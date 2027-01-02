#pragma once
// ---------------------------------------------------------------------------
// ZwFileClipboard - file copy / cut / paste.
//
// Copy and cut put a shell data object on the clipboard, built from absolute PIDLs so a
// selection that spans folders (search results) still works. The "cut" state travels as
// CFSTR_PREFERREDDROPEFFECT, the convention the shell itself uses, so Explorer and other
// file managers paste what we copied with the right semantics.
//
// Paste goes through IFileOperation: the shell brings its progress, conflict and error UI,
// and moves can be undone from Explorer's undo stack. File lists that exist only as virtual
// files (a remote desktop session publishes FileGroupDescriptorW/FileContents instead of
// CF_HDROP) cannot be expressed as shell items, so those are written out directly.
// ---------------------------------------------------------------------------
#include "PrettyUtils/PrettyUtilsDefine.h"

// Builds a shell data object (CF_HDROP plus the other file formats) for `paths`, with
// `cut` marking them for a move. The caller owns the returned object. Null when nothing
// could be built (the paths are gone, the shell refused the data object, ...).
PRETTYTEXT_CLASS IDataObject* CreateFileDataObject(const std::vector<std::wstring>& paths,
                                                   bool cut);

// Puts `paths` on the clipboard; `cut` marks them for a move. False when nothing could be
// placed (the paths are gone, the shell refused the data object, ...).
PRETTYTEXT_CLASS bool SetFileClipboard(const std::vector<std::wstring>& paths, bool cut);

// True when the clipboard holds a file list: a shell CF_HDROP list, or the virtual file
// list a remote desktop session publishes. Cheap: used for the menu state on every
// right-click, so it does not open the data object.
PRETTYTEXT_CLASS bool ClipboardHasFiles();

// Pastes the clipboard into `target_folder` and shows the shell's own UI. Virtual file
// lists (remote desktop) are written out directly; those exist only as a descriptor plus
// streamed contents and cannot be handed to IFileOperation. False when the clipboard has
// no files or nothing could be written.
PRETTYTEXT_CLASS bool PasteFileClipboard(const std::wstring& target_folder, HWND owner);

// Absolute paths of the file list held by a shell data object (CF_HDROP), e.g. the object
// of an in-flight drag. Empty when the object carries no files.
PRETTYTEXT_CLASS std::vector<std::wstring> FilePathsFromDataObject(IDataObject* data);

// Moves or copies `paths` into `target_folder` through IFileOperation, so the shell brings
// its progress, conflict and error UI and the move can be undone from Explorer. `move`
// selects move vs copy. Items already living in `target_folder` and folders that contain
// it are skipped instead of making the shell report an error.
PRETTYTEXT_CLASS bool MoveOrCopyFiles(const std::vector<std::wstring>& paths,
                                      const std::wstring& target_folder, HWND owner, bool move);

// True when `path` already lives in `folder`, i.e. dropping it there would be a no-op. The
// drop targets use it to show the "forbidden" cursor instead of offering an operation that
// does nothing; MoveOrCopyFiles skips exactly these items.
PRETTYTEXT_CLASS bool IsDropIntoOwnFolder(const std::wstring& path, const std::wstring& folder);

// True when every path already lives in `folder`, i.e. a drop of the whole selection would be
// skipped: the drop targets refuse it up front.
PRETTYTEXT_CLASS bool AreAllInFolder(const std::vector<std::wstring>& paths,
                                     const std::wstring& folder);
