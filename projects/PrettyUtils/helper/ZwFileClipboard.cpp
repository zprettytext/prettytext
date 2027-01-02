#include "stdafx.h"
#include "ZwFileClipboard.h"
#include <shellapi.h>
#include <shlobj.h>

namespace {

// "Preferred DropEffect": the DROPEFFECT a paste should apply (MOVE for a cut).
CLIPFORMAT PreferredDropEffectFormat() {
    static const CLIPFORMAT format = ::RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    return format;
}

std::wstring TrimTrailingSeparator(std::wstring path) {
    while (path.size() > 1 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

// Folder holding `path`; empty for a root such as "C:\" (which has no usable parent).
std::wstring ParentFolder(const std::wstring& path) {
    const std::wstring trimmed = TrimTrailingSeparator(path);
    const size_t       pos     = trimmed.find_last_of(L"\\/");
    if (std::wstring::npos == pos || 0 == pos) return {};
    return trimmed.substr(0, pos);
}

// True when `folder` is `path` itself or a folder under it, i.e. moving it there is illegal.
bool IsSameOrInside(const std::wstring& folder, const std::wstring& path) {
    const std::wstring f = TrimTrailingSeparator(folder);
    const std::wstring p = TrimTrailingSeparator(path);
    if (f.empty() || p.empty()) return false;
    if (0 == ::_wcsicmp(f.c_str(), p.c_str())) return true;
    return f.size() > p.size() && 0 == ::_wcsnicmp(f.c_str(), p.c_str(), p.size()) &&
           f[p.size()] == L'\\';
}

IFileOperation* CreateFileOperation(HWND owner) {
    IFileOperation* operation = nullptr;
    const HRESULT   hr =
        ::CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation));
    if (FAILED(hr) || nullptr == operation) {
        LOG(ERROR) << "[Clipboard] cannot create the file operation: " << (long)hr;
        return nullptr;
    }
    if (nullptr != owner) operation->SetOwnerWindow(owner);
    operation->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR);
    return operation;
}

// Runs the queued item operations and reports the outcome. `operation` stays owned by the
// caller.
bool PerformFileOperation(IFileOperation* operation, UINT queued) {
    BOOL          aborted = FALSE;
    const HRESULT hr      = (0 == queued) ? E_FAIL : operation->PerformOperations();
    operation->GetAnyOperationsAborted(&aborted);
    if (FAILED(hr)) {
        LOG(ERROR) << "[Clipboard] file operation failed: " << (long)hr;
        return false;
    }
    if (aborted) {
        LOG(WARNING) << "[Clipboard] file operation cancelled after " << queued << " item(s)";
    }
    return true;
}

// Clipboard formats of a virtual file list: what a remote desktop session puts
// on the clipboard instead of CF_HDROP (MS-RDPECLIP). FileGroupDescriptorW
// carries the names and sizes, FileContents streams one item's bytes on demand.
CLIPFORMAT FileGroupDescriptorFormat() {
    static const CLIPFORMAT format = ::RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW);
    return format;
}

CLIPFORMAT FileContentsFormat() {
    static const CLIPFORMAT format = ::RegisterClipboardFormatW(CFSTR_FILECONTENTS);
    return format;
}

