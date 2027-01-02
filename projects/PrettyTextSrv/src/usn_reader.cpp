// ---------------------------------------------------------------------------
// usn_reader.cpp - multi-volume USN journal reader (see usn_design.md)
// ---------------------------------------------------------------------------
#include "usn_reader.h"

#include <winioctl.h>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace pti {
namespace usn {

#ifndef FSCTL_READ_USN_JOURNAL
#define FSCTL_READ_USN_JOURNAL CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 46, METHOD_NEITHER, FILE_ANY_ACCESS)
#endif

namespace {

// One MiB per volume (design §13): a burst costs one completion, and an idle volume costs
// nothing at all - the request simply stays pending in the driver.
constexpr size_t kReadBufferBytes = 1u << 20;
// Upper bound on one WaitForMultipleObjects call, so commands and freed queue space are
// re-evaluated regularly even when nothing completes.
constexpr DWORD kWaitSliceMs = 1000;
// Upper bound on cancelling an outstanding request (detach / stop).
constexpr DWORD kCancelWaitMs = 5000;
// A completion that delivered nothing usable must not turn into a spin loop.
constexpr ULONGLONG kIdleRetryMs = 250;
// Complete a pending request as soon as *any* record exists: a single small change is
// delivered at once instead of waiting for a batch size, while the read still returns
// everything available, so a burst costs one wakeup rather than one per record.
constexpr u64 kBytesToWaitFor = 1;
// Kernel-side bound on a pending request. It completes when records arrive *or* when this
// expires (returning only the continuation USN), so a request can never stay pending forever:
// an idle volume costs one completion per window instead of an indefinite wait, which is the
// property the old cancel-per-round polling loop was working around.
constexpr u64 kKernelWaitMs = 5000;

std::string hexId(u64 id) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%08llx", (unsigned long long)id);
    return buf;
}

} // namespace

// ---------------------------------------------------------------------------
// ChangeQueue
// ---------------------------------------------------------------------------
ChangeQueue::ChangeQueue(size_t maxBatches, size_t maxBytes)
    : maxBatches_(maxBatches ? maxBatches : 1), maxBytes_(maxBytes ? maxBytes : 1) {}

bool ChangeQueue::pushBatch(Batch&& b) {
    // Size before the move: a failed push must leave `b` untouched so the caller can retry.
    size_t bytes = sizeof(Item) + b.changes.size() * sizeof(Change);
    for (const auto& c : b.changes) bytes += c.name.size();

    std::lock_guard<std::mutex> lk(mtx_);
    if (closed_) return true;                     // shutting down: the batch is dropped
    if (batches_ >= maxBatches_ || bytes_ + bytes > maxBytes_) return false;
    Item item;
    item.kind  = Item::Kind::Batch;
    item.batch = std::move(b);
    batches_ += 1;
    bytes_ += bytes;
    items_.push_back(std::move(item));
    cv_.notify_one();
    return true;
}

void ChangeQueue::pushEvent(VolumeEvent e) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (closed_) return;
    Item item;
    item.kind  = Item::Kind::Event;
    item.event = std::move(e);
    items_.push_back(std::move(item));
    cv_.notify_one();
}

bool ChangeQueue::take(Item& out, DWORD timeoutMs) {
    std::unique_lock<std::mutex> lk(mtx_);
    if (!cv_.wait_for(lk, std::chrono::milliseconds(timeoutMs),
                      [this] { return closed_ || !items_.empty(); }))
        return false;
    if (items_.empty()) return false;             // closed and drained
    out = std::move(items_.front());
    items_.pop_front();
    if (out.kind == Item::Kind::Batch) {
        --batches_;
        size_t bytes = sizeof(Item) + out.batch.changes.size() * sizeof(Change);
        for (const auto& c : out.batch.changes) bytes += c.name.size();
        bytes_ = bytes_ >= bytes ? bytes_ - bytes : 0;
    }
    const HANDLE space = space_.load();
    lk.unlock();
    if (space) ::SetEvent(space);                 // let the reader submit the next read
    return true;
}

void ChangeQueue::close() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        closed_ = true;
    }
    cv_.notify_all();
}

bool ChangeQueue::full() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return batches_ >= maxBatches_ || bytes_ >= maxBytes_;
}

// ---------------------------------------------------------------------------
// Reader
// ---------------------------------------------------------------------------
Reader::Reader(ChangeQueue& queue) : queue_(queue) {}

Reader::~Reader() {
    stop();
    closeOwnHandles();
}

