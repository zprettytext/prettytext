#include "stdafx.h"
#include <shlwapi.h>
#include <shellapi.h>
#include <urlmon.h>
#include "MsEdgeWebView2.h"
#include "messageroute/TauriEventBridge.h"
#include "PrettyUtils/ui/directx/DirectDeviceFactory.h"
#include "PrettyUtils/base/common/ExecutionTimer.h"
#include "PrettyUtils/ui/webview/WebAppBundle.h"
#include "PrettyUtils/ui/print/ImagePrint.h"
#include <nlohmann/json.hpp>
#include "ZipArchive.h"

static bool StringEndWith(std::string const& fullString, std::string const& ending) {
  if (fullString.length() >= ending.length()) {
    return (0 == fullString.compare(fullString.length() - ending.length(), ending.length(), ending));
  }

  return false;
}

static std::string GetMimeTypeByFileName(const std::string& fileName)
{
  std::string mimeType = "";
  if (StringEndWith(fileName, ".html") || StringEndWith(fileName, ".htm"))
  {
    mimeType = "text/html";
  }
  else if (StringEndWith(fileName, ".js"))
  {
    mimeType = "application/x-javascript";
  }
  else if (StringEndWith(fileName, ".css"))
  {
    mimeType = "text/css";
  }
  else if (StringEndWith(fileName, "jpg") || StringEndWith(fileName, ".jpeg") || StringEndWith(fileName, ".pjpeg") ||
    StringEndWith(fileName, ".jfif") ||
    StringEndWith(fileName, ".pjp"))
  {
    mimeType = "image/jpeg";
  }
  else if (StringEndWith(fileName, ".svg"))
  {
    mimeType = "image/svg+xml";
  }
  else if (StringEndWith(fileName, ".png"))
  {
    mimeType = "image/png";
  }
  else if (StringEndWith(fileName, ".bmp"))
  {
    mimeType = "image/bmp";
  }
  else if (StringEndWith(fileName, ".webp"))
  {
    mimeType = "image/webp";
  }
  else if (StringEndWith(fileName, ".gif"))
  {
    mimeType = "image/gif";
  }
  else if (StringEndWith(fileName, ".apng"))
  {
    mimeType = "image/apng";
  }
  else if (StringEndWith(fileName, ".ico") || StringEndWith(fileName, ".cur"))
  {
    mimeType = "image/x-icon";
  }
  else if (StringEndWith(fileName, ".tif") || StringEndWith(fileName, ".tiff"))
  {
    mimeType = "image/tiff";
  }
  else if (StringEndWith(fileName, ".avif"))
  {
    mimeType = "image/avif";
  }
  else if (StringEndWith(fileName, ".pdf"))
  {
    mimeType = "application/pdf";
  }
  else if (StringEndWith(fileName, ".docx") || StringEndWith(fileName, ".docm"))
  {
    mimeType = "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
  }
  else
  {
    mimeType = "image/jpeg";
  }

  return mimeType;
}

static inline std::wstring GetResponseHeaderByFileName(const std::wstring& filePath)
{
  std::wstring strResponseHeader;
  const std::wstring mimeType = ZW_UTF2W(GetMimeTypeByFileName(ZW_W2UTF(filePath)));
  if (!mimeType.empty())
  {
    strResponseHeader = _T("Content-Type: ") + mimeType + _T("; charset=utf-8");
  }
  else
  {
    strResponseHeader = _T("Content-Type: text/html; charset=utf-8");
  }

 /*strResponseHeader += _T("\nCache-Control: max-age=31536000, immutable");
  strResponseHeader += _T("\nAccess-Control-Allow-Origin: *");*/
  return strResponseHeader;
}

// Host[:port] of an absolute http(s) URL, or empty when the URL has no authority.
static std::wstring GetUrlDomain(const std::wstring& url)
{
  const size_t scheme = url.find(L"://");
  if (scheme == std::wstring::npos)
  {
    return std::wstring();
  }
  const std::wstring rest = url.substr(scheme + 3);
  const size_t end = rest.find_first_of(L"/?#");
  return (end == std::wstring::npos) ? rest : rest.substr(0, end);
}

// Local bundle pages are served under "*.localhost" (e.g. prettytext.localhost).
// Anything else is a remote domain and must open outside the app shell.
static bool IsLocalhostDomain(const std::wstring& domain)
{
  std::wstring host = domain;
  const size_t colon = host.find(L':');
  if (colon != std::wstring::npos)
  {
    host = host.substr(0, colon);
  }
  const std::wstring suffix = L".localhost";
  return host == L"localhost" ||
    (host.size() > suffix.size() &&
      host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0);
}

// Lowercase extension (including the dot) of a path, or empty when none.
static std::wstring LowerExtension(const std::wstring& path)
{
  const size_t dot = path.find_last_of(L'.');
  if (dot == std::wstring::npos)
  {
    return std::wstring();
  }
  std::wstring ext = path.substr(dot);
  for (wchar_t& c : ext)
  {
    if (c >= L'A' && c <= L'Z')
    {
      c = (wchar_t)(c - L'A' + L'a');
    }
  }
  return ext;
}

// Only formats the web view can display may be pulled from disk through the bridge. The
// webview is trusted app content, but keeping the list narrow limits the surface. PDFs are
// here for the preview, which the browser renders with its built-in viewer. Word
// documents are raw bytes for the doc viewer page, which renders them in the page. The legacy
// .doc format is missing on purpose: the page reports it as unsupported before reading any
// bytes, so it never needs to come through here.
static bool IsServableLocalFile(const std::wstring& path)
{
  static const wchar_t* kExts[] = {
      L".png",  L".jpg",  L".jpeg", L".jpe", L".jfif", L".pjpeg", L".pjp",
      L".gif",  L".webp", L".apng", L".bmp", L".svg",  L".ico",   L".cur",
      L".tif",  L".tiff", L".avif", L".heic", L".heif", L".pdf",
      L".docx", L".docm"};
  const std::wstring ext = LowerExtension(path);
  if (ext.empty())
  {
    return false;
  }
  for (const wchar_t* candidate : kExts)
  {
    if (ext == candidate)
    {
      return true;
    }
  }
  return false;
}

// Percent-decode a wide query value into its raw UTF-8 bytes. `encodeURIComponent`
// on the JS side emits %XX for every non-ASCII byte, so a byte string is enough.
static bool UrlDecodeToUtf8(const std::wstring& encoded, std::string& out)
{
  out.clear();
  out.reserve(encoded.size());
  for (size_t i = 0; i < encoded.size(); ++i)
  {
    const wchar_t c = encoded[i];
    if (c == L'+')
    {
      out.push_back(' ');
      continue;
    }
    if (c == L'%')
    {
      if (i + 2 >= encoded.size())
      {
        return false;
      }
      auto hex = [](wchar_t h) -> int {
        if (h >= L'0' && h <= L'9') return (int)(h - L'0');
        if (h >= L'a' && h <= L'f') return 10 + (int)(h - L'a');
        if (h >= L'A' && h <= L'F') return 10 + (int)(h - L'A');
        return -1;
      };
      const int hi = hex(encoded[i + 1]);
      const int lo = hex(encoded[i + 2]);
      if (hi < 0 || lo < 0)
      {
        return false;
      }
      out.push_back((char)((hi << 4) | lo));
      i += 2;
      continue;
    }
    if (c < 128)
    {
      out.push_back((char)c);
      continue;
    }
    return false;
  }
  return true;
}

