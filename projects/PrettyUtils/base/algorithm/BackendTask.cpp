#include "stdafx.h"
#include "BackendTask.h"

namespace {

// Parallel worker count; PRETTYTEXT_WORKER_THREADS overrides it.
//   0 = no parallel pool: every worker task goes through the serial lane, which reproduces the
//       old "one worker thread for everything" behaviour (the quickest way to bisect a
//       concurrency bug in the field).
//   1..8 = that many parallel threads next to the serial lane.
constexpr size_t kDefaultParallelThreads = 2;

size_t ParallelThreadCount()
{
  wchar_t     buf[16] = {};
  const DWORD len     = ::GetEnvironmentVariableW(L"PRETTYTEXT_WORKER_THREADS", buf, 16);
  if (len > 0 && len < 16) {
    const int value = _wtoi(buf);
    if (value >= 0 && value <= 8) return (size_t)value;
  }
  return kDefaultParallelThreads;
}

// Runs one job: an escaping exception would take the whole process down, so it is logged here
// instead (the job's own reply/failure logging is already done, or was never going to be).
void RunJob(const std::function<void()>& job)
{
  try {
    job();
  } catch (const std::exception& e) {
    LOG(ERROR) << "[worker] task threw: " << e.what();
  } catch (...) {
    LOG(ERROR) << "[worker] task threw an unknown exception";
  }
}

// One-time setup shared by the lane and the pool threads.
void InitWorkerThread(const std::wstring& name)
{
  SetThreadName(name);
  // Tasks reach for the shell, GDI+ and HTTP stacks, which want an apartment. The threads never
  // exit, so there is no matching CoUninitialize; a failed call only means this thread already
  // had an apartment.
  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
}

} // namespace

BackendTaskPool& BackendTaskPool::Instance()
{
  // Never destroyed (see the header): tasks may still be running when the UI exits.
  static BackendTaskPool* pool = new BackendTaskPool();
  return *pool;
}

BackendTaskPool::BackendTaskPool() : _parallelThreads(ParallelThreadCount())
{
  // Detached: a blocked task must never keep the process alive.
  std::thread([this] { RunSerial(); }).detach();
  for (size_t i = 0; i < _parallelThreads; ++i)
    std::thread([this, i] { RunParallel(i); }).detach();
  LOG(INFO) << "[worker] backend started: 1 serial lane + " << _parallelThreads
            << " parallel thread(s)";
}

void BackendTaskPool::PostTask(const std::function<void()>& task)
{
  if (0 == _parallelThreads) {      // rollback mode: one worker thread for everything
    PostSerialTask(task);
    return;
  }
  {
    std::lock_guard<std::mutex> lk(_poolMtx);
    _poolQueue.push_back(task);
  }
  _poolCv.notify_one();      // an idle thread takes it right away
}

void BackendTaskPool::PostSerialTask(const std::function<void()>& task)
{
  {
    std::lock_guard<std::mutex> lk(_serialMtx);
    _serialQueue.push_back(task);
  }
  _serialCv.notify_one();
}

void BackendTaskPool::RunSerial()
{
  InitWorkerThread(L"back_task_serial");

  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lk(_serialMtx);
      _serialCv.wait(lk, [this] { return !_serialQueue.empty(); });
      job = std::move(_serialQueue.front());
      _serialQueue.pop_front();
    }
    RunJob(job);
  }
}

void BackendTaskPool::RunParallel(size_t index)
{
  wchar_t name[32] = {};
  swprintf_s(name, L"back_task_%zu", index);
  InitWorkerThread(name);

  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lk(_poolMtx);
      _poolCv.wait(lk, [this] { return !_poolQueue.empty(); });
      job = std::move(_poolQueue.front());
      _poolQueue.pop_front();
      _parallelBusy.fetch_add(1, std::memory_order_relaxed);
    }
    RunJob(job);
    _parallelBusy.fetch_sub(1, std::memory_order_relaxed);
  }
}