bool Reader::start(std::string& err) {
    if (thread_.joinable()) return true;
    control_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);    // manual reset: commands/stop
    space_   = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);   // auto reset: queue space
    if (!control_ || !space_) {
        err = "CreateEvent failed: " + lastErrorText(::GetLastError());
        closeOwnHandles();
        return false;
    }
    queue_.setSpaceEvent(space_);
    {
        std::lock_guard<std::mutex> lk(cmdMtx_);
        stopRequested_ = false;
    }
    thread_ = std::thread(&Reader::threadMain, this);
    return true;
}

void Reader::stop() {
    if (!thread_.joinable()) return;
    {
        std::lock_guard<std::mutex> lk(cmdMtx_);
        stopRequested_ = true;
    }
    // Drop the queue's reference first: a take() racing with the join must not set an event that
    // is about to be closed.
    queue_.setSpaceEvent(nullptr);
    if (control_) ::SetEvent(control_);
    thread_.join();
    // Every handle and buffer is released here, after the last completion was recycled.
    closeOwnHandles();
}

void Reader::addVolume(const VolumeSpec& spec) {
    if (!control_) {
        logErr("[usn] %s: reader is not running; volume not monitored\n", spec.label.c_str());
        return;
    }
    {
        std::lock_guard<std::mutex> lk(cmdMtx_);
        Command cmd;
        cmd.kind = CommandKind::Add;
        cmd.spec = spec;
        cmds_.push_back(std::move(cmd));
    }
    ::SetEvent(control_);
}

void Reader::detachVolume(u32 serial) {
    if (!control_) return;
    {
        std::lock_guard<std::mutex> lk(cmdMtx_);
        Command cmd;
        cmd.kind = CommandKind::Detach;
        cmd.serial = serial;
        cmds_.push_back(std::move(cmd));
    }
    ::SetEvent(control_);
}

Reader::VolumeContext* Reader::find(u32 serial) {
    for (auto& v : vols_) {
        if (!v->dead && v->spec.serial == serial) return v.get();
    }
    return nullptr;
}

void Reader::pushEvent(const VolumeContext& ctx, VolumeEvent::Kind kind,
                       const std::string& detail) {
    VolumeEvent ev;
    ev.kind      = kind;
    ev.serial    = ctx.spec.serial;
    ev.label     = ctx.spec.label;
    ev.journalId = ctx.journal.journalId;
    ev.readUsn   = ctx.readUsn;
    ev.firstUsn  = ctx.journal.firstUsn;
    ev.lowestValidUsn = ctx.journal.lowestValidUsn;
    ev.nextUsn   = ctx.journal.nextUsn;
    ev.detail    = detail;
    queue_.pushEvent(std::move(ev));
}