// Serves an on-disk file for the dedicated bridge route (an image for the viewer page, a
// PDF opened as a document). Returns false when the URL is not that route or the file cannot
// be served, so the caller falls through to the normal zip lookup.
static bool TryServeLocalFile(const std::wstring& url, ICoreWebView2Environment* env,
                              ICoreWebView2WebResourceRequestedEventArgs* args)
{
  const size_t marker = url.find(L"/__local");
  if (marker == std::wstring::npos || env == nullptr || args == nullptr)
  {
    return false;
  }
  const size_t after = marker + 8; // length of "/__local"
  if (after < url.size() && url[after] != L'?' && url[after] != L'/')
  {
    return false;
  }

  const size_t query = url.find(L"?p=", after);
  if (query == std::wstring::npos)
  {
    return false;
  }
  std::wstring raw = url.substr(query + 3);
  const size_t amp = raw.find(L'&');
  if (amp != std::wstring::npos)
  {
    raw = raw.substr(0, amp);
  }
  const size_t hash = raw.find(L'#');
  if (hash != std::wstring::npos)
  {
    raw = raw.substr(0, hash);
  }

  std::string decoded;
  if (!UrlDecodeToUtf8(raw, decoded) || decoded.empty())
  {
    return false;
  }
  const std::wstring filePath = ZW_UTF2W(decoded);
  if (!IsServableLocalFile(filePath))
  {
    return false;
  }

  Microsoft::WRL::ComPtr<IStream> stream;
  if (FAILED(::SHCreateStreamOnFileEx(filePath.c_str(), STGM_READ | STGM_SHARE_DENY_NONE,
                                      FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, &stream)) ||
      stream == nullptr)
  {
    return false;
  }

  const std::wstring header = GetResponseHeaderByFileName(filePath);
  Microsoft::WRL::ComPtr<ICoreWebView2WebResourceResponse> response;
  if (FAILED(env->CreateWebResourceResponse(stream.Get(), 200, L"OK", header.c_str(), &response)) ||
      response == nullptr)
  {
    return false;
  }
  args->put_Response(response.Get());
  return true;
}

static Microsoft::WRL::ComPtr<ICoreWebView2Environment> m_env;
bool MsEdgeWebView2::InitEnv(const std::wstring& webview2Path)
{
  if (nullptr != m_env)
  {
    return true;
  }

  auto ret = CreateCoreWebView2EnvironmentWithOptions(webview2Path.empty() ? nullptr : webview2Path.c_str(), GetAppDataFolderPath().c_str(),
    nullptr, Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
      [](HRESULT result, ICoreWebView2Environment* env) -> HRESULT
      {
        m_env = env;
        return S_OK;
      }).Get());
  if (ret == S_OK)
  {
    /*base::App::GetInstance()->RegisterQuitRouting(base::BindOnce([]() {
      m_env = nullptr;
    }));*/

    return true;
  }

  return false;
}

HRESULT MsEdgeWebView2::OnNavigationCompleted(ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args)
{
  for (auto it : m_sinks)
  {
    if (it != nullptr)
    {
      BOOL succes = FALSE;

      args->get_IsSuccess(&succes);

      COREWEBVIEW2_WEB_ERROR_STATUS status = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
      args->get_WebErrorStatus(&status);

      // 导航成功后重置 crash 重载计数器
      if (succes)
      {
        m_crashReloadCount = 0;
      }

      it->OnNavigateFinish(succes, status);
    }
  }
  return S_OK;
}

HRESULT MsEdgeWebView2::OnNavigationStarting(ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args)
{
  if (sender == nullptr || args == nullptr)
  {
    return S_OK;
  }

  // The first navigation has no source page yet, so an empty source is allowed.
  std::wstring sourceUrl;
  LPWSTR source = nullptr;
  if (SUCCEEDED(sender->get_Source(&source)) && source != nullptr)
  {
    sourceUrl = source;
    ::CoTaskMemFree(source);
  }

  LPWSTR uri = nullptr;
  if (FAILED(args->get_Uri(&uri)) || uri == nullptr)
  {
    return S_OK;
  }
  const std::wstring targetUrl(uri);
  ::CoTaskMemFree(uri);

  // Only a page loaded from the local bundle may navigate inside the webview.
  // Links pointing at a remote domain go to the system browser so the app shell
  // is never replaced by an external site.
  const bool httpTarget = targetUrl.compare(0, 5, L"http:") == 0 ||
                          targetUrl.compare(0, 6, L"https:") == 0;
  if (!sourceUrl.empty() && IsLocalhostDomain(GetUrlDomain(sourceUrl)) && httpTarget &&
      !IsLocalhostDomain(GetUrlDomain(targetUrl)))
  {
    ShellExecuteW(nullptr, L"open", targetUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    args->put_Cancel(TRUE);
    return S_OK;
  }

  // The navigation stays in the webview: let the app show the loading URL.
  for (auto* sink : m_sinks)
  {
    if (sink != nullptr)
    {
      sink->OnNavigateStart(targetUrl);
    }
  }
  return S_OK;
}

HRESULT MsEdgeWebView2::OnWebResourceRequested(ICoreWebView2* sender, ICoreWebView2WebResourceRequestedEventArgs* args)
{
  
  if (args == nullptr)
  {
    return S_OK;
  }

  Microsoft::WRL::ComPtr<ICoreWebView2WebResourceRequest> request;
  args->get_Request(&request);
  if (request == nullptr)
  {
    return S_OK;
  }

  COREWEBVIEW2_WEB_RESOURCE_CONTEXT context = COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL;
  args->get_ResourceContext(&context);

  LPWSTR uri = nullptr;
  request->get_Uri(&uri);
  std::wstring currentUrl(uri);
  ExecutionTimer timer(ZW_W2UTF(currentUrl));
  size_t found = currentUrl.find(_T(".localhost/"));
  if (found == std::string::npos) {
    std::map<std::wstring, std::wstring> reqHeaders;
    for (auto it : m_sinks)
    {
      if (it != nullptr)
      {
        if (it->OnGetRequestHeader(currentUrl, reqHeaders))
        {
          break;
        }
      }
    }
    if (!reqHeaders.empty())
    {
      for (const auto& it : reqHeaders)
      {
        ICoreWebView2HttpRequestHeaders* headers;
        request->get_Headers(&headers);
        headers->SetHeader(it.first.c_str(), it.second.c_str());
      }
    }
    return S_OK;
  }

  // Local file bridge: <host>/__local?p=<url-encoded path>. Lets the page load
  // on-disk images directly (Chromium decodes them) instead of base64-invoking
  // every byte. Handled before the query string is stripped below.
  if (TryServeLocalFile(currentUrl, m_env.Get(), args))
  {
    return S_OK;
  }

  size_t queryStartPos = currentUrl.find('?');
  if (queryStartPos != std::string::npos)
  {
    currentUrl = currentUrl.substr(0, queryStartPos);
  }

  LoadZipFile(currentUrl, args);
  return S_OK;
}

HRESULT MsEdgeWebView2::OnWebMessageReceived(ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args)
{
  LPWSTR webMessageAsJson = nullptr;
  args->TryGetWebMessageAsString(&webMessageAsJson);
  if (webMessageAsJson)
  {
    OutputDebugStringW(webMessageAsJson);
    OutputDebugStringW(L"\n");
    if (std::wstring(L"FilesDropped") == webMessageAsJson)
    {
      Microsoft::WRL::ComPtr <ICoreWebView2WebMessageReceivedEventArgs2> args2;
      args->QueryInterface(IID_PPV_ARGS(&args2));
      if (args2)
      {
        Microsoft::WRL::ComPtr<ICoreWebView2ObjectCollectionView> objectsCollection;
        args2->get_AdditionalObjects(&objectsCollection);
        unsigned int length = 0;
        objectsCollection->get_Count(&length);
        std::vector<std::wstring> paths;

        for (unsigned int i = 0; i < length; i++)
        {
          Microsoft::WRL::ComPtr<IUnknown> object;
          objectsCollection->GetValueAtIndex(i, &object);
          if (object)
          {
            Microsoft::WRL::ComPtr<ICoreWebView2File> file;
            object->QueryInterface(IID_PPV_ARGS(&file));
            if (file)
            {
              LPWSTR path = nullptr;
              file->get_Path(&path);
              paths.push_back(path);
            }
          }
        }

        for (auto it : m_sinks)
        {
          if (it != nullptr)
          {
            if (it->OnDropFiles(L"FilesDropped", paths))
            {
              break;
            }
          }
        }
        return S_OK;
      }
    }



    std::wstring message(webMessageAsJson);

    const std::wstring prefix = L"Svg2Png_Result:";

    if (message.starts_with(prefix)) {
        std::string pngBase64 = ZW_W2UTF(message.substr(prefix.size()));
        std::string outData;
        base::Base64Decode(pngBase64, &outData);
        OnFaviconReady(outData);
        return S_OK;
    }



    bool ret = false;
    for (auto it : m_sinks)
    {
      if (it != nullptr)
      {
        ret = it->OnRecvWebMessage(webMessageAsJson);
        if (ret)
        {
          break;
        }
      }
    }
    if (!ret)
    {
      m_msgRoute.OnRecvWebMessage(this, webMessageAsJson);
    }
    return S_OK;
  }

  // Object messages carry no string payload; the only one handled here is the
  // print SharedBuffer transfer from the image viewer.
  LPWSTR jsonPayload = nullptr;
  args->get_WebMessageAsJson(&jsonPayload);
  if (jsonPayload != nullptr)
  {
    TryHandlePrintSharedBuffer(std::wstring(jsonPayload), args);
  }
  return S_OK;
}

bool MsEdgeWebView2::TryHandlePrintSharedBuffer(const std::wstring& message,
                                                ICoreWebView2WebMessageReceivedEventArgs* args)
{
  if (message.find(L"\"__print\"") == std::wstring::npos || args == nullptr)
  {
    return false;
  }

  nlohmann::json parsed;
  try
  {
    parsed = nlohmann::json::parse(ZW_W2UTF(message));
  }
  catch (...)
  {
    return false;
  }
  if (!parsed.is_object() || !parsed.value("__print", false))
  {
    return false;
  }

  const int width = parsed.value("width", 0);
  const int height = parsed.value("height", 0);
  const int stride = parsed.value("stride", width * 4);
  const float dpiX = parsed.value("dpiX", 96.0f);
  const float dpiY = parsed.value("dpiY", 96.0f);
  const std::string title = parsed.value("title", std::string());
  if (width <= 0 || height <= 0)
  {
    return false;
  }

  Microsoft::WRL::ComPtr<ICoreWebView2WebMessageReceivedEventArgs2> args2;
  args->QueryInterface(IID_PPV_ARGS(&args2));
  if (args2 == nullptr)
  {
    return false;
  }
  Microsoft::WRL::ComPtr<ICoreWebView2ObjectCollectionView> objects;
  args2->get_AdditionalObjects(&objects);
  if (objects == nullptr)
  {
    return false;
  }

  unsigned int count = 0;
  objects->get_Count(&count);
  for (unsigned int i = 0; i < count; ++i)
  {
    Microsoft::WRL::ComPtr<IUnknown> object;
    objects->GetValueAtIndex(i, &object);
    Microsoft::WRL::ComPtr<ICoreWebView2SharedBuffer> shared;
    if (object == nullptr || FAILED(object->QueryInterface(IID_PPV_ARGS(&shared))) || shared == nullptr)
    {
      continue;
    }

    BYTE* bytes = nullptr;
    if (FAILED(shared->get_Buffer(&bytes)) || bytes == nullptr)
    {
      continue;
    }

    image_print::PrintSource source;
    source.pixels = bytes;
    source.width = (UINT)width;
    source.height = (UINT)height;
    source.stride = stride;
    source.dpiX = dpiX;
    source.dpiY = dpiY;
    source.title = ZW_UTF2W(title);
    const bool ok = image_print::ShowPrintPreview(GetParentWindow(), source);
    shared->Close();
    TauriEventBridge::EmitTo(this, "printPreviewOpened", nlohmann::json{{"ok", ok}});
    return true;
  }
  return false;
}

HRESULT MsEdgeWebView2::OnAcceleratorKeyPressed(ICoreWebView2Controller* sender, ICoreWebView2AcceleratorKeyPressedEventArgs* args)
{
  COREWEBVIEW2_KEY_EVENT_KIND kind = COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN;
  args->get_KeyEventKind(&kind);

  if (kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN ||
    kind == COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) {
    UINT key = 0;
    args->get_VirtualKey(&key);

    for (auto it : m_sinks) {
        if (it != nullptr) {
            if (it->OnAcceleratorKeyPressed(key)) {
                args->put_Handled(TRUE);
                return S_OK;
            }
        }
    }
  }
  return S_OK;
}

namespace {

constexpr wchar_t kPopupWindowClass[] = L"PrettyText.WebView.Popup";

// A modeless popup window hosting its own WebView2, used for window.open() and
// target="_blank" links. The window owns the webview; both are destroyed with
// the window.
struct NewWindowPopup : public IWebViewInstSink
{
  HWND hwnd               = nullptr;
  MsEdgeWebView2 *webView = nullptr;
  std::wstring url;

  void OnTitleChanged(const std::wstring &title) override
  {
    if (hwnd != nullptr && !title.empty())
    {
      ::SetWindowTextW(hwnd, title.c_str());
    }
  }
};

std::map<HWND, NewWindowPopup *> &PopupMap()
{
  static std::map<HWND, NewWindowPopup *> s_popups;
  return s_popups;
}

void ResizePopupWebView(NewWindowPopup *popup)
{
  if (popup == nullptr || popup->hwnd == nullptr || popup->webView == nullptr)
  {
    return;
  }

  RECT rcClient = {};
  ::GetClientRect(popup->hwnd, &rcClient);
  popup->webView->SetPos(rcClient);
}

void DestroyPopup(NewWindowPopup *popup)
{
  if (popup == nullptr)
  {
    return;
  }

  // Delete the webview first: it notifies its sinks (this record) while closing.
  delete popup->webView;
  delete popup;
}

LRESULT CALLBACK NewWindowPopupProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
  auto *popup = reinterpret_cast<NewWindowPopup *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));

  switch (message)
  {
  case WM_NCCREATE:
  {
    const auto *cs = reinterpret_cast<const CREATESTRUCTW *>(lParam);
    ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    return TRUE;
  }
  case WM_SIZE:
    ResizePopupWebView(popup);
    return 0;
  case WM_SETFOCUS:
    if (popup != nullptr && popup->webView != nullptr)
    {
      popup->webView->SetFocus(true);
    }
    return 0;
  case WM_CLOSE:
    ::DestroyWindow(hwnd);
    return 0;
  case WM_NCDESTROY:
    ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    PopupMap().erase(hwnd);
    DestroyPopup(popup);
    break;
  default:
    break;
  }

  return ::DefWindowProcW(hwnd, message, wParam, lParam);
}

