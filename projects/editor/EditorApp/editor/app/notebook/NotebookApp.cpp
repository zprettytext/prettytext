#include "stdafx.h"
#include "nlohmann/json.hpp"
#include "NotebookApp.h"
#include "editor/app/file_search/FileContentSearchApp.h"
#include "PrettyUtils/helper/ZwFileClipboard.h"
#include "EditorApp/editor/app/common/CloudStorageFactory.h"


namespace editor_app {
    using json = nlohmann::json;

    // Local-only record of the cloud version a note was last synced at. `token` is
    // the object ETag, which for our single-PUT uploads equals the content MD5.
    // This file is never synced: the base version is per-device state and must stay
    // outside the note content, otherwise writing the token back would change the
    // content and trigger an endless upload loop.
    struct SyncVersionRecord {
        std::string token;
        int64_t     syncedAt = 0;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(SyncVersionRecord, token, syncedAt);
    };

    // Local hash cache: lets a scan reuse a file's hash while its size and mtime are
    // unchanged, so a full notebook scan does not have to read every note again.
    // `mtime` is only ever compared with this device's own previous value, never with
    // another device or the server, so clock skew cannot affect it.
    struct HashCacheEntry {
        int64_t     size = 0;
        int64_t     mtime = 0;
        std::string hash;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(HashCacheEntry, size, mtime, hash);
    };

    namespace {
        char LowerAscii(char c) {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }

        // Hash comparison is case-insensitive on purpose: some object storage
        // backends return the ETag in upper case while our local hash is lower case.
        bool IsSameHash(const std::string& a, const std::string& b) {
            if (a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (LowerAscii(a[i]) != LowerAscii(b[i])) return false;
            }
            return true;
        }

        // Serializes access to every local-only state file between the UI thread and
        // the sync worker.
        std::mutex& LocalStateMutex() {
            static std::mutex s_mutex;
            return s_mutex;
        }

        const wchar_t* kSyncIndexFile = L"sync.json";

        // Writes `<path>.tmp` first and then replaces the target, so a crash can
        // never leave a truncated state file behind.
        bool WriteFileAtomic(const std::wstring& path, const std::string& content) {
            const std::wstring temp = path + L".tmp";
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                if (!out.is_open()) return false;
                out.write(content.data(), static_cast<std::streamsize>(content.size()));
                if (!out.good()) {
                    out.close();
                    DeleteFile(temp.c_str());
                    return false;
                }
            }
            if (MoveFileExW(temp.c_str(), path.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                return true;
            }
            DeleteFile(temp.c_str());
            return false;
        }

        // Local-only state files must never be synced or shown as notes.
        bool IsLocalStatePath(const std::string& relPath) {
            const std::size_t slash = relPath.find_last_of('/');
            const std::string name = (slash == std::string::npos) ? relPath : relPath.substr(slash + 1);
            return name == "sync.json" || name == "sync.json.tmp";
        }

        // The active backend's own folder name, e.g. "r2_prettytext". A folder with
        // this name inside the notebook is a self-copy left by an older build that
        // scanned the parent `notebook` directory: that build saw the backend folder
        // as note content and uploaded it under "<backend>/...". Mirroring it back
        // would nest the whole notebook one level deeper on every round.
        const std::string& NestedRootDirName() {
            static const std::string name = GetNotebookConfigDirName();
            return name;
        }

        bool IsNestedRootPath(const std::string& relPath) {
            const std::string& name = NestedRootDirName();
            if (relPath.size() <= name.size()) return false;
            if (relPath.compare(0, name.size(), name) != 0) return false;
            return relPath[name.size()] == '/';
        }

        // Removes the directories a confirmed deletion emptied, walking upwards. A
        // directory is only removed when the cloud has no object left under it: the bucket
        // holds no directory objects, so an empty directory must not outlive the notes it
        // used to contain. `RemoveDirectoryW` refuses non-empty directories, which keeps
        // any directory that still has local content.
        void PruneEmptyParentDirs(const std::wstring& notePath,
                                  const std::set<std::string>& liveCloudDirs,
                                  const std::string& relPath,
                                  std::vector<std::string>& outRemovedDirs) {
            std::string dir = relPath;
            for (;;) {
                const std::size_t slash = dir.find_last_of('/');
                if (slash == std::string::npos || slash == 0) return;
                dir = dir.substr(0, slash);

                if (liveCloudDirs.count(dir + "/") != 0) return;  // still holds objects

                if (RemoveDirectoryW((notePath + ZW_UTF2W(dir)).c_str())) {
                    outRemovedDirs.push_back(dir);
                    continue;
                }
                // Removed already for an earlier path of this round: keep walking up.
                const DWORD error = GetLastError();
                if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return;
            }
        }

        // ---- one-time migration away from the shared delete.log ---------------
        //
        // The legacy design kept a shared tombstone list in the object "delete.log".
        // Deletions are now signalled by the provider (OSS delete marker / R2 absence
        // plus the local version index), so the old object and file are consumed once
        // and then removed.

        struct LegacyDeleteEntry {
            std::string hash;
            int64_t     deleteTime = 0;
        };

        // Legacy format: { "<relpath>": { "hash": "...", "deleteTime": <int> } }
        std::map<std::string, LegacyDeleteEntry> ReadLegacyDeleteLog(const std::wstring& path) {
            std::map<std::string, LegacyDeleteEntry> records;
            std::ifstream file(path);
            json doc = json::parse(file, nullptr, false);
            if (!doc.is_object()) return records;
            for (auto it = doc.begin(); it != doc.end(); ++it) {
                if (!it.value().is_object()) continue;
                LegacyDeleteEntry entry;
                entry.hash        = it.value().value("hash", std::string());
                entry.deleteTime  = it.value().value("deleteTime", static_cast<int64_t>(0));
                records[it.key()] = entry;
            }
            return records;
        }

        void MigrateLegacyDeleteLog(ICloudObjectStorage* storage, const std::wstring& notePath,
                                    std::map<std::string, CloudFile>& bucket) {
            const auto cloudIt = bucket.find("delete.log");
            const std::wstring localPath = notePath + L"delete.log";
            if (cloudIt == bucket.end() && !PathFileExists(localPath.c_str())) {
                return;
            }

            auto records = ReadLegacyDeleteLog(localPath);
            if (cloudIt != bucket.end()) {
                auto tmpDir = GetAppDataFolderSubPath(L"TmpFiles", true);
                const std::wstring tempPath =
                    tmpDir.empty() ? std::wstring() : tmpDir + L"\\delete.log.migrate";
                if (!tempPath.empty() && storage->Download("delete.log", ZW_W2UTF(tempPath))) {
                    const auto cloudRecords = ReadLegacyDeleteLog(tempPath);
                    for (const auto& item : cloudRecords) {
                        auto it = records.find(item.first);
                        if (it == records.end() || it->second.deleteTime < item.second.deleteTime) {
                            records[item.first] = item.second;
                        }
                    }
                    DeleteFile(tempPath.c_str());
                }
            }

            // Re-apply every tombstone: drop the cloud object when it still holds the
            // deleted content (a different content means the note was recreated).
            for (const auto& item : records) {
                const auto cf = bucket.find(item.first);
                if (cf != bucket.end() && IsSameHash(cf->second.hash, item.second.hash)) {
                    storage->Delete(item.first);
                    bucket.erase(cf);
                }
            }

            if (cloudIt != bucket.end()) {
                storage->Delete("delete.log");
                bucket.erase(cloudIt);
            }
            DeleteFile(localPath.c_str());
            LOG(INFO) << "[notebook] legacy delete.log migrated";
        }

        // ---- local state file (sync.json: versions + hash cache) -----------

        // Callers pass the notebook folder with or without a trailing separator, so
        // normalize here instead of relying on every call site.
        std::wstring NormalizeNoteDir(const std::wstring& notePath) {
            std::wstring dir = notePath;
            if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
                dir.push_back(L'\\');
            }
            return dir;
        }

        std::wstring SyncStateFilePath(const std::wstring& notePath) {
            return NormalizeNoteDir(notePath) + kSyncIndexFile;
        }

        // Parsing sync.json is expensive and this process is its only writer, so the
        // parsed document is cached in memory and persisted whenever it changes. The
        // first access pays for the parse; every later read or merge reuses the object
        // instead of reading and decoding the whole file again.
        json& StateDocUnlocked(const std::wstring& notePath) {
            static std::map<std::wstring, json> s_cache;

            const std::wstring key = NormalizeNoteDir(notePath);
            const auto cached = s_cache.find(key);
            if (cached != s_cache.end()) return cached->second;

            std::ifstream file(key + kSyncIndexFile);
            json doc = json::parse(file, nullptr, false);
            if (!doc.is_object()) doc = json::object();
            return s_cache.emplace(key, std::move(doc)).first->second;
        }

        bool WriteStateDocUnlocked(const std::wstring& notePath, const json& doc) {
            return WriteFileAtomic(SyncStateFilePath(notePath), doc.dump());
        }

        std::map<std::string, SyncVersionRecord> ReadVersionIndexUnlocked(const std::wstring& notePath) {
            const json& doc = StateDocUnlocked(notePath);
            const auto it = doc.find("versions");
            if (it != doc.end() && it->is_object()) {
                return it->get<std::map<std::string, SyncVersionRecord>>();
            }
            return {};
        }

        std::map<std::string, SyncVersionRecord> LoadVersionIndex(const std::wstring& notePath) {
            std::lock_guard<std::mutex> lock(LocalStateMutex());
            return ReadVersionIndexUnlocked(notePath);
        }

        // Single-key lookup: lets the edit paths read one base version without building
        // the whole index on every save.
        std::string FindVersionToken(const std::wstring& notePath, const std::string& relPath) {
            std::lock_guard<std::mutex> lock(LocalStateMutex());
            const json& doc = StateDocUnlocked(notePath);
            const auto versionsIt = doc.find("versions");
            if (versionsIt == doc.end() || !versionsIt->is_object()) return {};
            const auto rec = versionsIt->find(relPath);
            if (rec == versionsIt->end() || !rec->is_object()) return {};
            return rec->value("token", std::string());
        }

        std::map<std::string, HashCacheEntry> LoadHashIndex(const std::wstring& notePath) {
            std::lock_guard<std::mutex> lock(LocalStateMutex());
            const json& doc = StateDocUnlocked(notePath);
            const auto it = doc.find("hashes");
            if (it != doc.end() && it->is_object()) {
                return it->get<std::map<std::string, HashCacheEntry>>();
            }
            return {};
        }

        // Merges freshly computed hashes into the cache under the lock.
        bool MergeHashIndex(const std::wstring& notePath,
                            const std::map<std::string, HashCacheEntry>& updates) {
            if (updates.empty()) return false;
            std::lock_guard<std::mutex> lock(LocalStateMutex());

            json& doc = StateDocUnlocked(notePath);
            std::map<std::string, HashCacheEntry> records;
            const auto it = doc.find("hashes");
            if (it != doc.end() && it->is_object()) {
                records = it->get<std::map<std::string, HashCacheEntry>>();
            }
            for (const auto& item : updates) records[item.first] = item.second;
            doc["hashes"] = records;
            return WriteStateDocUnlocked(notePath, doc);
        }

        // Applies `add`/`remove` to the version index under the lock. Returns true when
        // the file changed. The index is bookkeeping only: failing to update it must
        // never break the sync itself.
        bool MergeVersionIndex(const std::wstring& notePath,
                               const std::map<std::string, SyncVersionRecord>& add,
                               const std::vector<std::string>& remove) {
            std::lock_guard<std::mutex> lock(LocalStateMutex());

            json& doc = StateDocUnlocked(notePath);
            auto versionsIt = doc.find("versions");
            if (versionsIt == doc.end() || !versionsIt->is_object()) {
                doc["versions"] = json::object();
                versionsIt = doc.find("versions");
            }

            bool changed = false;
            json& versions = *versionsIt;
            for (const auto& key : remove) {
                if (versions.erase(key) > 0) changed = true;
            }
            for (const auto& item : add) {
                versions[item.first] = item.second;
                changed = true;
            }

            // `remove` means the path is gone, so its cached hash goes with it.
            auto hashesIt = doc.find("hashes");
            if (!remove.empty() && hashesIt != doc.end() && hashesIt->is_object()) {
                json& hashes = *hashesIt;
                for (const auto& key : remove) {
                    if (hashes.erase(key) > 0) changed = true;
                }
            }

            if (!changed) return false;
            return WriteStateDocUnlocked(notePath, doc);
        }