void Reader::startVolume(const VolumeSpec& spec) {
    if (find(spec.serial)) {
        logErr("[usn] %s: already monitored\n", spec.label.c_str());
        return;
    }
    auto ctx = std::make_unique<VolumeContext>();
    ctx->spec = spec;

    if (vols_.size() >= kMaxVolumes) {
        logErr("[usn] %s: %zu volume(s) per reader is the WaitForMultipleObjects limit; this "
               "volume is not monitored\n", spec.label.c_str(), kMaxVolumes);
        pushEvent(*ctx, VolumeEvent::Kind::Failed,
                  "reader wait-object limit reached; volume is not monitored");
        return;
    }

    ctx->ioEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ctx->ioEvent) {
        const DWORD error = ::GetLastError();
        pushEvent(*ctx, VolumeEvent::Kind::Failed,
                  "CreateEvent failed: " + lastErrorText(error));
        logErr("[usn] %s: CreateEvent failed: %s\n", spec.label.c_str(),
               lastErrorText(error).c_str());
        return;
    }
    ctx->buffer.resize(kReadBufferBytes);

    ctx->handle = usn::openVolume(spec.device);
    if (ctx->handle == INVALID_HANDLE_VALUE) {
        const DWORD error = ::GetLastError();
        pushEvent(*ctx, VolumeEvent::Kind::Failed,
                  "open volume failed: " + lastErrorText(error));
        logErr("[usn] %s: open %ls failed: %s\n", spec.label.c_str(), spec.device.c_str(),
               lastErrorText(error).c_str());
        ::CloseHandle(ctx->ioEvent);
        return;
    }

    std::string err;
    if (!queryJournal(ctx->handle, ctx->journal, err)) {
        pushEvent(*ctx, VolumeEvent::Kind::Failed, err);
        logErr("[usn] %s: %s\n", spec.label.c_str(), err.c_str());
        ::CloseHandle(ctx->handle);
        ::CloseHandle(ctx->ioEvent);
        return;
    }
    logMsg("[usn] %s: journal %lld..%lld (id %s)\n", spec.label.c_str(),
           (long long)ctx->journal.firstUsn, (long long)ctx->journal.nextUsn,
           hexId(ctx->journal.journalId).c_str());

    // Every (re)connect re-validates the saved position against the journal that is really
    // there. A silent jump would leave a hole in the index, so an unusable chain is reported as
    // Stalled and the owner rescans the volume (design §4.2 / §11).
    const char* why = nullptr;
    if (spec.journalId == 0) {
        why = "no saved journal position";
    } else if (ctx->journal.journalId != spec.journalId) {
        why = "journal identity changed";
    } else if (spec.startUsn < ctx->journal.firstUsn ||
               spec.startUsn < ctx->journal.lowestValidUsn) {
        why = "saved position is older than the journal window";
    } else if (spec.startUsn > ctx->journal.nextUsn) {
        why = "saved position is beyond the journal";
    }
    if (why) {
        const std::string detail =
            std::string(why) + " (saved usn " + std::to_string(spec.startUsn) + ", journal " +
            std::to_string(ctx->journal.firstUsn) + ".." +
            std::to_string(ctx->journal.nextUsn) + " id " + hexId(ctx->journal.journalId) + ")";
        pushEvent(*ctx, VolumeEvent::Kind::Stalled, detail);
        logErr("[usn] %s: %s\n", spec.label.c_str(), detail.c_str());
        ::CloseHandle(ctx->handle);
        ::CloseHandle(ctx->ioEvent);
        return;
    }

    ctx->readUsn = spec.startUsn;
    pushEvent(*ctx, VolumeEvent::Kind::Attached, std::string());
    vols_.push_back(std::move(ctx));
}

void Reader::detachSerial(u32 serial, bool notify) {
    VolumeContext* ctx = find(serial);
    if (!ctx) return;
    // Whatever was already parsed has to reach the owner before it learns the volume is gone.
    deliverPending(*ctx, true);
    ctx->dead = true;
    if (notify) pushEvent(*ctx, VolumeEvent::Kind::Detached, std::string());
}

void Reader::fail(VolumeContext& ctx, VolumeEvent::Kind kind, const std::string& detail) {
    if (ctx.dead) return;
    deliverPending(ctx, true);
    ctx.dead = true;
    pushEvent(ctx, kind, detail);
    logErr("[usn] %s: %s\n", ctx.spec.label.c_str(), detail.c_str());
}

void Reader::deliverPending(VolumeContext& ctx, bool force) {
    if (!ctx.hasPending) return;
    if (!force && queue_.full()) return;      // reader pauses instead of dropping the change
    const i64 next  = ctx.pending.nextUsn;
    Batch     batch = std::move(ctx.pending);
    ctx.hasPending  = false;
    if (!queue_.pushBatch(std::move(batch))) {
        if (force) {
            // Shutting down (the queue is closed): drop the batch but keep the cursor, so the
            // persisted checkpoint stays behind the change and a restart replays it.
            logErr("[usn] %s: dropping the batch at usn %lld (queue closed)\n",
                   ctx.spec.label.c_str(), (long long)next);
            return;
        }
        // The queue filled up in the meantime; pushBatch left the batch untouched.
        ctx.pending    = std::move(batch);
        ctx.hasPending = true;
        return;
    }
    // The reader cursor advances only once the batch was accepted (design §9): the committed
    // position stays behind until the writer applied it.
    ctx.readUsn = next;
}

void Reader::submitRead(VolumeContext& ctx) {
    ctx.request.startUsn          = ctx.readUsn;
    ctx.request.reasonMask        = kIndexReasons;
    ctx.request.returnOnlyOnClose = 0;
    ctx.request.timeout           = kKernelWaitMs;
    ctx.request.bytesToWaitFor    = kBytesToWaitFor;
    ctx.request.usnJournalId      = ctx.journal.journalId;

    ::ResetEvent(ctx.ioEvent);
    std::memset(&ctx.overlapped, 0, sizeof(ctx.overlapped));
    ctx.overlapped.hEvent = ctx.ioEvent;

    DWORD bytes = 0;
    if (::DeviceIoControl(ctx.handle, FSCTL_READ_USN_JOURNAL, &ctx.request, sizeof(ctx.request),
                          ctx.buffer.data(), (DWORD)ctx.buffer.size(), &bytes, &ctx.overlapped)) {
        // Synchronous completion: process it here, the event will not be signaled.
        completeRead(ctx);
        return;
    }
    const DWORD error = ::GetLastError();
    if (error == ERROR_IO_PENDING) {
        ctx.ioPending = true;
        return;
    }
    fail(ctx, VolumeEvent::Kind::Failed,
         "FSCTL_READ_USN_JOURNAL failed: " + lastErrorText(error));
}

