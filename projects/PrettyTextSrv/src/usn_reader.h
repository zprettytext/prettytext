#pragma once
// ---------------------------------------------------------------------------
// usn_reader.h - multi-volume USN journal reader (see usn_design.md).
//
// One reader thread owns every volume's journal handle, its single OVERLAPPED request, its
// event and its read buffer, and waits on all of them with WaitForMultipleObjects. Parsed
// batches go into a bounded ChangeQueue; the owner consumes them on its own thread (the
// service's DB writer) and commits the index plus the per-volume checkpoint there.
//
// Properties this module guarantees:
//   - at most one outstanding FSCTL_READ_USN_JOURNAL per volume, one buffer and one event;
//   - OVERLAPPED / buffer / event / handle are never freed while the request may still write
//     to them (CancelIoEx + GetOverlappedResult first, a deliberate leak if that never
//     completes);
//   - every signaled event is processed, not just the lowest index WaitForMultipleObjects
//     reports (no starvation by wait-array order);
//   - handles are opened, queried and closed only on the reader thread;
//   - the reader cursor advances per volume and is independent of the committed checkpoint;
//   - the queue is bounded: a full queue stops new reads instead of dropping changes.
// ---------------------------------------------------------------------------
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common.h"
#include "usn.h"

namespace pti {
namespace usn {

// One parsed FSCTL_READ_USN_JOURNAL response, ready to be applied.
struct Batch {
    u32                 serial = 0;
    i64                 startUsn = 0;   // position the request started at
    i64                 nextUsn = 0;    // continuation USN (the reader cursor after this batch)
    std::vector<Change> changes;
};

// Something the reader has to report about a volume. Events are never dropped, even when the
// batch queue is full: the owner has to learn about a volume it can no longer read.
struct VolumeEvent {
    enum class Kind {
        Attached,   // journal opened, saved position validated: the tail is live now
        Detached,   // the handle is closed on request; the owner may replace the generation
        Stalled,    // journal id / window / record format is unusable: full rescan required
        Failed,     // open or read failed (device gone, access denied, ...)
    };
    Kind        kind      = Kind::Failed;
    u32         serial    = 0;
    std::string label;
    u64         journalId = 0;
    i64         readUsn   = 0;   // position the reader had reached
    i64         firstUsn  = 0;
    i64         lowestValidUsn = 0;
    i64         nextUsn   = 0;
    std::string detail;
};

struct Item {
    enum class Kind { Batch, Event } kind = Kind::Batch;
    Batch       batch;
    VolumeEvent event;
};

// Bounded reader -> writer queue (design §9). The reader refuses a batch when the queue is
// full and then pauses its reads (backpressure); the writer takes one item at a time and
// signals `spaceEvent` so the reader re-evaluates.
class ChangeQueue {
public:
    ChangeQueue(size_t maxBatches = 128, size_t maxBytes = 32u << 20);
    ChangeQueue(const ChangeQueue&) = delete;
    ChangeQueue& operator=(const ChangeQueue&) = delete;

    // Event the consumer sets whenever an item leaves the queue (an auto-reset event owned by
    // the reader). Atomic: the reader installs/clears it while the consumer may be taking.
    void setSpaceEvent(HANDLE ev) { space_.store(ev); }

    // False means the queue is full; `b` is left untouched and the caller retries later.
    // True after close(): the batch is discarded, the consumer is gone.
    bool pushBatch(Batch&& b);
    // Always accepted (dropped after close()).
    void pushEvent(VolumeEvent e);

    // Blocks up to `timeoutMs`. False on timeout, or when closed and drained.
    bool take(Item& out, DWORD timeoutMs);
    void close();
    bool full() const;

private:
    mutable std::mutex      mtx_;
    std::condition_variable cv_;
    std::deque<Item>        items_;
    size_t                  batches_ = 0;
    size_t                  bytes_   = 0;
    size_t                  maxBatches_;
    size_t                  maxBytes_;
    bool                    closed_  = false;
    std::atomic<HANDLE>     space_{ nullptr };
};

// What the reader needs to take over one volume's journal.
struct VolumeSpec {
    std::wstring device;             // \\.\C:
    std::string  label;              // C:
    u32          serial = 0;
    // Position the index already reflects (the persisted checkpoint). The reader validates it
    // against the journal it finds and reports Stalled when the chain cannot be continued -
    // it never silently starts at a different position.
    u64 journalId = 0;
    i64 startUsn  = 0;
};

class Reader {
public:
    explicit Reader(ChangeQueue& queue);
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    bool start(std::string& err);
    // Stops submitting new requests, cancels whatever is pending, closes every handle and joins.
    // `stop()` must have run before the owner closes the index files.
    void stop();

    // Lifecycle requests; both only queue a command for the reader thread.
    // Each one is answered with a VolumeEvent (Attached / Detached / Stalled / Failed).
    void addVolume(const VolumeSpec& spec);
    void detachVolume(u32 serial);

    // WaitForMultipleObjects handles the control event plus one event per outstanding request:
    // MAXIMUM_WAIT_OBJECTS (64) minus the two reader-owned events.
    static constexpr size_t kMaxVolumes = MAXIMUM_WAIT_OBJECTS - 2;

private:
    enum class CommandKind { Add, Detach };
    struct Command {
        CommandKind kind = CommandKind::Add;
        VolumeSpec  spec;
        u32         serial = 0;
    };

    struct VolumeContext {
        VolumeSpec      spec;
        HANDLE          handle  = INVALID_HANDLE_VALUE;
        HANDLE          ioEvent = nullptr;
        OVERLAPPED      overlapped{};
        ReadRequest     request{};
        std::vector<u8> buffer;
        JournalData     journal{};
        i64             readUsn = 0;
        bool            ioPending = false;
        // Set when a completion did not advance the cursor: wait a moment instead of spinning.
        ULONGLONG       idleUntil = 0;
        // Parsed response waiting for room in the queue (the change must not be dropped).
        Batch           pending;
        bool            hasPending = false;
        // Set when the context is finished; released by releaseDead() at a safe point.
        bool            dead = false;
        // A cancelled request never came back: the memory is leaked on purpose.
        bool            abandoned = false;
    };

    void threadMain();
    bool processCommands();      // false: a stop was requested
    void submitReads();
    void submitRead(VolumeContext& ctx);
    void completeRead(VolumeContext& ctx);
    void deliverPending(VolumeContext& ctx, bool force);
    void startVolume(const VolumeSpec& spec);
    void detachSerial(u32 serial, bool notify);
    void fail(VolumeContext& ctx, VolumeEvent::Kind kind, const std::string& detail);
    void pushEvent(const VolumeContext& ctx, VolumeEvent::Kind kind, const std::string& detail);
    void cancelPending(VolumeContext& ctx);
    void releaseDead();
    void detachAll();
    void closeOwnHandles();
    VolumeContext* find(u32 serial);

    ChangeQueue&                      queue_;
    std::vector<std::unique_ptr<VolumeContext>> vols_;
    // Contexts that could not be cancelled: never freed (see cancelPending).
    std::vector<std::unique_ptr<VolumeContext>> abandoned_;

    std::mutex          cmdMtx_;
    std::deque<Command> cmds_;
    bool                stopRequested_ = false;
    HANDLE              control_ = nullptr;   // manual reset: commands or stop
    HANDLE              space_   = nullptr;   // auto reset: the writer freed queue space
    std::thread         thread_;
};

} // namespace usn
} // namespace pti
