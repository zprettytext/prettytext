#pragma once
// ---------------------------------------------------------------------------
// mmf_apply.h - USN-style event application on top of an mmf::Store.
//
// It turns journal events (create / rename / hard link / write / delete) into the store
// operations the spec requires (appendRecord / linkVersion / tombstone) and keeps an
// frn -> RecId translation so the store itself needs no FRN index. name/parent/attributes come
// from the journal record; size and mtime are the only fields the caller takes from the MFT.
//
// The slot index uses the record number; identity uses the complete FRN.
//
// The translation table is a flat array indexed by that record number. The key space is
// the $MFT slot range (dense, and known up front), so a lookup is a bounds check plus one
// load, and one entry costs 4 B instead of ~48 B for an unordered_map. Only the *current*
// version of an frn occupies a slot; older versions are reached through nextVersion.
//
// Events come from the USN journal reader in service.cpp.
// ---------------------------------------------------------------------------
#include "mmf_store.h"

#include <string>
#include <vector>
#include <unordered_map>

namespace pti {
namespace mmf {

struct Ev {
    // Create / Rename / Delete name one directory entry; Write updates size/mtime/attributes of
    // every live link of the frn. Delete removes the named link, or every link when unnamed.
    enum Kind { Create, Rename, Write, Delete } kind = Create;
    u64         frn = 0;
    u64         parentFrn = 0;
    std::string name;
    u32         attrs = 0;
    u64         size = 0;
    u64         mtime = 0;
    bool        metadataKnown = false;
};

struct ApplyStats {
    u64 appended = 0;      // new records (create)
    u64 versioned = 0;     // new versions (rename)
    u64 tombstoned = 0;    // deletes applied
    u64 updated = 0;       // in-place size/mtime updates (one per live link of the frn)
    u64 ignored = 0;       // events for an frn the index does not know
    // Reconciliation could not place a row. These are skipped, never fatal: failing the whole
    // batch would delete the checkpoint and rescan a volume millions of records big.
    u64 skippedLink = 0;       // the directory of the link is not in this volume's index
    u64 unreadable = 0;        // the MFT slot could not be read
    u64 unresolvedParent = 0;  // parent chain too deep / cyclic / record has no directory entry
};

class Applier {
public:
    // See the note above: the record number without the sequence is the key.
    static constexpr u64 kFrnMask = 0x0000FFFFFFFFFFFFull;
    static u64 frnKey(u64 frn) { return frn & kFrnMask; }

    // Builds the frn -> RecId table from the records already in the store.
    bool attach(Store& st, std::string& err);

    // Applies one event; the caller closes the batch with publish().
    bool apply(const Ev& ev, ApplyStats& stats, std::string& err);
    void publish();

    RecId find(u64 frn) const {
        const u64 n = frnKey(frn);
        if (!st_ || n >= slot_.size()) return INVALID_REC;
        const RecId id = slot_[n];
        const Record* r = st_->record(id);
        return r && r->frn == frn && !tombstoned(*r) ? id : INVALID_REC;
    }
    RecId findSlot(u64 frn) const {
        const u64 n = frnKey(frn);
        return n < slot_.size() ? slot_[n] : INVALID_REC;
    }
    std::vector<RecId> links(u64 frn) const;
    // Live row of `frn` with this parent and name, or INVALID_REC.
    RecId findNamed(u64 frn, u64 parentFrn, const std::string& name) const;
    bool addLink(const Ev& ev, RecId& id, ApplyStats& stats, std::string& err);
    bool removeLink(RecId id, ApplyStats& stats, std::string& err);
    // Adds the directory entry only when the frn has no live row with the same parent and name,
    // so replaying the same journal record (retry, restart replay) cannot duplicate a row.
    bool addLinkIfMissing(const Ev& ev, RecId& id, ApplyStats& stats, std::string& err);
    // Versions exactly the given row into a new parent/name. apply(Ev::Rename) picks the row from
    // the slot, which is wrong when only one of several hard links is renamed; the journal's
    // rename-old record names that link, so the caller passes it in.
    bool renameLink(RecId oldId, const Ev& ev, ApplyStats& stats, std::string& err);
    size_t slots() const { return slot_.size(); }
    size_t bytes() const { return slot_.size() * sizeof(RecId); }

private:
    void ensureSlot(u64 n);
    // Replaces the slot of an frn. The sibling hard links in extras_ are untouched: a rename
    // versions one directory entry, and the other paths of the same file stay valid.
    void setSlot(u64 frn, RecId id);
    void clearSlot(u64 frn);
    // Points the frn's bookkeeping at `newId` wherever `oldId` was referenced.
    void replaceLink(u64 frn, RecId oldId, RecId newId);
    // Frees the slot of `frn` from a previous owner: NTFS reuses record numbers, and the slot can
    // still point at the old file's rows (its delete record was never applied) or at a tombstone.
    // The journal names the owner of the number now, so the stale row is removed (or just the
    // pointer dropped) before the new entry is appended.
    void retireSlotForReuse(u64 frn, ApplyStats& stats);

    Store*             st_ = nullptr;
    std::unordered_map<u64, std::vector<RecId>> extras_;
    std::vector<RecId> slot_;      // record number -> current RecId (INVALID when unknown)
};

} // namespace mmf
} // namespace pti