void Reader::submitReads() {
    for (size_t i = 0; i < vols_.size(); ++i) {
        VolumeContext& ctx = *vols_[i];
        if (ctx.dead || ctx.handle == INVALID_HANDLE_VALUE) continue;
        if (ctx.ioPending || ctx.hasPending) continue;
        if (::GetTickCount64() < ctx.idleUntil) continue;
        // Backpressure: a full queue pauses every read instead of growing without bound.
        if (queue_.full()) return;
        submitRead(ctx);
    }
}

void Reader::completeRead(VolumeContext& ctx) {
    ctx.ioPending = false;
    if (ctx.dead) return;

    DWORD bytes = 0;
    if (!::GetOverlappedResult(ctx.handle, &ctx.overlapped, &bytes, FALSE)) {
        const DWORD error = ::GetLastError();
        if (error == ERROR_OPERATION_ABORTED) return;   // detached or stopping
        fail(ctx, VolumeEvent::Kind::Failed, "journal read failed: " + lastErrorText(error));
        return;
    }
    if (bytes < sizeof(i64)) {
        ctx.idleUntil = ::GetTickCount64() + kIdleRetryMs;
        return;
    }

    Batch       batch;
    std::string err;
    u64         skipped = 0;
    batch.serial   = ctx.spec.serial;
    batch.startUsn = ctx.readUsn;
    if (!parseJournalBuffer(ctx.buffer.data(), bytes, batch.changes, batch.nextUsn, err,
                            &skipped)) {
        fail(ctx, VolumeEvent::Kind::Stalled,
             "unparsable journal response at usn " + std::to_string(batch.startUsn) + ": " + err);
        return;
    }
    if (skipped) {
        logMsg("[usn] %s: skipped %llu record(s) of an unsupported journal version (only V2 is "
               "indexed)\n", ctx.spec.label.c_str(), (unsigned long long)skipped);
    }
    if (batch.nextUsn < batch.startUsn) {
        fail(ctx, VolumeEvent::Kind::Stalled, "journal continuation moved backwards");
        return;
    }
    if (batch.nextUsn == batch.startUsn) {
        // Nothing new: ask again shortly instead of spinning on an immediate completion.
        ctx.idleUntil = ::GetTickCount64() + kIdleRetryMs;
        return;
    }
    if (batch.changes.empty()) {
        // The kernel skipped everything (reason mask): only the cursor moves, there is nothing
        // for the writer to apply.
        ctx.readUsn = batch.nextUsn;
        return;
    }
    ctx.pending    = std::move(batch);
    ctx.hasPending = true;
}

void Reader::cancelPending(VolumeContext& ctx) {
    if (!ctx.ioPending) return;
    if (!::CancelIoEx(ctx.handle, &ctx.overlapped)) {
        const DWORD error = ::GetLastError();
        if (error != ERROR_NOT_FOUND) {
            logErr("[usn] %s: CancelIoEx failed: %s\n", ctx.spec.label.c_str(),
                   lastErrorText(error).c_str());
        }
    }
    if (::WaitForSingleObject(ctx.ioEvent, kCancelWaitMs) != WAIT_OBJECT_0) {
        // The driver never completed the request. Closing the handle, the event or freeing the
        // buffer would hand memory back while the kernel may still write into it, so the whole
        // context is leaked on purpose (design §10.2).
        ctx.abandoned = true;
        logErr("[usn] %s: the cancelled journal read did not complete within %lu ms; leaking its "
               "context instead of freeing memory the driver may still own\n",
               ctx.spec.label.c_str(), (unsigned long)kCancelWaitMs);
        return;
    }
    DWORD bytes = 0;
    if (!::GetOverlappedResult(ctx.handle, &ctx.overlapped, &bytes, FALSE)) {
        const DWORD error = ::GetLastError();
        if (error != ERROR_OPERATION_ABORTED) {
            logErr("[usn] %s: cancelled journal read ended with %s\n", ctx.spec.label.c_str(),
                   lastErrorText(error).c_str());
        }
    }
    ctx.ioPending = false;
}