        bool IsVersionKey(const std::string& key, const std::string& path, const std::string& prefix,
                          bool isDir) {
            if (key == path) return true;
            if (!isDir) return false;
            return key.size() > prefix.size() && key.compare(0, prefix.size(), prefix) == 0;
        }

        // Drops the entry for `path` (or the whole subtree when `isDir`) from both the
        // version index and the hash cache.
        void ForgetVersions(const std::wstring& notePath, const std::string& path, bool isDir) {
            if (path.empty()) return;
            std::lock_guard<std::mutex> lock(LocalStateMutex());

            json& doc = StateDocUnlocked(notePath);
            const std::string prefix = path + "/";
            bool changed = false;

            for (const char* section : {"versions", "hashes"}) {
                auto it = doc.find(section);
                if (it == doc.end() || !it->is_object()) continue;
                json& records = *it;
                for (auto rec = records.begin(); rec != records.end();) {
                    if (IsVersionKey(rec.key(), path, prefix, isDir)) {
                        rec = records.erase(rec);
                        changed = true;
                    } else {
                        ++rec;
                    }
                }
            }

            if (changed) WriteStateDocUnlocked(notePath, doc);
        }

        // Drops the recursive self-copy described by NestedRootDirName(): the cloud
        // objects under "<backend>/..." and the matching local folder. A mirrored
        // object is only removed when its real counterpart still exists, so a folder
        // that is not a self-copy is left alone. Returns true when anything changed.
        bool PurgeNestedRoot(ICloudObjectStorage* storage, const std::wstring& notePath,
                             std::map<std::string, CloudFile>& cloudFiles) {
            const std::string& name = NestedRootDirName();
            const std::string prefix = name + "/";

            std::vector<std::string> mirrored;
            for (const auto& item : cloudFiles) {
                if (item.first.size() > prefix.size() &&
                    item.first.compare(0, prefix.size(), prefix) == 0) {
                    mirrored.push_back(item.first);
                }
            }
            if (mirrored.empty()) return false;

            std::set<std::string> allKeys;
            for (const auto& item : cloudFiles) allKeys.insert(item.first);

            const std::wstring dir = NormalizeNoteDir(notePath) + ZW_UTF2W(name);
            bool purged = false;
            for (const auto& key : mirrored) {
                const std::string real = key.substr(prefix.size());
                if (allKeys.count(real) == 0 &&
                    !PathFileExists((NormalizeNoteDir(notePath) + ZW_UTF2W(real)).c_str())) {
                    continue;
                }
                storage->Delete(key, std::string());
                cloudFiles.erase(key);
                purged = true;
            }

            if (purged) {
                std::error_code ec;
                std::filesystem::remove_all(std::filesystem::path(dir), ec);
                ForgetVersions(notePath, name, true);
                LOG(INFO) << "[notebook] purged recursive notebook self-copy: " << ZW_W2UTF(dir);
            }
            return purged;
        }

        // Moves the cached hashes of `oldPath` (or a whole subtree when `isDir`) to
        // `newPath`. The remembered base versions are deliberately NOT moved: a
        // renamed note is a new object key, so its new path has to start without a
        // base. A moved base would make the new path look "unchanged since the last
        // sync", and an upload that never reached the cloud would then be read as a
        // remote deletion of the renamed note.
        void RenameHashCache(const std::wstring& notePath, const std::string& oldPath,
                             const std::string& newPath, bool isDir) {
            if (oldPath.empty() || newPath.empty() || oldPath == newPath) return;
            std::lock_guard<std::mutex> lock(LocalStateMutex());

            json& doc = StateDocUnlocked(notePath);
            auto it = doc.find("hashes");
            if (it == doc.end() || !it->is_object()) return;

            const std::string prefix = oldPath + "/";
            json moved = json::object();
            json& records = *it;
            for (auto rec = records.begin(); rec != records.end();) {
                if (IsVersionKey(rec.key(), oldPath, prefix, isDir)) {
                    moved[newPath + rec.key().substr(oldPath.size())] = rec.value();
                    rec = records.erase(rec);
                } else {
                    ++rec;
                }
            }
            for (auto& item : moved.items()) records[item.key()] = item.value();

            if (!moved.empty()) WriteStateDocUnlocked(notePath, doc);
        }

        // Stable, file-name safe per-device token used to name conflict copies.
        const std::string& LocalDeviceName() {
            static const std::string name = []() -> std::string {
                wchar_t buffer[MAX_COMPUTERNAME_LENGTH + 1] = {};
                DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
                std::string raw;
                if (GetComputerNameW(buffer, &size)) {
                    raw = ZW_W2UTF(std::wstring(buffer, size));
                }
                if (raw.empty()) raw = "device";
                std::string safe;
                for (char c : raw) {
                    const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                                    (c >= 'a' && c <= 'z') || c == '-' || c == '_';
                    safe.push_back(ok ? c : '_');
                }
                return safe.empty() ? std::string("device") : safe;
            }();
            return name;
        }