bool DataObjectHasFormat(IDataObject* data, CLIPFORMAT format) {
    if (nullptr == data) return false;
    FORMATETC query{ format, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    return SUCCEEDED(data->QueryGetData(&query));
}

std::wstring JoinPath(const std::wstring& folder, const std::wstring& name) {
    if (folder.empty()) return name;
    if (folder.back() == L'\\' || folder.back() == L'/') return folder + name;
    return folder + L'\\' + name;
}

// One entry of a virtual file list; `path` is relative to the paste target.
struct VirtualFileItem {
    std::wstring path;
    DWORD        attributes   = FILE_ATTRIBUTE_NORMAL;
    bool         hasWriteTime = false;
    FILETIME     writeTime{};
    bool         hasSize      = false;
    ULONGLONG    size         = 0;   // FD_FILESIZE, when the source declares it
};

// Turns a descriptor name into a relative path that cannot escape the target
// folder: no absolute path, no drive letter and no ".." component.
bool NormalizeVirtualName(const wchar_t* raw, std::wstring& out) {
    if (nullptr == raw) return false;

    std::wstring name(raw);
    for (wchar_t& c : name) {
        if (c == L'/') c = L'\\';
    }
    if (name.empty() || name.front() == L'\\') return false;
    if (name.size() >= 2 && name[1] == L':') return false;
    while (name.size() > 1 && name.back() == L'\\') name.pop_back();

    size_t start = 0;
    while (start <= name.size()) {
        const size_t       sep = name.find(L'\\', start);
        const std::wstring part =
            name.substr(start, (std::wstring::npos == sep) ? std::wstring::npos : sep - start);
        if (part.empty() || part == L"." || part == L"..") return false;
        if (std::wstring::npos == sep) break;
        start = sep + 1;
    }
    out = std::move(name);
    return true;
}

// Creates `path` and the missing parents; true when the folder exists afterwards.
bool EnsureDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    if (INVALID_FILE_ATTRIBUTES != attributes) {
        return 0 != (attributes & FILE_ATTRIBUTE_DIRECTORY);
    }
    const std::wstring parent = ParentFolder(path);
    if (!parent.empty() && !EnsureDirectory(parent)) return false;
    if (0 != ::CreateDirectoryW(path.c_str(), nullptr)) return true;
    return ERROR_ALREADY_EXISTS == ::GetLastError();
}

// Virtual paste never replaces a file that is already there: a taken name
// becomes "name (2).ext", the way a second copy is kept in Explorer.
std::wstring UniqueFilePath(const std::wstring& path) {
    if (INVALID_FILE_ATTRIBUTES == ::GetFileAttributesW(path.c_str())) return path;

    const size_t slash     = path.find_last_of(L"\\/");
    const size_t nameStart = (std::wstring::npos == slash) ? 0 : slash + 1;
    const size_t dot       = path.find_last_of(L'.');
    const bool   hasExt    = std::wstring::npos != dot && dot > nameStart && dot + 1 < path.size();
    const std::wstring stem = hasExt ? path.substr(0, dot) : path;
    const std::wstring ext  = hasExt ? path.substr(dot) : std::wstring();

    for (int n = 2; n < 10000; ++n) {
        const std::wstring candidate = stem + L" (" + std::to_wstring(n) + L")" + ext;
        if (INVALID_FILE_ATTRIBUTES == ::GetFileAttributesW(candidate.c_str())) return candidate;
    }
    return path;
}

bool WriteAll(HANDLE file, const void* data, SIZE_T size) {
    const auto* bytes = static_cast<const char*>(data);
    while (size > 0) {
        const DWORD chunk   = (size > (1u << 20)) ? (1u << 20) : static_cast<DWORD>(size);
        DWORD       written = 0;
        if (!::WriteFile(file, bytes, chunk, &written, nullptr) || chunk != written) return false;
        bytes += chunk;
        size -= chunk;
    }
    return true;
}