void Reader::releaseDead() {
    for (size_t i = 0; i < vols_.size();) {
        VolumeContext& ctx = *vols_[i];
        if (!ctx.dead) {
            ++i;
            continue;
        }
        cancelPending(ctx);
        if (ctx.abandoned) {
            abandoned_.push_back(std::move(vols_[i]));
        } else {
            if (ctx.handle != INVALID_HANDLE_VALUE) {
                ::CloseHandle(ctx.handle);
                ctx.handle = INVALID_HANDLE_VALUE;
            }
            if (ctx.ioEvent) {
                ::CloseHandle(ctx.ioEvent);
                ctx.ioEvent = nullptr;
            }
        }
        vols_.erase(vols_.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

bool Reader::processCommands() {
    std::deque<Command> cmds;
    {
        std::lock_guard<std::mutex> lk(cmdMtx_);
        if (stopRequested_) return false;
        cmds.swap(cmds_);
    }
    for (const auto& cmd : cmds) {
        if (cmd.kind == CommandKind::Add) {
            startVolume(cmd.spec);
        } else {
            detachSerial(cmd.serial, true);
        }
    }
    return true;
}

void Reader::threadMain() {
    for (;;) {
        releaseDead();
        if (!processCommands()) break;

        for (size_t i = 0; i < vols_.size(); ++i) {
            if (vols_[i]->hasPending) deliverPending(*vols_[i], false);
        }
        submitReads();

        // Wait array: the control event, the queue-space event and one event per outstanding
        // request. It is built and used only on this thread (design §6.3).
        std::vector<HANDLE>         handles;
        std::vector<VolumeContext*> waiting;
        handles.reserve(vols_.size() + 2);
        waiting.reserve(vols_.size());
        handles.push_back(control_);
        handles.push_back(space_);
        for (size_t i = 0; i < vols_.size(); ++i) {
            VolumeContext& ctx = *vols_[i];
            if (ctx.dead || !ctx.ioPending) continue;
            handles.push_back(ctx.ioEvent);
            waiting.push_back(&ctx);
        }

        const DWORD result = ::WaitForMultipleObjects((DWORD)handles.size(), handles.data(),
                                                     FALSE, kWaitSliceMs);
        if (result == WAIT_FAILED) {
            logErr("[usn] WaitForMultipleObjects failed: %s\n",
                   lastErrorText(::GetLastError()).c_str());
            ::Sleep(kWaitSliceMs);
            continue;
        }
        if (result == WAIT_TIMEOUT) continue;

        if (::WaitForSingleObject(control_, 0) == WAIT_OBJECT_0) {
            ::ResetEvent(control_);
            // Commands first. Requests that already completed stay signaled, so the next pass
            // still sees them.
            continue;
        }
        // Several events can be signaled at once and WaitForMultipleObjects only names the
        // lowest index, so every pending request is checked (design §6.2): no starvation.
        for (size_t i = 0; i < waiting.size(); ++i) {
            VolumeContext& ctx = *waiting[i];
            if (!ctx.ioPending || ctx.dead) continue;
            if (::WaitForSingleObject(ctx.ioEvent, 0) == WAIT_OBJECT_0) completeRead(ctx);
        }
    }
    detachAll();
}

void Reader::detachAll() {
    // No new requests; every outstanding one is recycled before anything is freed. No events:
    // the owner may already be gone (design §10.3).
    for (size_t i = 0; i < vols_.size(); ++i) {
        if (!vols_[i]->dead) {
            deliverPending(*vols_[i], true);
            vols_[i]->dead = true;
        }
    }
    releaseDead();
}

void Reader::closeOwnHandles() {
    // A context whose request never completed is left allocated on purpose: freeing it would
    // let the kernel write into released memory (see cancelPending).
    for (size_t i = 0; i < abandoned_.size(); ++i) abandoned_[i].release();
    abandoned_.clear();
    for (size_t i = 0; i < vols_.size(); ++i) {
        if (vols_[i]->handle != INVALID_HANDLE_VALUE) ::CloseHandle(vols_[i]->handle);
        if (vols_[i]->ioEvent) ::CloseHandle(vols_[i]->ioEvent);
    }
    vols_.clear();
    if (control_) {
        ::CloseHandle(control_);
        control_ = nullptr;
    }
    if (space_) {
        ::CloseHandle(space_);
        space_ = nullptr;
    }
}

} // namespace usn
} // namespace pti