        // Makes sure a copy of the current local file exists so a local edit survives
        // when the cloud version wins. Idempotent: when the first candidate already
        // holds the same content it is reused, so a retry (or a crash between the copy
        // and the download) never produces a second copy.
        bool EnsureConflictCopy(ICloudObjectStorage* storage, const std::wstring& notePath,
                                const std::string& relPath, const std::string& localHash,
                                std::string& outRelPath) {
            std::string dir;
            std::string name = relPath;
            const std::size_t slash = relPath.find_last_of('/');
            if (slash != std::string::npos) {
                dir  = relPath.substr(0, slash + 1);
                name = relPath.substr(slash + 1);
            }

            std::string stem = name;
            std::string ext;
            const std::size_t dot = name.find_last_of('.');
            if (dot != std::string::npos && dot != 0) {
                stem = name.substr(0, dot);
                ext  = name.substr(dot);
            }

            const std::wstring source = notePath + ZW_UTF2W(relPath);
            const std::string suffix = ".conflict-" + LocalDeviceName();
            for (int index = 1; index <= 99; ++index) {
                std::string candidate = dir + stem + suffix;
                if (index > 1) candidate += "-" + std::to_string(index);
                candidate += ext;

                const std::wstring full = notePath + ZW_UTF2W(candidate);
                if (PathFileExists(full.c_str())) {
                    if (IsSameHash(storage->GetFileHash(ZW_W2UTF(full)), localHash)) {
                        outRelPath = candidate;
                        return true;
                    }
                    continue;
                }
                if (CopyFileW(source.c_str(), full.c_str(), TRUE)) {
                    outRelPath = candidate;
                    return true;
                }

                const DWORD error = GetLastError();
                if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
                    // The name was taken between the check and the copy: try the next one.
                    continue;
                }
                // Drop a partially written copy so it cannot surface as a broken note.
                DeleteFile(full.c_str());
                LOG(WARNING) << "[notebook] conflict copy failed (" << error << "): "
                             << ZW_W2UTF(source) << " -> " << ZW_W2UTF(full);
                return false;
            }
            LOG(WARNING) << "[notebook] no free conflict copy name after 99 attempts: " << relPath;
            return false;
        }

        // Uploads a local note; on success the new ETag is remembered as its base.
        bool UploadToCloud(ICloudObjectStorage* storage, const std::wstring& notePath,
                           const CloudFile& local, const std::string& ifMatch,
                           const std::string& ifNoneMatch,
                           std::map<std::string, std::string>& tokensToAdd) {
            const std::string localPath = ZW_W2UTF(notePath) + local.path;
            std::string etag;
            const auto status = storage->UploadEx(localPath, local.path, ifMatch, ifNoneMatch, etag);
            if (status != ICloudObjectStorage::CommitStatus::Ok) {
                return false;
            }
            tokensToAdd[local.path] = etag.empty() ? local.hash : etag;
            return true;
        }

        // Downloads an object into the notebook folder and remembers its ETag.
        bool DownloadToLocal(ICloudObjectStorage* storage, const std::wstring& notePath,
                             const CloudFile& cloud,
                             std::map<std::string, std::string>& tokensToAdd) {
            const std::wstring localPath = notePath + ZW_UTF2W(cloud.path);
            EnsureDirectoryExists(localPath);
            if (!storage->Download(cloud.path, ZW_W2UTF(localPath))) {
                return false;
            }
            tokensToAdd[cloud.path] = cloud.hash;
            return true;
        }

        enum class EditUploadMode { Overwrite, CreateOnly };

        // Conditional upload used by the edit paths (new/edit/rename). On a backend with
        // real preconditions (R2) a conflict leaves the local file untouched: the next
        // sync round then keeps the local edit as a conflict copy and lets the cloud win.
        bool UploadEditedFile(ICloudObjectStorage* storage, const std::wstring& notePath,
                              const std::wstring& localPath, const std::string& relPath,
                              EditUploadMode mode) {
            std::string baseToken;
            if (mode == EditUploadMode::Overwrite) {
                baseToken = FindVersionToken(notePath, relPath);
            }

            std::string ifMatch;
            std::string ifNoneMatch;
            if (mode == EditUploadMode::CreateOnly) {
                ifNoneMatch = "*";
            }
            else if (baseToken.empty()) {
                // Nothing to match against (first upload of this path): never overwrite an
                // existing object blindly, let the sync round resolve it instead.
                ifNoneMatch = "*";
            }
            else {
                ifMatch = baseToken;
            }

            std::string etag;
            const auto status = storage->UploadEx(ZW_W2UTF(localPath), relPath, ifMatch,
                                                  ifNoneMatch, etag);
            if (status != ICloudObjectStorage::CommitStatus::Ok) {
                if (status == ICloudObjectStorage::CommitStatus::Conflict) {
                    LOG(INFO)
                        << "[notebook] edit upload conflict, local kept for the next sync";
                }
                return false;
            }

            // Directories are not stored as objects and carry no version.
            if (!relPath.empty() && relPath.back() == '/') return true;

            SyncVersionRecord rec;
            rec.token    = etag.empty() ? storage->GetFileHash(ZW_W2UTF(localPath)) : etag;
            rec.syncedAt = NowToUnixTime();
            MergeVersionIndex(notePath, {{relPath, rec}}, {});
            return true;
        }
    }

    void NotebookApp::InitView(element& parent)
    {
      _treeView = new element_ui::TreeView(this);
      auto dropdown = new element_ui::dropdown_editbox(EditorAppControlId_NoteSearch);
      dropdown->marginLeft(5.f);
      dropdown->marginRight(5.f);
      _treeView->flexShrink(1.0f);
      dropdown->init_view(&parent,"");
      parent.addChild(_treeView);

      _treeView->SetTreeData(&_treeData);
      auto notePath = GetNotebookRootPath(true);
      //_cloundStorage = std::make_unique<QiNiuClound>();
      _cloudStorage = CreateCloudStorage();
      try {
        _cloudStorage->Init();
      } catch (...) {
        // A broken remote configuration must not prevent the app from starting.
      }
      OpenFolder(notePath.c_str(), FALSE);

      GetView()->RegisterEventHandler(element_text_change, EditorAppControlId_NoteSearch,
          [this](const event_para &p, event_out_para &, bool &h) {
              OnSearchTextChange(p.text);
              h = true;
          });

      GetView()->RegisterEventHandler(select_menu_item, EditorAppControlId_NoteSearch,
          [this](const event_para &p, event_out_para &, bool &h) {
              FilerFileContent(p.text);
              h = true;
          });

      GetView()->RegisterEventHandler(key_press, EditorAppControlId_NoteSearch,
          [this](const event_para &p, event_out_para &o, bool &h) {
              switch (p.lp) {
                  case (int64_t)key_code::enter:
                  case (int64_t)key_code::kp_enter: {
                      std::string text;
                      p.ctx->view.GetControlValue(EditorAppControlId_NoteSearch, text);
                      if (!FilerFileContent(text)) {
                          std::vector<element_ui::TreeBaseItem *> v;
                          _treeView->GetNoReferSelectItems(v);
                          if (!v.empty()) {
                              OpenItem(v[0]);
                          }
                      }
                      o.return_code = element_ret_success;
                  } break;
                  case (int64_t)key_code::up: _treeView->SelectNeighborItem(*p.ctx, FALSE); break;
                  case (int64_t)key_code::down: _treeView->SelectNeighborItem(*p.ctx, TRUE); break;
              }
          });
    }

    NotebookApp::NotebookApp(view* _view) :BaseApp(_view), _treeData(&_defaultFileDirTreeClient)
        , _defaultFileDirTreeClient(&_treeData){
        _notePath = ZW_W2UTF(GetNotebookRootPath());
    }

    bool NotebookApp::Create(const EditorAppInitParas& paras)
    {
        _treeData.SetReferTree(new element_ui::TreeData(&_defaultFileDirTreeClient));
        _localFileSrc = new element_ui::LocalFileDirTreeDataSource(&_treeData);
        SetAppType(paras._appType);
        
       
       
        return true;
    }

    ZwReturn NotebookApp::OnKeyDown(element_ui::TreeViewNotify& notifyItem)
    {
        ZwReturn zr = ZwReturn::ZwReturn_Fail;
        key_info *k = (key_info*)notifyItem._lParam;
        if (k->key == key_code::enter)
        {
            auto selItems = _treeView->GetSelItems();
            if (!selItems.empty()) {
                OpenItem(selItems[0]);
                return ZwReturn::ZwReturn_Success;
            }
        }
        if (k->key == key_code::f2)
        {
            auto selItems = _treeView->GetSelItems();
            if (!selItems.empty()) {
                BeginRenameItem(selItems[0]);
                return ZwReturn::ZwReturn_Success;
            }
        }
        return zr;
    }

    ZwReturn NotebookApp::Notify(element_ui::TreeViewNotifyType notifyType, element_ui::TreeViewNotify& notifyItem)
    {
        if (!notifyItem._item && notifyType != element_ui::TreeViewNotifyType_KeyDown) return ZwReturn::ZwReturn_NullPtr;

        switch (notifyType)
        {
        case element_ui::TreeViewNotifyType_KeyDown:
            return OnKeyDown(notifyItem);
        case element_ui::TreeViewNotifyType_LButtonDown:
            if (notifyItem._hitTestPos == 1) {
                notifyItem._item->SwichExpanded(notifyItem._item);
            }
            break;

        case element_ui::TreeViewNotifyType_LButtonDoubleClick:
        {
            OpenItem(notifyItem._item);
        }
        break;

        case element_ui::TreeViewNotifyType_RButtonDown:
            OnContextMenu(notifyItem);
            break;

        case element_ui::TreeViewNotifyType_GetItemText:
            notifyItem._rc.left = (notifyItem._item->GetRealItem()->GetLevel() - 1) * 10.f + 32.f;
            //notifyItem.text = ((FileDirTreeItem*)notifyItem._item->GetRealItem())->_text;
            break;

        case element_ui::TreeViewNotifyType_SetitemText: {
            /* FileDirTreeItem *pItem = (FileDirTreeItem *)notifyItem._item->GetRealItem();
              ZwStringW buffer;
             GetOriginTreeData().GetFullPathW(pItem, '\\', FALSE,buffer);

             std::wstring oldPath(buffer);
             std::wstring newPath(buffer);
             oldPath += L"\\";
             newPath += L"\\";

             oldPath += ZW_UTF2W(pItem->_text);
             newPath += ZW_UTF2W(notifyItem.text);
             if (MoveFile(oldPath.c_str(), newPath.c_str())) {
               COrangeEditorApp *pApp = (COrangeEditorApp *)AfxGetApp();
               if (!PathIsDirectory(oldPath.c_str())) {
                 pApp->OnRenameFile(oldPath.c_str(), newPath.c_str());
               }

               int newTextLen = notifyItem.text.length();
               if (newTextLen > strlen(pItem->_text)) {

                 FileDirTreeItem *pNewItem = (FileDirTreeItem *)GetOriginTreeData().UpdateReallocItem(
                   pItem->GetRealItem(), sizeof(FileDirTreeItem)+  sizeof(wchar_t) * newTextLen);

                 if (pNewItem)
                 {
                   strcpy(pNewItem->_text, notifyItem.text.c_str());
                   if (notifyItem._item->IsReferItem()) {
                     notifyItem._item->SetReferItem(pNewItem);
                   }
                   notifyItem._item = pNewItem;
                   _treeView.DoSelectItem(notifyItem._item, TRUE);
                 }
               }
               else
               {
                 FileDirTreeItem *pTmp = (FileDirTreeItem *)notifyItem._item->GetRealItem();
                 strcpy(pTmp->_text, notifyItem.text.c_str());
               }
               return ZwReturn::ZwReturn_Success;
             } else {
               GetPrettyEditorService()->ShowToolTip(L"Rename file failed,maybe file name conflict!", _treeView, 2000);
               return ZwReturn::ZwReturn_FileNameConfict;
             }*/
        }
                                                   break;
        default:
            return ZwReturn::ZwReturn_Fail;
        }
        return ZwReturn::ZwReturn_Success;
    }

    void NotebookApp::OpenItem(element_ui::TreeBaseItem* pInItem)
    {
        ZwStringW buffer;
        GetOriginTreeData().GetFullPathW(pInItem, '\\', TRUE, buffer);

        if (PathFileExists(buffer.c_str()))
        {
            if (!PathIsDirectory(buffer.c_str()))
            {
                OpenFile(buffer.c_str());
            }
            else
            {
                pInItem->SwichExpanded(pInItem);
            }
        }
    }

    element_ui::TreeData& NotebookApp::GetOriginTreeData()
    {
        return _treeData;
    }

    void NotebookApp::DrawTreeItem(context const& ctx, const element_ui::TreeViewNotify& notifyItem)
    {
        auto* pRealItem = (element_ui::FileDirTreeItem*)notifyItem._item->GetRealItem();
        auto* pItem = notifyItem._item;
        auto& fontMgr = DWriteFontMgr::Singleton();
        rect rc(notifyItem._rc);

        if (pItem->_childList && pItem->_childList->Size() > 0 && pItem->_childList->_childLogicHeight > 0)
        {
            int val = pItem->IsExpanded() ? IcoFontIds::TriangleDown : IcoFontIds::TriangleRight;

            ctx.canvas.SetColor(rgb(190, 190, 190));
            fontMgr.DrawIcoFont(ctx, { rc.left + 2.f, rc.bottom - 1.f }, val);
        }

        if (pRealItem->GetType() == element_ui::FileDirTreeItemType_Dir) {
            int val = pRealItem->IsExpanded() ? IcoFontIds::FolderOpen : IcoFontIds::Folder;
            ctx.canvas.SetColor(rgba(190, 190, 190, 190));
            fontMgr.DrawIcoFont(ctx, { rc.left + 12.5f, rc.bottom - 1.f }, val);
        }
        else {
            ctx.canvas.SetColor(rgba(190, 190, 190, 190));
            fontMgr.DrawIcoFont(ctx, { rc.left + 12.5f, rc.bottom - 1.f }, IcoFontIds::File);
        }

        // The in-place editor draws the name while it is open.
        if (pItem == _renamingItem)
        {
            return;
        }

        ZwStringW text(ZW_UTF2W(pRealItem->_text));
        if (1 == pRealItem->_level)
        {
            text = L"Notebook";
        }
        element_ui::DrawTreeCaption(ctx, rc, rc.left + 28.f, pRealItem, std::wstring(text),
                                    rgb(190, 190, 190));
    }

    rect NotebookApp::GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem)
    {
        auto* pRealItem = (element_ui::FileDirTreeItem*)notifyItem._item->GetRealItem();
        std::wstring text(ZW_UTF2W(pRealItem->_text));
        if (1 == pRealItem->_level)
        {
            text = L"Notebook";
        }
        return element_ui::TreeCaptionRegion(notifyItem, 28.f, text);
    }

    namespace {
        struct NotebookScanNode {
            std::string name;   // UTF-8, as FileDirTreeItem::Init expects
            int  parent   = -1; // index into the node list, -1 = under the root
            bool isDir    = false;
            bool accepted = true;
        };

        // Materialises the worker's flat scan into tree items. A node's parent
        // always precedes it, and a filtered node hides its whole subtree.
        void BuildNotebookTree(element_ui::TreeData& treeData, element_ui::TreeView* treeView,
                               element_ui::TreeBaseItem* rootItem,
                               const std::vector<NotebookScanNode>& nodes)
        {
            std::vector<element_ui::TreeBaseItem*> items(nodes.size(), nullptr);
            for (size_t i = 0; i < nodes.size(); ++i) {
                const NotebookScanNode& node = nodes[i];
                if (!node.accepted) continue;  // items[i] stays null, hiding descendants

                element_ui::TreeBaseItem* parent = rootItem;
                if (node.parent >= 0) {
                    if (node.parent >= (int)i) continue;
                    parent = items[node.parent];
                    if (nullptr == parent) continue;
                }

                if (!parent->_childList) {
                    parent->_childList = treeData.GetItemList();
                }
                auto* pItem = (element_ui::FileDirTreeItem*)treeData.NewTreeItemEx(
                    sizeof(element_ui::FileDirTreeItem) + node.name.length());
                pItem->Init(node.name.c_str(), treeView->GetItemHeight());
                if (node.isDir) {
                    element_ui::TreeBaseItem::SetExpanded(pItem, FALSE);
                    pItem->SetType(element_ui::FileDirTreeItemType_Dir);
                }
                element_ui::TreeBaseItem::InsertChildItemAfter(parent, NULL, pItem, FALSE);
                items[i] = pItem;
            }
        }
    }  // namespace

    void NotebookApp::OpenFolder(const wchar_t* szFolder, BOOL useCache)
    {
        // The scan below replaces every item, so an open in-place rename has no
        // row left to anchor to.
        CancelRenameEditor();

        GetOriginTreeData().Reset();

        ZwStringA folder(ZW_W2UTF(szFolder));
        auto* pItem = (element_ui::FileDirTreeItem*)_treeData.NewTreeItemEx(
            sizeof(element_ui::FileDirTreeItem) + folder.length());
        pItem->Init(folder.c_str(), _treeView->GetItemHeight());
        pItem->SetType(element_ui::FileDirTreeItemType_Dir);
        GetOriginTreeData().InsertRootItemAfter(nullptr, pItem);
        element_ui::TreeBaseItem* rootItem = GetOriginTreeData().GetFirstRootItem();
        GetOriginTreeData()._itemIter.Init(rootItem, 0);

        const std::wstring nestedRoot = ZW_UTF2W(NestedRootDirName());
        auto filter = [nestedRoot](const p_path_info& pathInfo, WIN32_FIND_DATA* pData) {
            // Local-only state files and the recursive backend self-copy must never
            // show up as notes.
            const std::wstring name(pData->cFileName);
            return name != L"delete.log" && name != L"sync.json" &&
                   name != L"sync.json.tmp" && name != nestedRoot;
        };

        // The recursive FindFirstFile walk is the slow part and runs on a worker;
        // only tree item creation stays on the UI thread. The scan uses its own
        // ZwFileFind copy, so the app's shared finder is never touched off-thread.
        auto nodes  = std::make_shared<std::vector<NotebookScanNode>>();
        auto finder = std::make_shared<ZwFileFind>(_localFileSrc->_fileFind);
        finder->_statusSearch.SetStatus(FILE_FIND_STATUS_IGNORE_HIDEN);
        finder->_findCallbackEx =
            [filter, nodes](p_path_info& pathInfo, WIN32_FIND_DATA* pData) -> intptr_t {
                const int parent = (int)(intptr_t)pathInfo.pData;
                const int index  = (int)nodes->size();
                NotebookScanNode node;
                node.name     = ZW_W2UTF(pData->cFileName);
                node.parent   = (parent == (int)(intptr_t)-1) ? -1 : parent;
                node.isDir    = (pData->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                node.accepted = filter(pathInfo, pData);
                nodes->push_back(std::move(node));
                return (intptr_t)index;
            };
        finder->AddDirEx(szFolder, (void*)(intptr_t)-1);

        const uint64_t generation = ++_scanGeneration;
        // Serial lane: the notebook cloud client and the app members these jobs touch are not
        // synchronized, so notebook work must keep running one task at a time.
        TaskManager::Singleton().PostSerialWorkerTask([this, finder, nodes, rootItem, generation] {
            finder->DoFindEx();
            const std::vector<NotebookScanNode> snapshot = *nodes;
            TaskManager::Singleton().PostUITask([this, snapshot, rootItem, generation] {
                if (nullptr == _treeView) return;
                if (generation != _scanGeneration.load()) return;  // a newer scan won
                BuildNotebookTree(_treeData, _treeView, rootItem, snapshot);
                _treeView->SetTreeData(&GetOriginTreeData());
                _treeView->DoSelectItem(rootItem, TRUE);
                _treeView->Invalid();
            });
        });
    }

    namespace {

        // Single-line name editor used by the in-place rename. Enter commits,
        // Esc cancels and losing the focus (a click on another row) commits.
        class RenameEditBox : public basic_input_box
        {
        public:
            explicit RenameEditBox(int64_t id) : basic_input_box() { set_id(id); }

            std::function<void(bool)> finished;

            bool key(context const& ctx, key_info k) override
            {
                if (k.action == key_action::press || k.action == key_action::repeat)
                {
                    if (k.key == key_code::enter || k.key == key_code::kp_enter)
                    {
                        Done(true);
                        return true;
                    }
                    if (k.key == key_code::escape)
                    {
                        Done(false);
                        return true;
                    }
                }
                return basic_input_box::key(ctx, k);
            }

            bool end_focus(context const& ctx) override
            {
                const bool ret = basic_input_box::end_focus(ctx);
                Done(true);
                return ret;
            }

            void draw(context const& ctx) override
            {
                auto&  cnv   = ctx.canvas;
                auto   state = cnv.new_state();
                cnv.SetColor(rgba(38, 40, 44, 255));
                cnv.FillRoundRect(_region, 2.f);
                cnv.SetColor(rgba(96, 96, 96, 255));
                cnv.SetLineWidth(1.f);
                cnv.DrawRoundRect(_region, 2.f);

                basic_input_box::draw(ctx);
            }

            void select_all_text()
            {
                if (_text.getLength() > 0)
                {
                    _text.selectAll();
                }
            }

        private:
            void Done(bool commit)
            {
                if (_done) return;
                _done = true;
                if (finished) finished(commit);
            }

            bool _done = false;
        };

    } // namespace

    // Non-modal overlay layer holding the rename edit box. It covers only the
    // row's caption, so clicks anywhere else fall through to the tree, which
    // takes the focus and ends the edit.
    class NotebookApp::InlineRenameEditor : public composition_layer
    {
    public:
        InlineRenameEditor(NotebookApp* app, view* view_)
            : composition_layer(view_, true, false)
            , _app(app)
        {
            // Re-anchor on resize/maximize instead of keeping a fixed offset.
            _owner_adjust_offset = false;

            _edit          = new RenameEditBox(EditorAppControlId_NoteRename);
            _edit->finished = [this](bool commit) { Finish(commit); };
            addChild(_edit);
        }

        bool Show(const std::string& text, const rect& rc)
        {
            if (nullptr == _view || rc.is_empty())
            {
                return false;
            }

            _edit->set_text(text);
            _view->push_layer(this);
            _shown = true;
            MoveTo(rc);

            // push_layer saved the tree's focus; hand it to the box so typing goes
            // there. remove() gives it back when the layer is dropped.
            _view->clear_focus_request();
            _view->set_focus(_edit, element::focus_request::from_click);
            if (!text.empty())
            {
                _edit->select_all_text();
            }
            return true;
        }

        void MoveTo(const rect& rc)
        {
            if (!_shown || _finished || rc.is_empty())
            {
                return;
            }
            _edit->width(static_cast<float>(rc.width()));
            _edit->height(static_cast<float>(rc.height()));
            set_offset(rc.top_left());
            _view->layout(this, nullptr, rc);
        }

        void Finish(bool commit)
        {
            if (_finished)
            {
                return;
            }
            _finished = true;

            const std::string text = _edit->get_text();
            _view->remove(this);
            _app->OnRenameEditorFinished(this, text, commit);

            // The view no longer references the layer, but a caller further up the
            // stack may still be using it (a key or focus handler), so drop it later.
            _view->PostDiffStackTask([this]() { delete this; });
        }

        // Called by view::layout_all on resize/max/restore. Only moves the box:
        // finishing the edit here would remove the layer while it is iterated.
        void adjust_offset() override
        {
            if (!_shown || _finished)
            {
                return;
            }
            const rect rc = _app->RenameEditorRectForEditing();
            if (!rc.is_empty())
            {
                MoveTo(rc);
            }
        }

        int mouse_interact() const override { return mouse_focus; }

    private:
        NotebookApp*   _app  = nullptr;
        RenameEditBox* _edit = nullptr;
        bool           _shown    = false;
        bool           _finished = false;
    };

    void NotebookApp::OnContextMenu(element_ui::TreeViewNotify& notifyInfo)
    {
        basic_menu *menu = new basic_menu(_view, EditorAppNotify_ViewContextMenu);
        menu->owner_id(GetId());
        menu->set_text_menu(true);
        menu->add_simple_menu_item(1,PR_STR(PR_STR_COMMON_NEW));
        menu->add_simple_menu_item(2,PR_STR(PR_STR_COMMON_NEW_CATEGORY));
        menu->add_spacer();
       
        if (ZwBaseGetGlobalData()->IsRunningAsMSIX())
        {
          auto* it = (element_ui::FileDirTreeItem*)notifyInfo._item->GetRealItem();
          ZwStringW buffer;
          GetOriginTreeData().GetFullPathW(it, '/', TRUE, buffer);
          if (buffer.find(L"AppData/Roaming/prettytext") == std::wstring::npos)
          {
            menu->add_simple_menu_item(3,PR_STR(PR_STR_COMMON_OPEN_PATH));
          }
        }
        else
        {
          menu->add_simple_menu_item(3,PR_STR(PR_STR_COMMON_OPEN_PATH));
        }
        menu->add_simple_menu_item(4,PR_STR(PR_STR_COMMON_RENAME));
        menu->add_simple_menu_item(5,PR_STR(PR_STR_COMMON_DELETE));
        menu->add_simple_menu_item(6,PR_STR(PR_STR_COMMON_COPY_PATH));
        menu->add_simple_menu_item(7,PR_STR(PR_STR_COMMON_COPY_RELATIVE_PATH));

        basic_menu::show_menu(*_view, menu, notifyInfo._ptCursor, 300.f);

        auto* it = (element_ui::FileDirTreeItem*)notifyInfo._item->GetRealItem();
        // The in-place rename anchors on the item as displayed (search results show
        // refer items), not on the real item it points at.
        element_ui::TreeBaseItem* displayItem = notifyInfo._item;
        menu->menu_item_click( [this, it, displayItem](const event_para& p) {
            switch (p.lp) {
                case 1: // create
                {
                    auto dialog = new basic_dialog(_view);
                    dialog->dialog_item_click([this, it](int64_t btn_id, std::string &text) {
                        if (btn_id == common_control_ok) {
                            NotebookOp op;
                            op.fileName     = text;
                            op.isDir        = false;
                            op.syncFile     = true;
                            op.syncCloud    = true;
                            op.syncTreeView = true;
                            SetNotebookOpItem(op, it);
                            ImplAddOp(op);

                            ZwStringW path;
                            GetOriginTreeData().GetFullPathW(op.realItem, '\\', TRUE, path);
                            path += L"\\";
                            path += ZW_UTF2W(op.fileName);
                            OpenFile(path.c_str());
                        }
                    });
                    basic_dialog::show_dialog(dialog, {button_ok | button_cancel | button_edit, PR_STR(PR_STR_DLG_CREATE_NOTE), "", {"new_note.txt", ""}});
                    break;
                }
            case 2: {
                    auto dialog = new basic_dialog(_view);
                    dialog->dialog_item_click([this, it](int64_t btn_id, std::string &text) {
                        if (btn_id == common_control_ok) {
                            NotebookOp op;
                            op.fileName     = text;
                            op.isDir        = true;
                            op.syncFile     = true;
                            op.syncCloud    = true;
                            op.syncTreeView = true;
                            SetNotebookOpItem(op, it);
                            ImplAddOp(op);
                        }
                    });
                    basic_dialog::show_dialog(dialog, {button_ok | button_cancel | button_edit,
                        "Create Note Category:", "", {"note_category", ""}});

                break;
            }
            case 3: //select file in explorer
            {
                _view->PostTask([this, it]
                    {
                        auto* pItem = (element_ui::FileDirTreeItem*)it->GetRealItem();
                        ZwStringW buffer;
                        GetOriginTreeData().GetFullPathW(pItem, '\\', TRUE, buffer);
                        OpenFolderAndSelectFile(buffer.c_str());
                    });
                break;
            }
            case 4:
            {
                BeginRenameItem(displayItem);
            }
            break;
            case 5: //delete
            {
                NotebookOp op;
                op.isDir = it->GetRealItem()->GetType() == element_ui::FileDirTreeItemType_Dir;
                op.syncFile = true;
                op.syncCloud = true;
                op.syncTreeView = true;
                SetNotebookOpItem(op, it);
                ImplDeleteOp(op);
            }
            break;
            case 6: //copy
            {
                ZwClipBoard clipBoard(_view->GetHostWindow());
                auto* pItem = (element_ui::FileDirTreeItem*)it->GetRealItem();
                ZwStringW buffer;
                GetOriginTreeData().GetFullPathW(pItem, '\\', TRUE, buffer);
                clipBoard.CopyToClipBoard(buffer.c_str(), buffer.GetLength());
            }
            break;
            case 7: 
            {
                ZwClipBoard clipBoard(_view->GetHostWindow());
                auto* pItem = (element_ui::FileDirTreeItem*)it->GetRealItem();
                ZwStringW buffer;
                GetOriginTreeData().GetFullPathW(pItem, '\\', TRUE, buffer);
                std::wstring fullPath = buffer;
                std::wstring notePath = ZW_UTF2W(_notePath);
                if (fullPath.find(notePath) == 0 && fullPath.length() > notePath.length()) {
                    std::wstring relativePath = fullPath.substr(notePath.length() + 1);
                    clipBoard.CopyToClipBoard(relativePath.c_str(), relativePath.length());
                } else {
                    clipBoard.CopyToClipBoard(buffer.c_str(), buffer.GetLength());
                }
            }
            break;
            default: break;
            }
            });
    }

    void NotebookApp::BeginRenameItem(element_ui::TreeBaseItem* item)
    {
        if (nullptr == item || nullptr == _treeView || nullptr == GetView())
        {
            return;
        }

        element_ui::TreeBaseItem* real = item->GetRealItem();
        if (nullptr == real)
        {
            return;
        }

        // Drop an edit that is still open before anchoring a new one.
        if (nullptr != _renameEditor)
        {
            _renameEditor->Finish(false);
        }

        const rect rc = RenameEditorRect(item);
        if (rc.is_empty())
        {
            return;
        }

        _renameXPath  = GetItemXPath(item, item->IsReferItem());
        _renameRefer  = item->IsReferItem();
        _renamingItem = item;

        auto* editor = new InlineRenameEditor(this, GetView());
        if (!editor->Show(static_cast<element_ui::FileDirTreeItem*>(real)->_text, rc))
        {
            delete editor;
            _renamingItem = nullptr;
            return;
        }

        _renameEditor = editor;
        _treeView->Invalid();
    }

    rect NotebookApp::RenameEditorRect(element_ui::TreeBaseItem* item)
    {
        if (nullptr == _treeView || nullptr == item)
        {
            return {};
        }

        element_ui::TreeData* tree = _treeView->GetDisplayTree();
        rect                  row;
        if (nullptr == tree || !tree->GetItemRect(item, row))
        {
            return {};
        }

        const rect  treeRc = _treeView->get_region();
        const point scroll = _treeView->GetScrollPos();

        // Same placement the caption uses in DrawTreeItem: per-level indent plus the
        // caption offset, shifted by the horizontal scroll.
        const float indent = static_cast<float>(item->GetLevel() - 1) * element_ui::kTreeItemIndent;
        const float left   = static_cast<float>(treeRc.left + indent + 28.0 - scroll.x);
        const float top    = static_cast<float>(row.top + treeRc.top - scroll.y);
        const float height = static_cast<float>(row.height());
        const float bottom = static_cast<float>(treeRc.bottom - _treeView->get_h_scroll_width());
        if (height <= 0.f || top < treeRc.top || top + height > bottom || left < treeRc.left)
        {
            return {};   // the row is (partly) scrolled out of the viewport
        }

        // Span the whole row width the tree leaves visible: the name is edited in
        // this box, so a long one has to stay readable while it is typed.
        const float right     = static_cast<float>(treeRc.right - _treeView->get_v_scroll_width());
        const float available = right - left - 4.f;
        if (available <= 0.f)
        {
            return {};
        }

        return rect(left, top, left + available, top + height);
    }

    rect NotebookApp::RenameEditorRectForEditing()
    {
        if (_renameXPath.empty())
        {
            return {};
        }

        element_ui::TreeBaseItem* item = FindItemXPath(_renameXPath, _renameRefer);
        if (nullptr == item)
        {
            return {};
        }

        // A rebuild replaces the items; keep the caption hidden on the new one.
        _renamingItem = item;
        return RenameEditorRect(item);
    }

    void NotebookApp::UpdateRenameEditor()
    {
        if (nullptr == _renameEditor)
        {
            return;
        }

        const rect rc = RenameEditorRectForEditing();
        if (rc.is_empty())
        {
            _renameEditor->Finish(true);
            return;
        }
        _renameEditor->MoveTo(rc);
    }

    void NotebookApp::OnTreeScrolled()
    {
        UpdateRenameEditor();
    }

    void NotebookApp::CancelRenameEditor()
    {
        if (nullptr != _renameEditor)
        {
            _renameEditor->Finish(false);
        }
    }

    void NotebookApp::OnRenameEditorFinished(InlineRenameEditor* editor, const std::string& name,
                                             bool commit)
    {
        if (_renameEditor != editor)
        {
            return;   // a newer edit replaced this one
        }

        _renameEditor = nullptr;
        _renamingItem = nullptr;
        if (nullptr != _treeView)
        {
            _treeView->Invalid();
        }

        if (commit)
        {
            ApplyRenameName(name);
        }
        _renameXPath.clear();
    }

    void NotebookApp::ApplyRenameName(const std::string& name)
    {
        if (name.empty())
        {
            return;
        }

        element_ui::TreeBaseItem* item = FindItemXPath(_renameXPath, _renameRefer);
        if (nullptr == item)
        {
            return;
        }

        auto* real = static_cast<element_ui::FileDirTreeItem*>(item->GetRealItem());
        if (nullptr == real || name == real->_text)
        {
            return;
        }

        NotebookOp op;
        op.fileName     = name;
        op.isDir        = real->GetType() == element_ui::FileDirTreeItemType_Dir;
        op.syncFile     = true;
        op.syncCloud    = true;
        op.syncTreeView = true;
        SetNotebookOpItem(op, item);
        ImplRenameOp(op);
    }

    void NotebookApp::OpenSelItems()
    {
        /* std::vector<TreeBaseItem*> selItems;

         if (_treeView.GetNoReferSelectItems(selItems)) {
           ZwStringW buffer;
           for (unsigned i = 0; i < selItems.size(); i++) {
             GetOriginTreeData().GetFullPathW((FileDirTreeItem *)selItems[i], '\\', TRUE,buffer);
             if (!PathIsDirectory(buffer.c_str())) {
               OpenFile(buffer.c_str());
             }
           }
         }*/
    }

    void NotebookApp::OpenFile(const wchar_t* lpszPath)
    {
      if (nullptr != lpszPath) {
        std::string path = ZW_W2UTF(lpszPath);

        // If the file is part of the active content search results, open it at the
        // first occurrence so the keyword is highlighted.
        int gotoOccur = -1;
        auto searchApp = dynamic_cast<FileContentSearchApp*>(
            AppImpl::Singleton().GetAppMgr().GetSpecialEditApp(EditorAppType_FileContentSearch));
        if (nullptr != searchApp && searchApp->HasSearchResult(lpszPath)) {
          gotoOccur = 0;
        }

        event_para ep(EditorAppNotify_OpenFile, 0, gotoOccur);
        ep.text = path;
        GetView()->notify(ep);
      }



        //if (!GetPrettyEditorService()->GetEditorClient()->SwitchToAppByPath(std::wstring(lpszPath))){

         /* auto paras = new PrettyTextAppInitParas(EditorApp_EDITOR, FILE_OPEN_FLAGS_SYNTAX);
          if (_fileDirStatus.GetStatus(ZwCommonStatus_FileContentSearch)) {
            paras->_flags |= FILE_OPEN_FLAGS_SEARCHFILE_OCCUR_POS;
            paras->_gotoSearchOccur = 0;
          }*/


          // }
    }

    void NotebookApp::RefreshFolder(element_ui::TreeBaseItem* pItem)
    {
        /*if (!pItem)
          return;
        GetOriginTreeData()._status.UnSetStatus(TreeListData_Flag_DoModify_Callback | TreeListData_Flag_Display);

        pItem->DelAllChildItem();

        ZwStringW buffer;
        GetOriginTreeData().GetFullPathW(pItem, '\\', TRUE, buffer);

        _localFileSrc->SetRootPath(buffer.c_str(), pItem);
        _localFileSrc->_fileFind.DoFindEx();

        GetOriginTreeData()._status.SetStatus(TreeListData_Flag_DoModify_Callback | TreeListData_Flag_Display);
        GetOriginTreeData()._itemIter.Init(GetOriginTreeData().GetFirstRootItem(), 0);*/
    }

    std::vector<std::pair<int, std::string>> NotebookApp::GetTopMatchPaths(const std::string& pattern, int n)
    {
        std::vector<std::pair<int, std::string>> matches;

        GetOriginTreeData().FilterItems(false,
            [&matches, &pattern, this](element_ui::TreeBaseItem* p) -> ZwReturn {
                auto* item = (element_ui::FileDirTreeItem*)p;
                if (element_ui::FileDirTreeItemType_Dir != item->GetType()) {
                    int score = CalculateMatchDegree(item->_text, pattern);
                    if (score > 0) { 
                        ZwStringW buffer;
                        _treeData.GetFullPathW(item, '/', TRUE, buffer);
                        std::string path = ZW_W2UTF(buffer);
                        matches.push_back({score, ReplaceString(path, _notePath, "note:/")});
                    }
                }
                return ZwReturn::ZwReturn_Success;
            });

        std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b) {
            return a.first > b.first; 
        });

        if (matches.size() > n) {
            matches.resize(n);
        }
        return matches;
    }

    bool NotebookApp::FilerFileContent(const std::string& text)
    {
        if (text[0] != '/')
        {
            return false;
        }
       
        auto app = dynamic_cast<editor_app::FileContentSearchApp*>(
            editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));

        ZwStringA trimText = text;
        trimText.TrimRight();
        EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_NOTEAPP_CONTENT_FILTER, trimText, 10);

        FileSearchParas searchParas;
        searchParas.folder = ZW_W2UTF(GetNotebookRootPath());
        searchParas.contentFilter = trimText.substr(1);
        searchParas.isStartContentSearchThread = true;
        searchParas.treeData = GetOriginTreeData().GetReferTree();
        app->SetSearchParas(searchParas);

        _treeView->SetTreeData(GetOriginTreeData().GetReferTree());

        _treeData.TraversalToReferTree([this, app](element_ui::TreeBaseItem* p) -> ZwReturn {

            auto* item = (element_ui::FileDirTreeItem*)p;
            if (element_ui::FileDirTreeItemType_Dir != item->GetType()) {
                if (item->IsVisable()) {
                    ZwStringW buffer;
                    _treeData.GetFullPathW(item, '\\', TRUE, buffer);
                    app->AddContentSearchPath(buffer, item);
                    return ZwReturn::ZwReturn_Fail;
                }
            }
            else if (strcmp(item->_text, ".git") == 0) {
                return ZwReturn::ZwReturn_Fail;
            }
            else if (item->GetLevel() == 1) {
                return ZwReturn::ZwReturn_Success;
            }

            return ZwReturn::ZwReturn_Fail;
            });

        app->EndInputFilePath();
        GetView()->refresh(*_treeView);
        event_para ep(EditorAppNotify_SetBottomTabViewSelectItem, 0, 0, 0);
        GetView()->notify(ep);
        return true;
    }

    bool NotebookApp::GetRootFath(ZwStringW& buffer)
    {
        auto* ppItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().GetFirstRootItem();
        GetOriginTreeData().GetFullPathW(ppItem, '\\', TRUE, buffer);
        return true;
    }

    void NotebookApp::OnSearchTextChange(const std::string& text)
    {
        if (text[0] == '/') return;

        if (text.length() > 0)
        {
            _treeView->SetTreeData(GetOriginTreeData().GetReferTree());
            _treeView->GetSelectItems();

            BOOL wildcardmode = FALSE;
            if (std::string::npos != text.find('?') || std::string::npos != text.find('*'))
                wildcardmode = TRUE;

            GetOriginTreeData().TraversalToReferTree(
                [text, wildcardmode](element_ui::TreeBaseItem* p) -> ZwReturn {
                    auto* item = (element_ui::FileDirTreeItem*)p;
                   /* if (item->GetLevel() == 1) {
                        return ZwReturn::ZwReturn_Success;
                    }*/
                    if (wildcardmode) {
                        if (0 == rk_fnmatch(text.c_str(), item->_text, 0))
                            return ZwReturn::ZwReturn_Success;
                    }
                    else {
                        if (StrStrIA(item->_text, text.c_str()))
                            return ZwReturn::ZwReturn_Success;
                    }
                    return ZwReturn::ZwReturn_Fail;
                });
        }
        else
        {
            _treeView->SetTreeData(&GetOriginTreeData());
        }
        GetView()->refresh(*_treeView);
    }

    void NotebookApp::OnIdle(int64_t idleCnt)
    {
        SyncNoteWithCloud();
    }

    // Raw FILETIME as 100ns ticks: local-only, and finer grained than the seconds
    // `FileTimeToUnixTime` keeps, so two edits inside the same second are still seen.
    int64_t FileTimeToTicks(const FILETIME& ft) {
        return (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }

    std::map<std::string, CloudFile> NotebookApp::GetLocalNotebookFiles()
    {
        auto notePath = GetNotebookRootPath();
        int rootLen = ZW_W2UTF(notePath).length() + 1;

        // Reuse the hash of every file whose size and mtime are unchanged, so a
        // periodic sync does not have to read the whole notebook again.
        const auto hashIndex = LoadHashIndex(notePath);
        std::map<std::string, HashCacheEntry> hashUpdates;

        std::map<std::string, CloudFile> files;
        ZwFileFind fileFinder;
        fileFinder._findCallback = std::bind(
          [&files, &hashIndex, &hashUpdates, rootLen, this](std::wstring &path, WIN32_FIND_DATA *pData, int curFileNumber) -> intptr_t {
            if (pData->dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) {
              return 0;
            }
            // Local-only sync state; never uploaded to the cloud.
            const std::wstring cFileName(pData->cFileName);
            if (cFileName == L"sync.json" || cFileName == L"sync.json.tmp") {
              return 0;
            }

            CloudFile file;
            const std::string dirPath  = ZW_W2UTF(path);
            const std::string fullPath = dirPath + ZW_W2UTF(pData->cFileName);
            const bool isDir = (pData->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;

            if (isDir) {
              const std::string cFileName = ZW_W2UTF(pData->cFileName);
              if ("." == cFileName || ".." == cFileName) {
                return 0;
              }
              file.path = fullPath + "/";
            }
            else {
              file.path  = fullPath;
              file.fsize = pData->nFileSizeLow;
            }

            file.putTime = FileTimeToUnixTime(pData->ftLastWriteTime);
            file.path    = FormatPathA(file.path);
            file.path    = file.path.substr(rootLen);

            // A self-copy of the backend folder is corruption, not a note; never
            // upload it back and re-create the recursion.
            if (IsNestedRootPath(file.path)) {
              return 0;
            }

            if (!isDir) {
              const int64_t mtime = FileTimeToTicks(pData->ftLastWriteTime);
              const auto cached = hashIndex.find(file.path);
              if (cached != hashIndex.end() && cached->second.size == file.fsize &&
                  cached->second.mtime == mtime && !cached->second.hash.empty()) {
                file.hash = cached->second.hash;
              }
              else {
                file.hash = _cloudStorage->GetFileHash(fullPath);
                HashCacheEntry entry;
                entry.size  = file.fsize;
                entry.mtime = mtime;
                entry.hash  = file.hash;
                hashUpdates[file.path] = entry;
              }
            }
            files.insert(std::make_pair(file.path, file));

            return 0;
          },
          std::placeholders::_1, std::placeholders::_2, std::placeholders::_3);
        fileFinder.AddDir(notePath.c_str());
        // fileFinder._statusSearch.SetStatus(FILE_FIND_STATUS_RETURN_DIR);
        fileFinder.DoFind();

        MergeHashIndex(notePath, hashUpdates);
        return files;
    }

    void NotebookApp::SyncNoteWithCloud()
    {
        if (_inSync) return;
        if (GetTickCount64() - _lastSyncFinishTime > 1000 * 30) {
            _inSync = true;

            TaskManager::Singleton().PostSerialWorkerTask([this]() {
                std::map<std::string, CloudFile> cloudFiles;
                if (_cloudStorage->ListBuckets("", cloudFiles))
                {
                  auto notePath = GetNotebookRootPath() + L"\\";

                  // Deletions are signalled by the provider now, so consume the legacy
                  // shared tombstone list once (this also drops it from the listing).
                  MigrateLegacyDeleteLog(_cloudStorage.get(), notePath, cloudFiles);

                  // Drop the recursive self-copy a build that scanned the parent
                  // `notebook` directory left behind, before scanning locally again.
                  if (PurgeNestedRoot(_cloudStorage.get(), notePath, cloudFiles)) {
                    const std::wstring nestedDir =
                        GetNotebookRootPath() + L"\\" + ZW_UTF2W(GetNotebookConfigDirName());
                    TaskManager::Singleton().PostUITask(
                      [this, nestedDir] { OnDeletePath(nestedDir, false); });
                  }

                  auto localFiles   = GetLocalNotebookFiles();
                  auto versionIndex = LoadVersionIndex(notePath);

                  std::map<std::string, std::string> versionTokensToAdd;
                  std::vector<std::string>           tokensToRemove;
                  std::vector<std::string>           pendingDeletes;
                  // Cloud objects this round removes; the directories they leave behind
                  // are cleaned up at the end of the round.
                  std::set<std::string>              removedCloudPaths;

                  int localCount = 0;
                  for (const auto& item : localFiles) {
                    if (item.first.empty() || item.first.back() != '/') ++localCount;
                  }

                  // ---- 1) objects that exist in the cloud ----
                  for (auto& item : cloudFiles) {
                    const CloudFile cloud = item.second;
                    if (cloud.path.empty() || cloud.path.back() == '/' ||
                        IsLocalStatePath(cloud.path)) {
                      continue;
                    }

                    const auto local = localFiles.find(cloud.path);
                    if (local == localFiles.end()) {
                      const auto base = versionIndex.find(cloud.path);
                      const bool hasBase =
                          base != versionIndex.end() && !base->second.token.empty();

                      if (hasBase && IsSameHash(base->second.token, cloud.hash)) {
                        // The cloud has not moved since we last saw it, so the local
                        // deletion is safe to propagate. The version is dropped only when
                        // the cloud agreed; otherwise it is kept so the next round retries
                        // the delete instead of forgetting the note.
                        if (_cloudStorage->Delete(cloud.path, base->second.token)) {
                          tokensToRemove.push_back(cloud.path);
                          removedCloudPaths.insert(cloud.path);
                        }
                      }
                      else {
                        // New object from another device, or a note that another device
                        // changed after it was deleted locally. The cloud version wins, so
                        // restore it rather than dropping the remote edit.
                        if (hasBase) {
                          LOG(INFO)
                              << "[notebook] deleted locally but changed in the cloud, "
                                 "restored: "
                              << cloud.path;
                        }
                        if (DownloadToLocal(_cloudStorage.get(), notePath, cloud,
                                            versionTokensToAdd)) {
                          std::wstring path = GetNotebookRootPath() + L"/" +
                                              ZW_UTF2W(cloud.path);
                          TaskManager::Singleton().PostUITask(
                            [this, path] { OnAddPath(path, false, true); });
                        }
                      }
                      continue;
                    }

                    const CloudFile& lf = local->second;
                    const auto base     = versionIndex.find(cloud.path);
                    const bool hasBase  = base != versionIndex.end() && !base->second.token.empty();

                    if (IsSameHash(lf.hash, cloud.hash)) {
                      // Same content: in sync, refresh the remembered base version.
                      versionTokensToAdd[cloud.path] = cloud.hash;
                    }
                    else if (hasBase && IsSameHash(base->second.token, cloud.hash)) {
                      // The cloud has not moved: only the local side changed.
                      UploadToCloud(_cloudStorage.get(), notePath, lf, cloud.hash, std::string(),
                                    versionTokensToAdd);
                    }
                    else if (hasBase && IsSameHash(base->second.token, lf.hash)) {
                      // The local file is untouched: a plain remote edit.
                      if (!DownloadToLocal(_cloudStorage.get(), notePath, cloud,
                                           versionTokensToAdd)) {
                        LOG(WARNING) << "[notebook] remote edit download failed, will retry: "
                                     << cloud.path;
                      }
                    }
                    else if (lf.fsize == 0) {
                      // An empty local file holds no edit worth keeping: typically a note
                      // created here but never written, whose first upload was rejected
                      // because the name already existed in the cloud. Let the cloud
                      // version win without leaving an empty conflict copy behind.
                      if (DownloadToLocal(_cloudStorage.get(), notePath, cloud,
                                          versionTokensToAdd)) {
                        LOG(INFO) << "[notebook] empty local file replaced by the cloud version: "
                                  << cloud.path;
                      }
                      else {
                        LOG(WARNING) << "[notebook] empty local file could not be replaced, "
                                        "will retry: " << cloud.path;
                      }
                    }
                    else {
                      // No baseline, or both sides changed. Without a base version there
                      // is no way to tell which side is newer that does not depend on a
                      // clock, so keep the local version as a conflict copy and let the
                      // cloud version win so the two sides converge again.
                      std::string conflictRel;
                      if (EnsureConflictCopy(_cloudStorage.get(), notePath, cloud.path, lf.hash,
                                             conflictRel)) {
                        if (DownloadToLocal(_cloudStorage.get(), notePath, cloud,
                                            versionTokensToAdd)) {
                          LOG(INFO) << "[notebook] conflict resolved: cloud version wins, "
                                       "local kept as "
                                    << conflictRel;
                        }
                        else {
                          // A failed download may have truncated the file: restore the
                          // local version from the copy and retry on the next round.
                          if (CopyFileW((notePath + ZW_UTF2W(conflictRel)).c_str(),
                                        (notePath + ZW_UTF2W(cloud.path)).c_str(), FALSE)) {
                            LOG(INFO) << "[notebook] conflict download failed, local restored from "
                                      << conflictRel;
                          }
                          else {
                            LOG(ERROR) << "[notebook] conflict download failed and the local file "
                                          "could not be restored from "
                                       << conflictRel << " (" << GetLastError()
                                       << "): " << cloud.path;
                          }
                        }
                      }
                      else {
                        // Without a copy the local edit cannot be preserved, so leave the
                        // file untouched (never overwrite it unbacked-up) and retry later.
                        LOG(WARNING) << "[notebook] conflict unresolved, local file kept: "
                                     << cloud.path;
                      }
                    }
                    localFiles.erase(local);
                  }

                  // ---- 2) files that only exist locally ----
                  for (auto& item : localFiles) {
                    const std::string rel = item.first;
                    if (IsLocalStatePath(rel)) continue;
                    // A directory exists only locally: the bucket holds the files, so there
                    // is nothing to create for it (and nothing to remember as a version).
                    if (!rel.empty() && rel.back() == '/') continue;

                    const CloudFile& lf = item.second;
                    const auto base     = versionIndex.find(rel);
                    if (base == versionIndex.end() || base->second.token.empty()) {
                      // Never synced: create it, but do not overwrite a same-named object
                      // another device may have created meanwhile.
                      if (UploadToCloud(_cloudStorage.get(), notePath, lf, std::string(), "*",
                                        versionTokensToAdd)) {
                        // Surface a note that appeared outside the editor in the tree.
                        const std::wstring path =
                            GetNotebookRootPath() + L"/" + ZW_UTF2W(rel);
                        TaskManager::Singleton().PostUITask(
                          [this, path] { OnAddPath(path, false, true); });
                      }
                    }
                    else if (IsSameHash(base->second.token, lf.hash)) {
                      // Unchanged locally but gone from the cloud: deleted elsewhere.
                      pendingDeletes.push_back(rel);
                    }
                    else {
                      // Edited after the remote deletion: the edit is newer, keep it.
                      UploadToCloud(_cloudStorage.get(), notePath, lf, std::string(), "*",
                                    versionTokensToAdd);
                    }
                  }

                  // ---- 3) confirm the deletions, with a safety valve ----
                  const bool tooMany = pendingDeletes.size() > 20 &&
                                       static_cast<int>(pendingDeletes.size()) * 10 > localCount;
                  if (tooMany) {
                    // A backend misconfiguration (bucket/prefix/credentials) looks exactly
                    // like "everything vanished"; never mass-delete on that.
                    LOG(INFO)
                        << "[notebook] too many cloud-missing notes, local deletes skipped";
                  }
                  else {
                    for (const auto& rel : pendingDeletes) {
                      int64_t deleteTime = 0;
                      if (!_cloudStorage->IsDeleted(rel, deleteTime)) {
                        // Only a positive "no such key" confirms the deletion. A failed
                        // probe (timeout, credentials, missing bucket) must keep the local
                        // note and retry, never delete it.
                        const auto state = _cloudStorage->Probe(rel);
                        if (state == ICloudObjectStorage::ObjectProbe::Error) {
                          LOG(WARNING) << "[notebook] cloud state unknown, local delete skipped: "
                                       << rel;
                          continue;
                        }
                        if (state == ICloudObjectStorage::ObjectProbe::Exists) {
                          continue;   // stale listing: it will be downloaded
                        }
                      }

                      const std::wstring localPath = notePath + ZW_UTF2W(rel);
                      if (!DeleteFile(localPath.c_str())) {
                        const DWORD error = GetLastError();
                        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
                          // The version is kept so the next round retries the delete;
                          // dropping it now would re-upload the note we just deleted.
                          LOG(WARNING) << "[notebook] local delete failed (" << error
                                       << "), will retry: " << ZW_W2UTF(localPath);
                          continue;
                        }
                      }
                      tokensToRemove.push_back(rel);
                      removedCloudPaths.insert(rel);

                      std::wstring path = GetNotebookRootPath() + L"/" + ZW_UTF2W(rel);
                      TaskManager::Singleton().PostUITask(
                        [this, path] { OnDeletePath(path, false); });
                    }
                  }

                  // ---- 4) drop the directories the deletions emptied ----
                  if (!removedCloudPaths.empty()) {
                    // Directory prefixes that still hold objects once this round's
                    // deletions are taken into account.
                    std::set<std::string> liveCloudDirs;
                    for (const auto& item : cloudFiles) {
                      const std::string& key = item.first;
                      if (key.empty() || key.back() == '/' ||
                          removedCloudPaths.count(key) != 0) {
                        continue;
                      }
                      for (std::size_t pos = key.find('/'); pos != std::string::npos;
                           pos = key.find('/', pos + 1)) {
                        liveCloudDirs.insert(key.substr(0, pos + 1));
                      }
                    }

                    std::vector<std::string> removedDirs;
                    for (const auto& rel : removedCloudPaths) {
                      PruneEmptyParentDirs(notePath, liveCloudDirs, rel, removedDirs);
                    }
                    for (const auto& dir : removedDirs) {
                      std::wstring path = GetNotebookRootPath() + L"/" +
                                          ZW_UTF2W(dir);
                      TaskManager::Singleton().PostUITask(
                        [this, path] { OnDeletePath(path, false); });
                    }
                  }

                  // ---- 5) persist the version index ----
                  if (!versionTokensToAdd.empty()) {
                    std::map<std::string, SyncVersionRecord> records;
                    for (const auto& item : versionTokensToAdd) {
                      SyncVersionRecord rec;
                      rec.token    = item.second;
                      rec.syncedAt = NowToUnixTime();
                      records[item.first] = rec;
                    }
                    MergeVersionIndex(notePath, records, {});
                  }
                  if (!tokensToRemove.empty()) {
                    MergeVersionIndex(notePath, {}, tokensToRemove);
                  }
                }
                _lastSyncFinishTime = GetTickCount64();
                _inSync = false;
                });
        }
    }

    std::string NotebookApp::GetItemXPath(element_ui::TreeBaseItem* item, bool isReferTree)
    {
        element_ui::TreeData& treeData = isReferTree ? *GetOriginTreeData().GetReferTree() : GetOriginTreeData();

        return treeData.GetItemXPath(item, [](element_ui::TreeBaseItem* it) -> std::string {
            auto* pItem = (element_ui::FileDirTreeItem*)it;
            return pItem->_text;
            });
    }

    element_ui::TreeBaseItem* NotebookApp::FindItemXPath(const std::string& path, bool isReferTree)
    {
        element_ui::TreeData& treeData = isReferTree ? *GetOriginTreeData().GetReferTree() : GetOriginTreeData();
        return treeData.FindItemXPath(path, [](element_ui::TreeBaseItem* it) -> std::string {
            auto* pItem = (element_ui::FileDirTreeItem*)it;
            return pItem->_text;
            });
    }

    void NotebookApp::ImplRenameOp(NotebookOp& op)
    {
        if (!op.IsValid())
        {
            return;
        }

        auto notePath = GetNotebookRootPath() + L"\\";
        int rootLen = ZW_W2UTF(notePath).length();

        ZwStringA buffer;
        GetOriginTreeData().GetFullPath(op.realItem, '\\', FALSE, buffer);
        std::wstring oldPath(ZW_UTF2W(buffer));
        std::wstring newPath(oldPath);
        oldPath += L"\\";
        newPath += L"\\";

        oldPath += ZW_UTF2W(op.realItem->_text);
        newPath += ZW_UTF2W(op.fileName);

        // Move first: the cloud changes below must only be applied when the file was
        // really renamed, otherwise a failed rename would delete the note during the
        // next sync.
        if (op.syncFile)
        {
            if (!MoveFile(oldPath.c_str(), newPath.c_str()))
            {
                return;
            }
        }

        // The rename keeps the content but changes the cloud key, so the new path
        // must not inherit a base version (neither from the old path nor from a note
        // that used to live under the new name): with a base that matches the file
        // hash, a failed upload would be mistaken for a remote deletion and the
        // renamed file would be deleted locally. Only the hash cache moves.
        const std::string oldRelPath = FormatPathA(ZW_W2UTF(oldPath).substr(rootLen));
        const std::string newRelPath = FormatPathA(ZW_W2UTF(newPath).substr(rootLen));
        ForgetVersions(notePath, newRelPath, op.isDir);
        RenameHashCache(notePath, oldRelPath, newRelPath, op.isDir);

        if (op.syncCloud)
        {
            // Remove the old cloud object(s).
            NotebookOp deleteOp;
            deleteOp.isDir         = op.isDir;
            deleteOp.syncCloud     = true;
            deleteOp.syncFile      = false;
            deleteOp.syncTreeView  = false;
            SetNotebookOpItem(deleteOp, op.realItem);
            ImplDeleteOp(deleteOp);

            // Upload the new path(s).
            std::vector<std::wstring> files;
            if (op.isDir)
            {
                GetFilesRecursive(newPath, files);
            }
            else
            {
                files.push_back(newPath);
            }
            if (!files.empty())
            {
                for (auto& it : files)
                {
                    std::string rec = FormatPathA(ZW_W2UTF(it));
                    std::string recPath = rec.substr(rootLen);
                    // The new path does not exist in the cloud yet, so create it instead
                    // of requiring a matching version.
                    const std::wstring localPath(it);

                    TaskManager::Singleton().PostSerialWorkerTask([this, notePath, localPath, recPath]() {
                        UploadEditedFile(_cloudStorage.get(), notePath, localPath, recPath,
                                         EditUploadMode::CreateOnly);
                        });
                }
            }
        }

        if (op.syncTreeView)
        {
            int newTextLen = op.fileName.length();
            if (newTextLen > strlen(op.realItem->_text)) {

                auto* pNewItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().UpdateReallocItem(
                    op.realItem, sizeof(element_ui::FileDirTreeItem) + newTextLen);

                if (pNewItem)
                {
                    strcpy(pNewItem->_text, op.fileName.c_str());
                    _treeView->InvalidateItemWidth(pNewItem);
                    if (op.referItem) {
                        op.referItem->SetReferItem(pNewItem);
                    }
                    _treeView->DoSelectItem(pNewItem, TRUE);
                }
            }
            else
            {
                strcpy(op.realItem->_text, op.fileName.c_str());
                _treeView->InvalidateItemWidth(op.realItem);
            }
        }
    }

    // True when `path` is `folder` itself or a path below it.
    static bool IsPathInsideFolder(const std::wstring& path, const std::wstring& folder)
    {
        std::wstring p(path);
        std::wstring f(folder);
        while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
        while (!f.empty() && (f.back() == L'\\' || f.back() == L'/')) f.pop_back();
        if (p.empty() || f.empty()) return false;
        if (0 == _wcsicmp(p.c_str(), f.c_str())) return true;
        return p.size() > f.size() && 0 == _wcsnicmp(p.c_str(), f.c_str(), f.size()) &&
               p[f.size()] == L'\\';
    }

    static std::wstring LeafName(const std::wstring& path)
    {
        std::wstring p(path);
        while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
        const size_t pos = p.find_last_of(L"\\/");
        return (std::wstring::npos == pos) ? p : p.substr(pos + 1);
    }

    void NotebookApp::ImplMoveOp(element_ui::TreeBaseItem* item, element_ui::TreeBaseItem* targetDir)
    {
        if (nullptr == item || nullptr == targetDir || item == targetDir) return;

        auto* realItem = (element_ui::FileDirTreeItem*)item->GetRealItem();
        auto* dirItem  = (element_ui::FileDirTreeItem*)targetDir->GetRealItem();
        if (nullptr == realItem || nullptr == dirItem) return;
        if (element_ui::FileDirTreeItemType_Dir != dirItem->GetType()) return;
        // A folder dropped into its own subtree would detach it from the tree.
        if (element_ui::TreeBaseItem::IsEqualOrUnderBranch(dirItem, realItem)) return;

        ZwStringW oldW;
        ZwStringW dirW;
        GetOriginTreeData().GetFullPathW(realItem, '\\', TRUE, oldW);
        GetOriginTreeData().GetFullPathW(dirItem, '\\', TRUE, dirW);

        const std::wstring oldPath(oldW.StdString());
        const std::wstring newPath(dirW.StdString() + L"\\" + ZW_UTF2W(realItem->_text));
        if (_wcsicmp(oldPath.c_str(), newPath.c_str()) == 0) return;

        const bool isDir = element_ui::FileDirTreeItemType_Dir == realItem->GetType();

        // Move first: the cloud changes below must only run for a real move, otherwise a
        // failed move would delete the note during the next sync.
        if (!MoveFile(oldPath.c_str(), newPath.c_str())) {
            LOG(ERROR) << "[notebook] move failed: " << ZW_W2UTF(oldPath) << " -> "
                       << ZW_W2UTF(newPath);
            return;
        }

        // The object key changes on a move, so the new path must not inherit a base version
        // (see ImplRenameOp); only the hash cache moves.
        const std::wstring notePath = GetNotebookRootPath() + L"\\";
        const int         rootLen   = (int)notePath.length();
        const std::string oldRel    = FormatPathA(ZW_W2UTF(oldPath).substr(rootLen));
        const std::string newRel    = FormatPathA(ZW_W2UTF(newPath).substr(rootLen));
        ForgetVersions(notePath, newRel, isDir);
        RenameHashCache(notePath, oldRel, newRel, isDir);

        if (nullptr != _cloudStorage) {
            // Drop the old keys first (a folder goes as one prefix), then create the new
            // ones; both run on the serial worker so the order is kept.
            std::string deleteKey = oldRel;
            if (isDir) deleteKey += "/";
            TaskManager::Singleton().PostSerialWorkerTask(
                [this, notePath, deleteKey, oldRel, isDir]() {
                    // Keep the remembered versions when the delete did not go through: the
                    // next sync round then resolves it instead of forgetting the note.
                    if (_cloudStorage->Delete(deleteKey, std::string())) {
                        ForgetVersions(notePath, oldRel, isDir);
                    }
                    else {
                        LOG(INFO) << "[notebook] cloud delete failed for a moved note, kept: "
                                  << deleteKey;
                    }
                });

            std::vector<std::wstring> files;
            if (isDir) {
                GetFilesRecursive(newPath, files);
            }
            else {
                files.push_back(newPath);
            }
            for (auto& file : files) {
                const std::string  relPath = FormatPathA(ZW_W2UTF(file).substr(rootLen));
                const std::wstring localPath(file);
                TaskManager::Singleton().PostSerialWorkerTask([this, notePath, localPath, relPath]() {
                    UploadEditedFile(_cloudStorage.get(), notePath, localPath, relPath,
                                     EditUploadMode::CreateOnly);
                });
            }
        }

        // Re-parent instead of delete + insert: the rows of a moved folder keep their
        // children (the tree is materialised once and expanding does not rescan).
        element_ui::TreeBaseItem* moved = element_ui::TreeBaseItem::TakeItem(realItem);
        if (nullptr == moved) return;

        element_ui::TreeBaseItem::AddChildItem(moved, dirItem, nullptr, FALSE);
        element_ui::TreeBaseItem::SetExpanded(dirItem, TRUE);
        _treeView->DoSelectItem(moved, TRUE);
        _treeView->Invalid();
    }

    std::vector<std::wstring> NotebookApp::GetDragPaths()
    {
        _dragSourceItems.clear();
        std::vector<std::wstring> paths;
        if (nullptr == _treeView) return paths;

        std::vector<element_ui::TreeBaseItem*> items;
        _treeView->GetNoReferSelectItems(items);   // resolves refer items to the real ones

        auto* rootItem = GetOriginTreeData().GetFirstRootItem();
        for (auto* item : items) {
            // The root row stands for the whole notebook folder, which is never moved.
            if (nullptr == item || item == rootItem) continue;
            ZwStringW buffer;
            GetOriginTreeData().GetFullPathW(item, '\\', TRUE, buffer);
            if (PathFileExists(buffer.c_str())) {
                paths.push_back(buffer.StdString());
                _dragSourceItems.push_back(item);
            }
        }
        return paths;
    }

    unsigned long NotebookApp::GetDragEffects()
    {
        // Copy only: a move out of the notebook would delete the local file while the object
        // stays remote, and the next sync round would bring it back.
        return DROPEFFECT_COPY;
    }

    element_ui::TreeBaseItem* NotebookApp::GetDropTargetItem(
        element_ui::TreeBaseItem* hitItem, const std::vector<std::wstring>& paths)
    {
        // Rows of the filtered (search) tree are not laid out by folder, so a drop has no
        // meaningful target there.
        if (nullptr == hitItem || _treeView->IsDisplayReferTree()) return nullptr;

        auto* realItem = (element_ui::FileDirTreeItem*)hitItem->GetRealItem();
        if (nullptr == realItem) return nullptr;

        element_ui::TreeBaseItem* dirItem = hitItem;
        if (element_ui::FileDirTreeItemType_Dir != realItem->GetType()) {
            dirItem = realItem->_ppParentItem;   // a note row means "into its folder"
        }
        if (nullptr == dirItem) return nullptr;

        ZwStringW dirW;
        GetOriginTreeData().GetFullPathW(dirItem->GetRealItem(), '\\', TRUE, dirW);
        const std::wstring dir(dirW.StdString());

        // Everything already lives in this folder: the drop would be skipped, so the cursor
        // shows "forbidden" instead of offering an operation that does nothing.
        if (AreAllInFolder(paths, dir)) return nullptr;

        // A folder cannot be moved into itself or into one of its own children.
        for (const auto& path : paths) {
            if (!PathIsDirectory(path.c_str())) continue;
            if (IsPathInsideFolder(dir, path)) return nullptr;
        }
        return dirItem;
    }

    void NotebookApp::OnDragFinished(unsigned long /*effect*/)
    {
        _dragSourceItems.clear();
    }

    bool NotebookApp::OnDropFiles(element_ui::TreeBaseItem* targetDirItem,
                                  const std::vector<std::wstring>& paths, bool move)
    {
        if (nullptr == targetDirItem || paths.empty()) return false;
        if (_treeView->IsDisplayReferTree()) return false;

        auto* dirItem = (element_ui::FileDirTreeItem*)targetDirItem->GetRealItem();
        if (nullptr == dirItem || element_ui::FileDirTreeItemType_Dir != dirItem->GetType()) {
            return false;
        }

        bool handled = false;

        // A move of rows this app put on the data object: move the items themselves so the
        // tree and the cloud keys follow the same rows.
        std::vector<std::wstring> movedPaths;
        if (move) {
            for (auto* source : _dragSourceItems) {
                if (nullptr == source) continue;
                ZwStringW buffer;
                GetOriginTreeData().GetFullPathW(source, '\\', TRUE, buffer);
                const std::wstring path(buffer.StdString());
                if (std::find(paths.begin(), paths.end(), path) == paths.end()) continue;

                ImplMoveOp(source, targetDirItem);
                movedPaths.push_back(path);
                handled = true;
            }
        }

        // Everything else is a copy (Ctrl+drag) or came from outside the notebook: bring it
        // in and register the new row.
        ZwStringW dirW;
        GetOriginTreeData().GetFullPathW(dirItem, '\\', TRUE, dirW);
        const std::wstring dir(dirW.StdString());

        for (const auto& path : paths) {
            if (std::find(movedPaths.begin(), movedPaths.end(), path) != movedPaths.end()) continue;

            const std::wstring leaf = LeafName(path);
            if (leaf.empty() || dir.empty()) continue;

            // A path inside the notebook that was not one of the dragged rows cannot be
            // moved row by row; copy it instead, so no cloud key is left behind.
            const bool effectiveMove =
                move && !IsPathInsideFolder(path, GetNotebookRootPath());
            if (!MoveOrCopyFiles({ path }, dir, GetView()->GetHostWindow(), effectiveMove)) continue;

            const std::wstring newPath = dir + L"\\" + leaf;
            NotebookOp        op;
            op.fileName     = ZW_W2UTF(leaf);
            op.isDir        = PathIsDirectory(newPath.c_str());
            op.syncFile     = false;
            op.syncCloud    = true;
            op.syncTreeView = true;
            SetNotebookOpItem(op, targetDirItem);
            ImplAddOp(op);
            handled = true;
        }

        _dragSourceItems.clear();
        return handled;
    }

    void NotebookApp::ImplDeleteOp(NotebookOp& op)
    {
        if (!op.IsValid())
        {
            return;
        }

        auto notePath = GetNotebookRootPath() + L"\\";
        int rootLen = ZW_W2UTF(notePath).length();
        ZwStringW path;
        GetOriginTreeData().GetFullPathW(op.realItem, '\\', TRUE, path);

        const std::string relPath = FormatPathA(ZW_W2UTF(path).substr(rootLen));

        // The base version is needed for the conditional cloud delete.
        const std::string baseToken = FindVersionToken(notePath, relPath);

        if (!op.syncCloud)
        {
            // Nothing is removed remotely, so the local bookkeeping can go right away.
            ForgetVersions(notePath, relPath, op.isDir);
        }
        else
        {
            std::string recPath = relPath;
            if (op.isDir)
            {
                recPath += "/";
            }
            TaskManager::Singleton().PostSerialWorkerTask(
                [this, notePath, recPath, baseToken, relPath, isDir = op.isDir]() {
                    // Drop the remembered version only when the cloud delete went through.
                    // Otherwise it is kept and the next round resolves the conflict by
                    // restoring the cloud version, instead of forgetting the note.
                    if (_cloudStorage->Delete(recPath, baseToken)) {
                        ForgetVersions(notePath, relPath, isDir);
                    }
                    else {
                        LOG(INFO) << "[notebook] cloud delete failed, kept for the next sync: "
                                  << recPath;
                    }
                });
        }

        if (op.syncFile)
        {
            if (op.isDir)
            {
                DelDirectory(path.c_str());
            }
            else
            {
                DeleteFile(path.c_str());
            }
        }

        if (op.syncTreeView)
        {
            _treeView->GetOriginTree()->DeleteItem(op.realItem);

            if (_treeView->IsDisplayReferTree())
            {
                auto item = (element_ui::FileDirTreeItem*)FindItemXPath(op.xpath, true);
                if (item)
                {
                    _treeView->GetReferTree()->DeleteItem(item);
                }
            }
            _treeView->Invalid();
        }
    }
    void NotebookApp::ImplAddOp(NotebookOp& op)
    {
        if (!op.IsValid())
        {
            return;
        }

        ZwStringW path;
        ZwStringW fileName = ZW_UTF2W(op.fileName);
        GetOriginTreeData().GetFullPathW(op.realItem, '\\', TRUE, path);
        path += L"\\";
        path += fileName;

        if (op.syncFile)
        {
            bool success = false;
            if (op.isDir)
            {
                if (CreateDirectory(path.GetBuffer(), nullptr))
                {
                    success = true;
                }
            }
            HANDLE hFile = CreateFile(path.GetBuffer(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hFile != INVALID_HANDLE_VALUE) {
                CloseHandle(hFile);
                success = true;
            }

            if (!success)
            {
                return;
            }
        }

        if (op.syncTreeView && std::string::npos == op.fileName.rfind("delete.log"))
        {
            std::string fullXpath = op.xpath;
            fullXpath += "/";
            fullXpath += op.fileName;

            auto item = (element_ui::FileDirTreeItem*)FindItemXPath(fullXpath);
            if (!item)
            {
                element_ui::FileDirTreeItem* pNewItem =
                    (element_ui::FileDirTreeItem*)_treeData.GetOriginTree()->InsertNewItemAfter(op.realItem,
                        sizeof(element_ui::FileDirTreeItem) + op.fileName.length());

                pNewItem->Init(op.fileName.c_str(), _treeView->GetItemHeight());
                if (op.isDir)
                {
                    pNewItem->SetType(element_ui::FileDirTreeItemType_Dir);
                }

                element_ui::TreeBaseItem* insertItem = pNewItem;
                if (_treeView->IsDisplayReferTree())
                {   
                    if (nullptr == op.referItem)
                    {
                        op.referItem = (element_ui::FileDirTreeItem*)FindItemXPath(op.xpath,true);
                    }

                    if (nullptr != op.referItem)
                    {
                        insertItem = _treeData.GetReferTree()->InsertReferChain(pNewItem);
                        op.referItem->SetExpanded(op.referItem, TRUE);
                    }
                }
               
                _treeView->DoSelectItem(insertItem, TRUE);
            }
        }

        if (op.syncCloud)
        {
            auto notePath = GetNotebookRootPath() + L"\\";
            int rootLen = ZW_W2UTF(notePath).length();
            std::string recPath = FormatPathA(ZW_W2UTF(path).substr(rootLen));

            if (op.isDir)
            {
                recPath += "/";
            }
            // Conditional upload: when another device changed the object meanwhile the
            // local edit is kept and resolved by the next sync round.
            const std::wstring localPath(path.c_str());
            TaskManager::Singleton().PostSerialWorkerTask([this, notePath, localPath, recPath]() {
                UploadEditedFile(_cloudStorage.get(), notePath, localPath, recPath,
                                 EditUploadMode::Overwrite);
                });
        }
    }

    void NotebookApp::SetNotebookOpItem(NotebookOp& op, element_ui::TreeBaseItem* item)
    {
        if (nullptr != item)
        {
            if (item->IsReferItem())
            {
                op.referItem = (element_ui::FileDirTreeItem*)item;
                op.realItem = (element_ui::FileDirTreeItem*)op.referItem->GetRealItem();
            }
            else
            {
                op.realItem = (element_ui::FileDirTreeItem*)item->GetRealItem();
            }
        }
        else if (!op.xpath.empty())
        {
            op.realItem = (element_ui::FileDirTreeItem*)FindItemXPath(op.xpath);
        }

        if (op.realItem && op.xpath.empty())
        {
            op.xpath = GetItemXPath(op.realItem, false);
        }
    }

    void NotebookApp::OnDeletePath(const std::wstring& path, bool syncCloud)
    {
        NotebookOp op;
        op.syncFile = false;
        op.syncCloud = syncCloud;
        op.syncTreeView = true;
        op.isDir = false;
        op.xpath = ZW_W2UTF(ConvertToXPath(path));
        SetNotebookOpItem(op, nullptr);
        ImplDeleteOp(op);
    }

    void NotebookApp::OnAddPath(const std::wstring& path, bool syncCloud, bool syncTreeView)
    {
        NotebookOp op;
        op.syncFile = false;
        op.syncCloud = syncCloud;
        op.syncTreeView = syncTreeView;
        std::wstring xpath = ConvertToXPath(path);

        std::vector<std::wstring> AStrings;
        SplitStringW(xpath, L"/", AStrings);
        if (AStrings.size() > 1)
        {
            std::wstring parentPath = AStrings[0];
            for (size_t i = 1; i < AStrings.size(); i++)
            {
                std::filesystem::path filePath(AStrings[i]);
                op.fileName = ZW_W2UTF(AStrings[i]);
                op.isDir = filePath.extension().empty();
                op.xpath = ZW_W2UTF(parentPath);
                SetNotebookOpItem(op, nullptr);
                ImplAddOp(op);

                parentPath += L"/";
                parentPath += AStrings[i];
            }
        }
    }

    void NotebookApp::OnFileSaved(const std::wstring& path)
    {
        std::wstring formatPath = FormatPathW(path,'\\');
        auto notePath = GetNotebookRootPath();
        if (std::wstring::npos != formatPath.find(notePath))
        {
            OnAddPath(formatPath, true, false);
        }
    }

    std::wstring NotebookApp::ConvertToXPath(const std::wstring& path)
    {
        auto notePath = GetNotebookRootPath();
        int rootLen = notePath.length() + 1;
        ZWASSERT(path.length() >= rootLen);
        std::wstring recPath = FormatPathW(path.substr(rootLen));
        return notePath + L"/" + recPath;
    }

    }
