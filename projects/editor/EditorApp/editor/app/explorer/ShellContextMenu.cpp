// ---------------------------------------------------------------------------
// ShellContextMenu.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "ShellContextMenu.h"
#include "ExplorerModel.h"

#include <ShObjIdl.h>
#include <ShlObj.h>
#include <shellapi.h>

#include <unordered_set>

namespace editor_app {

namespace {

#ifndef SCRATCH_QCM_FIRST
#define SCRATCH_QCM_FIRST 0x7000
#define SCRATCH_QCM_LAST  0x7FFF
#endif

// Active shell menu while the popup runs; used by the owner window subclass to
// feed menu messages back into the shell extensions.
thread_local IContextMenu2*  g_menu2 = nullptr;
thread_local IContextMenu3*  g_menu3 = nullptr;
thread_local WNDPROC         g_prevProc = nullptr;

LRESULT CALLBACK MenuOwnerProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    bool handled = false;
    LRESULT result = 0;

    switch (msg) {
    case WM_INITMENUPOPUP:
    case WM_DRAWITEM:
    case WM_MEASUREITEM:
    case WM_MENUCHAR:
        if (nullptr != g_menu3) {
            handled = SUCCEEDED(g_menu3->HandleMenuMsg2(msg, wParam, lParam, &result));
        } else if (nullptr != g_menu2) {
            handled = SUCCEEDED(g_menu2->HandleMenuMsg(msg, wParam, lParam));
        }
        break;
    default:
        break;
    }
    if (handled) return result;

    return g_prevProc ? ::CallWindowProc(g_prevProc, hWnd, msg, wParam, lParam)
                      : ::DefWindowProc(hWnd, msg, wParam, lParam);
}

std::wstring LeafName(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

// "C:" -> "C:\" so SHParseDisplayName resolves the drive root, not the current
// directory of that drive.
std::wstring NormalizeForShell(const std::wstring& path) {
    if (path.size() == 2 && path[1] == L':') return path + L'\\';
    return path;
}

// Containing folder used to group a selection; drive roots are their own group.
std::wstring ParentFolder(const std::wstring& path) {
    const std::wstring normalized = NormalizeForShell(path);
    const size_t pos = normalized.find_last_of(L'\\');
    if (pos == std::wstring::npos) return std::wstring();
    if (pos == 2) return L"\\";
    return normalized.substr(0, pos);
}

bool SameFolder(const std::wstring& a, const std::wstring& b) {
    std::wstring left  = ParentFolder(a);
    std::wstring right = ParentFolder(b);
    if (left.empty() || right.empty()) return false;
    if (!left.empty()) ::CharLowerBuffW(left.data(), (DWORD)left.size());
    if (!right.empty()) ::CharLowerBuffW(right.data(), (DWORD)right.size());
    return left == right;
}

// Builds the shell IContextMenu for a set of paths living in the same folder.
IContextMenu* CreateShellMenu(HWND owner, const std::vector<std::wstring>& paths) {
    std::vector<PIDLIST_ABSOLUTE> pidls;
    pidls.reserve(paths.size());
    for (const auto& path : paths) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        SFGAOF attrs = 0;
        if (SUCCEEDED(::SHParseDisplayName(NormalizeForShell(path).c_str(), nullptr, &pidl, 0,
                                           &attrs)) &&
            nullptr != pidl) {
            pidls.push_back(pidl);
        }
    }

    IContextMenu* menu = nullptr;
    if (!pidls.empty()) {
        IShellFolder* folder = nullptr;
        LPCITEMIDLIST parentChild = nullptr;
        if (SUCCEEDED(::SHBindToParent(pidls[0], IID_IShellFolder, (void**)&folder,
                                       &parentChild))) {
            (void)parentChild;
            std::vector<PCUITEMID_CHILD> children;
            children.reserve(pidls.size());
            for (auto* pidl : pidls) children.push_back(::ILFindLastID(pidl));
            folder->GetUIObjectOf(owner, (UINT)children.size(), children.data(),
                                  IID_IContextMenu, nullptr, (void**)&menu);
            folder->Release();
        }
    }

    for (auto* pidl : pidls) ::CoTaskMemFree(pidl);
    return menu;
}

bool IsSeparatorItem(HMENU menu, UINT pos) {
    MENUITEMINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask  = MIIM_FTYPE;
    if (!::GetMenuItemInfoW(menu, pos, TRUE, &info)) return false;
    return (info.fType & MFT_SEPARATOR) != 0;
}

// "Copy<TAB>Ctrl+C": the accelerator is display only - the menu returns its command id and
// never handles keys itself.
std::string WithAccelerator(const char* text, const char* accelerator) {
    std::string out(text ? text : "");
    out += '\t';
    out += accelerator;
    return out;
}

} // namespace

