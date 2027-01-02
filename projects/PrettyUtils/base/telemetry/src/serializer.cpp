#include "stdafx.h"
#include "serializer.h"


namespace telemetry::serializer {

namespace {

void escape_json(const std::string& src, std::ostringstream& out) {
    for (char c : src) {
        switch (c) {
        case '"':  out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\b': out << "\\b";  break;
        case '\f': out << "\\f";  break;
        case '\n': out << "\\n";  break;
        case '\r': out << "\\r";  break;
        case '\t': out << "\\t";  break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out << "\\u00" << "0123456789abcdef"[(c >> 4) & 0xF]
                    << "0123456789abcdef"[c & 0xF];
            } else {
                out << c;
            }
        }
    }
}

void write_properties(std::ostringstream& out,
                      const std::map<std::string, std::string>& props) {
    out << "{";
    bool first = true;
    for (const auto& [key, value] : props) {
        if (!first) out << ",";
        first = false;
        out << "\"";
        escape_json(key, out);
        out << "\":\"";
        escape_json(value, out);
        out << "\"";
    }
    out << "}";
}

void write_metrics(std::ostringstream& out,
                   const std::map<std::string, double>& metrics) {
    out << "{";
    bool first = true;
    for (const auto& [key, value] : metrics) {
        if (!first) out << ",";
        first = false;
        out << "\"";
        escape_json(key, out);
        out << "\":" << value;
    }
    out << "}";
}

void write_event(std::ostringstream& out, const TelemetryEvent& event) {
    out << "{"
        << "\"id\":\"";   escape_json(event.id, out);        out << "\","
        << "\"session_id\":\""; escape_json(event.session_id, out); out << "\","
        << "\"timestamp\":\"";  escape_json(event.timestamp, out);  out << "\","
        << "\"category\":\"" << category_to_string(event.category) << "\","
        << "\"name\":\"";  escape_json(event.name, out);     out << "\","
        << "\"properties\":";
    write_properties(out, event.properties);
    out << ",\"metrics\":";
    write_metrics(out, event.metrics);
    out << "}";
}

} // namespace

std::string serialize_batch(const TelemetryBatch& batch) {
    if (batch.events.empty()) {
        return "";
    }

    std::ostringstream out;
    out << "{"
        << "\"batch_id\":\"";     escape_json(batch.batch_id, out);       out << "\","
        << "\"client_id\":\"";    escape_json(batch.client_id, out);      out << "\","
        << "\"client_version\":\""; escape_json(batch.client_version, out); out << "\","
        << "\"os_name\":\"";      escape_json(batch.os_name, out);        out << "\","
        << "\"os_version\":\"";   escape_json(batch.os_version, out);     out << "\","
        << "\"created_at\":\"";   escape_json(batch.created_at, out);     out << "\",";

    // Only emit when attributed; keeps unlogged batches byte-identical.
    if (!batch.account_id.empty()) {
        out << "\"account_id\":\""; escape_json(batch.account_id, out); out << "\",";
    }

    out << "\"events\":[";

    for (size_t i = 0; i < batch.events.size(); ++i) {
        if (i > 0) out << ",";
        write_event(out, batch.events[i]);
    }

    out << "]}";
    return out.str();
}

std::string serialize_event(const TelemetryEvent& event) {
    std::ostringstream out;
    write_event(out, event);
    return out.str();
}

} // namespace telemetry::serializer