bool EnsurePopupWindowClass()
{
  static std::once_flag once;
  static bool registered = false;

  std::call_once(once, []() {
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = NewWindowPopupProc;
    wc.hInstance     = ::GetModuleHandleW(nullptr);
    wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kPopupWindowClass;
    registered = (::RegisterClassExW(&wc) != 0) || ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  });

  return registered;
}

// Creates an owned popup sized to 3/4 of `owner` (centered) and loads `url` in
// a new WebView2. All webviews share one environment, see InitEnv().
bool ShowNewWindowPopup(HWND owner, const std::wstring &url, const std::wstring &title)
{
  // Reuse an existing popup for the same URL instead of stacking duplicates.
  for (const auto &entry : PopupMap())
  {
    if (entry.second != nullptr && entry.second->url == url && ::IsWindow(entry.first))
    {
      ::ShowWindow(entry.first, SW_SHOWNORMAL);
      ::SetForegroundWindow(entry.first);
      return true;
    }
  }

  if (!EnsurePopupWindowClass())
  {
    LOG(ERROR) << "webview popup: cannot register the window class";
    return false;
  }

  RECT ownerRect = {};
  if (owner != nullptr)
  {
    ::GetWindowRect(owner, &ownerRect);
  }

  int ownerWidth  = ownerRect.right - ownerRect.left;
  int ownerHeight = ownerRect.bottom - ownerRect.top;
  if (ownerWidth <= 0 || ownerHeight <= 0)
  {
    ownerRect.left = 0;
    ownerRect.top  = 0;
    ownerWidth     = ::GetSystemMetrics(SM_CXSCREEN);
    ownerHeight    = ::GetSystemMetrics(SM_CYSCREEN);
  }

  int width  = ownerWidth * 3 / 4;
  int height = ownerHeight * 3 / 4;
  if (width < 320) width = 320;
  if (height < 240) height = 240;

  const int x = ownerRect.left + (ownerWidth - width) / 2;
  const int y = ownerRect.top + (ownerHeight - height) / 2;

  auto *popup = new NewWindowPopup();
  popup->url = url;
  popup->hwnd = ::CreateWindowExW(0, kPopupWindowClass, title.c_str(),
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, width, height,
                                  owner, nullptr, ::GetModuleHandleW(nullptr), popup);
  if (popup->hwnd == nullptr)
  {
    LOG(ERROR) << "webview popup: CreateWindowEx failed, error " << ::GetLastError();
    delete popup;
    return false;
  }

  PopupMap()[popup->hwnd] = popup;

  popup->webView = new MsEdgeWebView2();
  popup->webView->RegisterSink(popup);
  if (!popup->webView->CreateWebview(popup->hwnd))
  {
    LOG(ERROR) << "webview popup: CreateWebview failed";
    ::DestroyWindow(popup->hwnd);
    return false;
  }

  // CreateWebview completes asynchronously; Navigate() remembers the URL and
  // loads it from OnCreateWebView2Control().
  popup->webView->Navigate(url);
  ResizePopupWebView(popup);

  ::ShowWindow(popup->hwnd, SW_SHOWNORMAL);
  ::UpdateWindow(popup->hwnd);
  return true;
}

} // namespace

