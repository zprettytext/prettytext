#pragma once
#include "editor/EditorApp/editor/global/EditorAppDefine.h"
EDITOR_APP_API BaseApp* EditorApp_Create(view* _view,const EditorAppInitParas& paras); 
EDITOR_APP_API BaseApp* EditorApp_GetSpecialApp(int appType);
EDITOR_APP_API void EditorApp_Init(view *_view);
// Registers the host sink once. Helpers without a window of their own (the
// updater) use it to ask the host to run its exit path.
EDITOR_APP_API void EditorApp_SetHostSink(BaseAppSink* sink);
EDITOR_APP_API bool EditorApp_ShowGlobalSearch(bool show);
// Asks the resident index service (prettytext_srv.exe) to exit. The handshake is
// asynchronous and never blocks a thread: `done(ok, err)` runs on the UI thread when the
// request was acknowledged (ok=true) or the bounded handshake failed (ok=false, `err`
// carries the reason).
EDITOR_APP_API void EditorApp_RequestIndexServiceShutdown(const std::function<void(bool, const std::string&)>& done);
EDITOR_APP_API bool EditorApp_InstallNewPackage();
EDITOR_APP_API void EditorApp_InitView(view* _view);
EDITOR_APP_API void EditorApp_SetMainWin(HWND hWnd);
EDITOR_APP_API void EditorApp_OnIdle(int64_t idleCnt);
EDITOR_APP_API bool EditorApp_Delete(int64_t id);
EDITOR_APP_API intptr_t EditorApp_Invoke(int64_t cmd,const InvokeParas& notifyParas);
EDITOR_APP_API bool EditorApp_GetAllFileTypes(std::map<std::string, std::string> &fileTypes);
EDITOR_APP_API std::vector<std::string> EditorApp_GetRecentOpenFiles();
EDITOR_APP_API void EditorApp_CheckDelete(int64_t id, const std::function<void(bool)>& cb);
EDITOR_APP_API void EditorApp_OnExitApp(const std::function<void()>& exitClocure);
// Persists one console scene snapshot into the Home app's recent list.
EDITOR_APP_API void EditorApp_SaveConsoleSession(const ConsoleSessionSnapshot& snapshot);
EDITOR_APP_API bool EditorApp_GetLastWindowPlacement(WINDOWPLACEMENT& wp);
EDITOR_APP_API int  EditorApp_GetAllCustomCmds(std::vector<std::string> &customCommands);
EDITOR_APP_API void EditorApp_RunCustomCmd(int cmdIndex);
EDITOR_APP_API std::wstring EditorApp_FullPathToAlias(const std::wstring &fullPath);
EDITOR_APP_API std::wstring EditorApp_GetPathScheme(const std::wstring &fullPath);
EDITOR_APP_API std::wstring EditorApp_AliasToFullPath(const std::wstring& aliasPath);
// Resolves which app opens paras._filePath: aliases are expanded, images are routed to the
// native viewer (formats Windows' WIC decodes; SVG too when Direct2D's SVG renderer can
// draw it) or to the web-based viewer (the path becomes its URL), and markdown gets its
// own app. A ".svg" whose content is not an SVG document (a JavaScript module or an HTML
// page saved under that name) opens in the text editor. Both the document-tab host and
// the floating preview use this, so they never disagree; only the preview then turns an
// .html/.htm/.xhtml file into a rendered page (see EditorApp_MakeWebPageParas).
EDITOR_APP_API void EditorApp_ResolveFileOpenParas(EditorAppInitParas& paras);
// Forces paras to the web-based image viewer (the path becomes its URL). Used when the
// native viewer reports EditorAppNotifySinkCmd_FallbackToWebViewer at runtime.
EDITOR_APP_API void EditorApp_MakeWebViewerParas(EditorAppInitParas& paras);
// Rewrites a resolved text editor paras into the web app for documents only a browser can
// show: an .html/.htm/.xhtml page loads from its file:// URL (so its relative resources
// resolve), a .pdf is served to Chromium's PDF viewer through the local file bridge. Anything
// else keeps its routing.
EDITOR_APP_API void EditorApp_MakeWebPageParas(EditorAppInitParas& paras);
// Rewrites a resolved text editor paras into the doc viewer web app for a Word document
// (docx/docm/doc). The page streams the file through the local bridge and renders it in
// Chromium. Anything else keeps its routing.
EDITOR_APP_API void EditorApp_MakeOfficeViewerParas(EditorAppInitParas& paras);


