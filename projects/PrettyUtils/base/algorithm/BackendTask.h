#pragma once
// ---------------------------------------------------------------------------
// BackendTask.h - the background executors behind TaskManager's worker API.
//
//   serial lane   : one dedicated thread, FIFO. A task posted here never runs at the same time
//                   as another backend task, and is never blocked by the parallel pool.
//   parallel pool : N threads sharing one queue, so a task starts on whichever thread is idle;
//                   only when every thread is busy does it wait (FIFO, no starvation).
//
// Use the serial lane for any task that touches state which is not synchronized (shell/COM
// statics, cloud clients, the app database) - it keeps the old single-thread semantics for
// exactly those call sites. Everything else goes to the pool.
//
// Threads are created on first use, each gets its own COM apartment (STA) and a descriptive
// name (back_task_serial / back_task_0..N-1), and none of them is ever joined. The pool itself
// is allocated once and never destroyed: tasks may still be running when the UI exits, and
// tearing the queues down under a live thread is worse than leaking them at process exit.
//
// PRETTYTEXT_WORKER_THREADS overrides the number of parallel threads (default 2); 0 disables
// the pool entirely so every worker task goes through the serial lane, which is the old
// one-thread-for-everything behaviour and the quickest way to bisect a concurrency bug.
// ---------------------------------------------------------------------------
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

class PRETTYTEXT_CLASS BackendTaskPool
{
public:
  static BackendTaskPool& Instance();

  // May run concurrently with other pool tasks (no ordering guarantee across threads).
  void PostTask(const std::function<void()>& task);
  // Never runs concurrently with any other backend task: FIFO on its own thread.
  void PostSerialTask(const std::function<void()>& task);

  // Diagnostics (logging only).
  size_t ParallelCount() const { return _parallelThreads; }
  size_t ParallelBusy() const { return _parallelBusy.load(std::memory_order_relaxed); }

private:
  BackendTaskPool();
  BackendTaskPool(const BackendTaskPool&) = delete;
  BackendTaskPool& operator=(const BackendTaskPool&) = delete;

  void RunSerial();
  void RunParallel(size_t index);

  // The serial lane owns its lock and queue, so a backlog in the pool can never delay it.
  std::mutex                        _serialMtx;
  std::condition_variable           _serialCv;
  std::deque<std::function<void()>> _serialQueue;

  // One queue drained by all parallel threads.
  std::mutex                        _poolMtx;
  std::condition_variable           _poolCv;
  std::deque<std::function<void()>> _poolQueue;
  std::atomic<size_t>               _parallelBusy{ 0 };
  size_t                            _parallelThreads = 0;
};