HRESULT MsEdgeWebView2::OnNewWindowRequested(ICoreWebView2* sender,ICoreWebView2NewWindowRequestedEventArgs* args)
{
  if (nullptr == args || nullptr == sender)
  {
    return S_OK;
  }

  LPWSTR uri = nullptr;
  if (FAILED(args->get_Uri(&uri)) || uri == nullptr)
  {
    return S_OK;
  }

  const std::wstring targetUrl(uri);
  ::CoTaskMemFree(uri);

  // Pages open in an in-app popup; other schemes (mailto:, custom protocols,
  // ...) keep going to the shell.
  const bool isWebUrl = targetUrl.compare(0, 5, L"http:") == 0 ||
                        targetUrl.compare(0, 6, L"https:") == 0 ||
                        targetUrl.compare(0, 11, L"about:blank") == 0;
  if (!isWebUrl)
  {
    HINSTANCE result = ::ShellExecuteW(nullptr, L"open", targetUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(result) > 32)
    {
      args->put_Handled(TRUE);
    }
    return S_OK;
  }

  std::wstring title = GetUrlDomain(targetUrl);
  if (title.empty())
  {
    title = targetUrl;
  }

  // Always claim the request: otherwise WebView2 falls back to a popup window
  // it creates itself, which this app cannot host.
  args->put_Handled(TRUE);

  if (!ShowNewWindowPopup(_parentWindow, targetUrl, title))
  {
    LOG(WARNING) << "webview popup: cannot open " << ZW_W2UTF(targetUrl);
    ::ShellExecuteW(nullptr, L"open", targetUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }

  return S_OK;
}

HRESULT MsEdgeWebView2::OnPermissionRequested(ICoreWebView2* sender, ICoreWebView2PermissionRequestedEventArgs* args)
{
  //COREWEBVIEW2_PERMISSION_KIND kind;
  //args->get_PermissionKind(&kind);
  args->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW);
  return S_OK;
}

HRESULT MsEdgeWebView2::OnDocumentTitleChanged(ICoreWebView2* sender, IUnknown* args)
{
  LPWSTR title = nullptr;
  sender->get_DocumentTitle(&title);
  if (title)
  {
    std::wstring currentTitle(title);
    for (auto it : m_sinks)
    {
      if (it != nullptr)
      {
        it->OnTitleChanged(currentTitle);
      }
    }
  }
  return S_OK;
}


HRESULT MsEdgeWebView2::OnProcessFailed(ICoreWebView2* sender, ICoreWebView2ProcessFailedEventArgs* args)
{
  COREWEBVIEW2_PROCESS_FAILED_KIND kind = COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED;
  if (args)
  {
    args->get_ProcessFailedKind(&kind);
  }

  // 只处理渲染进程崩溃（render process gone）和浏览器进程退出
  const bool isRenderCrash  = (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED ||
                                kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE);
  const bool isBrowserCrash = (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED);

  if (!isRenderCrash && !isBrowserCrash)
  {
    return S_OK;
  }

  if (m_crashReloadCount >= kMaxCrashReloadCount)
  {
    // 已达上限，不再重试，避免无限 crash 循环
    OutputDebugString(L"[WebView2] Crash reload limit reached, giving up.\n");
    return S_OK;
  }

  ++m_crashReloadCount;
  OutputDebugStringW((L"[WebView2] Process failed (kind=" + std::to_wstring((int)kind) +
    L"), reload attempt " + std::to_wstring(m_crashReloadCount) +
    L"/" + std::to_wstring(kMaxCrashReloadCount) + L"\n").c_str());

  if (isRenderCrash && m_webView2_3)
  {
    // 渲染进程崩溃：可以原地 Reload
    m_webView2_3->Reload();
  }
  else if (isBrowserCrash)
  {
    // 浏览器进程退出：需要重建 WebView
    std::wstring reloadUrl = m_navigationUrl;
    CloseWebView();
    HWND parent          = nullptr;
    IDCompositionVisual* rootVisual = nullptr;
    for (auto it : m_sinks)
    {
      if (it != nullptr && it->OnGetWebViewCreatePara(parent, rootVisual))
      {
        CreateCompositionWebview(parent, rootVisual);
        if (!reloadUrl.empty())
        {
          m_navigationUrl = reloadUrl;
        }
        break;
      }
    }
  }

  return S_OK;
}

MsEdgeWebView2::MsEdgeWebView2()
{
  _alive = std::make_shared<bool>(true);
  m_guid = GetGuid();
}

MsEdgeWebView2::~MsEdgeWebView2()
{
  // Mark first: a controller creation may still be pending and its callback
  // must not touch this object afterwards.
  if (_alive)
  {
    *_alive = false;
  }
  CloseWebView();
}

std::shared_ptr<CZipArchive> MsEdgeWebView2::GetZipArchive()
{
  std::lock_guard<std::mutex> lock(_zipMutex);
  return m_zipArchive;
}

void MsEdgeWebView2::SetZipArchive(std::shared_ptr<CZipArchive> archive)
{
  std::lock_guard<std::mutex> lock(_zipMutex);
  m_zipArchive = std::move(archive);
}

void MsEdgeWebView2::SetBlackgroundColor(COLORREF color)
{
  if (nullptr == m_controller)
  {
    return;
  }

  Microsoft::WRL::ComPtr<ICoreWebView2Controller2> w2Controller2;
  if (S_OK == m_controller->QueryInterface(IID_PPV_ARGS(&w2Controller2)))
  {
    COREWEBVIEW2_COLOR webviewColor;
    webviewColor.A = 0;
    webviewColor.R = GetRValue(color);
    webviewColor.G = GetGValue(color);
    webviewColor.B = GetBValue(color);
    w2Controller2->put_DefaultBackgroundColor(webviewColor);
  }
}

bool MsEdgeWebView2::CreateWebview(HWND parentWindow)
{
  _parentWindow = parentWindow;
  if (m_controller != nullptr)
  {
    return true;
  }

  if (!InitEnv(std::wstring()))
  {
    return false;
  }

  if (m_env == nullptr)
  {
    LOG(ERROR) << "CreateWebview: the WebView2 environment is not ready";
    return false;
  }

  const std::shared_ptr<bool> alive = _alive;
  return S_OK == m_env->CreateCoreWebView2Controller(parentWindow, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
    [this, alive](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT
    {
      if (alive && !*alive)
      {
        return S_OK;
      }
      if (SUCCEEDED(result))
      {
        OnCreateWebView2Control(controller);
      }
      return S_OK;
    }).Get());
}


bool MsEdgeWebView2::CreateCompositionWebview(HWND parentWindow,IDCompositionVisual* rootVisual)
{
  _parentWindow = parentWindow;
  if (m_controller != nullptr)
  {
    return true;
  }

  if (!InitEnv(std::wstring()))
  {
    return false;
  }
  _rootVisual = rootVisual;
  Microsoft::WRL::ComPtr<ICoreWebView2Environment3>webViewEnvironment3;
  m_env.As(&webViewEnvironment3);

  if (webViewEnvironment3)
  {
   const std::shared_ptr<bool> alive = _alive;
   return S_OK ==   webViewEnvironment3->CreateCoreWebView2CompositionController(
        parentWindow,
        Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
          [this, alive, rootVisual, parentWindow](HRESULT result, ICoreWebView2CompositionController* controller) -> HRESULT
          {
            if (alive && !*alive)
            {
              return S_OK;
            }
            if (SUCCEEDED(result))
            {
              DirectDeviceFactory::SingleInstance().GetDCompDevice()->CreateVisual(&_visual);
              // Only root-level visuals belong on the window's stack: a nested one is a child
              // of its layer's visual, and later AddVisual() calls reference the stack top.
              if (!_nestedVisual) {
                  ZwBaseGetGlobalData()->GetVisualStack().Push((HANDLE)_visual.Get());
              }
              rootVisual->AddVisual(_visual.Get(),TRUE,nullptr);
              m_compositionController = controller;
              controller->QueryInterface(IID_PPV_ARGS(&m_compositionController3));
             
              controller->QueryInterface(IID_PPV_ARGS(&m_controller));
              m_controller->put_IsVisible(true);
              m_compositionController->put_RootVisualTarget(_visual.Get());
              OnCreateWebView2Control(m_controller.Get());
              DirectDeviceFactory::SingleInstance().Commit();


              m_compositionController->add_CursorChanged(
                  Microsoft::WRL::Callback<ICoreWebView2CursorChangedEventHandler>(
                      [this](ICoreWebView2CompositionController *sender, IUnknown *) -> HRESULT {
                          sender->get_Cursor(&_cursor);
                          if (_cursor) {
                              ::SetCursor(_cursor);
                          }

                          return S_OK;
                      })
                      .Get(),
                  nullptr);
            }
            return S_OK;
          }).Get());
  }


  return true;
}

