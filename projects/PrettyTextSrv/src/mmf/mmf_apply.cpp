// common.h first: it provides logMsg/logErr (and pulls windows.h in the order the CRT
// time headers need).
#include "../common.h"

#include "mmf_apply.h"
#include <algorithm>

namespace pti {
namespace mmf {

namespace {
// The table grows in doubling steps: a 2.8M-record volume needs ~6 reallocations of a
// <=12 MB array, which is still far cheaper than the hash table this replaces.
constexpr u64 kSlotGrain = 1u << 16;
} // namespace

void Applier::ensureSlot(u64 n) {
    if (n < slot_.size()) return;
    u64 want = slot_.empty() ? kSlotGrain : slot_.size();
    while (want <= n) want *= 2;
    slot_.resize((size_t)want, INVALID_REC);
}

void Applier::setSlot(u64 frn, RecId id) {
    const u64 n = frnKey(frn);
    ensureSlot(n);
    slot_[n] = id;
}

void Applier::clearSlot(u64 frn) {
    const u64 n = frnKey(frn);
    if (n < slot_.size()) slot_[n] = INVALID_REC;
}

bool Applier::attach(Store& st, std::string& err) {
    st_ = &st;
    slot_.clear();
    extras_.clear();
    const Header* h = st.header();
    if (!h) { err = "store not mapped"; return false; }

    u64 collapsed = 0;
    u64 maxRec    = 0;
    for (u64 i = 0; i < h->count; ++i) {
        const Record* r = st.record((RecId)i);
        // Only the current version of an frn owns a slot; older versions (nextVersion != 0)
        // are reached through the chain, and tombstoned records are gone.
        if (!r || tombstoned(*r) || r->nextVersion != 0) continue;

        const u64 n = frnKey(r->frn);
        ensureSlot(n);
        const RecId prev = slot_[n];
        if (prev != INVALID_REC) {
            const Record* p = st.record(prev);
            if (p && p->frn == r->frn) {
                extras_[n].push_back((RecId)i);
                if (n > maxRec) maxRec = n;
                continue;
            }
            if (p && st.tombstone(prev)) ++collapsed;
            auto x = extras_.find(n);
            if (x != extras_.end()) {
                for (RecId id : x->second) if (st.tombstone(id)) ++collapsed;
                extras_.erase(x);
            }
        }
        slot_[n] = (RecId)i;
        if (n > maxRec) maxRec = n;
    }
    if (!slot_.empty()) {
        // Trim the doubling overshoot: the final size is the real record-number range.
        slot_.resize((size_t)maxRec + 1, INVALID_REC);
        slot_.shrink_to_fit();
    }
    if (collapsed)
        logMsg("mmf: attach() tombstoned %llu duplicate current record(s)\n",
               (unsigned long long)collapsed);
    logMsg("mmf: attach(): %llu record(s), frn table %zu slot(s) (%.1f MB)\n",
           (unsigned long long)h->count, slot_.size(), (double)bytes() / (1024.0 * 1024.0));
    return true;
}

std::vector<RecId> Applier::links(u64 frn) const {
    std::vector<RecId> result;
    const RecId first = find(frn);
    if (first == INVALID_REC) return result;
    result.push_back(first);
    auto it = extras_.find(frnKey(frn));
    if (it != extras_.end()) result.insert(result.end(), it->second.begin(), it->second.end());
    return result;
}

void Applier::retireSlotForReuse(u64 frn, ApplyStats& stats) {
    const u64 n = frnKey(frn);
    for (int guard = 0; guard < 16; ++guard) {
        if (n >= slot_.size()) return;
        const RecId cur = slot_[n];
        if (cur == INVALID_REC) return;
        const Record* r = st_->record(cur);
        if (r && !tombstoned(*r) && r->frn == frn) return;      // still the owner of the number
        if (r && !tombstoned(*r)) {
            // The previous file of this number is gone (the journal reused the record number).
            // removeLink retires the row and moves the slot on to the next link of that file.
            std::string ignored;
            if (removeLink(cur, stats, ignored)) continue;
        }
        // A tombstone (or a row that cannot be removed): just drop the pointer.
        auto it = extras_.find(n);
        if (it != extras_.end()) {
            auto pos = std::find(it->second.begin(), it->second.end(), cur);
            if (pos != it->second.end()) it->second.erase(pos);
            if (it->second.empty()) extras_.erase(it);
        }
        slot_[n] = INVALID_REC;
        return;
    }
}

bool Applier::addLink(const Ev& ev, RecId& id, ApplyStats& stats, std::string& err) {
    if (!st_) { err = "applier not attached"; return false; }
    const RecId parent = find(ev.parentFrn);
    if (parent == INVALID_REC) { err = "link parent absent"; return false; }
    const u64 n = frnKey(ev.frn);
    ensureSlot(n);
    if (slot_[n] != INVALID_REC && find(ev.frn) == INVALID_REC)
        retireSlotForReuse(ev.frn, stats);
    if (slot_[n] != INVALID_REC && find(ev.frn) == INVALID_REC) {
        err = "slot occupied by another sequence"; return false;
    }
    if (!st_->appendRecord(ev.frn, ev.parentFrn, ev.name, ev.attrs, ev.size, ev.mtime, parent, id, err)) return false;
    if (slot_[n] == INVALID_REC) slot_[n] = id;
    else extras_[n].push_back(id);
    ++stats.appended;
    return true;
}

bool Applier::removeLink(RecId id, ApplyStats& stats, std::string& err) {
    const Record* r = st_ ? st_->record(id) : nullptr;
    if (!r || tombstoned(*r)) { err = "invalid link"; return false; }
    const u64 n = frnKey(r->frn);
    if (n >= slot_.size()) { err = "missing link slot"; return false; }
    auto it = extras_.find(n);
    if (slot_[n] == id) {
        if (it != extras_.end() && !it->second.empty()) {
            slot_[n] = it->second.back(); it->second.pop_back();
            if (it->second.empty()) extras_.erase(it);
        } else slot_[n] = INVALID_REC;
    } else {
        if (it == extras_.end()) { err = "unknown link"; return false; }
        auto found = std::find(it->second.begin(), it->second.end(), id);
        if (found == it->second.end()) { err = "unknown link"; return false; }
        it->second.erase(found);
        if (it->second.empty()) extras_.erase(it);
    }
    if (!st_->tombstone(id)) { err = "tombstone failed"; return false; }
    ++stats.tombstoned;
    return true;
}

RecId Applier::findNamed(u64 frn, u64 parentFrn, const std::string& name) const {
    for (RecId link : links(frn)) {
        const Record* r = st_->record(link);
        if (!r || tombstoned(*r)) continue;
        if (r->parentFrn != parentFrn || r->nameLen != name.size()) continue;
        if (std::memcmp(st_->name(*r), name.data(), name.size()) == 0) return link;
    }
    return INVALID_REC;
}

bool Applier::addLinkIfMissing(const Ev& ev, RecId& id, ApplyStats& stats, std::string& err) {
    const RecId found = findNamed(ev.frn, ev.parentFrn, ev.name);
    if (found != INVALID_REC) {
        id = found;
        return true;
    }
    return addLink(ev, id, stats, err);
}

void Applier::replaceLink(u64 frn, RecId oldId, RecId newId) {
    const u64 n = frnKey(frn);
    if (n < slot_.size() && slot_[n] == oldId) {
        slot_[n] = newId;
        return;
    }
    auto it = extras_.find(n);
    if (it == extras_.end()) return;
    for (RecId& id : it->second) {
        if (id == oldId) {
            id = newId;
            return;
        }
    }
}

bool Applier::renameLink(RecId oldId, const Ev& ev, ApplyStats& stats, std::string& err) {
    if (!st_) { err = "applier not attached"; return false; }
    const Record* old = oldId == INVALID_REC ? nullptr : st_->record(oldId);
    if (!old || tombstoned(*old)) { err = "rename: invalid link"; return false; }
    const RecId parent = ev.parentFrn ? find(ev.parentFrn) : INVALID_REC;
    // A parent this volume does not index yet must not cost the batch: keep the old parent link so
    // the version chain - and every child record that points at this row - stays reachable.
    const bool        keptParent = parent == INVALID_REC;
    const std::string nm     = ev.name.empty() ? std::string(st_->name(*old), old->nameLen)
                                               : ev.name;
    RecId             id     = INVALID_REC;
    if (!st_->appendRecord(ev.frn, keptParent ? old->parentFrn : ev.parentFrn, nm,
                           (ev.metadataKnown || ev.attrs) ? ev.attrs : old->attrs,
                           (ev.metadataKnown || ev.size) ? ev.size : recSize(*old),
                           (ev.metadataKnown || ev.mtime) ? ev.mtime : recMtime(*old),
                           keptParent ? old->parent : parent, id, err))
        return false;
    if (!st_->linkVersion(oldId, id)) { err = "linkVersion failed"; return false; }
    replaceLink(ev.frn, oldId, id);
    ++stats.appended;
    ++stats.versioned;
    return true;
}

bool Applier::apply(const Ev& ev, ApplyStats& stats, std::string& err) {
    if (!st_) { err = "applier not attached"; return false; }
    RecId cur = find(ev.frn);
    if (cur != INVALID_REC) {
        const Record* r = st_->record(cur);
        // A slot can point at a record that was already tombstoned (a delete whose event
        // we missed): treat the frn as unknown so the file is indexed again.
        if (!r || tombstoned(*r)) cur = INVALID_REC;
    }

    switch (ev.kind) {
    case Ev::Delete:
        if (cur == INVALID_REC) {                 // created before the index was built
            ++stats.ignored;
            return true;
        }
        // Reconciliation removes the exact link it matched (see removeLink) and never calls
        // this. For a named event only the matching directory entry goes away - a hard-linked
        // file keeps its other paths; an unnamed event means "this file is gone" and drops
        // every link.
        for (RecId link : links(ev.frn)) {
            const Record* r = st_->record(link);
            if (!r) { err = "delete: missing link record"; return false; }
            if (!ev.name.empty() &&
                (r->parentFrn != ev.parentFrn || r->nameLen != ev.name.size() ||
                 std::memcmp(st_->name(*r), ev.name.data(), r->nameLen) != 0))
                continue;
            if (!removeLink(link, stats, err)) return false;
        }
        return true;

    case Ev::Create: {
        if (cur != INVALID_REC)
            return apply(Ev{ Ev::Rename, ev.frn, ev.parentFrn, ev.name, ev.attrs, ev.size,
                             ev.mtime, ev.metadataKnown },
                         stats, err);
        const u64 slot = frnKey(ev.frn);
        if (slot < slot_.size() && slot_[slot] != INVALID_REC) {
            err = "MFT slot occupied by another sequence; rebuild required"; return false;
        }
        const RecId parent = find(ev.parentFrn);
        if (parent == INVALID_REC) {
            err = "create parent is absent; reconciliation required";
            return false;
        }
        RecId id = INVALID_REC;
        if (!st_->appendRecord(ev.frn, ev.parentFrn, ev.name, ev.attrs, ev.size, ev.mtime, parent,
                               id, err))
            return false;
        setSlot(ev.frn, id);
        ++stats.appended;
        return true;
    }

    case Ev::Write: {
        if (cur == INVALID_REC) {
            // A write for something we never saw: index it so the file shows up at all,
            // but only when the event carries a name (a nameless record is useless).
            if (ev.name.empty()) {
                ++stats.ignored;
                return true;
            }
            Ev c   = ev;
            c.kind = Ev::Create;
            return apply(c, stats, err);
        }
        // A write only changes size/mtime/attrs: update the records in place instead of
        // appending a version. This keeps hot files (logs, browser state, build output) from
        // growing the generation and the nextVersion chain.
        //
        // The write belongs to the file, not to one directory entry: every hard link of the frn
        // (the slot record plus the siblings in extras_) has to carry the new metadata in the
        // same batch, otherwise the sibling rows stay stale until the next reconciliation
        // re-reads the MFT.
        for (RecId link : links(ev.frn)) {
            Record* r = st_->mutableRecord(link);
            if (!r) { err = "write: mutableRecord failed"; return false; }
            if (ev.metadataKnown || ev.size) setRecSize(*r, ev.size);
            if (ev.metadataKnown || ev.mtime) setRecMtime(*r, ev.mtime);
            if (ev.metadataKnown || ev.attrs) r->attrs = (u16)(ev.attrs & ~ATTR_TOMBSTONE);
            ++stats.updated;
        }
        return true;
    }

    case Ev::Rename: {
        if (cur == INVALID_REC) {
            if (ev.name.empty()) {
                ++stats.ignored;
                return true;
            }
            // Rename for something we never saw: treat it as a create so the index still
            // converges (the USN journal can start mid-life).
            Ev c   = ev;
            c.kind = Ev::Create;
            return apply(c, stats, err);
        }
        const Record*     old    = st_->record(cur);
        const RecId       parent = ev.parentFrn ? find(ev.parentFrn) : INVALID_REC;
        // A parent this volume does not index yet (a directory that only shows up later in the
        // same batch, a mount point into another volume) must not cost the whole batch: keep
        // the old parent link so the version chain - and with it every child record that
        // points at this one - stays intact. The record's parentFrn is kept consistent with
        // that link, so a reader can still trust it; the next reconciliation replaces both
        // once the new parent is placeable.
        const bool        keptParent = parent == INVALID_REC;
        if (keptParent)
            logMsg("mmf: frn %llx renamed with an unindexed parent; old parent link kept\n",
                   (unsigned long long)ev.frn);
        const std::string nm     = ev.name.empty() ? std::string(st_->name(*old), old->nameLen)
                                                   : ev.name;
        RecId             id     = INVALID_REC;
        if (!st_->appendRecord(ev.frn, keptParent ? old->parentFrn : ev.parentFrn, nm,
                               (ev.metadataKnown || ev.attrs) ? ev.attrs : old->attrs,
                               (ev.metadataKnown || ev.size) ? ev.size : recSize(*old),
                               (ev.metadataKnown || ev.mtime) ? ev.mtime : recMtime(*old),
                               keptParent ? old->parent : parent, id, err))
            return false;
        if (!st_->linkVersion(cur, id)) { err = "linkVersion failed"; return false; }
        setSlot(ev.frn, id);
        ++stats.appended;
        ++stats.versioned;
        return true;
    }

    }
    return true;
}

void Applier::publish() {
    if (!st_) return;
    st_->publishBatch();
}

} // namespace mmf
} // namespace pti
