#include "pch.h"
#include "TaskbarJumpList.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <propidl.h>
#include <propkey.h>
#include <wrl/client.h>
#include "PrettyUtils/ui/directx/DirectDeviceFactory.h"
#include <fstream>
#include <memory>
#include <vector>

#pragma comment(lib, "uuid.lib")  // CLSID_DestinationList and friends

namespace {

using Microsoft::WRL::ComPtr;

struct TaskDefinition {
    const wchar_t* id;        // --task=<id>
    int            label_id;  // PrettyRes string id
};

// shell32.dll stock icon 27 is the "power off" button.
constexpr int kExitIconIndex = 27;

// The order here is the order shown in the jump list.
constexpr TaskDefinition kTasks[] = {
    { kTaskExit, PR_STR_MENU_FILE_EXIT },
};

// Jump list tasks are named through the shell link's property store; IShellLink
// itself has no title.
bool SetTaskTitle(IShellLinkW* link, const std::wstring& title)
{
    ComPtr<IPropertyStore> store;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(store.GetAddressOf())))) {
        return false;
    }

    PROPVARIANT value;
    ::PropVariantInit(&value);
    value.vt = VT_LPWSTR;
    if (FAILED(::SHStrDupW(title.c_str(), &value.pwszVal))) {
        return false;
    }
    const HRESULT hr = store->SetValue(PKEY_Title, value);
    ::PropVariantClear(&value);
    if (FAILED(hr)) {
        return false;
    }
    return SUCCEEDED(store->Commit());
}

// The exit task icon is drawn from the Segoe icon font so it matches the menu
// glyphs instead of the old colored shell32 power button. Theme-specific file
// names keep the shell from reusing a cached icon after a theme switch.
constexpr int kExitIconSizes[] = {16, 24, 32, 48};

bool SystemUsesLightTheme()
{
    DWORD light = 1;
    DWORD size  = sizeof(light);
    HKEY key    = nullptr;
    if (ERROR_SUCCESS == ::RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_QUERY_VALUE, &key)) {
        ::RegQueryValueExW(key, L"SystemUsesLightTheme", nullptr, nullptr,
                           reinterpret_cast<LPBYTE>(&light), &size);
        ::RegCloseKey(key);
    }
    return 0 != light;
}

bool HasFontFamily(IDWriteFactory* factory, const wchar_t* name)
{
    ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(factory->GetSystemFontCollection(fonts.GetAddressOf()))) {
        return false;
    }
    UINT index = 0;
    BOOL exists = FALSE;
    return SUCCEEDED(fonts->FindFamilyName(name, &index, &exists)) && exists;
}

bool EncodePng(IWICImagingFactory* wic, IWICBitmap* bitmap, int size, std::vector<BYTE>& png)
{
    ComPtr<IWICFormatConverter> converted;
    HRESULT hr = wic->CreateFormatConverter(converted.GetAddressOf());
    if (FAILED(hr) || nullptr == converted) {
        return false;
    }
    hr = converted->Initialize(bitmap, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        return false;
    }

    ComPtr<IWICBitmapEncoder> encoder;
    hr = wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf());
    if (FAILED(hr) || nullptr == encoder) {
        return false;
    }
    ComPtr<IStream> stream;
    if (FAILED(::CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf()))) {
        return false;
    }
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr)) || nullptr == frame) {
        return false;
    }
    if (FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(static_cast<UINT>(size), static_cast<UINT>(size)))) {
        return false;
    }
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format)) || FAILED(frame->WriteSource(converted.Get(), nullptr)) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }

    STATSTG stat = {};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) {
        return false;
    }
    png.resize(static_cast<size_t>(stat.cbSize.QuadPart));
    LARGE_INTEGER zero = {};
    if (FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr))) {
        return false;
    }
    ULONG read = 0;
    if (FAILED(stream->Read(png.data(), static_cast<ULONG>(png.size()), &read)) ||
        read != png.size()) {
        return false;
    }
    return true;
}

