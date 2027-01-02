#include "stdafx.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include "EditorApp/editor/app/explorer/PrettyTextSrvClient.h"
#include "EditorApp/editor/app/home/HomeRecent.h"
#include "EditorApp/editor/global/TaskbarBadge.h"

using namespace editor_app;
BaseApp* EditorApp_GetSpecialApp(int appType)
{
  return AppImpl::Singleton().GetSpecialApp(appType);
}

BaseApp* EditorApp_Create(view* view_, const EditorAppInitParas& paras)
{
  return AppImpl::Singleton().CreateEditorApp(view_, paras);
}

bool EditorApp_Delete(int64_t id)
{
  return AppImpl::Singleton().DeleteApp(id);
}

intptr_t EditorApp_Invoke(int64_t cmd, const InvokeParas& notifyParas)
{
  return AppImpl::Singleton().Invoke(cmd, notifyParas);
}

void EditorApp_CheckDelete(int64_t id, const std::function<void(bool)>& cb)
{
    AppImpl::Singleton().CheckDeleteApp(id, cb);
}

bool EditorApp_GetAllFileTypes(std::map<std::string, std::string> &fileTypes)
{
    return AppImpl::Singleton().GetAllFileTypes(fileTypes);
}

std::vector<std::string>EditorApp_GetRecentOpenFiles()
{
    return AppImpl::Singleton().GetRecentOpenFiles();
}

void EditorApp_OnIdle(int64_t idleCnt)
{
  AppImpl::Singleton().OnIdle(idleCnt);
}

void EditorApp_OnExitApp(const std::function<void()>& exitClocure)
{
    AppImpl::Singleton().OnExitApp(exitClocure);
}

void EditorApp_SaveConsoleSession(const ConsoleSessionSnapshot& snapshot)
{
    if (snapshot.shell_index < 0) {
        return;
    }
    LOG(INFO) << "[SessionRestore] save: shell=" << snapshot.shell_index
              << " session='" << snapshot.session_id << "'"
              << " cwd='" << snapshot.cwd << "'"
              << " cmd='" << snapshot.command << "'";
    HomeRecentStore::Singleton().AddCmd(
        snapshot.shell_index, snapshot.shell_name, snapshot.shell_exe,
        snapshot.cwd, snapshot.command, snapshot.captured_at, snapshot.session_id);
}

bool EditorApp_ShowGlobalSearch(bool show)
{
    return AppImpl::Singleton().ShowGlobalSearch(show);
}

void EditorApp_RequestIndexServiceShutdown(const std::function<void(bool, const std::string&)>& done)
{
    RequestIndexServiceShutdown(done);
}

void EditorApp_Init(view* _view)
{
  AppImpl::Singleton().Init(_view);
}

void EditorApp_InitView(view* _view)
{
    AppImpl::Singleton().InitView(_view);
}

bool EditorApp_GetLastWindowPlacement(WINDOWPLACEMENT& wp)
{
    return AppImpl::Singleton().GetLastWindowPlacement(wp);
}

bool EditorApp_InstallNewPackage()
{
  return AppImpl::Singleton().InstallNewPackage();
}

void EditorApp_SetHostSink(BaseAppSink* sink)
{
  AppImpl::Singleton().SetHostSink(sink);
}

void EditorApp_SetMainWin(HWND hWnd)
{
  AppImpl::Singleton().SetMainWin(hWnd);
  TaskbarBadge::Singleton().OnInit(hWnd);
}

int EditorApp_GetAllCustomCmds(std::vector<std::string> &customCommands)
{
    return AppImpl::Singleton().GetAllCustomCmds(customCommands);
}
void EditorApp_RunCustomCmd(int cmdIndex)
{
    AppImpl::Singleton().RunCustomCmd(cmdIndex);
}

std::wstring EditorApp_GetPathScheme(const std::wstring &fullPath)
{
    return AppImpl::Singleton().GetPathScheme(fullPath);
}