// Streams one descriptor's bytes into `dest`. The source exposes either an
// IStream (usual for a remote session) or an HGLOBAL (small in-memory files).
bool WriteVirtualFile(IDataObject* data, UINT index, const VirtualFileItem& item,
                      const std::wstring& dest) {
    STGMEDIUM medium{};
    FORMATETC streamFormat{ FileContentsFormat(), nullptr, DVASPECT_CONTENT,
                            static_cast<LONG>(index), TYMED_ISTREAM };
    HRESULT   hr = data->GetData(&streamFormat, &medium);
    if (FAILED(hr)) {
        FORMATETC memoryFormat{ FileContentsFormat(), nullptr, DVASPECT_CONTENT,
                                static_cast<LONG>(index), TYMED_HGLOBAL };
        hr = data->GetData(&memoryFormat, &medium);
        if (FAILED(hr)) {
            LOG(WARNING) << "[Clipboard] cannot read virtual file " << index << ": " << (long)hr;
            return false;
        }
    }

    HANDLE file = ::CreateFileW(dest.c_str(), GENERIC_WRITE | FILE_WRITE_ATTRIBUTES, 0, nullptr,
                                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (INVALID_HANDLE_VALUE == file) {
        LOG(WARNING) << "[Clipboard] cannot create " << ZW_W2UTF(dest) << ": " << ::GetLastError();
        ::ReleaseStgMedium(&medium);
        return false;
    }

    bool ok = true;
    if (TYMED_ISTREAM == medium.tymed && nullptr != medium.pstm) {
        std::vector<char> buffer(1024 * 1024);
        for (;;) {
            ULONG         read   = 0;
            const HRESULT readHr =
                medium.pstm->Read(buffer.data(), static_cast<ULONG>(buffer.size()), &read);
            if (read > 0 && !WriteAll(file, buffer.data(), read)) {
                ok = false;
                break;
            }
            if (S_OK != readHr) {
                if (S_FALSE != readHr) ok = false;
                break;
            }
            if (0 == read) break;   // no progress: treat as the end of the stream
        }
    } else if (TYMED_HGLOBAL == medium.tymed && nullptr != medium.hGlobal) {
        const void* memory = ::GlobalLock(medium.hGlobal);
        if (nullptr == memory) {
            ok = false;
        } else {
            // The descriptor's size wins over the allocation size, which some
            // producers round up.
            SIZE_T size = ::GlobalSize(medium.hGlobal);
            if (item.hasSize && item.size < static_cast<ULONGLONG>(size)) {
                size = static_cast<SIZE_T>(item.size);
            }
            ok = WriteAll(file, memory, size);
            ::GlobalUnlock(medium.hGlobal);
        }
    } else {
        ok = false;
    }

    if (ok && item.hasWriteTime) {
        ::SetFileTime(file, nullptr, nullptr, &item.writeTime);
    }
    ::CloseHandle(file);
    ::ReleaseStgMedium(&medium);

    if (!ok) {
        LOG(WARNING) << "[Clipboard] cannot write " << ZW_W2UTF(dest);
        ::DeleteFileW(dest.c_str());
        return false;
    }
    const DWORD attributes = item.attributes & ~FILE_ATTRIBUTE_DIRECTORY;
    if (0 != attributes) {
        ::SetFileAttributesW(dest.c_str(), attributes);
    }
    return true;
}

// Copies a virtual file list (remote desktop clipboard) into `target_folder`.
bool PasteVirtualFiles(IDataObject* data, const std::wstring& target_folder) {
    FORMATETC format{ FileGroupDescriptorFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&format, &medium)) || TYMED_HGLOBAL != medium.tymed ||
        nullptr == medium.hGlobal) {
        if (0 != medium.tymed) ::ReleaseStgMedium(&medium);
        LOG(WARNING) << "[Clipboard] cannot read the virtual file list";
        return false;
    }

    std::vector<VirtualFileItem> items;
    const auto* group = static_cast<const FILEGROUPDESCRIPTORW*>(::GlobalLock(medium.hGlobal));
    if (nullptr != group) {
        // Never trust cItems past the bytes actually handed over.
        const SIZE_T available = ::GlobalSize(medium.hGlobal);
        const UINT   capacity =
            (available < sizeof(FILEGROUPDESCRIPTORW))
                ? 0
                : 1 + static_cast<UINT>((available - sizeof(FILEGROUPDESCRIPTORW)) /
                                        sizeof(FILEDESCRIPTORW));
        const UINT count = (group->cItems < capacity) ? group->cItems : capacity;
        for (UINT i = 0; i < count; ++i) {
            const FILEDESCRIPTORW& fd = group->fgd[i];
            VirtualFileItem        item;
            if (!NormalizeVirtualName(fd.cFileName, item.path)) {
                LOG(WARNING) << "[Clipboard] skipping an unsafe virtual file name: "
                             << ZW_W2UTF(fd.cFileName);
            }
            item.attributes   = (0 != (fd.dwFlags & FD_ATTRIBUTES)) ? fd.dwFileAttributes
                                                                    : FILE_ATTRIBUTE_NORMAL;
            item.hasWriteTime = 0 != (fd.dwFlags & FD_WRITESTIME);
            item.writeTime    = fd.ftLastWriteTime;
            item.hasSize      = 0 != (fd.dwFlags & FD_FILESIZE);
            item.size = (static_cast<ULONGLONG>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            items.push_back(std::move(item));
        }
        ::GlobalUnlock(medium.hGlobal);
    }
    ::ReleaseStgMedium(&medium);

    bool pasted = false;
    for (UINT i = 0; i < static_cast<UINT>(items.size()); ++i) {
        const VirtualFileItem& item = items[i];
        if (item.path.empty()) continue;

        const std::wstring dest = JoinPath(target_folder, item.path);
        if (0 != (item.attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            pasted = EnsureDirectory(dest) || pasted;
            continue;
        }

        const std::wstring parent = ParentFolder(dest);
        if (!parent.empty() && !EnsureDirectory(parent)) continue;

        pasted = WriteVirtualFile(data, i, item, UniqueFilePath(dest)) || pasted;
    }
    return pasted;
}

} // namespace