bool ShellOpenPath(const std::wstring& path) {
    if (path.empty()) {
        return false;
    }

    SHELLEXECUTEINFOW info = { sizeof(info) };
    info.fMask  = SEE_MASK_NOASYNC;
    info.lpVerb = L"open";
    info.lpFile = path.c_str();
    info.nShow  = SW_SHOWNORMAL;
    if (!::ShellExecuteExW(&info)) {
        LOG(WARNING) << "Explorer: ShellExecuteEx open failed, path: " << ZW_W2UTF(path)
                     << " error: " << ::GetLastError();
        return false;
    }
    return true;
}

std::wstring JoinMenuPaths(const std::vector<std::wstring>& paths, bool leafNameOnly) {
    std::wstring text;
    for (size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) text += L"\r\n";
        text += leafNameOnly ? LeafName(paths[i]) : paths[i];
    }
    return text;
}

void CopyMenuText(HWND owner, const std::wstring& text) {
    if (text.empty()) return;
    ZwClipBoard clipboard(owner);
    clipboard.CopyToClipBoard(text.c_str(), text.size());
}

ShellMenuResult ShowFileContextMenu(HWND owner,
                                    const std::vector<std::wstring>& paths,
                                    const std::wstring& contextPath,
                                    const POINT& screenPt,
                                    const ShellMenuOptions& options) {
    ShellMenuResult result;

    HMENU popup = ::CreatePopupMenu();
    if (nullptr == popup) {
        LOG(ERROR) << "Explorer: CreatePopupMenu failed";
        return result;
    }

    // Shell items: only the selection inside the context item's folder. Archive entries have
    // no shell item at all, so only the app commands are shown for them.
    std::vector<std::wstring> shellPaths;
    if (options.allowShellMenu && !contextPath.empty()) {
        if (paths.size() <= 1) {
            shellPaths.push_back(contextPath);
        } else {
            for (const auto& path : paths) {
                if (SameFolder(path, contextPath)) shellPaths.push_back(path);
            }
            if (shellPaths.empty()) shellPaths.push_back(contextPath);
        }
    }

    // Build the shell menu first so its verbs tell us which app commands are redundant.
    // The shell items go into the popup itself at position 0; app-only commands are inserted
    // ahead of them below, so both menus end up on one level.
    IContextMenu* shellMenu = nullptr;
    std::unordered_set<std::wstring> shellVerbs;
    int shellCount = 0;
    if (!shellPaths.empty()) {
        shellMenu = CreateShellMenu(owner, shellPaths);
        if (nullptr != shellMenu) {
            HCURSOR oldCursor = ::SetCursor(::LoadCursor(nullptr, IDC_APPSTARTING));
            const HRESULT hr = shellMenu->QueryContextMenu(popup, 0, SCRATCH_QCM_FIRST,
                                                            SCRATCH_QCM_LAST, CMF_NORMAL);
            ::SetCursor(oldCursor);

            if (FAILED(hr)) {
                LOG(WARNING) << "Explorer: shell QueryContextMenu failed"
                             << " (hr=" << (long)hr << ")";
            } else {
                shellCount = ::GetMenuItemCount(popup);
                for (int i = 0; i < shellCount; ++i) {
                    MENUITEMINFOW info{};
                    info.cbSize = sizeof(info);
                    info.fMask  = MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU;
                    if (!::GetMenuItemInfoW(popup, i, TRUE, &info)) continue;
                    if ((info.fType & MFT_SEPARATOR) || (nullptr != info.hSubMenu)) continue;
                    if (info.wID < SCRATCH_QCM_FIRST || info.wID > SCRATCH_QCM_LAST) continue;
                    wchar_t verb[64] = {};
                    if (FAILED(shellMenu->GetCommandString(
                            info.wID - SCRATCH_QCM_FIRST, GCS_VERBW, nullptr,
                            reinterpret_cast<LPSTR>(verb),
                            (UINT)(sizeof(verb) / sizeof(verb[0]))))) {
                        continue;
                    }
                    ::CharLowerBuffW(verb, (DWORD)wcslen(verb));
                    shellVerbs.insert(verb);
                }
                // Shell menus often start/end with a separator; drop those so the merged
                // menu does not open or close with an empty line.
                while (shellCount > 0 && IsSeparatorItem(popup, 0)) {
                    ::DeleteMenu(popup, 0, MF_BYPOSITION);
                    --shellCount;
                }
                while (shellCount > 0 && IsSeparatorItem(popup, (UINT)(shellCount - 1))) {
                    ::DeleteMenu(popup, shellCount - 1, MF_BYPOSITION);
                    --shellCount;
                }

                // The shell places Cut/Copy in a group near the bottom. Drop those items
                // and re-add them as app commands in the second group below. Menus that
                // do not offer our clipboard commands keep the shell items untouched.
                if (options.allowCut || options.allowCopy) {
                    auto isShellCutCopy = [&](UINT pos) {
                        MENUITEMINFOW info{};
                        info.cbSize = sizeof(info);
                        info.fMask  = MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU;
                        if (!::GetMenuItemInfoW(popup, pos, TRUE, &info)) return false;
                        if ((info.fType & MFT_SEPARATOR) || nullptr != info.hSubMenu) return false;
                        if (info.wID < SCRATCH_QCM_FIRST || info.wID > SCRATCH_QCM_LAST) return false;
                        wchar_t verb[64] = {};
                        if (FAILED(shellMenu->GetCommandString(
                                info.wID - SCRATCH_QCM_FIRST, GCS_VERBW, nullptr,
                                reinterpret_cast<LPSTR>(verb),
                                (UINT)(sizeof(verb) / sizeof(verb[0]))))) {
                            return false;
                        }
                        ::CharLowerBuffW(verb, (DWORD)wcslen(verb));
                        return 0 == ::wcscmp(verb, L"cut") || 0 == ::wcscmp(verb, L"copy");
                    };
                    for (int i = shellCount - 1; i >= 0; --i) {
                        if (isShellCutCopy((UINT)i)) {
                            ::DeleteMenu(popup, (UINT)i, MF_BYPOSITION);
                            --shellCount;
                        }
                    }
                    // Removing a whole group can leave two separators adjacent.
                    for (int i = shellCount - 1; i > 0; --i) {
                        if (IsSeparatorItem(popup, (UINT)i) &&
                            IsSeparatorItem(popup, (UINT)(i - 1))) {
                            ::DeleteMenu(popup, (UINT)i, MF_BYPOSITION);
                            --shellCount;
                        }
                    }
                }
            }

            if (0 == shellCount) {
                shellMenu->Release();
                shellMenu = nullptr;
            }
        }
    }

    // Put the app commands after the shell menu's first group (its first separator).
    // Shell menus without a separator have no group boundary, so append the app commands
    // at the end instead.
    int  insertPos     = shellCount;
    bool hasShellAfter = false;
    for (int i = 0; i < shellCount; ++i) {
        if (IsSeparatorItem(popup, (UINT)i)) {
            insertPos = i + 1;
            break;
        }
    }
    hasShellAfter = insertPos < shellCount;

    auto hasVerb = [&shellVerbs](const wchar_t* verb) {
        return shellVerbs.find(verb) != shellVerbs.end();
    };

    // Paste is skipped when the shell already provides it, so its Explorer action is reused.
    bool haveAppItems = false;
    auto addText = [&](UINT id, const char* text) {
        MENUITEMINFOW info{};
        info.cbSize   = sizeof(info);
        info.fMask    = MIIM_FTYPE | MIIM_ID | MIIM_STRING;
        info.fType    = MFT_STRING;
        info.wID      = id;
        std::wstring label = ZW_UTF2W(text);
        info.dwTypeData = const_cast<wchar_t*>(label.c_str());
        info.cch        = (UINT)label.size();
        if (!::InsertMenuItemW(popup, insertPos, TRUE, &info)) {
            LOG(WARNING) << "Explorer: InsertMenuItem failed, id: " << id
                         << " error: " << ::GetLastError();
            return false;
        }
        ++insertPos;
        haveAppItems = true;
        return true;
    };
    auto addSeparator = [&]() {
        MENUITEMINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask  = MIIM_FTYPE;
        info.fType  = MFT_SEPARATOR;
        if (!::InsertMenuItemW(popup, insertPos, TRUE, &info)) {
            LOG(WARNING) << "Explorer: InsertMenuSeparator failed, error: " << ::GetLastError();
            return;
        }
        ++insertPos;
    };

    if (!paths.empty()) {
        // Cut/Copy live in the second group with the other app commands. Shell-provided
        // Cut/Copy were removed above; archive entries have no shell item to begin with.
        if (options.allowCut) {
            addText(ShellMenuCmd_Cut,
                    WithAccelerator(PR_STR(PR_STR_CMD_CUT), "Ctrl+X").c_str());
        }
        if (options.allowCopy) {
            addText(ShellMenuCmd_Copy,
                    WithAccelerator(PR_STR(PR_STR_CMD_COPY), "Ctrl+C").c_str());
        }
        if (options.allowPaste && !hasVerb(L"paste")) {
            addText(ShellMenuCmd_Paste,
                    WithAccelerator(PR_STR(PR_STR_CMD_PASTE), "Ctrl+V").c_str());
        }

        // With a shell menu present, Explorer owns opening: it either has "open" or
        // offers its own "Open with" for files without an association. The app item is
        // only a fallback when no shell menu could be built (e.g. archive entries).
        if (options.allowOpen && nullptr == shellMenu) {
            addText(ShellMenuCmd_Open, PR_STR(PR_STR_COMMON_OPEN));
        }
        if (options.allowOpenInEditor) {
            addText(ShellMenuCmd_OpenInEditor, PR_STR(PR_STR_COMMON_OPEN_IN_EDITOR));
        }
        if (options.allowOpenContainingFolder) {
            addText(ShellMenuCmd_OpenContainingFolder,
                    PR_STR(PR_STR_EXPLORER_OPEN_CONTAINING_FOLDER));
        }
        if (options.allowBrowseContainingFolder) {
            addText(ShellMenuCmd_BrowseContainingFolder,
                    PR_STR(PR_STR_EXPLORER_BROWSE_CONTAINING_FOLDER));
        }
        addText(ShellMenuCmd_CopyPath, PR_STR(PR_STR_COMMON_COPY_PATH));
        addText(ShellMenuCmd_CopyFileName, PR_STR(PR_STR_COMMON_COPY_FILE_NAME));
    }
    if (options.allowAddToFavorites) {
        addText(ShellMenuCmd_AddToFavorites, PR_STR(PR_STR_EXPLORER_ADD_FAVORITE));
    }
    if (options.allowAddFavoritePath) {
        addText(ShellMenuCmd_AddFavoritePath, PR_STR(PR_STR_EXPLORER_ADD_FAVORITE_PATH));
    }
    if (options.allowRenameFavorite) {
        addText(ShellMenuCmd_RenameFavorite, PR_STR(PR_STR_COMMON_RENAME));
    }
    if (options.allowRemoveFromFavorites) {
        addText(ShellMenuCmd_RemoveFromFavorites, PR_STR(PR_STR_EXPLORER_REMOVE_FAVORITE));
    }
    if (options.allowExpandCollapse) {
        if (haveAppItems) addSeparator();
        addText(ShellMenuCmd_ExpandAll, PR_STR(PR_STR_CMD_UNCOLLAPSE_ALL));
        addText(ShellMenuCmd_CollapseAll, PR_STR(PR_STR_CMD_COLLAPSE_ALL));
    }
    if (haveAppItems && hasShellAfter) addSeparator();

    // Forward shell sub-menu messages while the popup is open.
    if (nullptr != shellMenu) {
        shellMenu->QueryInterface(IID_IContextMenu3, (void**)&g_menu3);
        if (nullptr == g_menu3) shellMenu->QueryInterface(IID_IContextMenu2, (void**)&g_menu2);
        if (nullptr != g_menu3 || nullptr != g_menu2) {
            g_prevProc =
                (WNDPROC)::SetWindowLongPtr(owner, GWLP_WNDPROC, (LONG_PTR)&MenuOwnerProc);
        }
    }

    const UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON;
    ::SetForegroundWindow(owner);
    const int  cmd   = ::TrackPopupMenuEx(popup, flags, screenPt.x, screenPt.y, owner, nullptr);

    if (nullptr != g_prevProc) {
        ::SetWindowLongPtr(owner, GWLP_WNDPROC, (LONG_PTR)g_prevProc);
        g_prevProc = nullptr;
    }
    if (nullptr != g_menu3) { g_menu3->Release(); g_menu3 = nullptr; }
    if (nullptr != g_menu2) { g_menu2->Release(); g_menu2 = nullptr; }

    if (nullptr != shellMenu) {
        if (cmd >= SCRATCH_QCM_FIRST && cmd <= SCRATCH_QCM_LAST) {
            CMINVOKECOMMANDINFOEX info = { 0 };
            info.cbSize  = sizeof(info);
            info.fMask   = CMIC_MASK_PTINVOKE;
            info.hwnd    = owner;
            info.lpVerb  = MAKEINTRESOURCEA(cmd - SCRATCH_QCM_FIRST);
            info.lpVerbW = MAKEINTRESOURCEW(cmd - SCRATCH_QCM_FIRST);
            info.nShow   = SW_SHOWNORMAL;
            info.ptInvoke = screenPt;
            if (FAILED(shellMenu->InvokeCommand((LPCMINVOKECOMMANDINFO)&info))) {
                LOG(WARNING) << "Explorer: shell InvokeCommand failed";
            }
            result.shellInvoked = true;
        }
        shellMenu->Release();
    } else if (cmd >= SCRATCH_QCM_FIRST && cmd <= SCRATCH_QCM_LAST) {
        result.cmd = ShellMenuCmd_None;
    }

    if (cmd > 0 && cmd < SCRATCH_QCM_FIRST) result.cmd = cmd;

    ::DestroyMenu(popup);
    return result;
}

void PromptFavoriteName(cycfi::elements::view* v, const std::wstring& current,
                        std::function<void(const std::wstring&)> onOk) {
    if (nullptr == v || !onOk) return;
    using namespace cycfi::elements;

    auto* dialog = new basic_dialog(v);
    dialog->dialog_item_click([onOk = std::move(onOk)](int64_t btn_id, std::string& text) {
        if (btn_id != common_control_ok) return;
        onOk(ZW_UTF2W(text));
    });
    basic_dialog::show_dialog(dialog, { button_ok | button_cancel | button_edit,
                                        PR_STR(PR_STR_LIST_NAME), "",
                                        { ZW_W2UTF(current), "" } });
}

void AddSelectionToFavorites(cycfi::elements::view* v, const std::vector<std::wstring>& paths) {
    auto& model = ExplorerModel::Singleton();
    if (paths.size() != 1 || nullptr == v) {
        model.AddToFavorites(paths);              // several at once: their leaf names
        return;
    }
    const std::wstring path = paths.front();
    PromptFavoriteName(v, ExplorerModel::DefaultFavoriteCaption(path),
                       [path](const std::wstring& name) {
                           ExplorerModel::Singleton().AddToFavorites({ path }, name);
                       });
}

} // namespace editor_app