std::wstring EditorApp_FullPathToAlias(const std::wstring &fullPath)
{
    return AppImpl::Singleton().FullPathToAlias(fullPath);
}

std::wstring EditorApp_AliasToFullPath(const std::wstring &aliasPath)
{
    return AppImpl::Singleton().AliasToFullPath(aliasPath);
}

namespace
{
    std::wstring LowerExtension(const std::wstring& path)
    {
        const auto dot = path.find_last_of(L'.');
        if (dot == std::wstring::npos) return std::wstring();
        std::wstring ext = path.substr(dot);
        for (auto& c : ext) {
            if (c >= L'A' && c <= L'Z') c += (L'a' - L'A');
        }
        return ext;
    }

    bool isMarkdownPath(const std::wstring& path)
    {
        const std::wstring ext = LowerExtension(path);
        return ext == L".md" || ext == L".markdown" || ext == L".mmd";
    }

    bool isSvgPath(const std::wstring& path)
    {
        return LowerExtension(path) == L".svg";
    }

    // Pages a browser can render. They are never worth opening as text in a preview: the
    // web viewer draws the markup and loads what the page references.
    bool isWebPagePath(const std::wstring& path)
    {
        const std::wstring ext = LowerExtension(path);
        return ext == L".html" || ext == L".htm" || ext == L".xhtml";
    }

    // A PDF has no text to show either: Chromium draws it with its own viewer.
    bool isPdfPath(const std::wstring& path)
    {
        return LowerExtension(path) == L".pdf";
    }

    // Word documents (OOXML; ".doc" is the legacy binary format). A text editor can only
    // show their package bytes as garbage, so they are rendered by the doc viewer page.
    // ".doc" is routed as well, so the page can say why it cannot be shown instead of
    // opening a wall of binary text. The page decides that from the extension alone and never
    // fetches those bytes, which is why IsServableLocalFile() does not list ".doc".
    bool isWordDocPath(const std::wstring& path)
    {
        const std::wstring ext = LowerExtension(path);
        return ext == L".docx" || ext == L".docm" || ext == L".doc";
    }

    // How an .svg file should be opened.
    enum class SvgRoute {
        NotSvgDocument,   // the content is not an SVG document: show it as text
        Web,              // a real SVG, but one Direct2D cannot draw completely
        Native,           // Direct2D can render it
    };

    // Direct2D's built-in SVG renderer (ID2D1SvgDocument) covers the path/shape/gradient
    // side of SVG 1.1 but ignores <text>, <style> CSS, <mask>, <pattern>, <filter>,
    // <symbol>, <marker> and <foreignObject>. Such elements simply disappear, so a file
    // that uses any of them has to keep using the web viewer, which is a full browser.
    // Content that is not an SVG document at all (a webpack asset module or an HTML page
    // behind a .svg name) is opened as text: no image engine can draw it.
    // Reading the file is cheap: SVG sources are small text files.
    SvgRoute RouteSvgFile(const std::wstring& path)
    {
        constexpr std::streamoff kMaxSniffBytes = 4 * 1024 * 1024;

        std::ifstream file(path, std::ios::binary);
        if (!file) {
            return SvgRoute::Web;   // cannot inspect it: let the viewer report the problem
        }
        file.seekg(0, std::ios::end);
        const std::streamoff length = file.tellg();
        if (length <= 0 || length > kMaxSniffBytes) {
            return SvgRoute::Web;
        }
        file.seekg(0, std::ios::beg);
        std::string text(static_cast<size_t>(length), '\0');
        if (!file.read(text.data(), static_cast<std::streamsize>(length))) {
            return SvgRoute::Web;
        }
        std::transform(text.begin(), text.end(), text.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        // A document starts with a tag, and an SVG document contains <svg> but is not an
        // HTML page (which can also carry an inline <svg>).
        size_t begin = 0;
        if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
            static_cast<unsigned char>(text[1]) == 0xBB &&
            static_cast<unsigned char>(text[2]) == 0xBF) {
            begin = 3;   // UTF-8 BOM
        }
        while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) {
            ++begin;
        }
        if (begin >= text.size() || text[begin] != '<' ||
            text.find("<svg") == std::string::npos ||
            text.find("<html") != std::string::npos ||
            text.find("<!doctype html") != std::string::npos) {
            return SvgRoute::NotSvgDocument;
        }