void MsEdgeWebView2::OnCreateWebView2Control(ICoreWebView2Controller* controller)
{
  // WebView created
  m_controller = controller;
  m_controller->get_CoreWebView2(&m_webview2);

      Microsoft::WRL::ComPtr<ICoreWebView2Controller4> w2Controller4;

      if (S_OK == m_controller->QueryInterface(IID_PPV_ARGS(&w2Controller4)))
      {
        w2Controller4->put_AllowExternalDrop(TRUE);
      }
      
      if (nullptr != m_webview2)
      {
        m_webview2->QueryInterface(IID_PPV_ARGS(&m_webView2_3));

    Microsoft::WRL::ComPtr<ICoreWebView2Settings> settings;
    m_webview2->get_Settings(&settings);
    settings->put_AreDevToolsEnabled(TRUE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);

    // Set User-Agent to make requests appear as Chrome instead of Edge
    Microsoft::WRL::ComPtr<ICoreWebView2Settings2> settings2;
    if (SUCCEEDED(settings->QueryInterface(IID_PPV_ARGS(&settings2))))
    {
      // Chrome-like User-Agent without Edge branding
      std::wstring chromeUA = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
      settings2->put_UserAgent(chromeUA.c_str());
    }

   


    m_webview2->QueryInterface(IID_PPV_ARGS(&m_webView2_4));
    if (nullptr != m_webView2_4)
    {
      m_webView2_4->add_DownloadStarting(
        Callback<ICoreWebView2DownloadStartingEventHandler>(this, &MsEdgeWebView2::OnDownloadStarting).
        Get(), nullptr);
    }
  }

  m_webview2->add_NewWindowRequested(
    Callback<ICoreWebView2NewWindowRequestedEventHandler>(this, &MsEdgeWebView2::OnNewWindowRequested).
    Get(), nullptr);

  Microsoft::WRL::ComPtr<ICoreWebView2Controller2> controller2;
  m_controller->QueryInterface(IID_PPV_ARGS(&controller2));

  COREWEBVIEW2_COLOR darkColor = {0, 0, 0, 255}; // ��ɫ����
  controller2->put_DefaultBackgroundColor(darkColor);

  m_controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(this,
    &MsEdgeWebView2::OnAcceleratorKeyPressed).Get(),
    &m_tokenAcceleratorKeyPressed);

  m_webview2->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(this, &MsEdgeWebView2::OnWebMessageReceived).
    Get(), &m_tokenWebMessageReceived);

 m_webview2->add_NavigationStarting(
        Callback<ICoreWebView2NavigationStartingEventHandler>(this, &MsEdgeWebView2::OnNavigationStarting)
        .Get(), &m_tokenNavigationStarting);
  m_webview2->add_NavigationCompleted(
    Callback<ICoreWebView2NavigationCompletedEventHandler>(this, &MsEdgeWebView2::OnNavigationCompleted)
    .Get(), &m_tokenNavigationCompleted);

  m_webview2->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>(this, &MsEdgeWebView2::OnPermissionRequested)
    .Get(), &m_tokenPermissionRequested);

  if (m_navigationUrl.find(L"127.") != std::wstring::npos || m_navigationUrl.find(L"localhost") != std::wstring::npos || m_navigationUrl.find(L"localhost") != std::wstring::npos)
  {
      int resSize = 0;
      void* resBuffer = nullptr;
      if (PrettyRes_GetRes(IDR_JS_TAURI_BRIDGE, L"JS", resBuffer, resSize))
      {
          std::string jsCode((char*)resBuffer, resSize);
          std::wstring wJsCode = utf2w(jsCode);
          m_webview2->AddScriptToExecuteOnDocumentCreated(wJsCode.c_str(), nullptr);
      }
  }

  m_webview2->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
  m_webview2->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(this,
    &MsEdgeWebView2::OnWebResourceRequested).Get(), &m_tokenWebResourceRequested);

  m_webview2->add_DocumentTitleChanged(Callback<ICoreWebView2DocumentTitleChangedEventHandler>(this,
    &MsEdgeWebView2::OnDocumentTitleChanged).Get(), &m_tokenDocumentTitleChanged);

  // 注册 crash 回调，最多自动重载 3 次
  m_webview2->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(this,
    &MsEdgeWebView2::OnProcessFailed).Get(), &m_tokenProcessFailed);

  Microsoft::WRL::ComPtr<ICoreWebView2Profile> profile;
  m_webview2->QueryInterface(IID_PPV_ARGS(&m_webView2_13));
  m_webView2_13->get_Profile(&profile);

  Microsoft::WRL::ComPtr<ICoreWebView2Profile2> profile2;
  if (SUCCEEDED(profile->QueryInterface(IID_PPV_ARGS(&profile2)))) {
      profile2->put_PreferredColorScheme(COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK);
  }

  m_webview2->QueryInterface(IID_PPV_ARGS(&m_webView2_15));
  if (m_webView2_15) {
      m_webView2_15->add_FaviconChanged(
          Microsoft::WRL::Callback<ICoreWebView2FaviconChangedEventHandler>(
              [this](ICoreWebView2* sender, IUnknown*) -> HRESULT {
                  this->UpdateFavicon();
                  return S_OK;
              })
              .Get(),
          &m_tokenFaviconChanged);
  }


  Navigate();


  for (auto it : m_sinks)
  {
    if (it != nullptr)
    {
      it->OnUnifyWebViewInstanceCreated(true);
    }
  }
  SetPos(_region);
}

bool MsEdgeWebView2::OnMouseMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (!m_compositionController)
    {
      return false;
    }
    ZwPoint point;
    POINTSTOPOINT(point, lParam);

    DWORD mouseData = 0;
    switch (message) {
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
          // Wheel lParam is in screen coordinates; convert to client first, then
          // make it relative to the webview region.
          ::ScreenToClient(hwnd, &point);
          mouseData = GET_WHEEL_DELTA_WPARAM(wParam);
          break;
        case WM_XBUTTONDBLCLK:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP: mouseData = GET_XBUTTON_WPARAM(wParam); break;
        default: break;
    }
    point.Offset(-_region.left, -_region.top);

    m_compositionController->SendMouseInput(static_cast<COREWEBVIEW2_MOUSE_EVENT_KIND>(message),
      static_cast<COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS>(GET_KEYSTATE_WPARAM(wParam)), mouseData,
      point);

    if (_cursor != GetCursor()) {
      ::SetCursor(_cursor);
    }
    return true;
}

void MsEdgeWebView2::Navigate(const std::wstring &url)
{
    if (url.empty())
    {
        return;
    }
    HWND parent                     = nullptr;
    IDCompositionVisual *rootVisual = nullptr;
    if (nullptr == m_webview2) {
        for (auto it : m_sinks) {
            if (it != nullptr && it->OnGetWebViewCreatePara(parent, rootVisual)) {
                CreateCompositionWebview(parent, rootVisual);
                break;
            }
        }
    }
   
    m_navigationUrl = url;
    Navigate();
}

void MsEdgeWebView2::Navigate()
{
    if (!m_webview2) {
        return;
    }
    if (!m_navigationUrl.empty()) {
        if (m_navigationUrl.find(_T(".localhost/")) != std::wstring::npos) {
            // One shared archive for every webview; WebAppBundle rebuilds it when
            // the active bundle changes and falls back to the embedded resource.
            SetZipArchive(WebAppBundle::Instance().AcquireActiveArchive());
        }
        m_webview2->Navigate(m_navigationUrl.c_str());
    }
}