// True when `path` already lives in `folder`, i.e. dropping it there would be a no-op. The
// drop targets use it to show the "forbidden" cursor instead of offering an operation that
// does nothing; MoveOrCopyFiles skips exactly these items.
bool IsDropIntoOwnFolder(const std::wstring& path, const std::wstring& folder) {
    const std::wstring parent = ParentFolder(path);
    if (parent.empty()) return false;
    return 0 == ::_wcsicmp(parent.c_str(), TrimTrailingSeparator(folder).c_str());
}

bool AreAllInFolder(const std::vector<std::wstring>& paths, const std::wstring& folder) {
    if (paths.empty()) return false;
    for (const auto& path : paths) {
        if (!IsDropIntoOwnFolder(path, folder)) return false;
    }
    return true;
}

namespace {

// Minimal CF_HDROP data object for pseudo-paths (apps:// links) that the shell cannot
// resolve as files. The shell still gets a normal CF_HDROP, so drops into the app's own
// windows keep working; no shell item is available for Explorer's file formats.
class RawPathDataObject final : public IDataObject {
public:
    RawPathDataObject(const std::vector<std::wstring>& paths, bool cut) : _cut(cut) {
        size_t chars = 1;
        for (const auto& path : paths) chars += path.size() + 1;
        const SIZE_T bytes = sizeof(DROPFILES) + chars * sizeof(wchar_t);
        _hdrop = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (nullptr == _hdrop) return;
        auto* df = static_cast<DROPFILES*>(::GlobalLock(_hdrop));
        if (nullptr == df) {
            ::GlobalFree(_hdrop);
            _hdrop = nullptr;
            return;
        }
        df->pFiles = sizeof(DROPFILES);
        df->fWide  = TRUE;
        wchar_t* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<char*>(df) + sizeof(DROPFILES));
        for (const auto& path : paths) {
            memcpy(dst, path.c_str(), path.size() * sizeof(wchar_t));
            dst += path.size();
            *dst++ = L'\0';
        }
        *dst = L'\0';
        ::GlobalUnlock(_hdrop);
    }