        static const char* const kUnsupported[] = {
            "<text", "<style", "<mask", "<pattern", "<filter", "<symbol", "<marker",
            "<foreignobject"
        };
        for (const char* tag : kUnsupported) {
            if (text.find(tag) != std::string::npos) {
                return SvgRoute::Web;
            }
        }
        return SvgRoute::Native;
    }

    // Formats the native viewer decodes: Windows' own codec set (WIC) reads them, so the
    // file can be shown without starting a web view.
    bool isNativeImagePath(const std::wstring& path)
    {
        const std::wstring ext = LowerExtension(path);
        return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".jpe" ||
               ext == L".jfif" || ext == L".pjpeg" || ext == L".pjp" || ext == L".bmp" ||
               ext == L".dib" || ext == L".gif" || ext == L".tif" || ext == L".tiff" ||
               ext == L".ico" || ext == L".cur";
    }

    // Image formats WIC has no codec for in the box: they stay on the web viewer, which
    // decodes them in Chromium.
    bool isImagePath(const std::wstring& path)
    {
        const std::wstring ext = LowerExtension(path);
        return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".jpe" ||
               ext == L".jfif" || ext == L".pjpeg" || ext == L".pjp" || ext == L".gif" ||
               ext == L".webp" || ext == L".apng" || ext == L".bmp" || ext == L".svg" ||
               ext == L".ico" || ext == L".cur" || ext == L".tif" || ext == L".tiff" ||
               ext == L".avif" || ext == L".heic" || ext == L".heif";
    }

    // Percent-encode a path (UTF-8 bytes) so it can be a URL query value.
    std::string UrlEncodePath(const std::wstring& path)
    {
        static const char kHex[] = "0123456789ABCDEF";
        const std::string utf8 = ZW_W2UTF(path);
        std::string out;
        out.reserve(utf8.size() * 3);
        for (unsigned char c : utf8) {
            const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                    (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                                    c == '.' || c == '~';
            if (unreserved) {
                out.push_back((char)c);
            } else {
                out.push_back('%');
                out.push_back(kHex[c >> 4]);
                out.push_back(kHex[c & 0x0F]);
            }
        }
        return out;
    }
}

void EditorApp_ResolveFileOpenParas(EditorAppInitParas& paras)
{
    if (paras._filePath.empty()) {
        return;
    }

    paras._filePath = EditorApp_AliasToFullPath(paras._filePath);

    // SVG: content that is not an SVG document at all is opened as text - some tools ship
    // JavaScript or HTML behind a .svg name, and no image engine can draw that. A real
    // SVG is drawn by Direct2D unless it needs features the renderer does not implement;
    // those fall through to the web viewer below.
    if (isSvgPath(paras._filePath)) {
        switch (RouteSvgFile(paras._filePath)) {
        case SvgRoute::Native:
            paras._appType = EditorAppType_ImageView;
            return;
        case SvgRoute::NotSvgDocument:
            paras._appType = EditorAppType_FileEditor;
            return;
        case SvgRoute::Web:
        default:
            break;   // handled by the web viewer branch below
        }
    }

    // Images Windows can decode go to the native viewer (no web view, no Chromium start-up).
    if (isNativeImagePath(paras._filePath)) {
        paras._appType = EditorAppType_ImageView;
        return;
    }

    // The rest (webp, apng, svg, avif, heic, ...) go to the web-based viewer, which
    // decodes them in Chromium and only needs the host to stream the bytes.
    if (isImagePath(paras._filePath)) {
        const std::wstring path = paras._filePath;
        paras._appType  = EditorAppType_Setting;
        paras._filePath = L"https://prettytext.localhost/imageviewer?path=" +
                          ZW_UTF2W(UrlEncodePath(path));
        return;
    }

    // Word: the doc viewer page reads the file through the local bridge and renders it in
    // Chromium. This is a real document tab (or an Explorer preview), not a viewer window,
    // so the page only has to draw the bytes.
    if (isWordDocPath(paras._filePath)) {
        const std::wstring path = paras._filePath;
        paras._appType  = EditorAppType_WebApp;
        paras._filePath = L"https://prettytext.localhost/docviewer?path=" +
                          ZW_UTF2W(UrlEncodePath(path));
        return;
    }

    paras._appType = isMarkdownPath(paras._filePath) ? EditorAppType_Markdown
                                                     : EditorAppType_FileEditor;
}