void MsEdgeWebView2::SetPos(const RECT &rc)
{
    _region = rc;
    if (nullptr != m_compositionController && nullptr != _visual) {
        // A nested visual (preview pane) is positioned inside its layer's visual, so the
        // window position has to lose the layer's origin.
        _visual->SetOffsetX((float)(rc.left - _visualOrigin.x));
        _visual->SetOffsetY((float)(rc.top - _visualOrigin.y));
        DirectDeviceFactory::SingleInstance().Commit();
        ZwRect zRc(rc);
        /*zRc.OffsetRect(-rc.left, -rc.top);
        zRc.left = 0;
        zRc.top  = 0;*/
        m_controller->put_Bounds(zRc);
    }
    else if (nullptr != m_controller) {
        m_controller->put_Bounds(rc);
    }
}

void MsEdgeWebView2::SetFocus(bool toFocus)
{
  if (nullptr != m_controller) {
    m_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
  }
}

void MsEdgeWebView2::Refresh()
{
  if (nullptr != m_webview2)
  {
    m_webview2->Reload();
  }
}

bool MsEdgeWebView2::RebindCompositionVisual(IDCompositionVisual* rootVisual, bool visible)
{
  if (nullptr == m_compositionController) {
    return false;
  }
  if (nullptr == rootVisual) {
    // Drop the stale visual so later SetPos/SetVisible calls do not touch it.
    _rootVisual = nullptr;
    _visual.Reset();
    return false;
  }

  _rootVisual = rootVisual;
  _visual.Reset();

  HRESULT hr = DirectDeviceFactory::SingleInstance().GetDCompDevice()->CreateVisual(&_visual);
  if (FAILED(hr) || nullptr == _visual) {
    LOG(ERROR) << "MsEdgeWebView2: CreateVisual failed after device reset, hr=0x"
               << std::hex << hr;
    return false;
  }

  // A hidden webview is added later by SetVisible(true); adding it here would
  // make SetVisible add the same visual a second time.
  if (visible) {
    hr = _rootVisual->AddVisual(_visual.Get(), TRUE, nullptr);
    if (FAILED(hr)) {
      LOG(ERROR) << "MsEdgeWebView2: AddVisual failed after device reset, hr=0x"
                 << std::hex << hr;
      return false;
    }
    if (!_nestedVisual) {
      ZwBaseGetGlobalData()->GetVisualStack().Push((HANDLE)_visual.Get());
    }
  }

  hr = m_compositionController->put_RootVisualTarget(_visual.Get());
  if (FAILED(hr)) {
    LOG(ERROR) << "MsEdgeWebView2: put_RootVisualTarget failed after device reset, hr=0x"
               << std::hex << hr;
    return false;
  }

  if (m_controller) {
    m_controller->put_IsVisible(visible ? TRUE : FALSE);
  }
  SetPos(_region);
  DirectDeviceFactory::SingleInstance().Commit();
  return true;
}

void MsEdgeWebView2::SetVisible(bool bVisible)
{
  if (_visual != nullptr && _rootVisual != nullptr)
  {
    BOOL realVisible = FALSE;
    m_controller->get_IsVisible(&realVisible);
    if (!bVisible && realVisible)
    {
       _rootVisual->RemoveVisual(_visual.Get());
       if (!_nestedVisual) {
           ZwBaseGetGlobalData()->GetVisualStack().Remove((HANDLE)_visual.Get());
       }
       m_controller->put_IsVisible(bVisible);
       DirectDeviceFactory::SingleInstance().Commit();
    }
    if (bVisible && !realVisible) {
        _rootVisual->AddVisual(_visual.Get(),TRUE,nullptr);
        if (!_nestedVisual) {
            ZwBaseGetGlobalData()->GetVisualStack().Push((HANDLE)_visual.Get());
        }
        m_controller->put_IsVisible(bVisible);
        DirectDeviceFactory::SingleInstance().Commit();
    }

    m_controller->get_IsVisible(&realVisible);
    json payload;
    payload["visible"] = bVisible;
    TauriEventBridge::EmitTo(this, "webviewVisibility", payload);
  }
  
}

void MsEdgeWebView2::PostWebMessage(const std::wstring& message)
{
  if (nullptr != m_webview2 && !message.empty())
  {
    OutputDebugString(message.c_str());
    OutputDebugString(_T("\n"));
    m_webview2->PostWebMessageAsJson(message.c_str());
  }
}

std::wstring MsEdgeWebView2::GetUrl()
{
  if (nullptr == m_webview2)
  {
    return std::wstring();
  }

  LPWSTR* source = nullptr;
  if (SUCCEEDED(m_webview2->get_Source(source)) && nullptr != (*source))
  {
    return std::wstring(*source);
  }

  return m_navigationUrl;
}

bool MsEdgeWebView2::SetParent(HWND parentWindow)
{
  if (nullptr != m_controller) {
    m_controller->put_ParentWindow(parentWindow);
    SetFocus(true);
    return true;
  }

  return false;
}

HWND MsEdgeWebView2::GetParentWindow()
{
  if (nullptr != _parentWindow)
  {
    return _parentWindow;
  }
  if (nullptr != m_controller)
  {
    HWND parent = nullptr;
    if (SUCCEEDED(m_controller->get_ParentWindow(&parent)))
    {
      return parent;
    }
  }
  return nullptr;
}

void MsEdgeWebView2::ExecuteJavascript(const std::wstring& jsCode)
{
  if (nullptr != m_webview2)
  {
    m_webview2->ExecuteScript(jsCode.c_str(), nullptr);
  }
}

void MsEdgeWebView2::CloseWebView()
{
  if (nullptr == m_controller)
  {
    return;
  }
  if (!_nestedVisual)
  {
    ZwBaseGetGlobalData()->GetVisualStack().Remove((HANDLE)_visual.Get());
  }
  m_msgRoute.OnUnifyWebViewInstanceDestroyed(GetGuid());
  for (auto it : m_sinks)
  {
    if (it != nullptr)
    {
      it->OnUnifyWebViewInstanceDestroyed(GetGuid());
    }
  }

  if (nullptr != m_controller)
  {
    m_controller->remove_AcceleratorKeyPressed(m_tokenPermissionRequested);
  }
  m_navigationUrl.clear();

  if (nullptr != m_webview2)
  {
    m_webview2->remove_WebResourceRequested(m_tokenWebResourceRequested);
    m_webview2->remove_NavigationCompleted(m_tokenNavigationCompleted);
    m_webview2->remove_NavigationStarting(m_tokenNavigationStarting);
    m_webview2->remove_WebMessageReceived(m_tokenWebMessageReceived);
    m_webview2->remove_PermissionRequested(m_tokenPermissionRequested);
    m_webview2->remove_DocumentTitleChanged(m_tokenDocumentTitleChanged);
  }
  m_controller = nullptr;
}

void MsEdgeWebView2::ReleaseWebView()
{
  // Unhook the WebView2 events, tell the listeners the instance is gone and drop the
  // controller; the visual and the interface pointers are ours to clear.
  CloseWebView();

  m_webview2               = nullptr;
  m_webView2_3             = nullptr;
  m_webView2_4             = nullptr;
  m_webView2_13            = nullptr;
  m_webView2_15            = nullptr;
  m_compositionController  = nullptr;
  m_compositionController3 = nullptr;
  _visual                  = nullptr;
  m_navigationUrl.clear();
  m_crashReloadCount = 0;
}

std::wstring MsEdgeWebView2::GetDocumentTitle()
{
  LPWSTR title = nullptr;
  if (nullptr != m_webview2)
  {
    m_webview2->get_DocumentTitle(&title);
  }
  return  std::wstring(title);
}