bool RenderGlyphPng(int size, bool light, std::vector<BYTE>& png)
{
    DirectDeviceFactory& devices = DirectDeviceFactory::SingleInstance();
    ComPtr<ID2D1Factory2> d2dFactory = devices.GetD2dFactory();
    ComPtr<IDWriteFactory> dwrite = devices.GetDWriteFactory();
    ComPtr<IWICImagingFactory> wic = devices.GetWICImagingFactory();
    if (nullptr == d2dFactory || nullptr == dwrite || nullptr == wic) {
        return false;
    }

    // Fluent Icons is the Windows 11 set; MDL2 is its Windows 10 predecessor.
    const wchar_t* family = nullptr;
    if (HasFontFamily(dwrite.Get(), L"Segoe Fluent Icons")) {
        family = L"Segoe Fluent Icons";
    }
    else if (HasFontFamily(dwrite.Get(), L"Segoe MDL2 Assets")) {
        family = L"Segoe MDL2 Assets";
    }
    if (nullptr == family) {
        return false;
    }

    ComPtr<IDWriteTextFormat> format;
    HRESULT hr = dwrite->CreateTextFormat(family, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          static_cast<FLOAT>(size) * 0.80f, L"",
                                          format.GetAddressOf());
    if (FAILED(hr) || nullptr == format) {
        return false;
    }
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    ComPtr<IWICBitmap> bitmap;
    hr = wic->CreateBitmap(static_cast<UINT>(size), static_cast<UINT>(size),
                           GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                           bitmap.GetAddressOf());
    if (FAILED(hr) || nullptr == bitmap) {
        return false;
    }

    ComPtr<ID2D1RenderTarget> target;
    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    hr = d2dFactory->CreateWicBitmapRenderTarget(bitmap.Get(), &props, target.GetAddressOf());
    if (FAILED(hr) || nullptr == target) {
        return false;
    }

    target->BeginDraw();
    target->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    const float channel = light ? (0x20 / 255.0f) : (0xF2 / 255.0f);
    ComPtr<ID2D1SolidColorBrush> brush;
    if (SUCCEEDED(target->CreateSolidColorBrush(D2D1::ColorF(channel, channel, channel, 1.0f),
                                                brush.GetAddressOf())) && nullptr != brush) {
        const wchar_t glyph[] = L"\uE7E8";  // PowerButton
        target->DrawText(glyph, 1, format.Get(),
                         D2D1::RectF(0.0f, 0.0f, static_cast<float>(size), static_cast<float>(size)),
                         brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
    }
    hr = target->EndDraw();
    if (FAILED(hr)) {
        return false;
    }

    return EncodePng(wic.Get(), bitmap.Get(), size, png);
}

#pragma pack(push, 1)
struct IconDirHeader {
    WORD reserved;
    WORD type;
    WORD count;
};
struct IconDirEntry {
    BYTE  width;
    BYTE  height;
    BYTE  colorCount;
    BYTE  reserved;
    WORD  planes;
    WORD  bitCount;
    DWORD bytesInRes;
    DWORD imageOffset;
};
#pragma pack(pop)

bool WriteIcoFile(const std::wstring& path, const std::vector<std::vector<BYTE>>& images)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }

    IconDirHeader header = {0, 1, static_cast<WORD>(images.size())};
    file.write(reinterpret_cast<const char*>(&header), sizeof(header));

    DWORD offset = static_cast<DWORD>(sizeof(header) + sizeof(IconDirEntry) * images.size());
    for (size_t i = 0; i < images.size(); ++i) {
        const int size = kExitIconSizes[i];
        IconDirEntry entry = {};
        entry.width        = static_cast<BYTE>(size >= 256 ? 0 : size);
        entry.height       = entry.width;
        entry.planes       = 1;
        entry.bitCount     = 32;
        entry.bytesInRes   = static_cast<DWORD>(images[i].size());
        entry.imageOffset  = offset;
        offset += entry.bytesInRes;
        file.write(reinterpret_cast<const char*>(&entry), sizeof(entry));
    }
    for (const auto& image : images) {
        file.write(reinterpret_cast<const char*>(image.data()),
                   static_cast<std::streamsize>(image.size()));
    }
    return file.good();
}