void EditorApp_MakeWebViewerParas(EditorAppInitParas& paras)
{
    if (paras._filePath.empty()) {
        return;
    }
    const std::wstring path = paras._filePath;
    paras._appType  = EditorAppType_Setting;
    paras._filePath = L"https://prettytext.localhost/imageviewer?path=" +
                      ZW_UTF2W(UrlEncodePath(path));
}

void EditorApp_MakeWebPageParas(EditorAppInitParas& paras)
{
    // Only a file routed to the text editor can turn into a document: web viewer paras
    // already carry a URL, and its last path segment may well end in ".html".
    const bool isPdf = isPdfPath(paras._filePath);
    if (paras._appType != EditorAppType_FileEditor ||
        (!isPdf && !isWebPagePath(paras._filePath))) {
        return;
    }
    if (!IsFileExists(paras._filePath)) {
        return;   // keep the text editor routing: it reports a missing file the usual way
    }

    if (isPdf) {
        // Chromium's PDF viewer loads the bytes through the local file bridge, which serves
        // them with the application/pdf type the viewer needs. A page, in contrast, has to
        // load from its own directory and gets the file URL below.
        paras._appType  = EditorAppType_WebApp;
        paras._filePath = L"https://prettytext.localhost/__local?p=" +
                          ZW_UTF2W(UrlEncodePath(paras._filePath));
        return;
    }

    // The page has to load from its own directory, otherwise its relative css/js/images
    // cannot resolve - serving the bytes through a viewer page would not let them.
    wchar_t url[4096] = {};
    DWORD   length    = (DWORD)(sizeof(url) / sizeof(url[0]));
    if (FAILED(::UrlCreateFromPathW(paras._filePath.c_str(), url, &length, 0))) {
        LOG(WARNING) << "EditorApp_MakeWebPageParas: no file URL for " << ZW_W2UTF(paras._filePath);
        return;
    }
    const size_t used = wcslen(url);
    if (0 == used) {
        LOG(WARNING) << "EditorApp_MakeWebPageParas: empty file URL for " << ZW_W2UTF(paras._filePath);
        return;
    }

    paras._appType  = EditorAppType_WebApp;
    paras._filePath = std::wstring(url, used);
}

void EditorApp_MakeOfficeViewerParas(EditorAppInitParas& paras)
{
    // Same contract as EditorApp_MakeWebPageParas: only an unresolved text file can turn
    // into a rendered document. The preview pane calls this so it does not depend on the
    // caller having resolved the paras already.
    if (paras._appType != EditorAppType_FileEditor || paras._filePath.empty() ||
        !isWordDocPath(paras._filePath)) {
        return;
    }
    const std::wstring path = paras._filePath;
    paras._appType  = EditorAppType_WebApp;
    paras._filePath = L"https://prettytext.localhost/docviewer?path=" +
                      ZW_UTF2W(UrlEncodePath(path));
}