void MsEdgeWebView2::UpdateFavicon() {
    std::wstring url = GetUrl();
    if (url.empty())
        return;

    std::wstring faviconUrl;
    LPWSTR faviconUri = nullptr;
    if (SUCCEEDED(m_webView2_15->get_FaviconUri(&faviconUri))) {
        faviconUrl = faviconUri;
        CoTaskMemFree(faviconUri);
    }

    if (faviconUrl.empty())
    {
        // Extract origin (scheme + host) from URL
        // e.g., "https://www.example.com/page" -> origin="https://www.example.com"
        std::wstring::size_type schemeEnd = url.find(L"://");
        std::wstring::size_type pathStart = std::wstring::npos;
        if (schemeEnd != std::wstring::npos) {
            pathStart = url.find(L'/', schemeEnd + 3);
        }
        else {
            pathStart = url.find(L'/');
        }

        std::wstring origin = (pathStart != std::wstring::npos) ? url.substr(0, pathStart) : url;
        std::wstring host;
        if (schemeEnd != std::wstring::npos) {
            host = (pathStart != std::wstring::npos) ? url.substr(schemeEnd + 3, pathStart - schemeEnd - 3)
                                                     : url.substr(schemeEnd + 3);
        }
        else {
            host = origin;
        }

        faviconUrl = origin + L"/favicon.ico";
    }
    
    

    // Extract image format from favicon URL extension
    std::wstring imageFormat = L"ico";
    {
        std::wstring urlWithoutQuery = faviconUrl;
        size_t queryPos = urlWithoutQuery.find(L'?');
        if (queryPos != std::wstring::npos) {
            urlWithoutQuery = urlWithoutQuery.substr(0, queryPos);
        }
        size_t dotPos = urlWithoutQuery.find_last_of(L'.');
        if (dotPos != std::wstring::npos) {
            std::wstring ext = urlWithoutQuery.substr(dotPos + 1);
            // Convert to lowercase
            for (auto& ch : ext) ch = towlower(ch);
            if (!ext.empty()) {
                imageFormat = ext;
            }
        }
    }

    // Snapshot the shared archive on the calling thread: the worker must not
    // read m_zipArchive while a navigation may be replacing it.
    const auto archive = GetZipArchive();
    // The tasks below can outlive this object when the webview is destroyed
    // while the download is in flight; keep the liveness token with them and
    // re-check it before touching `this` on the UI thread.
    const std::shared_ptr<bool> alive = _alive;
    const std::wstring guid = GetGuid();
    TaskManager::Singleton().PostWorkerTask([faviconUrl, url, this, imageFormat, archive, alive, guid]() {
        // Prefer the favicon packed in the loaded zip archive.
        std::string zipData;
        {
            std::wstring zipUrl = faviconUrl;
            const std::wstring::size_type queryPos = zipUrl.find(L'?');
            if (queryPos != std::wstring::npos) {
                zipUrl = zipUrl.substr(0, queryPos);
            }

            std::wstring domain;
            std::wstring path;
            if (archive != nullptr && GetDomainPathFromURL(zipUrl, domain, path) && !path.empty()) {
                auto zipFile = archive->GetFile(w2utf(path));
                if (nullptr != zipFile && nullptr != zipFile->data() && zipFile->GetDataSize() > 0 &&
                    zipFile->GetDataSize() < 10 * 1024 * 1024) {
                    zipData.assign(reinterpret_cast<const char*>(zipFile->data().get()), zipFile->GetDataSize());
                }
            }
        }

        if (!zipData.empty()) {
            TaskManager::Singleton().PostUITask([zipData, this, imageFormat, alive]() {
                if (!alive || !*alive) {
                    return;
                }
                if (imageFormat == L"svg")
                {
                    std::string out;
                    base::Base64Encode(zipData, &out);
                    ConvertSvg2Png(out, 64, 64);
                }
                else
                {
                    OnFaviconReady(zipData);
                }
            });
            return;
        }

        std::wstring tempPath = GetTempsPath();
        tempPath += L"\\favicon_" ;
        tempPath += guid;
        tempPath += L"." + imageFormat;

        HRESULT hr = URLDownloadToFileW(nullptr, faviconUrl.c_str(), tempPath.c_str(), 0, nullptr);
        /*if (FAILED(hr)) {
            std::wstring fallbackUrl = L"https://favicon.run/favicon?domain=" + host + L"&sz=64";
            hr = URLDownloadToFileW(nullptr, fallbackUrl.c_str(), tempPath.c_str(), 0, nullptr);
        }*/
        if (SUCCEEDED(hr)) {
        TaskManager::Singleton().PostUITask([tempPath, this, imageFormat, alive](){
                if (!alive || !*alive) {
                    return;
                }
                HANDLE hFile = CreateFileW(tempPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hFile != INVALID_HANDLE_VALUE) {
                    DWORD fileSize = GetFileSize(hFile, nullptr);
                    if (fileSize > 0 && fileSize < 10 * 1024 * 1024) {
                        std::string buffer;
                        buffer.resize(fileSize);
                        DWORD bytesRead = 0;
                        if (ReadFile(hFile, buffer.data(), fileSize, &bytesRead, nullptr)) {
                            if (imageFormat == L"svg")
                            {
                                std::string out;
                                base::Base64Encode(buffer, &out);
                                ConvertSvg2Png(out,64,64);
                            }
                            else
                            {
                                OnFaviconReady(buffer);
                            }
                        }
                    }
                    CloseHandle(hFile);
                }
                DeleteFileW(tempPath.c_str());
            });
        }

       
            
    });
}


void MsEdgeWebView2::OnFaviconReady(const std::string& faviconData) {
    std::wstring url = GetUrl();
    for (auto it : m_sinks)
    {
        if (it != nullptr)
        {
            it->OnFaviconChanged(url, faviconData);
        }
    }
}


std::wstring MsEdgeWebView2::GetGuid()
{
  return m_guid;
}

void MsEdgeWebView2::RegisterSink(IWebViewInstSink* sink)
{
  if (nullptr == sink)
  {
    return;
  }
  const auto it = std::find(m_sinks.begin(), m_sinks.end(), sink);
  if (it == m_sinks.end())
  {
    m_sinks.push_back(sink);
  }
}

void MsEdgeWebView2::UnRegisterSink(IWebViewInstSink* sink)
{
  if (nullptr == sink)
  {
    return;
  }
  const auto it = std::find(m_sinks.begin(), m_sinks.end(), sink);
  if (it != m_sinks.end())
  {
    m_sinks.erase(it);
  }
}

bool MsEdgeWebView2::NavigateZipFile(const std::wstring& homeUrl, const std::wstring& baseUrl, const std::wstring& indexFileName)
{
  /*MemoryStream memStream;
  if (memStream.LoadFromFile(homeUrl.c_str()))
  {
    const std::shared_ptr<StreamReader> streamReader(StreamReader::CreateForData(memStream.GetBuffer(), memStream.GetSize()));
    m_zipArchive.Load(streamReader, "", true);
    m_zipFileBaseUrl = GetLocalBaseUrl(homeUrl);
    Navigate(baseUrl + indexFileName);
    return true;
  }*/
  
  return false;
}

bool MsEdgeWebView2::NavigateZipMemFile(void*buf, int len, const std::wstring& homeUrl, const std::wstring& indexFileName)
{
  if (nullptr != buf && len > 0)
  {
    // In-memory overrides are instance-local and must not touch the shared
    // bundle archive used by the other webviews.
    const std::shared_ptr<StreamReader> streamReader(StreamReader::CreateForData(buf, len));
    auto archive = std::make_shared<CZipArchive>();
    if (streamReader == nullptr || archive == nullptr || !archive->Load(streamReader, "", true)) {
      return false;
    }
    SetZipArchive(archive);
    Navigate(homeUrl + indexFileName);
    return true;
  }

  return false;
}

bool MsEdgeWebView2::IsWebViewCreated() 
{
  return nullptr != m_webview2;
}

intptr_t MsEdgeWebView2::OnGetFavIconData()
{
    for (auto it : m_sinks) {
        if (it != nullptr) {
           auto data = it->OnGetFavIconData();
           if (data != 0)
           {
               return data;
           }
        }
    }
  return 0;
}