    ~RawPathDataObject() {
        if (nullptr != _hdrop) ::GlobalFree(_hdrop);
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (nullptr == ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDataObject) {
            *ppv = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG ref = InterlockedDecrement(&_ref);
        if (0 == ref) delete this;
        return ref;
    }

    STDMETHODIMP GetData(FORMATETC* format, STGMEDIUM* medium) override {
        if (nullptr == format || nullptr == medium) return E_INVALIDARG;
        if (format->cfFormat == CF_HDROP) {
            if (0 == (format->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
            if (nullptr == _hdrop) return E_UNEXPECTED;
            return CopyGlobal(_hdrop, medium);
        }
        if (format->cfFormat == PreferredDropEffectFormat()) {
            if (0 == (format->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
            HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
            if (nullptr == h) return E_OUTOFMEMORY;
            auto* effect = static_cast<DWORD*>(::GlobalLock(h));
            if (nullptr == effect) {
                ::GlobalFree(h);
                return E_OUTOFMEMORY;
            }
            *effect = _cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
            ::GlobalUnlock(h);
            medium->tymed          = TYMED_HGLOBAL;
            medium->hGlobal        = h;
            medium->pUnkForRelease = nullptr;
            return S_OK;
        }
        return DV_E_FORMATETC;
    }

    STDMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    STDMETHODIMP QueryGetData(FORMATETC* format) override {
        if (nullptr == format) return E_INVALIDARG;
        if (format->cfFormat != CF_HDROP && format->cfFormat != PreferredDropEffectFormat()) {
            return DV_E_FORMATETC;
        }
        if (0 == (format->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
        return S_OK;
    }
    STDMETHODIMP GetCanonicalFormatEtc(FORMATETC* in, FORMATETC* out) override {
        if (nullptr == out) return E_INVALIDARG;
        *out = (nullptr != in) ? *in : FORMATETC{};
        out->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }
    STDMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP EnumFormatEtc(DWORD direction, IEnumFORMATETC** enumer) override {
        if (nullptr == enumer) return E_INVALIDARG;
        *enumer = nullptr;
        if (DATADIR_GET != direction) return E_NOTIMPL;
        const FORMATETC formats[] = {
            { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL },
            { PreferredDropEffectFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL },
        };
        return ::SHCreateStdEnumFmtEtc(2, formats, enumer);
    }
    STDMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    STDMETHODIMP DUnadvise(DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
    static HRESULT CopyGlobal(HGLOBAL source, STGMEDIUM* medium) {
        const SIZE_T size = ::GlobalSize(source);
        HGLOBAL dst = ::GlobalAlloc(GMEM_MOVEABLE, size);
        if (nullptr == dst) return E_OUTOFMEMORY;
        const void* src = ::GlobalLock(source);
        void*       out = ::GlobalLock(dst);
        if (nullptr == src || nullptr == out) {
            if (nullptr != src) ::GlobalUnlock(source);
            if (nullptr != out) ::GlobalUnlock(dst);
            ::GlobalFree(dst);
            return E_OUTOFMEMORY;
        }
        memcpy(out, src, size);
        ::GlobalUnlock(dst);
        ::GlobalUnlock(source);
        medium->tymed          = TYMED_HGLOBAL;
        medium->hGlobal        = dst;
        medium->pUnkForRelease = nullptr;
        return S_OK;
    }

    HGLOBAL _hdrop = nullptr;
    bool    _cut   = false;
    ULONG   _ref   = 1;
};

}  // namespace

IDataObject* CreateFileDataObject(const std::vector<std::wstring>& paths, bool cut) {
    if (paths.empty()) return nullptr;

    // Absolute PIDLs: the selection may span folders (search results), which a single
    // parent folder could not describe. SHCreateShellItemArrayFromIDLists wants an array of
    // PCIDLIST_ABSOLUTE, so the list is kept in that type (the shell copies the items).
    std::vector<PIDLIST_ABSOLUTE>  owned;
    std::vector<PCIDLIST_ABSOLUTE> pidls;
    owned.reserve(paths.size());
    pidls.reserve(paths.size());
    bool anyFailed = false;
    for (const auto& path : paths) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (FAILED(::SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr))) {
            anyFailed = true;
            continue;
        }
        // SHParseDisplayName accepts URI-like text (apps://...) and returns a PIDL
        // without a filesystem item. Those paths must not become shell items: the
        // resulting data object would carry no usable CF_HDROP for our own drops.
        PWSTR filePath = nullptr;
        const HRESULT pathHr = ::SHGetNameFromIDList(pidl, SIGDN_FILESYSPATH, &filePath);
        if (FAILED(pathHr) || nullptr == filePath) {
            if (nullptr != filePath) ::CoTaskMemFree(filePath);
            ::CoTaskMemFree(pidl);
            anyFailed = true;
            continue;
        }
        ::CoTaskMemFree(filePath);
        owned.push_back(pidl);
        pidls.push_back(pidl);
    }
    if (pidls.empty()) {
        // Pseudo-paths such as apps:// links only work inside the app; carry them as CF_HDROP.
        return new RawPathDataObject(paths, cut);
    }
    if (anyFailed) {
        LOG(WARNING) << "[Clipboard] some paths could not be resolved as shell items";
    }

    IShellItemArray* array = nullptr;
    const HRESULT array_hr = ::SHCreateShellItemArrayFromIDLists(
        static_cast<UINT>(pidls.size()), pidls.data(), &array);
    for (PIDLIST_ABSOLUTE pidl : owned) {
        ::CoTaskMemFree(pidl);
    }
    if (FAILED(array_hr) || nullptr == array) {
        LOG(ERROR) << "[Clipboard] cannot build the shell item array: " << (long)array_hr;
        return nullptr;
    }

    IDataObject* data = nullptr;
    const HRESULT data_hr = array->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data));
    array->Release();
    if (FAILED(data_hr) || nullptr == data) {
        LOG(ERROR) << "[Clipboard] cannot build the data object: " << (long)data_hr;
        return nullptr;
    }

    STGMEDIUM medium{};
    medium.tymed   = TYMED_HGLOBAL;
    medium.hGlobal = ::GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (nullptr != medium.hGlobal) {
        auto* effect = static_cast<DWORD*>(::GlobalLock(medium.hGlobal));
        if (nullptr != effect) {
            *effect = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
            ::GlobalUnlock(medium.hGlobal);
        }

        FORMATETC format{ PreferredDropEffectFormat(), nullptr, DVASPECT_CONTENT, -1,
                          TYMED_HGLOBAL };
        // fRelease = TRUE: the data object owns the medium once SetData succeeded.
        if (FAILED(data->SetData(&format, &medium, TRUE))) {
            ::GlobalFree(medium.hGlobal);
        }
    }
    return data;
}

bool SetFileClipboard(const std::vector<std::wstring>& paths, bool cut) {
    IDataObject* data = CreateFileDataObject(paths, cut);
    if (nullptr == data) return false;

    const HRESULT set_hr = ::OleSetClipboard(data);
    data->Release();
    if (FAILED(set_hr)) {
        LOG(ERROR) << "[Clipboard] OleSetClipboard failed: " << (long)set_hr;
        return false;
    }

    // Keep the items pasteable after this process exits.
    ::OleFlushClipboard();
    return true;
}

bool ClipboardHasFiles() {
    if (FALSE != ::IsClipboardFormatAvailable(CF_HDROP)) return true;
    // Files copied from a remote desktop session are virtual files: no HDROP,
    // the list arrives as FileGroupDescriptorW (see PasteVirtualFiles).
    return FALSE != ::IsClipboardFormatAvailable(FileGroupDescriptorFormat());
}

bool PasteFileClipboard(const std::wstring& target_folder, HWND owner) {
    if (target_folder.empty()) return false;

    IDataObject* data = nullptr;
    if (FAILED(::OleGetClipboard(&data)) || nullptr == data) return false;

    // A remote desktop clipboard has no CF_HDROP: the list is virtual and the
    // bytes are streamed from FileContents, so there is no shell item for
    // IFileOperation to copy. Materialise the files here instead.
    if (!DataObjectHasFormat(data, CF_HDROP) &&
        DataObjectHasFormat(data, FileGroupDescriptorFormat())) {
        const bool ok = PasteVirtualFiles(data, target_folder);
        data->Release();
        return ok;
    }

    // A cut source asks for a move; anything else (Explorer copy, plain file list) copies.
    DWORD effect = DROPEFFECT_COPY;
    FORMATETC format{ PreferredDropEffectFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM medium{};
    if (SUCCEEDED(data->GetData(&format, &medium))) {
        if (TYMED_HGLOBAL == medium.tymed && nullptr != medium.hGlobal) {
            const auto* value = static_cast<const DWORD*>(::GlobalLock(medium.hGlobal));
            if (nullptr != value) {
                effect = *value;
                ::GlobalUnlock(medium.hGlobal);
            }
        }
        ::ReleaseStgMedium(&medium);
    }
    const bool move = 0 != (effect & DROPEFFECT_MOVE);

    IShellItemArray* items = nullptr;
    const HRESULT items_hr = ::SHCreateShellItemArrayFromDataObject(data, IID_PPV_ARGS(&items));
    data->Release();
    if (FAILED(items_hr) || nullptr == items) {
        LOG(WARNING) << "[Clipboard] the clipboard holds no file list";
        return false;
    }

    IShellItem* folder = nullptr;
    const HRESULT folder_hr =
        ::SHCreateItemFromParsingName(target_folder.c_str(), nullptr, IID_PPV_ARGS(&folder));
    if (FAILED(folder_hr) || nullptr == folder) {
        LOG(ERROR) << "[Clipboard] cannot open the target folder: " << ZW_W2UTF(target_folder);
        items->Release();
        return false;
    }

    IFileOperation* operation = CreateFileOperation(owner);
    if (nullptr == operation) {
        folder->Release();
        items->Release();
        return false;
    }

    DWORD count = 0;
    items->GetCount(&count);
    UINT  queued = 0;
    for (DWORD i = 0; i < count; ++i) {
        IShellItem* item = nullptr;
        if (FAILED(items->GetItemAt(i, &item)) || nullptr == item) continue;

        const HRESULT hr = move ? operation->MoveItem(item, folder, nullptr, nullptr)
                                : operation->CopyItem(item, folder, nullptr, nullptr);
        if (FAILED(hr)) {
            LOG(WARNING) << "[Clipboard] cannot queue item " << i << ": " << (long)hr;
        } else {
            ++queued;
        }
        item->Release();
    }

    const bool ok = PerformFileOperation(operation, queued);
    operation->Release();
    folder->Release();
    items->Release();

    if (!ok) {
        LOG(ERROR) << "[Clipboard] paste failed";
        return false;
    }
    return true;
}

std::vector<std::wstring> FilePathsFromDataObject(IDataObject* data) {
    std::vector<std::wstring> paths;
    if (nullptr == data) return paths;

    FORMATETC format{ CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&format, &medium))) return paths;

    if (TYMED_HGLOBAL == medium.tymed && nullptr != medium.hGlobal) {
        const auto  drop  = static_cast<HDROP>(medium.hGlobal);
        const UINT  count = ::DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            const UINT length = ::DragQueryFileW(drop, i, nullptr, 0);
            if (0 == length) continue;
            std::wstring path(length + 1, L'\0');
            const UINT   copied = ::DragQueryFileW(drop, i, &path[0], length + 1);
            if (0 == copied) continue;
            path.resize(copied);
            paths.push_back(std::move(path));
        }
    }
    ::ReleaseStgMedium(&medium);
    return paths;
}

bool MoveOrCopyFiles(const std::vector<std::wstring>& paths, const std::wstring& target_folder,
                     HWND owner, bool move) {
    if (paths.empty() || target_folder.empty()) return false;

    IShellItem* folder = nullptr;
    const HRESULT folder_hr =
        ::SHCreateItemFromParsingName(target_folder.c_str(), nullptr, IID_PPV_ARGS(&folder));
    if (FAILED(folder_hr) || nullptr == folder) {
        LOG(ERROR) << "[FileDrop] cannot open the target folder: " << ZW_W2UTF(target_folder);
        return false;
    }

    IFileOperation* operation = CreateFileOperation(owner);
    if (nullptr == operation) {
        folder->Release();
        return false;
    }

    UINT queued  = 0;
    UINT skipped = 0;
    for (const auto& path : paths) {
        // Dropping an item into the folder it already lives in is a no-op the shell would
        // report as an error; a folder cannot be moved into itself or its own children.
        if (IsDropIntoOwnFolder(path, target_folder) || IsSameOrInside(target_folder, path)) {
            LOG(INFO) << "[FileDrop] skipped " << ZW_W2UTF(path) << ": already in "
                      << ZW_W2UTF(target_folder);
            ++skipped;
            continue;
        }

        IShellItem* item = nullptr;
        if (FAILED(::SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) ||
            nullptr == item) {
            LOG(WARNING) << "[FileDrop] cannot resolve " << ZW_W2UTF(path);
            continue;
        }

        const HRESULT hr = move ? operation->MoveItem(item, folder, nullptr, nullptr)
                                : operation->CopyItem(item, folder, nullptr, nullptr);
        if (FAILED(hr)) {
            LOG(WARNING) << "[FileDrop] cannot queue " << ZW_W2UTF(path) << ": " << (long)hr;
        } else {
            ++queued;
        }
        item->Release();
    }

    // Everything was already in place: nothing to run, and nothing failed either.
    if (0 == queued) {
        folder->Release();
        operation->Release();
        return skipped > 0;
    }

    const bool ok = PerformFileOperation(operation, queued);
    operation->Release();
    folder->Release();
    return ok;
}
