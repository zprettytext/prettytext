#pragma once
#include "../mft.h"
#include "mmf_apply.h"
#include <cstring>
#include <functional>
#include <unordered_set>

namespace pti { namespace mmf {
// One reconciliation pass. Callers provide an authoritative reader and a notification sink.
template<class Read, class Notify>
bool reconcileRecords(Store& store, Applier& applier, const std::vector<u64>& records,
                      Read&& read, Notify&& notify, ApplyStats& stats, std::string& err,
                      const std::function<bool(u64)>& skip = {}) {
    // Depth bound of the parent walk: deeper chains are treated as unresolvable (skipped), so a
    // corrupt MFT cannot turn one USN batch into an unbounded recursion.
    constexpr size_t kMaxParentDepth = 128;
    std::unordered_set<u64> done, visiting;
    std::function<bool(u64)> reconcile = [&](u64 number) -> bool {
        number &= mmf::Applier::kFrnMask;
        // NTFS system records are not user-facing index entries.
        if (number < 16 && number != 5) return true;
        // The caller says this slot's row is newer than the MFT snapshot (it was indexed from a
        // journal record). Touching it would version the row back to the stale name/parent - also
        // for the parent walk below, which runs for records that are not in the batch at all.
        if (skip && skip(number)) return true;
        if (done.count(number)) return true;
        if (!visiting.insert(number).second || visiting.size() > kMaxParentDepth) {
            // Cyclic or absurdly deep parent chain: this link cannot be placed. Skipping it
            // beats failing the batch, which would rescan the whole volume and land here again.
            visiting.erase(number);
            ++stats.unresolvedParent;
            return true;
        }
        MftEntry current;
        const auto state = read(number, current, err);
        if (state == NtfsVolume::RecordState::Error) {
            // A slot the device would not hand over must not throw the batch away: the change
            // is dropped (counted) and the next reconciliation of this record picks it up.
            visiting.erase(number);
            done.insert(number);
            ++stats.unreadable;
            return true;
        }
        const RecId first = applier.findSlot(number);
        const Record* firstRecord = first == INVALID_REC ? nullptr : store.record(first);
        const u64 oldFrn = firstRecord ? firstRecord->frn : 0;
        std::vector<RecId> existing = firstRecord ? applier.links(oldFrn) : std::vector<RecId>{};
        std::vector<MftName> wanted;
        if (state == NtfsVolume::RecordState::Present) {
            wanted = current.names;
            if (wanted.empty() && !current.name.empty()) wanted.push_back({current.parentFrn, current.name});
            if (wanted.empty()) {
                // Live record without a (parsable) directory entry: nothing to index.
                visiting.erase(number);
                done.insert(number);
                ++stats.unresolvedParent;
                return true;
            }
            for (const auto& link : wanted) {
                if ((link.parentFrn & Applier::kFrnMask) != number && !reconcile(link.parentFrn)) return false;
            }
        }
        const bool dirLink = (current.attrs & 0x10) != 0;
        auto matches = [&](const Record& r, const MftName& link) {
            if (r.parentFrn != link.parentFrn) {
                // A directory that moved below a record this volume does not index keeps its
                // old parent link (see below). Accepting that recorded link keeps the row -
                // and every child that points at it - reachable, and versions the move once
                // instead of once per batch. Files are unaffected: moving a file changes no
                // parent link of its own.
                if (!dirLink || applier.find(link.parentFrn) != INVALID_REC) return false;
            }
            return r.nameLen == link.name.size() &&
                   std::memcmp(store.name(r), link.name.data(), link.name.size()) == 0;
        };
        std::vector<bool> matched(wanted.size(), false);
        // Directory moves must preserve the version chain so child records follow their
        // parent: Ev::Rename links the new version, which is what re-points every child. That
        // is why a directory takes this path even when its new parent is not in this volume's
        // index yet - apply() keeps the old parent link in that case, so the row (and the whole
        // subtree below it) stays reachable instead of being tombstoned here and rebuilt from
        // scratch later. NTFS directories have a single searchable directory entry.
        if (state == NtfsVolume::RecordState::Present && oldFrn == current.frn &&
            existing.size() == 1 && wanted.size() == 1 && dirLink) {
            const Record* old = store.record(existing[0]);
            if (old && !matches(*old, wanted[0])) {
                Ev ev{}; ev.kind = Ev::Rename; ev.frn = current.frn;
                ev.parentFrn = wanted[0].parentFrn; ev.name = wanted[0].name;
                ev.attrs = current.attrs; ev.size = current.size; ev.mtime = current.mtime;
                ev.metadataKnown = true;
                if (!applier.apply(ev, stats, err)) return false;
                const RecId changed = applier.find(current.frn);
                notify(number, existing[0], changed, oldFrn, state, current);
                existing.assign(1, changed);
            }
        }
        for (RecId id : existing) {
            const Record* r = store.record(id);
            size_t match = wanted.size();
            if (r && state == NtfsVolume::RecordState::Present && r->frn == current.frn) {
                for (size_t j = 0; j < wanted.size(); ++j)
                    if (!matched[j] && matches(*r, wanted[j])) { match = j; break; }
            }
            if (match == wanted.size()) {
                if (!applier.removeLink(id, stats, err)) return false;
                notify(number, id, INVALID_REC, oldFrn, state, current);
            } else {
                matched[match] = true;
                if (recSize(*r) != current.size ||
                    recMtime(*r) != ((current.mtime >> kMtimeShift) << kMtimeShift) ||
                    r->attrs != (u16)(current.attrs & ~ATTR_TOMBSTONE)) {
                    Record* write = store.mutableRecord(id);
                    if (!write) { err = "cannot update link metadata"; return false; }
                    setRecSize(*write, current.size); setRecMtime(*write, current.mtime);
                    write->attrs = (u16)(current.attrs & ~ATTR_TOMBSTONE);
                    ++stats.updated;
                    // The record kept its RecId: only metadata changed, and the client reads
                    // that live from the mapping. Reporting the id on both sides would make it
                    // erase and re-insert the row (duplicates in a field-sorted list), so the
                    // event is sent without ids - it still tells the client that this volume
                    // changed, which is what schedules its refresh.
                    notify(number, INVALID_REC, INVALID_REC, oldFrn, state, current);
                }
            }
        }
        for (size_t j = 0; j < wanted.size(); ++j) {
            if (matched[j]) continue;
            if ((wanted[j].parentFrn & Applier::kFrnMask) == number) {
                // A link that is its own parent cannot be placed; count it instead of failing.
                ++stats.unresolvedParent;
                continue;
            }
            // A row only becomes a path when its directory is in this volume's index: records
            // under a system record (<16), under a mount point into another volume, or whose
            // directory was deleted meanwhile have no resolvable parent. Skip the link (the
            // journal keeps delivering later changes) instead of rebuilding the volume.
            if (applier.find(wanted[j].parentFrn) == INVALID_REC) {
                ++stats.skippedLink;
                continue;
            }
            Ev ev{}; ev.frn = current.frn; ev.parentFrn = wanted[j].parentFrn;
            ev.name = wanted[j].name; ev.attrs = current.attrs;
            ev.size = current.size; ev.mtime = current.mtime; ev.metadataKnown = true;
            RecId id = INVALID_REC;
            if (!applier.addLink(ev, id, stats, err)) return false;
            notify(number, INVALID_REC, id, oldFrn, state, current);
        }
        visiting.erase(number);
        done.insert(number);
        return true;
    };
    for (u64 record : records) if (!reconcile(record)) return false;
    return true;
}
} }