// Writes the theme's exit icon next to the app's cache and returns its path.
bool WriteExitIcon(std::wstring& iconPath)
{
    const bool         light  = SystemUsesLightTheme();
    const std::wstring folder = GetAppDataFolderSubPath(L"cache", true);
    if (folder.empty()) {
        return false;
    }
    const std::wstring path =
        folder + (light ? L"\\task_exit_light.ico" : L"\\task_exit_dark.ico");

    std::vector<std::vector<BYTE>> images;
    images.reserve(_countof(kExitIconSizes));
    for (int size : kExitIconSizes) {
        std::vector<BYTE> png;
        if (!RenderGlyphPng(size, light, png)) {
            LOG(WARNING) << "JumpList: cannot render the exit icon";
            return false;
        }
        images.push_back(std::move(png));
    }

    if (!WriteIcoFile(path, images)) {
        LOG(WARNING) << "JumpList: cannot write the exit icon: " << ZW_W2UTF(path);
        return false;
    }
    iconPath = path;
    return true;
}

} // namespace

bool InstallTaskbarJumpList()
{
    wchar_t exePath[MAX_PATH] = {};
    if (0 == ::GetModuleFileNameW(nullptr, exePath, _countof(exePath))) {
        LOG(ERROR) << "JumpList: GetModuleFileName failed, error=" << ::GetLastError();
        return false;
    }

    ComPtr<ICustomDestinationList> list;
    HRESULT hr = ::CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(list.GetAddressOf()));
    if (FAILED(hr)) {
        LOG(WARNING) << "JumpList: CoCreateInstance(DestinationList) failed, hr=" << hr;
        return false;
    }

    // No SetAppID on purpose: the implicit AUMID (derived from the exe path)
    // matches the shortcut the installer creates, so the tasks belong to the
    // button the user pinned instead of a second group.
    UINT minSlots = 0;
    ComPtr<IObjectArray> removed;
    hr = list->BeginList(&minSlots, IID_PPV_ARGS(removed.GetAddressOf()));
    if (FAILED(hr)) {
        LOG(WARNING) << "JumpList: BeginList failed, hr=" << hr;
        return false;
    }

    ComPtr<IObjectCollection> collection;
    hr = ::CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER,
                            IID_PPV_ARGS(collection.GetAddressOf()));
    if (FAILED(hr)) {
        LOG(WARNING) << "JumpList: CoCreateInstance(EnumerableObjectCollection) failed, hr=" << hr;
        return false;
    }

    const std::wstring exe(exePath);
    // The exit task shows the same power glyph as the app's menus. The shell's
    // stock icon and then the app icon cover a failed generation.
    std::wstring iconPath;
    int iconIndex = 0;
    if (!WriteExitIcon(iconPath)) {
        wchar_t systemDir[MAX_PATH] = {};
        if (0 != ::GetSystemDirectoryW(systemDir, _countof(systemDir))) {
            iconPath  = std::wstring(systemDir) + L"\\shell32.dll";
            iconIndex = kExitIconIndex;
        }
        else {
            iconPath = exe;
        }
    }

    for (const auto& task : kTasks) {
        const std::wstring label = ZW_UTF2W(PR_STR(task.label_id));
        if (label.empty()) {
            continue;
        }

        ComPtr<IShellLinkW> link;
        hr = ::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(link.GetAddressOf()));
        if (FAILED(hr)) {
            LOG(WARNING) << "JumpList: CoCreateInstance(ShellLink) failed, hr=" << hr;
            break;
        }

        link->SetPath(exe.c_str());
        const std::wstring arguments = std::wstring(L"--task=") + task.id;
        link->SetArguments(arguments.c_str());
        link->SetDescription(label.c_str());
        link->SetIconLocation(iconPath.c_str(), iconIndex);

        if (!SetTaskTitle(link.Get(), label)) {
            LOG(WARNING) << "JumpList: cannot set the title of task " << task.id;
            continue;
        }
        collection->AddObject(link.Get());
    }

    ComPtr<IObjectArray> tasks;
    hr = collection.As(&tasks);
    if (FAILED(hr)) {
        LOG(WARNING) << "JumpList: cannot read the task collection, hr=" << hr;
        return false;
    }

    hr = list->AddUserTasks(tasks.Get());
    if (FAILED(hr)) {
        LOG(WARNING) << "JumpList: AddUserTasks failed, hr=" << hr;
        return false;
    }
    hr = list->CommitList();
    if (FAILED(hr)) {
        LOG(WARNING) << "JumpList: CommitList failed, hr=" << hr;
        return false;
    }
    return true;
}