void MsEdgeWebView2::LoadZipFile(const std::wstring& currentUrl,ICoreWebView2WebResourceRequestedEventArgs* args)
{
  std::wstring domain;
  std::wstring path;
  GetDomainPathFromURL(currentUrl, domain, path);
  std::vector<std::wstring> dest;
 
  if (path.empty()) {
      path = L"index.html";
  }
  else if (path.find(L'.') == std::wstring::npos)
  {
      path += L"/index.html";
  }

  Microsoft::WRL::ComPtr<IStream> content;
  const auto archive = GetZipArchive();
  auto file = (archive != nullptr) ? archive->GetFile(w2utf(path)) : nullptr;
  if (nullptr != file)
  {
    content.Attach(::SHCreateMemStream(file->data().get(), file->GetDataSize()));
  }

  if (nullptr == content)
  {
    // The page is missing from the loaded bundle: the exe and webapps.zip are
    // out of sync (a rebuilt app without a rebuilt web app bundle, or the other
    // way round). Answer with a readable 404; leaving the request unanswered
    // makes WebView2 fall through to the network and show a misleading
    // ERR_CONNECTION_REFUSED page.
    LOG(WARNING) << "webapp page missing from the loaded bundle: " << w2utf(path);
    const std::string body =
        "<!doctype html><meta charset=\"utf-8\">"
        "<body style=\"font:14px/1.6 system-ui;padding:24px;color:#ddd;background:#1c1c1f\">"
        "<p>The web app page is not in the loaded bundle:</p><pre>" + w2utf(path) + "</pre>"
        "<p>Rebuild the web app bundle (npm run build) and the app.</p>";
    Microsoft::WRL::ComPtr<IStream> missing;
    missing.Attach(::SHCreateMemStream(reinterpret_cast<const BYTE*>(body.data()),
                                       static_cast<UINT>(body.size())));
    Microsoft::WRL::ComPtr<ICoreWebView2WebResourceResponse> notFound;
    if (missing && SUCCEEDED(m_env->CreateWebResourceResponse(
                       missing.Get(), 404, L"Not Found",
                       L"Content-Type: text/html; charset=utf-8", &notFound)))
    {
      args->put_Response(notFound.Get());
    }
    return;
  }
  const std::wstring strResponseHeader = GetResponseHeaderByFileName(path);
  Microsoft::WRL::ComPtr<ICoreWebView2WebResourceResponse> response;
  if (SUCCEEDED(m_env->CreateWebResourceResponse(content.Get(), 200, _T("SUCCESS"), strResponseHeader.c_str(), &response)))
  {
    args->put_Response(response.Get());
  }
}

void MsEdgeWebView2::RegisterMessageHander(IWebViewMessageHander* hander)
{
  m_msgRoute.RegisterMessageHander(hander);
}

HRESULT MsEdgeWebView2::OnDownloadStarting(ICoreWebView2* sender, ICoreWebView2DownloadStartingEventArgs* args)
{
  if (nullptr != args)
  {
    Microsoft::WRL::ComPtr<ICoreWebView2DownloadOperation> download;
    HRESULT hr = args->get_DownloadOperation(&download);
    if (SUCCEEDED(hr))
    {
      //download->get_Uri(&uri);
      //downloadFileInfo.url = uri.get();
      download->add_StateChanged(Callback<ICoreWebView2StateChangedEventHandler>(
          this, &MsEdgeWebView2::OnDownloadStateChanged).Get(), nullptr);
      return S_OK;
    }
  }
  return S_OK;
}

HRESULT MsEdgeWebView2::OnDownloadStateChanged(ICoreWebView2DownloadOperation* sender, IUnknown* args)
{
  if (nullptr == sender)
  {
    return S_OK;
  }
  bool isSuccussful = false;
  COREWEBVIEW2_DOWNLOAD_STATE state;
  if (SUCCEEDED(sender->get_State(&state)))
  {
    switch (state)
    {
    case COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED:
      isSuccussful = true;
    case COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED:
    {
      LPWSTR uri = nullptr;
      sender->get_Uri(&uri);
      std::wstring currentUrl(uri);

      sender->get_ResultFilePath(&uri);
      std::wstring savePath(uri);

      for (auto it : m_sinks)
      {
        if (it != nullptr)
        {
          it->OnDownloadFinish(currentUrl, savePath, isSuccussful);
        }
      }
    }
    break;
    }
  }

  return S_OK;
}

void MsEdgeWebView2::DragEnter(void* dropInfo)
{
    if (m_compositionController3 && dropInfo)
    {
         auto info = (Win32DragDropParams*)dropInfo;
         ZwPoint point{ (long)info->pt_x, (long)info->pt_y };
         ::ScreenToClient(_parentWindow, &point);
         point.Offset(-_region.left, -_region.top);
         m_compositionController3->DragEnter((IDataObject*)info->pDataObj, info->grfKeyState, point, (DWORD*)info->pdwEffect);
    }
}

void MsEdgeWebView2::DragOver(void* dropInfo)
{
    if (m_compositionController3 && dropInfo)
    {
        auto info = (Win32DragDropParams *)dropInfo;
        ZwPoint point{(long)info->pt_x, (long)info->pt_y};
        ::ScreenToClient(_parentWindow, &point);
        point.Offset(-_region.left, -_region.top);
        m_compositionController3->DragOver(info->grfKeyState, point, (DWORD *)info->pdwEffect);
    }
}

void MsEdgeWebView2::DragLeave()
{
    if (m_compositionController3)
    {
         m_compositionController3->DragLeave();
    }
}

void MsEdgeWebView2::Drop(void* dropInfo)
{
    if (m_compositionController3 && dropInfo) {
        std::vector<std::wstring> filePaths;
        auto info     = (Win32DragDropParams *)dropInfo;
        auto pDataObj = (IDataObject *)info->pDataObj;
        FORMATETC fmt = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM stg;
        if (SUCCEEDED(pDataObj->GetData(&fmt, &stg))) {
            HDROP hDropCode = (HDROP)stg.hGlobal;
            auto fileCount  = DragQueryFile(hDropCode, 0xFFFFFFFF, NULL, 0);

            for (UINT i = 0; i < fileCount; ++i) {
                wchar_t filePath[MAX_PATH * 2];
                DragQueryFile(hDropCode, i, filePath, MAX_PATH * 2);
                filePaths.push_back(filePath);
            }
        }

        ZwPoint point{(long)info->pt_x, (long)info->pt_y};
        ::ScreenToClient(_parentWindow, &point);
        point.Offset(-_region.left, -_region.top);
        m_compositionController3->Drop((IDataObject *)info->pDataObj, info->grfKeyState, point,
            (DWORD *)info->pdwEffect);

        if (!filePaths.empty())
        {
            for (auto it : m_sinks) {
                if (it != nullptr) {
                    if (it->OnDropFiles(L"FilesDropped", filePaths)) {
                        break;
                    }
                }
            }
        }
    }
}

void MsEdgeWebView2::EndFocus() 
{
    if (m_controller)
    {
        m_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
}
void MsEdgeWebView2::ConvertSvg2Png(const std::string &svgBase64, int width, int height)
{
    std::string script = R"(
(async function(){

const svgBase64 = ")" + svgBase64
                         + R"(";

const targetWidth = )" + std::to_string(width)
                         + R"(;
const targetHeight = )" + std::to_string(height)
                         + R"(;


function base64ToBlob(base64)
{
    const binary = atob(base64);

    const bytes =
        new Uint8Array(binary.length);

    for(let i = 0; i < binary.length; i++)
    {
        bytes[i] = binary.charCodeAt(i);
    }

    return new Blob(
        [bytes],
        {
            type:"image/svg+xml"
        });
}


function blobToBase64(blob)
{
    return new Promise(resolve =>
    {
        const reader = new FileReader();

        reader.onloadend = () =>
        {
            resolve(
                reader.result.split(",")[1]
            );
        };

        reader.readAsDataURL(blob);
    });
}


const svgBlob =
    base64ToBlob(svgBase64);


const url =
    URL.createObjectURL(svgBlob);


const img =
    new Image();


img.onload = async function()
{
    const canvas =
        document.createElement("canvas");


    canvas.width = targetWidth;
    canvas.height = targetHeight;


    const ctx =
        canvas.getContext("2d");


    ctx.clearRect(
        0,
        0,
        targetWidth,
        targetHeight);


    ctx.drawImage(
        img,
        0,
        0,
        targetWidth,
        targetHeight);


    canvas.toBlob(
        async function(blob)
        {
            const png =
                await blobToBase64(blob);


            chrome.webview.postMessage(
                "Svg2Png_Result:" + png
            );


            URL.revokeObjectURL(url);

        },
        "image/png"
    );
};


img.onerror = function()
{
    chrome.webview.postMessage(
        "ERROR:SVG_LOAD_FAILED"
    );
};


img.src = url;


})();
)";
    ExecuteJavascript(ZW_UTF2W(script));
}
