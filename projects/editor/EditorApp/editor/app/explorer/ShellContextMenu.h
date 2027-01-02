#pragma once
// ---------------------------------------------------------------------------
// ShellContextMenu - Windows (Explorer) context menu for Explorer items.
//
// Explorer's shell menu and the app commands share one flat menu. Commands the
// shell already provides (open / cut / copy / paste) are dropped in favour of
// the shell item, identified by its canonical verb. Shell sub-menus
// ("Send to", "Open with") need WM_INITMENUPOPUP handling, so the owner window
// is subclassed for the lifetime of the popup and the messages are forwarded to
// IContextMenu2/3.
//
// Multi-selection: the shell menu can only be built for items of one folder, so
// the selection is reduced to the items sharing the context item's folder; the
// app commands still operate on the whole selection.
// ---------------------------------------------------------------------------
#include <functional>
#include <string>
#include <vector>

namespace cycfi { namespace elements { class view; } }

namespace editor_app {

enum ShellMenuCmd {
    ShellMenuCmd_None = 0,
    // Shell default action: the registered app for a file, Explorer for a folder.
    ShellMenuCmd_Open = 1,
    // Opens the file in the app's own editor.
    ShellMenuCmd_OpenInEditor,
    // Opens the containing folder in Explorer and selects the file.
    ShellMenuCmd_OpenContainingFolder,
    // Leaves the results view, browses the item's folder inside the Explorer and selects the
    // item there (search results only).
    ShellMenuCmd_BrowseContainingFolder,
    ShellMenuCmd_CopyPath,
    ShellMenuCmd_CopyFileName,
    // Clipboard: file copy / cut / paste (the shortcuts do the same).
    ShellMenuCmd_Copy,
    ShellMenuCmd_Cut,
    ShellMenuCmd_Paste,
    ShellMenuCmd_ExpandAll,
    ShellMenuCmd_CollapseAll,
    ShellMenuCmd_AddToFavorites,
    ShellMenuCmd_RemoveFromFavorites,
    // Favourites group only: asks for a path typed by hand.
    ShellMenuCmd_AddFavoritePath,
    // Favourite node only: changes the name shown in the tree.
    ShellMenuCmd_RenameFavorite,
};

struct ShellMenuOptions {
    // Clipboard commands. Copy works for any selection (archive entries are extracted to a
    // temporary copy first); cut needs real files, and paste needs files on the clipboard.
    bool allowCopy  = false;
    bool allowCut   = false;
    bool allowPaste = false;
    bool allowOpen          = false;   // single item selected (file or folder)
    bool allowOpenInEditor  = false;   // single file selected
    bool allowOpenContainingFolder = false;  // single file selected
    // Search results only: browse the item's folder in place and select the item. Unlike
    // "open containing folder" this stays inside the Explorer instead of starting Explorer.
    bool allowBrowseContainingFolder = false;
    // False for items the shell has no item for (entries inside an archive): only the app
    // commands are shown, no shell items are merged in.
    bool allowShellMenu     = true;
    bool allowExpandCollapse = false;  // tree only
    bool allowAddToFavorites    = false;
    bool allowRemoveFromFavorites = false;
    // Favourites group: lets the user enter a directory or file path by hand.
    bool allowAddFavoritePath   = false;
    // Favourite node: lets the user change the caption (alias) of that favourite.
    bool allowRenameFavorite    = false;
};

struct ShellMenuResult {
    int  cmd          = ShellMenuCmd_None;
    bool shellInvoked = false;         // a shell item ran (refresh afterwards)
};

// Shows the menu at `screenPt`. `paths` is the whole selection, `contextPath`
// the right-clicked item (empty = clicked on empty space).
ShellMenuResult ShowFileContextMenu(HWND owner,
                                    const std::vector<std::wstring>& paths,
                                    const std::wstring& contextPath,
                                    const POINT& screenPt,
                                    const ShellMenuOptions& options);

// Opens one item with the shell's default action (ShellExecuteEx "open"): the
// registered application for a file, Explorer for a folder.
bool ShellOpenPath(const std::wstring& path);

// Menu helpers shared by the call sites.
std::wstring JoinMenuPaths(const std::vector<std::wstring>& paths, bool leafNameOnly);
void         CopyMenuText(HWND owner, const std::wstring& text);

// Asks for the caption of a favourite ("add" and rename use the same box), prefilled with
// `current`. Non-blocking: `onOk` runs with the trimmed text when the user confirms.
void PromptFavoriteName(cycfi::elements::view* v, const std::wstring& current,
                        std::function<void(const std::wstring&)> onOk);

// "Add to favorites" from any menu: one favourite per path. With a single path the caption
// is asked for first (a long folder path would otherwise become the tree label).
void AddSelectionToFavorites(cycfi::elements::view* v, const std::vector<std::wstring>& paths);

} // namespace editor_app
