#pragma once
namespace telemetry {

/// Manages a telemetry session.
///
/// A session begins when the SDK is initialized and ends at shutdown.
/// Each session has a unique ID (UUID v4), a start timestamp, and a
/// monotonically incrementing sequence number for event ordering.
class PRETTYTEXT_CLASS Session {
public:
    Session();

    /// The session's UUID v4 identifier.
    const std::string& id() const { return session_id_; }

    /// ISO 8601 UTC timestamp of when the session started.
    std::string started_at_iso() const;

    /// Monotonically incrementing event counter within this session.
    uint32_t sequence_number() const { return seq_; }

    /// Bump the sequence number. Called each time an event is recorded.
    uint32_t next_sequence() { return ++seq_; }

    /// Elapsed wall-clock time since session start.
    double elapsed_seconds() const;

private:
    std::string session_id_;
    std::chrono::system_clock::time_point started_at_;
    uint32_t seq_ = 0;
};

} // namespace telemetry
