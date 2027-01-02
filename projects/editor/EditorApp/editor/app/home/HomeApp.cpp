#include "stdafx.h"
#define JSON_USE_IMPLICIT_CONVERSIONS 0
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <string_view>
#include <utility>
#include "nlohmann/json.hpp"
#include <infra/base64.hpp>
#include "PrettyUtils/base/io/PrettyUtilsDb.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"
#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/PrettyRes.h"
#include "../explorer/FileIconCache.h"
#include "../apps/web/WebAppMsgHander.h"
#include "HomeRecent.h"
#include "HomeApp.h"

namespace editor_app {
namespace {

using pretty_theme::ColorId;
using pretty_theme::kGlobalStyle;
using json = nlohmann::json;

color ThemeColor(ColorId id)
{
    return FromColor(pretty_theme::ThemeManager::Instance().GetStyle(kGlobalStyle).Get(id));
}

std::string Bilingual(std::wstring_view zh, std::wstring_view en)
{
    return PrettyRes_GetLanguage() == PRETTYRES_LANG_ZH
               ? ZW_W2UTF(std::wstring(zh))
               : ZW_W2UTF(std::wstring(en));
}

// A glyph or symbol that is language-neutral. Goes through a wide literal because the
// callers pass it around as UTF-8 (converted by ZW_W2UTF).
std::string Utf8(std::wstring_view text)
{
    return ZW_W2UTF(std::wstring(text));
}

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string Trim(std::string s)
{
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::vector<std::string> SplitWords(const std::string& text)
{
    std::vector<std::string> words;
    std::string word;
    for (unsigned char c : text) {
        if (std::isspace(c)) {
            if (!word.empty()) {
                words.push_back(word);
                word.clear();
            }
        } else {
            word.push_back(static_cast<char>(c));
        }
    }
    if (!word.empty()) {
        words.push_back(word);
    }
    return words;
}

const char kWebOrigin[] = "https://prettytext.localhost";
const char kStateKey[]  = "home.nova.state";
const int  kMaxRecent   = 10;

// The grids live inside a scroll viewport. Nothing in the framework clips a
// child to a parent's rect (draw_tree() only tests ctx.rc, which is the whole
// layer), so the viewport publishes its rect here and the owners of the cells
// clip themselves to it. Without that, content scrolled past the top would
// paint over the header.
rect g_scroll_clip{ 0.0, 0.0, 0.0, 0.0 };
bool g_scroll_clip_on = false;

bool HomeInClip(const rect& r)
{
    if (!g_scroll_clip_on) {
        return true;
    }
    return r.left < g_scroll_clip.right && r.right > g_scroll_clip.left &&
           r.top < g_scroll_clip.bottom && r.bottom > g_scroll_clip.top;
}

bool InRect(const rect& r, const point& p)
{
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

// view::scroll() hands the wheel to the deepest hit element only and does not
// bubble it, so every Home cell forwards it to the viewport through this hook.
std::function<bool(double)> g_scroll_wheel;

// Tile context-menu command ids. They must be compile-time constants: the click
// handler is a lambda, and a captured local would not be usable in a case label.
enum HomeTileMenuCmd : int64_t {
    kTileMenuOpen   = 1,
    kTileMenuPin    = 2,
    kTileMenuHide   = 3,
    kTileMenuRemove = 4,
    // The terminal drop-down numbers its rows from here, one id per directory.
    kDirMenuBase    = 1000,
};

color Rgba(uint8_t r, uint8_t g, uint8_t b)
{
    return rgba(r, g, b, 255);
}

bool HasPrefix(const std::string& text, const char* prefix)
{
    const size_t n = std::char_traits<char>::length(prefix);
    return text.size() >= n && 0 == text.compare(0, n, prefix);
}

// Recent-row ids are prefixed ("tile:", "web:", "cmd:") so they never collide
// with the plain ids of the catalog, and so a tile can tell which grid it came
// from without a second field.
bool IsRecentKey(const std::string& id)
{
    return HasPrefix(id, "tile:") || HasPrefix(id, "web:") || HasPrefix(id, "cmd:");
}

// The catalog id behind a recent tile key (pin/hide always work on those).
std::string RawTileId(const std::string& id)
{
    return HasPrefix(id, "tile:") ? id.substr(5) : id;
}

// The middle-dot separator.
std::string Sep()
{
    return Utf8(L" · ");
}

// Move i forward to the next UTF-8 boundary, so a truncated string never ends
// in the middle of a code point.
size_t Utf8Align(const std::string& s, size_t i)
{
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) {
        ++i;
    }
    return i;
}

std::string EllipsizePath(const std::string& path, size_t max_chars)
{
    if (path.size() <= max_chars) {
        return path;
    }
    const size_t keep = max_chars > 3 ? max_chars - 3 : max_chars;
    return "..." + path.substr(Utf8Align(path, path.size() - keep));
}

// Rows the terminal caret lists: one per distinct (folder, captured command).
// A tab closed at its prompt left a record with no command; those rows only
// reopen the folder, so identical ones collapse instead of repeating. The
// editor's current folder is skipped there: the tile body already opens a
// terminal in it, so a plain row for it would only repeat that action.
std::vector<std::pair<std::string, std::string>> CmdSessionRows(const HomeTileDef& def)
{
    std::vector<std::pair<std::string, std::string>> rows;
    rows.reserve(def.dirs.size());
    for (size_t i = 0; i < def.dirs.size(); ++i) {
        const std::string command = i < def.dir_restore_commands.size()
            ? def.dir_restore_commands[i]
            : std::string();
        if (def.dirs[i].empty() && command.empty()) {
            continue;
        }
        const std::pair<std::string, std::string> row(def.dirs[i], command);
        if (std::find(rows.begin(), rows.end(), row) == rows.end()) {
            rows.push_back(row);
        }
    }
    return rows;
}

std::string HostOf(const std::string& url)
{
    const size_t scheme = url.find("://");
    const size_t begin  = (std::string::npos == scheme) ? 0 : scheme + 3;
    const size_t slash  = url.find('/', begin);
    std::string host = url.substr(begin, (std::string::npos == slash) ? std::string::npos
                                                                      : slash - begin);
    return host.empty() ? url : host;
}

// Accents for the entries that have no catalog colour of their own: one per
// shell, so three terminals stay distinguishable in the Recent row.
color AccentForShell(int index)
{
    switch (index) {
    case 0:  return Rgba(100, 116, 139);  // cmd: mid slate, so its dark icon shows
    case 1:  return Rgba(37, 99, 235);    // pwsh
    case 2:  return Rgba(249, 115, 22);   // git bash
    default: return Rgba(71, 85, 105);
    }
}

// Stable colour per site: the same host always gets the same tile, and the
// palette is dark enough for the white favicon to sit on.
color AccentForHost(const std::string& host)
{
    uint32_t hash = 2166136261u;
    for (unsigned char c : host) {
        hash = (hash ^ c) * 16777619u;
    }
    switch (hash % 6u) {
    case 0:  return Rgba(37, 99, 235);
    case 1:  return Rgba(124, 58, 237);
    case 2:  return Rgba(13, 148, 136);
    case 3:  return Rgba(219, 39, 119);
    case 4:  return Rgba(217, 119, 6);
    default: return Rgba(71, 85, 105);
    }
}

// Every tile now takes its mark from the bundled icon font
// (PrettyRes/font/elements_basic.ttf, code point table in
// elements/support/icon_ids.hpp). The one exception is the Windows Task Manager
// tile: the font has no activity-trace glyph, so it is painted here with canvas
// primitives in the same flat silhouette the font uses, which keeps both
// sources visually identical on a tile.
void DrawVectorIcon(canvas& cnv, HomeIconKind kind, const rect& box)
{
    if (kind != HomeIconKind::pulse) {
        return;
    }
    const double cx = (box.left + box.right) * 0.5;
    const double cy = (box.top + box.bottom) * 0.5;
    // Authored in a 44x44 design box, the footprint a 24px font glyph takes on a
    // full card; compact tiles scale it down.
    const double s  = std::min(box.width(), box.height()) / 44.0;
    const auto   P  = [&](double x, double y) { return point{ cx + x * s, cy + y * s }; };

    // Activity trace, the usual "task manager" mark.
    const point trace[6] = { P(-13.0, 0.0), P(-6.0, 0.0), P(-2.5, -9.0),
                             P(2.5, 9.0), P(6.0, 0.0), P(13.0, 0.0) };
    cnv.SetColor(rgba(255, 255, 255, 255));
    cnv.SetLineWidth(2.6f);
    for (int i = 1; i < 6; ++i) {
        cnv.DrawLine(trace[i - 1], trace[i]);
    }
    cnv.SetLineWidth(1.f);
}

void DrawTileGlyph(canvas& cnv, const HomeTileDef& def, const rect& box, float glyph_size)
{
    if (def.icon == HomeIconKind::none) {
        cnv.DrawFontIcon(def.glyph, box, glyph_size);
        return;
    }
    DrawVectorIcon(cnv, def.icon, box);
}

std::vector<HomeTileDef> BuildCatalog()
{
    const bool zh = PrettyRes_GetLanguage() == PRETTYRES_LANG_ZH;
    const auto name = [zh](std::wstring_view a, std::wstring_view b) {
        return zh ? ZW_W2UTF(std::wstring(a)) : ZW_W2UTF(std::wstring(b));
    };
    std::vector<HomeTileDef> tiles;
    tiles.push_back({ "taskmanager", name(L"任务管理器", L"task manager"), name(L"系统", L"system"),
                      std::string(kWebOrigin) + "/taskmanager", "",
                      { "task manager", "taskmgr", Utf8(L"任务"), Utf8(L"管理器"), "scheduler", Utf8(L"进程") },
                      icons::web_taskMgr, Rgba(239, 68, 68) });
    tiles.push_back({ "settings", name(L"设置", L"settings"), name(L"系统", L"system"),
                      std::string(kWebOrigin) + "/settings", "",
                      { "settings", "preference", "option", Utf8(L"设置"), Utf8(L"配置") },
                      icons::cog, Rgba(100, 116, 139) });
    tiles.push_back({ "reader", name(L"阅读器", L"reader"), name(L"工具", L"tool"),
                      std::string(kWebOrigin) + "/reader", "",
                      { "reader", "read", "doc", Utf8(L"阅读"), Utf8(L"文档") },
                      icons::reader, Rgba(99, 102, 241) });
    tiles.push_back({ "imageviewer", name(L"图片查看器", L"image viewer"), name(L"工具", L"tool"),
                      std::string(kWebOrigin) + "/imageviewer", "",
                      { "image", "viewer", "picture", "photo", Utf8(L"图片"), Utf8(L"查看") },
                      icons::picture, Rgba(14, 165, 233) });
    tiles.push_back({ "gifrecorder", name(L"GIF 录制", L"gif recorder"), name(L"工具", L"tool"),
                      std::string(kWebOrigin) + "/gifrecorder", "",
                      { "gif", "recorder", "screen", Utf8(L"录制"), Utf8(L"录屏") },
                      icons::gif_recorder, Rgba(236, 72, 153) });
    tiles.push_back({ "fileunlock", name(L"文件解锁", L"file unlock"), name(L"工具", L"tool"),
                      std::string(kWebOrigin) + "/fileunlock", "",
                      { "file", "unlock", "handle", Utf8(L"解锁"), Utf8(L"占用") },
                      icons::lock_open, Rgba(224, 166, 60) });
    tiles.push_back({ "diskcleanup", name(L"磁盘清理", L"disk cleanup"), name(L"工具", L"tool"),
                      std::string(kWebOrigin) + "/diskcleanup", "",
                      { "disk", "cleanup", "clean", "temp", "cache", "storage", Utf8(L"磁盘"), Utf8(L"清理"), Utf8(L"空间") },
                      icons::trash, Rgba(234, 88, 12) });
    tiles.push_back({ "calendar", name(L"日历", L"calendar"), name(L"工具", L"tool"),
                      std::string(kWebOrigin) + "/calendar", "",
                      { "calendar", "date", "schedule", Utf8(L"日历") },
                      icons::calender, Rgba(124, 58, 237) });
    tiles.push_back({ "screenshot", name(L"屏幕截图", L"screen capture"), name(L"工具", L"tool"),
                      "", "",
                      { "screen", "capture", "screenshot", Utf8(L"截图"), Utf8(L"屏幕截图") },
                      icons::screen_cut, Rgba(14, 165, 233), HomeIconKind::none, "PrettyScreenShot.exe" });
    tiles.push_back({ "colorpicker", name(L"取色", L"color picker"), name(L"工具", L"tool"),
                      "", "",
                      { "color", "picker", Utf8(L"取色"), Utf8(L"取色器") },
                      icons::color_picker, Rgba(236, 72, 153), HomeIconKind::none, "PrettyColorPicker.exe" });
    tiles.push_back({ "explorer", name(L"我的电脑", L"my computer"), name(L"工具", L"tool"),
                      "", "",
                      { "explorer", "computer", "my computer", "file manager", Utf8(L"我的电脑"), Utf8(L"文件") },
                      icons::my_computer, Rgba(59, 130, 246) });
    tiles.back().app_type = EditorAppType_Explorer;
    tiles.push_back({ "cmd-env", name(L"环境变量", L"Env variables"), name(L"快捷方式", L"Shortcut"),
                      "", "env_vars",
                      { "env", "environment", "variables", "path", Utf8(L"环境变量") },
                      icons::env_var, Rgba(14, 165, 233) });
    tiles.push_back({ "cmd-event", name(L"事件查看器", L"Event Viewer"), name(L"快捷方式", L"Shortcut"),
                      "", "event_viewer",
                      { "event", "viewer", "logs", Utf8(L"事件"), Utf8(L"日志") },
                      icons::file, Rgba(245, 158, 11) });
    tiles.push_back({ "cmd-taskmgr", name(L"系统任务管理器", L"Windows Task Manager"), name(L"快捷方式", L"Shortcut"),
                      "", "task_manager",
                      { "task manager", "taskmgr", "process", Utf8(L"任务管理器") },
                      icons::Working, Rgba(239, 68, 68), HomeIconKind::pulse });
    return tiles;
}

bool IsCommand(const HomeTileDef& def)
{
    return !def.setting.empty();
}

bool LaunchSiblingTool(const std::string& exeName)
{
    wchar_t modulePath[MAX_PATH] = {};
    if (::GetModuleFileNameW(nullptr, modulePath, MAX_PATH) == 0) {
        LOG(ERROR) << "[HomeApp] GetModuleFileNameW failed, error=" << ::GetLastError();
        return false;
    }
    std::wstring dir(modulePath);
    const size_t pos = dir.find_last_of(L"\\/");
    dir = (pos != std::wstring::npos) ? dir.substr(0, pos + 1) : std::wstring();
    const std::wstring tool = dir + ZW_UTF2W(exeName);
    const intptr_t result = reinterpret_cast<intptr_t>(::ShellExecuteW(
        nullptr, L"open", tool.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL));
    if (result <= 32) {
        LOG(ERROR) << "[HomeApp] failed to launch " << exeName
                   << ", ShellExecute error " << result;
        return false;
    }
    return true;
}

bool RunQuickCommand(const std::string& setting)
{
    intptr_t result = 0;
    if (setting == "env_vars") {
        result = reinterpret_cast<intptr_t>(::ShellExecuteA(nullptr, "open", "rundll32.exe",
                                                            "sysdm.cpl,EditEnvironmentVariables", nullptr,
                                                            SW_SHOWNORMAL));
    } else if (setting == "event_viewer") {
        result = reinterpret_cast<intptr_t>(::ShellExecuteA(nullptr, "open", "eventvwr", nullptr,
                                                            nullptr, SW_SHOWNORMAL));
    } else if (setting == "task_manager") {
        result = reinterpret_cast<intptr_t>(::ShellExecuteA(nullptr, "open", "taskmgr", nullptr,
                                                            nullptr, SW_SHOWNORMAL));
    } else {
        LOG(WARNING) << "[HomeApp] unknown quick command: " << setting;
        return false;
    }
    if (result <= 32) {
        LOG(ERROR) << "[HomeApp] failed to run quick command " << setting
                   << ", ShellExecute error " << result;
        return false;
    }
    return true;
}

class HomeText : public element
{
public:
    explicit HomeText(std::string text, float size, ColorId color,
                      int alignment = align::left | align::middle)
        : _text(std::move(text)), _size(size), _color(color), _align(alignment)
    {
        height(size + 8.f);
    }

    void SetText(std::string text) { _text = std::move(text); }
    void SetColor(ColorId color) { _color = color; }
    void SetOnClick(std::function<void()> fn) { _on_click = std::move(fn); }

    // Section headers scroll with the grids, so they have to clip and to stop
    // taking clicks once they are outside the viewport.
    void ClipToViewport(bool on) { _clip_scroll = on; }

    int mouse_interact() const override
    {
        if (!_on_click || (_clip_scroll && !HomeInClip(_region))) {
            return 0;
        }
        return mouse_click;
    }

    bool scroll(context const&, point dir, point) override
    {
        return g_scroll_wheel ? g_scroll_wheel(dir.y) : false;
    }

    bool cursor(context const& ctx, point p, cursor_tracking status, cursor_type& cursorType) override
    {
        _hover = _on_click && status != cursor_tracking::leaving;
        return element::cursor(ctx, p, status, cursorType);
    }

    bool click(context const& ctx, mouse_button btn) override
    {
        if (_on_click && btn.down && btn.state == mouse_button::left) {
            _on_click();
            return true;
        }
        return false;
    }

    void draw(context const& ctx) override
    {
        if (_clip_scroll && !HomeInClip(_region)) {
            return;
        }
        auto state = ctx.canvas.new_state();
        if (_clip_scroll) {
            ctx.canvas.ClipRect(g_scroll_clip);
        }
        ctx.canvas.ClipRect(_region);
        ctx.canvas.SetColor(ThemeColor(_hover ? ColorId::Accent : _color));
        ctx.canvas.SetFontSize(_size);
        ctx.canvas.FillText(_text.c_str(), _region, _align);
    }

private:
    std::string            _text;
    float                  _size;
    ColorId                _color;
    int                    _align;
    bool                   _hover = false;
    bool                   _clip_scroll = false;
    std::function<void()>  _on_click;
};

// PNGs compiled into PrettyRes.dll, decoded once on first paint. `scale` is the
// value pixmap() encodes as 96/scale dpi: 2x artwork (192 px drawn at 96 DIP)
// therefore passes 0.5f, and src/dest rects stay in DIPs.
class HomePngResource
{
public:
    HomePngResource(int id, float scale) : _id(id), _scale(scale) {}

    void Draw(canvas& cnv, const rect& dest)
    {
        const point size = Ensure();
        if (size.x > 0.f && size.y > 0.f) {
            cnv.DrawImage(*_pm, { 0.0, 0.0, size.x, size.y }, dest);
        }
    }

    point Size() { return Ensure(); }

    // Fit inside `box` without distorting the artwork, centred in the box.
    void DrawContain(canvas& cnv, const rect& box)
    {
        const point size = Ensure();
        if (size.x <= 0.f || size.y <= 0.f) {
            return;
        }
        const double k = std::min(box.width() / size.x, box.height() / size.y);
        const double w = size.x * k;
        const double h = size.y * k;
        const double cx = (box.left + box.right) * 0.5;
        const double cy = (box.top + box.bottom) * 0.5;
        cnv.DrawImage(*_pm, { 0.0, 0.0, size.x, size.y },
                      { cx - w * 0.5, cy - h * 0.5, cx + w * 0.5, cy + h * 0.5 });
    }

private:
    point Ensure()
    {
        if (!_tried) {
            _tried = true;
            void* data  = nullptr;
            int   bytes = 0;
            if (PrettyRes_GetRes(_id, L"PNG", data, bytes) &&
                nullptr != data && bytes > 0) {
                try {
                    _pm = std::make_unique<pixmap>(
                        data, static_cast<std::size_t>(bytes), _scale);
                } catch (...) {
                    _pm.reset();
                }
            }
        }
        return nullptr != _pm ? _pm->size() : point{ 0.f, 0.f };
    }

    int                     _id;
    float                   _scale;
    bool                    _tried = false;
    std::unique_ptr<pixmap> _pm;
};

// Mascot and name share one line. The name is a PNG per language because this
// canvas has a single fixed-size text format (SetFontSize is a no-op). The
// longer description is a framework tooltip: it costs no layout space, so the
// field sits directly under the brand.
class HomeNovaBrand : public element
{
public:
    explicit HomeNovaBrand(view* v) : _view(v)
    {
        width(240.f);
        height(40.f);
    }

    // mouse_click is needed for hit_test to deliver cursor events; the second
    // flag keeps a click here from stealing focus from the field.
    int mouse_interact() const override
    {
        return mouse_click | mouse_no_impact_focus;
    }

    // element::cursor() turns this into a two-line tooltip on hover and hides
    // it on leave. No custom drawing and no reserved space.
    std::any get_cmd(get_cmd_id cmd) const override
    {
        if (cmd == get_cmd_id::tooltip) {
            return TooltipText();
        }
        if (cmd == get_cmd_id::tooltip_position) {
            // tooltip::show treats the point as the popup's top-left corner, so
            // back up by half the measured width. The brand is centred by the
            // Home hero column, so its own centre is the Home app centre; the
            // view centre would be the whole editor window and sit too far
            // left when the sidebar/docks are visible.
            if (nullptr != _view && nullptr != _view->GetNativeCanvas()) {
                canvas cvs{ _view->GetNativeCanvas() };
                const std::string text = TooltipText();
                // point::x is double, so keep the accumulator double too;
                // std::max(float, double) has no matching overload.
                double widest = 0.0;
                size_t start = 0;
                while (start <= text.size()) {
                    const size_t end = text.find('\n', start);
                    const std::string line = text.substr(
                        start, end == std::string::npos ? std::string::npos : end - start);
                    if (!line.empty()) {
                        widest = std::max(widest, cvs.MeasureText(line.c_str()).size.x);
                    }
                    if (end == std::string::npos) {
                        break;
                    }
                    start = end + 1;
                }
                point at{ (_region.left + _region.right) * 0.5, _region.bottom + 6.0 };
                at.x -= (widest + 10.0) * 0.5;   // tooltip adds 10px of padding
                return at;
            }
        }
        return element::get_cmd(cmd);
    }

    void draw(context const& ctx) override
    {
        auto  state = ctx.canvas.new_state();
        const point ns = Name().Size();
        const double name_h = 36.0;
        const double name_w = ns.y > 0.f ? name_h * ns.x / ns.y : 0.0;
        const double bunny_h = 30.0;
        const double bunny_w = bunny_h * 0.783;
        const double gap = 10.0;
        const double row_w = bunny_w + gap + name_w;
        const double left = (_region.left + _region.right - row_w) * 0.5;
        const double top = _region.top;

        _rabbit.DrawContain(ctx.canvas,
                            { left, top, left + bunny_w, top + name_h });
        Name().DrawContain(ctx.canvas,
                           { left + bunny_w + gap, top, left + row_w, top + name_h });
    }

private:
    std::string TooltipText() const
    {
        return Bilingual(L"一只来自外星的小兔子"
                         L"，带着智慧与温暖，"
                         L"陪伴主人探索未知世界。",
                         L"A little rabbit from outer space, bringing wisdom "
                         L"and warmth, and accompanying you as you explore "
                         L"the unknown.");
    }

    HomePngResource& Name()
    {
        return PrettyRes_GetLanguage() == PRETTYRES_LANG_ZH ? _nameZh : _nameEn;
    }

    HomePngResource _rabbit { IDR_PNG_NOVA_192,   0.5f };
    HomePngResource _nameZh { IDR_PNG_NOVA_NAME_ZH, 0.5f };
    HomePngResource _nameEn { IDR_PNG_NOVA_NAME_EN, 0.5f };
    mutable view*   _view = nullptr;
};

// All tile callbacks in one bundle, so drag support doesn't explode the ctor.
struct HomeTileCallbacks {
    std::function<void(const HomeTileDef&)>                 click;
    std::function<void(const HomeTileDef&, const point&)>   context;
    std::function<void(const HomeTileDef&, const point&)>   dropdown;
    std::function<void(const HomeTileDef&)>                 drag_start;
    std::function<void(const point&)>                       drag_move;
    std::function<void(const HomeTileDef&, const point&)>   drag_end;
};

class HomeTile : public element
{
public:
    HomeTile(const HomeTileDef& def, bool pinned, HomeTileCallbacks cb, bool compact = false)
        : _def(def), _pinned(pinned), _cb(std::move(cb)), _compact(compact)
    {
        // Compact tiles (the Recent row) are icon-only squares, so the row reads
        // like a dock. Apps and commands are square cards with the icon above
        // the label; the hover tooltip still carries name + category.
        width(_compact ? 56.f : 124.f);
        height(_compact ? 56.f : 108.f);
        marginRight(12.f);
        marginBottom(12.f);
    }

    void Update(const HomeTileDef& def, bool pinned)
    {
        _def    = def;
        _pinned = pinned;
        _bitmap.reset();
        _bitmap_tried = false;
    }

    const std::string& id() const { return _def.id; }
    const HomeTileDef& def() const { return _def; }
    void drop_target(bool v) { _drop_target = v; }
    void dragging(bool v) { _dragging = v; }

    // A terminal with more than one session row, or with a saved scene to
    // replay, carries a caret in its bottom-right corner: the body opens a
    // fresh terminal, the caret lists every recorded session.
    bool HasBadge() const
    {
        if (!_compact || !_cb.dropdown || _def.shell_index < 0)
            return false;
        const auto rows = CmdSessionRows(_def);
        if (rows.size() > 1) {
            return true;
        }
        for (const auto& row : rows) {
            if (!row.second.empty()) {
                return true;
            }
        }
        return false;
    }

    rect BadgeRect() const
    {
        const rect box = _region.inset(1.f, 1.f);
        return rect{ box.right - 21.0, box.bottom - 21.0, box.right - 3.0, box.bottom - 3.0 };
    }

    // Scrolled out of the viewport: no paint, no hit.
    int mouse_interact() const override { return HomeInClip(_region) ? mouse_click : 0; }

    bool scroll(context const&, point dir, point) override
    {
        return g_scroll_wheel ? g_scroll_wheel(dir.y) : false;
    }

    bool cursor(context const& ctx, point p, cursor_tracking status, cursor_type& cursorType) override
    {
        _hover = status != cursor_tracking::leaving;
        // Highlight the caret only when the pointer is actually over it, not
        // merely over the tile.
        _badgeHover = _hover && HasBadge() && InRect(BadgeRect(), p);
        cursorType = cursor_type::arrow;
        return element::cursor(ctx, p, status, cursorType);
    }

    void drag(context const& ctx, mouse_button btn) override
    {
        if (!_pressed || btn.state != mouse_button::left || !btn.indrag) {
            return;
        }
        if (!_dragging) {
            const float thx = static_cast<float>(::GetSystemMetrics(SM_CXDRAG));
            const float thy = static_cast<float>(::GetSystemMetrics(SM_CYDRAG));
            if (std::fabs(btn.pos.x - _press_pos.x) < thx &&
                std::fabs(btn.pos.y - _press_pos.y) < thy) {
                return;
            }
            _dragging = true;
            if (_cb.drag_start) {
                _cb.drag_start(_def);
            }
        }
        if (_cb.drag_move) {
            _cb.drag_move(btn.pos);
        }
        ctx.view.refresh(_region);
    }

    bool click(context const& ctx, mouse_button btn) override
    {
        if (!btn.down) {
            // Both callbacks can rebuild the grids, which detaches this tile, so
            // clear the local state and repaint before handing control over.
            const bool was_dragging = _dragging;
            _dragging = false;
            _pressed  = false;
            ctx.view.refresh(_region);
            if (was_dragging) {
                if (_cb.drag_end) {
                    _cb.drag_end(_def, btn.pos);
                }
                return true;
            }
            if (_cb.click) {
                if (HasBadge() && InRect(BadgeRect(), btn.pos) && _cb.dropdown) {
                    _cb.dropdown(_def, btn.pos);
                    return true;
                }
                _cb.click(_def);
            }
            return true;
        }
        if (btn.state == mouse_button::right) {
            if (_cb.context) {
                _cb.context(_def, btn.pos);
            }
            return true;
        }
        if (btn.state == mouse_button::left) {
            _pressed   = true;
            _dragging  = false;
            _press_pos = btn.pos;
        }
        return true;
    }

    std::any get_cmd(get_cmd_id cmd) const override
    {
        if (cmd == get_cmd_id::tooltip) {
            std::string text = _def.name;
            if (!_def.category.empty()) {
                // Terminals read "CMD  (dot)  D:\work\prettytext", matching how the
                // record is named in the store; catalog tiles keep "name - type".
                text += (_def.shell_index >= 0 ? Sep() : std::string(" - ")) + _def.category;
            }
            // The count matches the caret rows exactly (see CmdSessionRows).
            const size_t rows = CmdSessionRows(_def).size();
            if (rows > 1) {
                // "CMD  (dot)  D:\work\prettytext (+2)": same count as the caret menu.
                text += " (+" + std::to_string(rows) + ")";
            }
            return text;
        }
        return element::get_cmd(cmd);
    }

    void draw(context const& ctx) override
    {
        if (!HomeInClip(_region)) {
            return;
        }
        auto state = ctx.canvas.new_state();
        ctx.canvas.ClipRect(g_scroll_clip_on ? g_scroll_clip : _region);
        ctx.canvas.ClipRect(_region);
        const rect box = _region.inset(1.f, 1.f);

        const float radius = _compact ? 10.f : 8.f;
        const ColorId bg = _dragging ? ColorId::Border
                         : (_drop_target ? ColorId::Accent
                            : (_hover ? ColorId::PanelHover : ColorId::PanelBack));
        ctx.canvas.SetColor(ThemeColor(bg));
        ctx.canvas.FillRoundRect(box, radius);
        ctx.canvas.SetColor(ThemeColor(_drop_target ? ColorId::Accent : ColorId::Border));
        ctx.canvas.SetLineWidth(_drop_target ? 2.f : 1.f);
        ctx.canvas.DrawRoundRect(box, radius);
        ctx.canvas.SetLineWidth(1.f);

        if (_compact) {
            // Icon only, centred: no name, no category. Keeping the square
            // tight lets the ten most recent apps sit on a single row.
            const double cx = (box.left + box.right) * 0.5;
            const double cy = (box.top + box.bottom) * 0.5;
            const rect icon{ cx - 17.0, cy - 17.0, cx + 17.0, cy + 17.0 };
            DrawIconMark(ctx, icon, true);
            if (HasBadge()) {
                DrawBadge(ctx, box, bg);
            }

            if (_pinned) {
                const rect pin{ box.right - 17.f, box.top + 4.f, box.right - 3.f, box.top + 18.f };
                ctx.canvas.SetColor(ThemeColor(bg));
                ctx.canvas.FillRoundRect(pin, 6.f);
                ctx.canvas.SetColor(ThemeColor(ColorId::Accent));
                ctx.canvas.DrawFontIcon(icons::pin, pin, 10.f);
            }
            return;
        }

        // Icon above the label, both centred. The category line is gone: the
        // tile is a shortcut to something, its type ("tool", "command") is noise.
        const double cx = (box.left + box.right) * 0.5;
        const rect icon{ cx - 22.0, box.top + 14.0, cx + 22.0, box.top + 58.0 };
        DrawIconMark(ctx, icon, false);

        const rect label{ box.left + 6.0, box.top + 62.0, box.right - 6.0, box.bottom - 6.0 };
        ctx.canvas.SetColor(ThemeColor(ColorId::Text));
        ctx.canvas.SetFontSize(13.f);
        ctx.canvas.FillText(_def.name.c_str(), label,
                            align::center | align::middle | align::shorter);

        if (_pinned) {
            const rect pin{ box.right - 20.f, box.top + 6.f, box.right - 6.f, box.top + 20.f };
            ctx.canvas.SetColor(ThemeColor(bg));
            ctx.canvas.FillRoundRect(pin, 6.f);
            ctx.canvas.SetColor(ThemeColor(ColorId::Accent));
            ctx.canvas.DrawFontIcon(icons::pin, pin, 10.f);
        }
    }

private:
    // Favicons arrive as base64 PNG; decode once and keep the pixmap for the
    // life of this tile (a rebuild makes a fresh tile with fresh data).
    pixmap* Bitmap()
    {
        if (!_bitmap_tried && !_def.icon_png.empty()) {
            _bitmap_tried = true;
            try {
                const std::vector<std::byte> bytes = cycfi::base64_decode(_def.icon_png);
                if (!bytes.empty()) {
                    _bitmap = std::make_unique<pixmap>(bytes.data(), bytes.size(), 1.f);
                }
            } catch (...) {
                _bitmap.reset();
            }
        }
        return _bitmap.get();
    }

    // The coloured plate plus whatever mark belongs on it: a real favicon, the
    // shell's own exe icon, or the icon font / vector fallback.
    void DrawIconMark(context const& ctx, const rect& icon, bool compact)
    {
        auto state = ctx.canvas.new_state();
        ctx.canvas.SetColor(_def.accent);
        ctx.canvas.FillRoundRect(icon, 9.f);

        pixmap* pm = nullptr;
        double  side = compact ? 24.0 : 30.0;
        if (!_def.icon_png.empty()) {
            pm = Bitmap();
            // A site favicon is a square with its own padding: give it more of
            // the plate than a shell icon, which already sits in a window frame.
            side = compact ? 26.0 : 34.0;
        } else if (!_def.icon_path.empty()) {
            pm = FileIconCache::Singleton().Get(
                FileIconCache::KeyForPath(ZW_UTF2W(_def.icon_path)));
        }
        if (nullptr != pm) {
            const point  size = pm->size();
            const double cx   = (icon.left + icon.right) * 0.5;
            const double cy   = (icon.top + icon.bottom) * 0.5;
            const rect   dest{ cx - side * 0.5, cy - side * 0.5,
                               cx + side * 0.5, cy + side * 0.5 };
            ctx.canvas.DrawImage(*pm, { 0.0, 0.0, size.x, size.y }, dest);
            return;
        }

        ctx.canvas.SetColor(rgba(255, 255, 255, 255));
        DrawTileGlyph(ctx.canvas, _def, icon, compact ? 19.f : 24.f);
    }

    // The terminal drop-down caret. Sits on top of the plate's corner, the way
    // a taskbar jump-list arrow does, and brightens on hover so it reads as a
    // separate hit area rather than part of the icon.
    void DrawBadge(context const& ctx, const rect& box, ColorId bg)
    {
        const rect badge = BadgeRect();
        ctx.canvas.SetColor(_badgeHover ? ThemeColor(ColorId::Accent) : ThemeColor(bg));
        ctx.canvas.FillRoundRect(badge, 6.f);
        // A hairline keeps the notch readable both on the plate it overlaps and
        // on the tile background it runs into.
        if (!_badgeHover) {
            ctx.canvas.SetColor(ThemeColor(ColorId::Border));
            ctx.canvas.SetLineWidth(1.f);
            ctx.canvas.DrawRoundRect(badge, 6.f);
        }

        const double cx = (badge.left + badge.right) * 0.5;
        const double cy = (badge.top + badge.bottom) * 0.5;
        ctx.canvas.SetColor(_badgeHover ? rgba(255, 255, 255, 255)
                                        : ThemeColor(ColorId::TextSecondary));
        ctx.canvas.SetLineWidth(2.f);
        ctx.canvas.DrawLine({ cx - 4.0, cy - 1.5 }, { cx, cy + 2.0 });
        ctx.canvas.DrawLine({ cx, cy + 2.0 }, { cx + 4.0, cy - 1.5 });
        ctx.canvas.SetLineWidth(1.f);
    }

    HomeTileDef        _def;
    bool               _pinned = false;
    HomeTileCallbacks  _cb;
    bool               _compact = false;
    bool               _hover = false;
    bool               _badgeHover = false; // caret hover, independent of tile hover
    bool               _pressed = false;
    bool               _dragging = false;
    bool               _drop_target = false;
    point              _press_pos;
    std::unique_ptr<pixmap> _bitmap;
    bool               _bitmap_tried = false;
};

// ---- Search field -----------------------------------------------------------

// The AI affordances are tinted with the editor's own accent. The reference
// mock used its violet, but the editor owns exactly one accent token: a second
// accent beside the theme's would read as borrowed, so every sparkle, pill and
// chip mark takes this one and follows the theme instead of a fixed hue.
color AiAccent()
{
    return ThemeColor(ColorId::Accent);
}

// Four point sparkle: the long points sit on the axes, the short ones on the
// diagonals, which is what separates it from a plain diamond at 11px.
void DrawSparkle(canvas& cnv, const rect& box, color c)
{
    const double cx = (box.left + box.right) * 0.5;
    const double cy = (box.top + box.bottom) * 0.5;
    const double r  = std::min(box.width(), box.height()) * 0.5;
    const double k  = r * 0.28;
    const point  pts[8] = {
        { cx,     cy - r }, { cx + k, cy - k },
        { cx + r, cy     }, { cx + k, cy + k },
        { cx,     cy + r }, { cx - k, cy + k },
        { cx - r, cy     }, { cx - k, cy - k },
    };
    cnv.SetColor(c);
    cnv.BeginPath(pts[0]);
    for (int i = 1; i < 8; ++i) {
        cnv.AddLinePath(pts[i]);
    }
    cnv.EndPath();
    cnv.FillPath();
    cnv.DeletePath();
}

// The chip plus is a hairline, not the icon font's display bold one: it is a
// quiet "put this in the field" mark, not a button of its own.
void DrawPlus(canvas& cnv, const rect& box, color c)
{
    const double cx = (box.left + box.right) * 0.5;
    const double cy = (box.top + box.bottom) * 0.5;
    const double r  = std::min(box.width(), box.height()) * 0.5;
    cnv.SetColor(c);
    cnv.SetLineWidth(1.6f);
    cnv.DrawLine({ cx - r, cy }, { cx + r, cy });
    cnv.DrawLine({ cx, cy - r }, { cx, cy + r });
    cnv.SetLineWidth(1.f);
}

// An input box owns the caret and the IME anchor but knows nothing about the
// field drawn around it, so the field learns about focus through this hook.
class HomeSearchInput : public basic_input_box
{
public:
    std::function<void(bool)> on_focus_change;

    void begin_focus(context const& ctx, focus_request req) override
    {
        basic_input_box::begin_focus(ctx, req);
        if (on_focus_change) {
            on_focus_change(true);
        }
    }

    bool end_focus(context const& ctx) override
    {
        const bool released = basic_input_box::end_focus(ctx);
        if (released && on_focus_change) {
            on_focus_change(false);
        }
        return released;
    }
};

// The Home search field: magnifier, AI pill that opens the AI pane, and the
// Ctrl K chip.
class HomeSearchBox : public h_layout
{
public:
    HomeSearchBox()
    {
        alignItems(YGAlignCenter);
        YGNodeStyleSetFlexShrink(node(), 1.0f);
        height(48.f);
        paddingLeft(18.f);
        // 12 (right edge) + 54 (chip) + 10 (gap) + 46 (pill) + 8 (gap): the input has to
        // stop before the pill, not run underneath it.
        paddingRight(130.f);
        YGNodeStyleSetMinWidth(node(), 240.f);
    }

    void init_view(int64_t id, int64_t attachId)
    {
        auto* box = new HomeSearchInput;
        box->set_id(id);
        box->attach_control(attachId);
        box->set_placeholder(Bilingual(L"搜索应用、命令，或问 AI 任何事...",
                                       L"Search apps, commands, or ask AI anything..."));
        box->flexGrow(1.f);
        YGNodeStyleSetFlexShrink(box->node(), 1.f);
        // measure() of a bare text box is content sized, but a zero floor keeps
        // Yoga from giving it a width it cannot honour inside the padding.
        YGNodeStyleSetMinWidth(box->node(), 0.f);
        box->marginLeft(28.f);
        box->on_focus_change = [this](bool focused) {
            _focused = focused;
            if (_on_repaint) {
                _on_repaint();
            }
        };
        _box = box;
        addChild(box);
    }

    basic_input_box* box() const { return _box; }

    void SetOnAi(std::function<void()> fn) { _on_ai = std::move(fn); }
    void SetOnRepaint(std::function<void()> fn) { _on_repaint = std::move(fn); }
    // The Ctrl K chip runs the same action as pressing Ctrl K or "/".
    void SetOnShortcut(std::function<void()> fn) { _on_shortcut = std::move(fn); }

    void draw(context const& ctx) override
    {
        auto state = ctx.canvas.new_state();
        const rect bar  = _region;
        // A sunken panel fill: on Home it floats over WindowBack.
        ctx.canvas.SetColor(ThemeColor(ColorId::PanelBack));
        ctx.canvas.FillRoundRect(bar, 10.f);
        // The border turns accent exactly while the caret is in the field, so
        // the field and the results drop-down light up as one control.
        ctx.canvas.SetColor(ThemeColor(_focused ? ColorId::Accent : ColorId::BorderHover));
        ctx.canvas.SetLineWidth(1.f);
        ctx.canvas.DrawRoundRect(bar.inset(0.5, 0.5), 10.f);

        const double my = (bar.top + bar.bottom) * 0.5;
        // 20x20 box and a 19px em: the glyph carries side bearings, so the
        // same call at 15px drew a magnifier that read as an 11px speck.
        ctx.canvas.SetColor(ThemeColor(ColorId::TextSecondary));
        ctx.canvas.DrawFontIcon(icons::search2,
                                { bar.left + 16.0, my - 10.0, bar.left + 36.0, my + 10.0 },
                                19.f);

        rect pill = AiPillRect();
        const float pill_r = static_cast<float>(pill.height() * 0.5);
        ctx.canvas.SetColor(AiAccent().opacity(_hover_ai ? 0.30f : 0.16f));
        ctx.canvas.FillRoundRect(pill, pill_r);
        ctx.canvas.SetColor(AiAccent().opacity(_hover_ai ? 0.90f : 0.55f));
        ctx.canvas.DrawRoundRect(pill.inset(0.5, 0.5), pill_r);

        const double py = (pill.top + pill.bottom) * 0.5;
        ctx.canvas.SetColor(AiAccent());
        DrawSparkle(ctx.canvas,
                    { pill.left + 9.0, py - 5.5, pill.left + 20.0, py + 5.5 }, AiAccent());
        ctx.canvas.FillText("AI", { pill.left + 22.0, pill.top, pill.right - 4.0, pill.bottom },
                            align::center | align::middle);

        rect key = KbdRect();
        ctx.canvas.SetColor(ThemeColor(ColorId::Border).opacity(0.5f));
        ctx.canvas.FillRoundRect(key, 6.f);
        ctx.canvas.SetColor(ThemeColor(_hover_kbd ? ColorId::BorderHover : ColorId::Border));
        ctx.canvas.DrawRoundRect(key.inset(0.5, 0.5), 6.f);
        ctx.canvas.SetColor(ThemeColor(ColorId::TextSecondary));
        ctx.canvas.FillText("Ctrl K", key, align::center | align::middle);
    }

    int mouse_interact() const override { return mouse_click; }

    bool scroll(context const&, point dir, point) override
    {
        // The field must not scroll the page it floats above.
        return g_scroll_wheel ? g_scroll_wheel(dir.y) : false;
    }

    bool click(context const& ctx, mouse_button btn) override
    {
        if (!btn.down || btn.state != mouse_button::left) {
            return false;
        }
        rect pill = AiPillRect();
        if (pill.isPointInsideRect(btn.pos)) {
            if (_on_ai) {
                _on_ai();
            }
            return true;
        }
        if (KbdRect().isPointInsideRect(btn.pos) && _on_shortcut) {
            _on_shortcut();
            return true;
        }
        // The empty part of the field just puts the caret where the user was aiming.
        Focus(ctx);
        return true;
    }

    bool cursor(context const& ctx, point p, cursor_tracking status,
                cursor_type& type) override
    {
        const bool leaving = (status == cursor_tracking::leaving);
        rect pill = AiPillRect();
        rect key  = KbdRect();
        _hover_ai  = !leaving && pill.isPointInsideRect(p);
        _hover_kbd = !leaving && key.isPointInsideRect(p);
        if (_hover_ai || _hover_kbd) {
            type = cursor_type::hand;
            return true;
        }
        // view::cursor() refreshes whichever element the pointer landed on, and
        // the pills live in this container's padding, so the hover wash repaints
        // without a push.
        return element::cursor(ctx, p, status, type);
    }

private:
    void Focus(context const& ctx)
    {
        if (nullptr != _box) {
            ctx.view.set_focus(_box, element::focus_request::from_click);
        }
    }

    rect AiPillRect() const
    {
        const double h     = 26.0;
        const double right = KbdRect().left - 10.0;
        return { right - 46.0, (_region.top + _region.bottom - h) * 0.5,
                 right,        (_region.top + _region.bottom + h) * 0.5 };
    }

    rect KbdRect() const
    {
        const double h     = 24.0;
        const double right = _region.right - 12.0;
        return { right - 54.0, (_region.top + _region.bottom - h) * 0.5,
                 right,        (_region.top + _region.bottom + h) * 0.5 };
    }

    basic_input_box*        _box      = nullptr;
    bool                    _focused  = false;
    bool                    _hover_ai = false;
    bool                    _hover_kbd = false;
    std::function<void()>   _on_ai;
    std::function<void()>   _on_repaint;
    std::function<void()>   _on_shortcut;
};


// HomeSearchBox is defined in this translation unit only, so HomeApp keeps a
// plain element* for it (the header cannot name the type); every access to the
// input box goes through this cast.
HomeSearchBox* AsHomeSearchBox(element* e)
{
    return dynamic_cast<HomeSearchBox*>(e);
}

// Yoga in this fork has no intrinsic text measure: `element::limits()` returns
// the full available box, so any child without an explicit width takes the
// whole row (which is why the chips first came out as full width bars). Chips
// therefore measure their label up front with the view's canvas.
float HomeLabelWidth(view* v, const std::string& text)
{
    if (nullptr != v) {
        if (D2DCanvas* native = v->GetNativeCanvas()) {
            canvas cnv{ native };
            return cnv.MeasureText(text.c_str()).size.x;
        }
    }
    // No window yet (the app can be built before it is attached): fall back to
    // the text format's average advance so the layout is at least close.
    float w = 0.f;
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            w += 7.2f;
            ++i;
        } else {
            w += 14.f;
            i += (c < 0xE0) ? 2 : (c < 0xF0 ? 3 : 4);
        }
    }
    return w;
}

// Hard-wrap one tooltip line: the tooltip layer sizes itself to its longest
// line, so an unbounded command would stretch it past the window.
std::string WrapTooltipLine(const std::string& text, size_t max_chars)
{
    std::string out;
    size_t start = 0;
    while (start < text.size()) {
        const size_t end = Utf8Align(text, std::min(text.size(), start + max_chars));
        out.append(text, start, end - start);
        start = end;
        if (start < text.size()) {
            out.push_back('\n');
        }
    }
    return out;
}

// A menu row clips its text when the popup hits its maximum width. Hovering
// such a row shows the full scene in a tooltip, like other hover text in Home.
class HomeCmdScenesMenuItem : public basic_menu_item
{
public:
    HomeCmdScenesMenuItem(int64_t id, const std::string& text, std::string tip)
        : basic_menu_item(id, text), _tip(std::move(tip))
    {
    }

    bool cursor(context const& ctx, point p, cursor_tracking status,
                cursor_type& cursorType) override
    {
        const bool handled = basic_menu_item::cursor(ctx, p, status, cursorType);
        if (cursor_tracking::leaving == status) {
            tooltip::hide(GetId());
        } else if (ctx.canvas.MeasureText(menu_text().c_str()).size.x >
                   _region.width() - 30.f) {
            tooltip::show(ctx.view, GetId(), point{ p.x + 12.f, _region.bottom + 4.f }, _tip);
        }
        return handled;
    }

private:
    std::string _tip;
};

// The plus that leads every suggestion chip. A bare element so the chip's
// padding decides the spacing, and the chip's hit area stays whole.
class HomeChipMark : public element
{
public:
    void draw(context const& ctx) override
    {
        auto state = ctx.canvas.new_state();
        DrawPlus(ctx.canvas, _region, AiAccent());
    }
};

// A suggestion under the field. Clicking runs a command or asks the assistant;
// both paths are supplied by the caller, so the chip knows nothing about them.
class HomeChip : public h_layout
{
public:
    // `text_width` comes from HomeLabelWidth(): the label cannot size the chip
    // by itself, and a clipped or half-empty pill reads as a bug.
    HomeChip(std::string label, float text_width, std::function<void()> on_click)
        : _on_click(std::move(on_click))
    {
        height(30.f);
        paddingLeft(13.f).paddingRight(16.f);
        alignItems(YGAlignCenter);
        marginRight(10.f);
        marginBottom(10.f);
        YGNodeStyleSetFlexShrink(node(), 0.f);
        // 13 + 12 + 7 + text + 16, mirroring the padding and the mark slot.
        width(48.f + text_width);

        auto* mark = new HomeChipMark;
        mark->width(12.f);
        mark->height(12.f);
        mark->marginRight(7.f);
        addChild(mark);

        auto* label_el = new HomeText(std::move(label), 14.f, ColorId::Text);
        // The chip width is exact, so the label must not push past it when the
        // measurement is a fraction short.
        YGNodeStyleSetFlexShrink(label_el->node(), 1.f);
        YGNodeStyleSetMinWidth(label_el->node(), 0.f);
        _label = label_el;
        addChild(_label);
    }

    int mouse_interact() const override { return mouse_click; }

    bool click(context const& ctx, mouse_button btn) override
    {
        if (btn.down && btn.state == mouse_button::left && _on_click) {
            _on_click();
            return true;
        }
        return false;
    }

    bool cursor(context const& ctx, point p, cursor_tracking status,
                cursor_type& type) override
    {
        const bool hover = status != cursor_tracking::leaving;
        if (hover != _hover) {
            _hover = hover;
            _label->SetColor(_hover ? ColorId::Accent : ColorId::Text);
        }
        if (hover) {
            type = cursor_type::hand;
        }
        return element::cursor(ctx, p, status, type);
    }

    void draw(context const& ctx) override
    {
        auto state = ctx.canvas.new_state();
        ctx.canvas.SetColor(ThemeColor(_hover ? ColorId::PanelHover : ColorId::PanelBack));
        ctx.canvas.FillRoundRect(_region, 15.f);
        ctx.canvas.SetColor(ThemeColor(_hover ? ColorId::BorderHover : ColorId::Border));
        ctx.canvas.SetLineWidth(1.f);
        ctx.canvas.DrawRoundRect(_region.inset(0.5, 0.5), 15.f);
    }

private:
    HomeText*             _label   = nullptr;
    bool                  _hover   = false;
    std::function<void()> _on_click;
};

class HomeRoot : public v_layout
{
public:
    void SetOnShortcut(std::function<bool(const key_info&)> fn) { _on_shortcut = std::move(fn); }

    bool key(context const& ctx, key_info k) override
    {
        if (_on_shortcut && _on_shortcut(k)) {
            return true;
        }
        return v_layout::key(ctx, k);
    }

    std::any get_cmd(get_cmd_id cmd) const override
    {
        switch (cmd) {
        case get_cmd_id::title:
        case get_cmd_id::tooltip:
            return ZW_UTF2W(PR_STR(PR_STR_MENU_HOME));
        case get_cmd_id::has_icon:
            return true;
        case get_cmd_id::icon_id:
            return int64_t(icons::apps1);
        case get_cmd_id::icon_color:
            // The home tab is the only app tab with a tinted icon.
            return Rgba(74, 222, 128);
        case get_cmd_id::tab_menu:
            return int64_t(ElementUIId_DocTabAppMenu);
        default:
            break;
        }
        return element::get_cmd(cmd);
    }

    void draw(context const& ctx) override
    {
        auto state = ctx.canvas.new_state();
        ctx.canvas.SetColor(ThemeColor(ColorId::WindowBack));
        ctx.canvas.FillRect(_region);
    }

private:
    std::function<bool(const key_info&)> _on_shortcut;
};

// ---- Toast -----------------------------------------------------------------

class HomeToast : public composition_layer
{
public:
    HomeToast(view* v, std::string text)
        // Alpha surface. composition_layer snaps its surface outward to whole
        // physical pixels while the paint is clipped to the (rounded) region, so
        // a fractional origin can leave a stripe up to one pixel wide that the
        // toast never paints. On an opaque surface that stripe shows whatever the
        // composition surface holds by default -- white -- which read as a
        // hairline round the card with fatter spikes at the corners. With alpha
        // the same stripe is simply transparent, and the rounded clip keeps the
        // corners properly anti-aliased.
        : composition_layer(v, true, false), _text(std::move(text))
    {
        corner_radius(9.f);
        background(ThemeColor(ColorId::PanelBack));
    }

    void draw(context const& ctx) override
    {
        auto state = ctx.canvas.new_state();
        // Body and corners come from the layer background; the border sits one pixel
        // inside the clip so it is never cut.
        const rect box = _region.inset(1.f, 1.f);
        ctx.canvas.SetColor(ThemeColor(ColorId::Accent));
        ctx.canvas.DrawRoundRect(box, 8.f);
        const rect ico{ box.left + 12.f, box.top + 9.f, box.left + 32.f, box.top + 29.f };
        ctx.canvas.DrawFontIcon(icons::info, ico, 15.f);
        const rect txt{ box.left + 40.f, box.top + 3.f, box.right - 12.f, box.bottom - 3.f };
        ctx.canvas.SetColor(ThemeColor(ColorId::Text));
        ctx.canvas.SetFontSize(13.f);
        ctx.canvas.FillText(_text.c_str(), txt, align::left | align::middle | align::shorter);
    }

private:
    std::string _text;
};

// Vertical scroll container for the grids below the header.
//
// Yoga assigns every child's rect, so scrolling is expressed as a negative top
// margin on the content followed by a re-layout: hit testing then matches what
// is painted, with no canvas transform to compensate. Paint clipping comes from
// g_scroll_clip, which the cells consult themselves (the framework's draw_tree
// only clips to the layer rect).
class HomeViewport : public element
{
public:
    HomeViewport()
    {
        // The scrollbar lives in this gutter, so no tile covers its hit area.
        paddingRight(10.f);
        flexGrow(1.f);
        flexShrink(1.f);

        _content = new v_layout;
        _content->flexShrink(0.f);
        addChild(_content);
    }

    v_layout* content() const { return _content; }
    void SetOnRelayout(std::function<void()> fn) { _relayout = std::move(fn); }

    void set_region(const rect& val) override
    {
        element::set_region(val);
        PublishClip();
    }

    double max_scroll() const
    {
        const double content_h = (nullptr != _content) ? _content->get_region().height() : 0.0;
        return (content_h > _region.height()) ? (content_h - _region.height()) : 0.0;
    }

    void ScrollTo(double y)
    {
        if (y < 0.0) {
            y = 0.0;
        }
        const double max_y = max_scroll();
        if (y > max_y) {
            y = max_y;
        }
        if (std::fabs(y - _scroll_y) < 0.5) {
            return;
        }
        _scroll_y = y;
        Apply();
    }

    void ScrollBy(double dy) { ScrollTo(_scroll_y + dy); }

    // Called right after a layout pass that may have changed the content height.
    void EnsureInRange()
    {
        const double max_y = max_scroll();
        if (_scroll_y > max_y) {
            _scroll_y = max_y;
            Apply();
        }
    }

    int mouse_interact() const override { return mouse_click; }

    bool scroll(context const&, point dir, point) override
    {
        ScrollBy(-dir.y * 72.0);
        return true;
    }

    bool click(context const& ctx, mouse_button btn) override
    {
        if (btn.state != mouse_button::left) {
            return false;
        }
        // Only the gutter reacts; clicks on empty grid space stay harmless.
        if (!InRect(bar_rect(), btn.pos)) {
            return false;
        }
        if (!btn.down) {
            _bar_drag = false;
            ctx.view.refresh(_region);
            return true;
        }
        if (max_scroll() <= 0.0) {
            return false;
        }
        const rect thumb = thumb_rect();
        _grab     = InRect(thumb, btn.pos) ? (btn.pos.y - thumb.top) : (thumb.height() / 2.0);
        _bar_drag = true;
        DragBarTo(btn.pos.y);
        return true;
    }

    void drag(context const&, mouse_button btn) override
    {
        if (_bar_drag) {
            DragBarTo(btn.pos.y);
        }
    }

    void draw(context const& ctx) override
    {
        auto state = ctx.canvas.new_state();
        PublishClip();
        ctx.canvas.ClipRect(_region);
        if (max_scroll() <= 0.0) {
            return;
        }
        ctx.canvas.SetColor(ThemeColor(ColorId::Border));
        ctx.canvas.FillRoundRect(bar_rect(), 3.f);
        ctx.canvas.SetColor(ThemeColor(_bar_drag ? ColorId::Accent : ColorId::TextSecondary));
        ctx.canvas.FillRoundRect(thumb_rect(), 3.f);
    }

private:
    void PublishClip()
    {
        g_scroll_clip    = _region;
        g_scroll_clip_on = _region.width() > 0.0 && _region.height() > 0.0;
    }

    void Apply()
    {
        if (nullptr != _content) {
            _content->marginTop(static_cast<float>(-_scroll_y));
        }
        if (_relayout) {
            _relayout();
        }
    }

    rect bar_rect() const
    {
        const double w = 7.0;
        return { _region.right - w - 1.0, _region.top + 2.0,
                 _region.right - 1.0, _region.bottom - 2.0 };
    }

    rect thumb_rect() const
    {
        const rect bar   = bar_rect();
        const double max_y = max_scroll();
        double track_h = bar.height();
        double thumb_h = track_h;
        if (max_y > 0.0) {
            const double content_h = max_y + _region.height();
            thumb_h = track_h * (_region.height() / content_h);
            if (thumb_h < 28.0) {
                thumb_h = 28.0;
            }
            if (thumb_h > track_h) {
                thumb_h = track_h;
            }
        }
        const double room = track_h - thumb_h;
        double top = bar.top;
        if (max_y > 0.0 && room > 0.0) {
            double ratio = _scroll_y / max_y;
            if (ratio > 1.0) {
                ratio = 1.0;
            }
            top += room * ratio;
        }
        return { bar.left, top, bar.right, top + thumb_h };
    }

    void DragBarTo(double y)
    {
        const rect bar   = bar_rect();
        const double max_y = max_scroll();
        if (max_y <= 0.0) {
            return;
        }
        const double thumb_h = thumb_rect().height();
        const double room    = bar.height() - thumb_h;
        if (room <= 0.0) {
            return;
        }
        double top = y - _grab;
        if (top < bar.top) {
            top = bar.top;
        }
        if (top > bar.top + room) {
            top = bar.top + room;
        }
        ScrollTo((top - bar.top) / room * max_y);
    }

    v_layout*              _content = nullptr;
    std::function<void()>  _relayout;
    double                 _scroll_y = 0.0;
    double                 _grab     = 0.0;
    bool                   _bar_drag = false;
};

} // namespace

const std::vector<HomeTileDef>& HomeAppCatalog()
{
    static const std::vector<HomeTileDef> catalog = [] {
        std::vector<HomeTileDef> apps = BuildCatalog();
        // The home page opens a terminal from a chip instead of a tile, so it is not in
        // BuildCatalog (which is what the grid renders). The assistant can still offer it
        // like any other app, hence this extra entry.
        HomeTileDef terminal;
        terminal.id       = "terminal";
        terminal.name     = Bilingual(L"终端", L"terminal");
        terminal.category = Bilingual(L"工具", L"tool");
        terminal.keywords = { "terminal", "console", "shell", "cmd", "powershell", "pwsh",
                              Utf8(L"终端"), Utf8(L"命令行"),
                              Utf8(L"控制台") };
        apps.push_back(std::move(terminal));
        return apps;
    }();
    return catalog;
}

const HomeTileDef* FindHomeApp(const std::string& text)
{
    const std::string q = Lower(Trim(text));
    if (q.empty()) {
        return nullptr;
    }
    const auto& catalog = HomeAppCatalog();

    for (const auto& def : catalog) {
        if (Lower(def.id) == q) {
            return &def;
        }
    }
    const std::vector<std::string> terms = SplitWords(q);
    for (const auto& def : catalog) {
        std::string hay = Lower(def.name + " " + def.category + " " + def.id);
        for (const auto& kw : def.keywords) {
            hay += " " + Lower(kw);
        }
        bool all = true;
        for (const auto& term : terms) {
            if (hay.find(term) == std::string::npos) {
                all = false;
                break;
            }
        }
        if (all) {
            return &def;
        }
    }

    // Second pass: the query may carry a qualifier the all-terms rule rejects
    // ("cmd终端", "文件解锁APP"). Accept the entry whose name or keyword appears inside
    // the query, preferring the longest match so "任务管理器" beats "管理器".
    const HomeTileDef* best    = nullptr;
    size_t             bestLen = 0;
    for (const auto& def : catalog) {
        const auto consider = [&](const std::string& token) {
            const std::string lowered = Lower(token);
            if (lowered.size() < 2 || q.find(lowered) == std::string::npos) {
                return;
            }
            if (lowered.size() > bestLen) {
                bestLen = lowered.size();
                best    = &def;
            }
        };
        consider(def.name);
        for (const auto& kw : def.keywords) {
            consider(kw);
        }
    }
    return best;
}

bool LaunchHomeApp(const HomeTileDef& def, view* hostView)
{
    HomeRecentStore::Singleton().AddTile(def.id, def.name);

    if ("terminal" == def.id) {
        if (nullptr == hostView) {
            return false;
        }
        // Same path as the home page's "open terminal" chip: shell 0, current folder.
        event_para ep(EditorAppNotify_OpenConsole, 0, int64_t(0));
        ep.custom_paras.push_back(std::string());
        hostView->notify(ep);
        return true;
    }
    if (!def.url.empty()) {
        if (nullptr == hostView) {
            return false;
        }
        event_para ep(EditorAppNotify_OpenWebApp, 0, -1);
        ep.text = def.url;
        ep.custom_paras.push_back(def.name);
        hostView->notify(ep);
        return true;
    }
    if (!def.setting.empty()) {
        return RunQuickCommand(def.setting);
    }
    if (!def.exe.empty()) {
        return LaunchSiblingTool(def.exe);
    }
    if (def.app_type >= 0 && nullptr != hostView) {
        event_para ep(EditorAppNotify_OpenApp, 0, def.app_type);
        hostView->notify(ep);
        return true;
    }
    LOG(WARNING) << "[HomeApp] nothing to launch for tile " << def.id;
    return false;
}

HomeApp::HomeApp(view* view_) : BaseApp(view_) {}

HomeApp::~HomeApp()
{
    // Every hook that points back into this instance goes first: a web app or a
    // terminal can report a recent item at any moment, and the store callbacks
    // capture `this`.
    FileIconCache::Singleton().RemoveListener(_iconListener);
    _iconListener = 0;
    _iconWeak.Cancel();
    HomeRecentStore::Singleton().SetChangeHandler({});
    HomeRecentStore::Singleton().SetUrlToTile({});

    // The wheel hook and the viewport's relayout callback both point into this
    // instance; the element tree is owned by the tab container and may outlive
    // us for a frame.
    g_scroll_wheel = nullptr;
    g_scroll_clip_on = false;
    if (nullptr != _viewport) {
        static_cast<HomeViewport*>(_viewport)->SetOnRelayout({});
    }
    HideToast();
    HideSearchResults();
}

bool HomeApp::Create(const EditorAppInitParas& paras)
{
    SetAppType(paras._appType);

    _catalog = BuildCatalog();
    // An internal page opened through the web app ("https://prettytext.localhost/
    // reader") is the same thing as its catalog tile, so the recent store folds
    // the two into one record instead of showing the tile twice.
    HomeRecentStore::Singleton().SetUrlToTile([this](const std::string& url) -> std::string {
        for (const auto& def : _catalog) {
            if (!def.url.empty() && def.url == url) {
                return def.id;
            }
        }
        return {};
    });
    LoadState();

    _root = new HomeRoot;
    static_cast<HomeRoot*>(_root)->SetOnShortcut([this](const key_info& k) {
        if (k.action != key_action::press) {
            return false;
        }
        if ((k.modifiers & mod_control) != 0 && k.key == key_code::k) {
            FocusSearch();
            return true;
        }
        if (k.key == key_code::slash) {
            FocusSearch();
            return true;
        }
        return false;
    });
    _root->flexGrow(1.f);
    _root->flexShrink(1.f);
    _root->padding(28.f);

    // Google-style header: mascot, name and tagline sit on the centre line, and
    // the field below them is capped so a wide window keeps empty space on both
    // sides instead of turning search into a full-width banner.
    auto* header = new v_layout;
    header->alignItems(YGAlignCenter);
    header->marginBottom(10.f);

    auto* hero = new v_layout;
    hero->alignItems(YGAlignCenter);
    YGNodeStyleSetWidthPercent(hero->node(), 100.f);
    hero->maxWidth(820.f);
    header->addChild(hero);

    auto* brand = new HomeNovaBrand(_view);
    brand->marginBottom(10.f);
    hero->addChild(brand);

    auto* search_box = new HomeSearchBox;
    search_box->init_view(kSearchBoxId, kSearchBoxId);
    YGNodeStyleSetWidthPercent(search_box->node(), 100.f);
    search_box->SetOnAi([this] { AskAIPane(); });
    search_box->SetOnShortcut([this] { FocusSearch(); });
    // The field paints itself, so a focus change has to be pushed: the caret
    // lives in a child and nothing else would repaint the border.
    search_box->SetOnRepaint([this] {
        if (nullptr != _view && nullptr != _searchBox) {
            _view->refresh(*_searchBox);
        }
    });
    hero->addChild(search_box);
    _searchBox = search_box;

    auto* chips = new h_layout;
    chips->flexWrap(YGWrapWrap);
    chips->justifyContent(YGJustifyCenter);
    chips->marginTop(14.f);
    YGNodeStyleSetWidthPercent(chips->node(), 100.f);
    auto add_chip = [this, chips](std::wstring_view zh, std::wstring_view en,
                                  std::function<void()> action) {
        const std::string label = Bilingual(zh, en);
        chips->addChild(new HomeChip(label, HomeLabelWidth(_view, label), std::move(action)));
    };
    // Shell 0 is the first entry of the console settings (cmd.exe); the chip is
    // a shortcut, not a shell picker, so it always lands on that one.
    add_chip(L"打开终端", L"Open terminal", [this] {
        if (nullptr == _view) {
            return;
        }
        // A bare `0` for lp is ambiguous: event_para also has overloads taking
        // a `const context*` and a `std::string`, and the literal converts to
        // all three. Name the type so the int64_t overload wins.
        event_para ep(EditorAppNotify_OpenConsole, 0, int64_t(0));
        ep.custom_paras.push_back(std::string());
        _view->notify(ep);
    });
    add_chip(L"打开设置", L"Open settings", [this] {
        const HomeTileDef* def = FindTile("settings");
        if (nullptr != def) {
            LaunchTile(*def);
        }
    });
    add_chip(L"打开任务管理器", L"Open task manager", [this] {
        const HomeTileDef* def = FindTile("taskmanager");
        if (nullptr != def) {
            LaunchTile(*def);
        }
    });
    // The AI page answers the summary intent from the recent store, so this chip and
    // typing the same words give the same reply.
    add_chip(L"总结我的常用应用", L"Summarize my frequent apps",
             [this] {
        AskAIPane(Bilingual(L"总结我的常用应用",
                            L"summarize my frequently used apps"));
    });
    hero->addChild(chips);
    _root->addChild(header);

    // Everything below the header scrolls: more apps than fit produce a
    // scrollbar in the gutter instead of being cut off.
    auto* viewport = new HomeViewport;
    viewport->SetOnRelayout([this] { Relayout(); });
    _viewport = viewport;
    _root->addChild(viewport);
    v_layout* body = viewport->content();

    g_scroll_wheel = [this](double dy) -> bool {
        if (nullptr == _viewport) {
            return false;
        }
        static_cast<HomeViewport*>(_viewport)->ScrollBy(-dy * 72.0);
        return true;
    };

    auto make_section = [this, body](std::wstring_view zh, std::wstring_view en) -> h_layout* {
        auto* section = new v_layout;
        section->marginBottom(14.f);
        auto* titleBar = new h_layout;
        titleBar->height(24.f);
        titleBar->alignItems(YGAlignCenter);
        auto* title = new HomeText(Bilingual(zh, en), 16.f, ColorId::Text);
        title->ClipToViewport(true);
        titleBar->addChild(title);
        section->addChild(titleBar);
        auto* grid = new h_layout;
        grid->flexWrap(YGWrapWrap);
        section->addChild(grid);
        body->addChild(section);
        return grid;
    };

    _recentGrid = make_section(L"最近使用", L"Recent");
    _appsGrid   = make_section(L"常用应用", L"Apps");

    auto* cmdSection = new v_layout;
    cmdSection->marginBottom(14.f);
    auto* cmdTitle = new HomeText(Bilingual(L"快捷方式", L"Shortcuts"),
                                  16.f, ColorId::Text);
    cmdTitle->ClipToViewport(true);
    cmdSection->addChild(cmdTitle);
    auto* cmdGrid = new h_layout;
    cmdGrid->flexWrap(YGWrapWrap);
    for (const auto& def : _catalog) {
        if (IsCommand(def) && !_state.hidden.count(def.id)) {
            HomeTileCallbacks cb;
            cb.click = [this](const HomeTileDef& d) { LaunchTile(d); };
            cb.context = [this](const HomeTileDef& d, const point& p) { OnTileContextMenu(d, p); };
            cmdGrid->addChild(new HomeTile(def, false, std::move(cb)));
        }
    }
    cmdSection->addChild(cmdGrid);
    body->addChild(cmdSection);

    RebuildGrids();

    // From here on the recent row follows the store: opening a web app or a
    // terminal anywhere in the editor lands here and repaints the strip.
    HomeRecentStore::Singleton().SetChangeHandler([this] {
        if (nullptr != _root && nullptr != _view) {
            RebuildGrids();
        }
    });
    // Shell icons are rasterised asynchronously; repaint once they arrive.
    FileIconCache::Singleton().SetScale(GetView()->get_scale());
    _iconListener = FileIconCache::Singleton().AddListener(_iconWeak, [this] {
        if (nullptr != _recentGrid && nullptr != _view) {
            _view->refresh(*_recentGrid);
        }
    });

    GetView()->RegisterEventHandler(element_text_change, kSearchBoxId,
        [this](const event_para& p, event_out_para&, bool& h) {
            OnSearchTextChange(p.text);
            h = true;
        });
    GetView()->RegisterEventHandler(key_press, kSearchBoxId,
        [this](const event_para& p, event_out_para& o, bool& h) {
            OnSearchKey(p, o);
            h = true;
        });
    return true;
}

void HomeApp::OnViewReady()
{
}

element* HomeApp::GetEditorView() { return _root; }

std::any HomeApp::GetCmd(EditorAppGetCmd cmd)
{
    switch (cmd) {
    case EditorAppGetCmd_GetTitle:
    case EditorAppGetCmd_Tooltip:
        return ZW_UTF2W(PR_STR(PR_STR_MENU_HOME));
    case EditorAppGetCmd_HasIcon:
        return true;
    case EditorAppGetCmd_IconId:
        return int64_t(icons::apps1);
    case EditorAppGetCmd_IconColor:
        return Rgba(74, 222, 128);
    case EditorAppGetCmd_TabMenu:
        return int64_t(ElementUIId_DocTabAppMenu);
    default:
        break;
    }
    return {};
}

void HomeApp::OnThemeChanged()
{
    if (nullptr != _root && nullptr != _view) {
        _view->refresh(*_root);
    }
}

const HomeTileDef* HomeApp::FindTile(const std::string& id) const
{
    for (const auto& def : _catalog) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

HomeTileDef* HomeApp::FindAppByName(const std::string& text)
{
    const std::string q = Lower(Trim(text));
    if (q.empty()) {
        return nullptr;
    }
    for (auto& def : _catalog) {
        if (IsCommand(def)) {
            continue;
        }
        const std::string id = Lower(def.id);
        if (id == q) {
            return &def;
        }
        std::string hay = Lower(def.name + " " + def.category + " " + def.id);
        for (const auto& kw : def.keywords) {
            hay += " " + Lower(kw);
        }
        bool all = true;
        for (const auto& term : SplitWords(q)) {
            if (hay.find(term) == std::string::npos) {
                all = false;
                break;
            }
        }
        if (all) {
            return &def;
        }
    }
    return nullptr;
}

void HomeApp::LoadState()
{
    _state = HomeState{};
    _state.appOrder.reserve(_catalog.size());
    for (const auto& def : _catalog) {
        if (!IsCommand(def)) {
            _state.appOrder.push_back(def.id);
        }
    }

    // The recent row lives in HomeRecentStore now (it also takes web apps and
    // terminals). That store is process-wide and outlives a Home tab, so it is
    // seeded only once: from this file's old "recent" array when there is one,
    // otherwise with the same starter set the web Home shipped with.
    auto seed_recent = [this](const json* doc) {
        HomeRecentStore& store = HomeRecentStore::Singleton();
        if (!store.Empty()) {
            return;
        }
        std::vector<std::string> ids;
        if (nullptr != doc && doc->contains("recent") && (*doc)["recent"].is_array()) {
            for (const auto& item : (*doc)["recent"]) {
                if (item.is_string()) {
                    const std::string id = item.get<std::string>();
                    if (nullptr != FindTile(id)) {
                        ids.push_back(id);
                    }
                }
            }
        } else {
            ids = { "taskmanager", "settings", "reader", "imageviewer" };
        }
        // AddTile() pushes to the front, so replay the list backwards to keep
        // the saved order (most recent first).
        for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
            const HomeTileDef* def = FindTile(*it);
            if (nullptr != def) {
                store.AddTile(*it, def->name);
            }
        }
    };

    std::string raw;
    if (!PrettyUtilsDb::Singleton().GetProperty(kStateKey, raw) || raw.empty()) {
        seed_recent(nullptr);
        return;
    }

    json doc = json::parse(raw, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        LOG(WARNING) << "[HomeApp] invalid saved state, using defaults";
        seed_recent(nullptr);
        return;
    }

    auto load_ids = [this](const json& arr, const char* field) -> std::vector<std::string> {
        std::vector<std::string> result;
        if (!arr.is_array()) {
            return result;
        }
        for (const auto& item : arr) {
            if (item.is_string()) {
                std::string id = item.get<std::string>();
                if (nullptr != FindTile(id)) {
                    result.push_back(id);
                }
            }
        }
        if (result.size() != arr.size()) {
            LOG(WARNING) << "[HomeApp] dropped unknown ids in " << field;
        }
        return result;
    };

    seed_recent(&doc);
    if (doc.contains("appOrder")) {
        auto order = load_ids(doc["appOrder"], "appOrder");
        if (!order.empty()) {
            std::set<std::string> known(order.begin(), order.end());
            for (const auto& def : _catalog) {
                if (!IsCommand(def) && !known.count(def.id)) {
                    order.push_back(def.id);
                }
            }
            _state.appOrder = std::move(order);
        }
    }
    if (doc.contains("pinned")) {
        for (const auto& id : load_ids(doc["pinned"], "pinned")) {
            _state.pinned.insert(id);
        }
    }
}

void HomeApp::SaveState() const
{
    json doc;
    doc["appOrder"]  = _state.appOrder;
    doc["pinned"]    = std::vector<std::string>(_state.pinned.begin(), _state.pinned.end());
    try {
        PrettyUtilsDb::Singleton().SetProperty(kStateKey, doc.dump());
    } catch (const std::exception& e) {
        LOG(ERROR) << "[HomeApp] failed to persist state: " << e.what();
    }
}

std::vector<HomeTileDef> HomeApp::OrderedApps() const
{
    std::map<std::string, size_t> order;
    for (size_t i = 0; i < _state.appOrder.size(); ++i) {
        order[_state.appOrder[i]] = i;
    }

    std::vector<const HomeTileDef*> apps;
    for (const auto& def : _catalog) {
        if (!IsCommand(def) && !_state.hidden.count(def.id)) {
            apps.push_back(&def);
        }
    }
    std::sort(apps.begin(), apps.end(), [&order](const HomeTileDef* a, const HomeTileDef* b) {
        size_t ia = order.count(a->id) ? order[a->id] : size_t(1e9);
        size_t ib = order.count(b->id) ? order[b->id] : size_t(1e9);
        return ia < ib;
    });

    std::vector<HomeTileDef> result;
    result.reserve(apps.size());
    for (const auto* def : apps) {
        result.push_back(*def);
    }
    return result;
}

void HomeApp::RebuildGrids()
{
    if (nullptr == _root || nullptr == _view) {
        return;
    }

    ClearDrag();
    auto rebuild = [this](element* grid, const std::vector<HomeTileDef>& defs, bool compact) {
        while (grid->childCount() > 0) {
            element* child = grid->getChild(static_cast<int>(grid->childCount()) - 1);
            if (nullptr != child) {
                // removeChild() only unlinks the yoga node; the tile is heap
                // owned, and this may run from inside that tile's own click
                // handler, so free it after the current paint pass.
                grid->removeChild(child);
                _view->PostDiffStackTask([child] { delete child; });
            }
        }
        HomeTileCallbacks cb;
        cb.click = [this](const HomeTileDef& d) { LaunchTile(d); };
        cb.context = [this](const HomeTileDef& d, const point& p) { OnTileContextMenu(d, p); };
        cb.dropdown = [this](const HomeTileDef& d, const point& p) { ShowCmdSessions(d, p); };
        cb.drag_start = [this](const HomeTileDef& d) { OnTileDragStart(d.id); };
        cb.drag_move = [this](const point& p) { OnTileDragMove(p); };
        cb.drag_end = [this](const HomeTileDef& d, const point& p) { OnTileDragEnd(p); };
        for (const auto& def : defs) {
            grid->addChild(new HomeTile(def, _state.pinned.count(def.id) > 0, cb, compact));
        }
    };

    rebuild(_recentGrid, BuildRecentDefs(), true);
    rebuild(_appsGrid, OrderedApps(), false);

    _view->layout(_root, true);
    // Hiding a tile shortens the content; keep the offset inside the new range.
    if (nullptr != _viewport) {
        static_cast<HomeViewport*>(_viewport)->EnsureInRange();
    }
}

void HomeApp::Relayout()
{
    if (nullptr != _view && nullptr != _root) {
        _view->layout(_root, true);
    }
}

std::vector<HomeTileDef> HomeApp::BuildRecentDefs()
{
    std::vector<HomeTileDef> defs;
    std::map<std::string, size_t> slots;   // terminal group id -> index in defs

    for (const auto& item : HomeRecentStore::Singleton().Items()) {
        if (HomeRecentKind::cmd == item.kind) {
            // Every directory of one shell shares a single tile; the tile opens
            // the newest one and its caret lists the rest.
            const std::string group = HomeRecentStore::CmdKey(item.index);
            auto slot = slots.find(group);
            if (slot != slots.end()) {
                HomeTileDef& existing = defs[slot->second];
                if (existing.dirs.size() < 10) {
                    existing.dirs.push_back(item.cwd);
                    existing.dir_restore_commands.push_back(item.command);
                }
                continue;
            }
            if (defs.size() >= size_t(kMaxRecent)) {
                break;
            }
            HomeTileDef def;
            def.id          = group;
            def.name        = item.title;
            def.category    = item.cwd;
            def.shell_index = item.index;
            def.icon_path   = item.shell;
            def.glyph       = icons::console;
            def.accent      = AccentForShell(item.index);
            def.dirs.push_back(item.cwd);
            def.dir_restore_commands.push_back(item.command);
            slots[group] = defs.size();
            defs.push_back(std::move(def));
            continue;
        }

        if (HomeRecentKind::web == item.kind) {
            // A catalog page opened before any Home tab existed is stored under
            // its url; its tile record already covers it, so skip the copy.
            bool owned = false;
            for (const auto& tile : _catalog) {
                if (!tile.url.empty() && tile.url == item.url) {
                    owned = true;
                    break;
                }
            }
            if (owned) {
                continue;
            }
            if (defs.size() >= size_t(kMaxRecent)) {
                break;
            }
            HomeTileDef def;
            def.id       = item.key;
            def.url      = item.url;
            def.name     = item.title.empty() ? HostOf(item.url) : item.title;
            def.category = HostOf(item.url);
            def.icon_png = item.icon;
            def.glyph    = icons::web;
            def.accent   = AccentForHost(def.category);
            defs.push_back(std::move(def));
            continue;
        }

        // Catalog tile: reuse its colour, glyph and name, but keep the prefixed
        // key so launch / menu / drag can tell it from the app grid's copy.
        const HomeTileDef* source = FindTile(item.key.substr(5));
        if (nullptr == source || _state.hidden.count(source->id)) {
            continue;
        }
        if (defs.size() >= size_t(kMaxRecent)) {
            break;
        }
        HomeTileDef def = *source;
        def.id = item.key;
        defs.push_back(std::move(def));
    }
    return defs;
}

void HomeApp::LaunchTile(const HomeTileDef& def)
{
    if (HasPrefix(def.id, "web:")) {
        LaunchRecentWeb(def);
        return;
    }
    if (HasPrefix(def.id, "cmd:")) {
        // Clicking the tile itself opens a fresh terminal in the editor's
        // current folder; the saved scene is only restored from the caret list.
        LaunchConsoleNew(def);
        return;
    }
    if (HasPrefix(def.id, "tile:")) {
        const HomeTileDef* source = FindTile(def.id.substr(5));
        if (nullptr != source) {
            LaunchCatalogTile(*source);
        }
        return;
    }
    LaunchCatalogTile(def);
}

void HomeApp::LaunchCatalogTile(const HomeTileDef& def)
{
    // Records it at the head of the recent list; the store notifies us and the
    // strip rebuilds itself.
    HomeRecentStore::Singleton().AddTile(def.id, def.name);

    if (!def.url.empty()) {
        event_para ep(EditorAppNotify_OpenWebApp, 0, -1);
        ep.text = def.url;
        ep.custom_paras.push_back(def.name);
        GetView()->notify(ep);
    } else if (!def.setting.empty()) {
        if (!RunQuickCommand(def.setting)) {
            ShowToast(Bilingual(L"打开失败: ", L"Failed to open: ") + def.name);
        }
    } else if (!def.exe.empty()) {
        if (!LaunchSiblingTool(def.exe)) {
            ShowToast(Bilingual(L"打开失败: ", L"Failed to open: ") + def.name);
        }
    } else if (def.app_type >= 0 && nullptr != _view) {
        event_para ep(EditorAppNotify_OpenApp, 0, def.app_type);
        _view->notify(ep);
    }
}

void HomeApp::LaunchRecentWeb(const HomeTileDef& def)
{
    if (def.url.empty()) {
        return;
    }
    HomeRecentStore::Singleton().AddWeb(def.url, def.name);
    if (nullptr == _view) {
        return;
    }
    event_para ep(EditorAppNotify_OpenWebApp, 0, -1);
    ep.text = def.url;
    ep.custom_paras.push_back(def.name);
    _view->notify(ep);
}

void HomeApp::LaunchConsoleNew(const HomeTileDef& def)
{
    if (def.shell_index < 0 || nullptr == _view) {
        return;
    }
    // No cwd and no command: the host opens the terminal in the editor's
    // current folder. A saved scene (if any) is left untouched for the caret
    // list to restore later.
    event_para ep(EditorAppNotify_OpenConsole, 0, def.shell_index);
    _view->notify(ep);
}

void HomeApp::ShowCmdSessions(const HomeTileDef& def, const point& pos)
{
    if (def.shell_index < 0 || nullptr == _view) {
        return;
    }
    // Every recorded session is listed. One that closed at its prompt has no
    // command and simply reopens a terminal in its folder.
    const auto sessions = CmdSessionRows(def);
    if (sessions.empty()) {
        return;
    }

    basic_menu* menu = new basic_menu(_view, kTileMenuId);
    menu->owner_id(kTileMenuId);
    menu->set_text_menu(true);
    // One row per session, sized to the longest label: a fixed width either
    // cuts long commands or leaves short ones with a mostly empty popup.
    float width = 0.f;
    for (size_t i = 0; i < sessions.size(); ++i) {
        const std::string dir = sessions[i].first.empty()
            ? Bilingual(L"编辑器当前目录", L"Editor's current folder")
            : sessions[i].first;
        std::string label = dir;
        std::string tip = WrapTooltipLine(dir, 90);
        if (!sessions[i].second.empty()) {
            label += "  |  " + sessions[i].second;
            tip += '\n';
            tip += WrapTooltipLine(sessions[i].second, 90);
        }
        menu->addChild(new HomeCmdScenesMenuItem(
            kDirMenuBase + int64_t(i), label, std::move(tip)));
        width = std::max(width, HomeLabelWidth(_view, label));
    }
    const float max_width = std::max(320.f, static_cast<float>(_view->get_region().width()) - 40.f);
    width = std::clamp(width + 36.f, 320.f, std::min(960.f, max_width));

    const HomeTileDef picked = def;
    menu->menu_item_click([this, picked, sessions](const event_para& p) {
        const int64_t index = static_cast<int64_t>(p.lp) - kDirMenuBase;
        if (index < 0 || size_t(index) >= sessions.size()) {
            return;
        }
        const auto& row = sessions[size_t(index)];
        if (row.second.empty()) {
            LaunchRecentCmd(picked, row.first);
        } else {
            RestoreCmdSession(picked, row.first, row.second);
        }
    });

    basic_menu::show_menu(*_view, menu, pos, width);
}

void HomeApp::LaunchRecentCmd(const HomeTileDef& def, const std::string& cwd)
{
    if (def.shell_index < 0 || nullptr == _view) {
        return;
    }
    // The opening tab records itself (it owns the session id the store keys
    // on), so this path only asks the host to create it.
    // Open in the given directory only. A saved scene is intentionally left
    // untouched -- only RestoreCmdSession (caret list double-click) consumes it.
    event_para ep(EditorAppNotify_OpenConsole, 0, def.shell_index);
    ep.custom_paras.push_back(cwd);
    _view->notify(ep);
}

void HomeApp::RestoreCmdSession(const HomeTileDef& def, const std::string& cwd,
                                const std::string& command)
{
    if (def.shell_index < 0 || nullptr == _view) {
        return;
    }
    // Consume that exact scene so a second restore does not replay the command,
    // then open the terminal with cwd + command (custom_paras[0]/[1]). The new
    // tab records itself under its own session id.
    HomeRecentStore::Singleton().TakeCmdRestore(def.shell_index, cwd, command);

    event_para ep(EditorAppNotify_OpenConsole, 0, def.shell_index);
    ep.custom_paras.push_back(cwd);
    if (!command.empty()) {
        ep.custom_paras.push_back(command);
    }
    _view->notify(ep);
}

void HomeApp::ShowDirMenu(const HomeTileDef& def, const point& pos)
{
    if (nullptr == _view || def.dirs.size() < 2) {
        return;
    }
    basic_menu* menu = new basic_menu(_view, kTileMenuId);
    menu->owner_id(kTileMenuId);
    menu->set_text_menu(true);
    for (size_t i = 0; i < def.dirs.size(); ++i) {
        const std::string dir = def.dirs[i].empty()
            ? Bilingual(L"编辑器当前目录", L"Editor's current folder")
            : def.dirs[i];
        menu->add_simple_menu_item(static_cast<int>(kDirMenuBase + int64_t(i)),
                                   EllipsizePath(dir, 56));
    }

    const HomeTileDef picked = def;
    menu->menu_item_click([this, picked](const event_para& p) {
        const int64_t row = static_cast<int64_t>(p.lp) - kDirMenuBase;
        if (row < 0 || size_t(row) >= picked.dirs.size()) {
            return;
        }
        LaunchRecentCmd(picked, picked.dirs[size_t(row)]);
    });

    basic_menu::show_menu(*_view, menu, pos, 320.f);
}

void HomeApp::TogglePin(const std::string& id)
{
    auto it = _state.pinned.find(id);
    if (it != _state.pinned.end()) {
        _state.pinned.erase(it);
    } else {
        _state.pinned.insert(id);
    }
    // Pinning also counts as using it: it belongs at the head of the recent row.
    if (const HomeTileDef* def = FindTile(id)) {
        HomeRecentStore::Singleton().AddTile(id, def->name);
    }
    SaveState();
    RebuildGrids();
}

void HomeApp::HideApp(const std::string& id)
{
    _state.hidden.insert(id);
    HomeRecentStore::Singleton().Remove(HomeRecentStore::TileKey(id));
    SaveState();
    RebuildGrids();
}

void HomeApp::RemoveRecent(const std::string& key)
{
    // A terminal group key removes every directory recorded for that shell.
    HomeRecentStore::Singleton().Remove(key);
}

void HomeApp::OnTileContextMenu(const HomeTileDef& def, const point& pos)
{
    if (nullptr == _view) {
        return;
    }

    const bool recent  = IsRecentKey(def.id);
    const bool shell   = HasPrefix(def.id, "cmd:");
    // A catalog tile keeps its full menu in the recent row; only the dynamic
    // entries (a site, a terminal) cannot be pinned or hidden.
    const bool catalog = !recent || HasPrefix(def.id, "tile:");
    const std::string raw_id = RawTileId(def.id);

    basic_menu* menu = new basic_menu(_view, kTileMenuId);
    menu->owner_id(kTileMenuId);
    menu->set_text_menu(true);

    menu->add_simple_menu_item(kTileMenuOpen,
                               Bilingual(L"打开 ", L"Open ") + def.name);
    // A terminal remembers several folders: list them here too, so the caret
    // corner is a shortcut rather than the only way in.
    if (shell && def.dirs.size() > 1) {
        // This menu opens folders, so the editor's current folder has no row
        // (the Open item above already covers it), and several sessions in one
        // folder are listed once.
        std::vector<size_t> rows;
        for (size_t i = 1; i < def.dirs.size(); ++i) {
            if (def.dirs[i].empty() ||
                std::find(def.dirs.begin(), def.dirs.begin() + i, def.dirs[i]) !=
                    def.dirs.begin() + i) {
                continue;
            }
            rows.push_back(i);
        }
        if (!rows.empty()) {
            menu->add_spacer();
            for (size_t i : rows) {
                menu->add_simple_menu_item(static_cast<int>(kDirMenuBase + int64_t(i)),
                                           EllipsizePath(def.dirs[i], 56));
            }
        }
    }
    if (catalog && !IsCommand(def)) {
        const bool pinned = _state.pinned.count(raw_id) > 0;
        menu->add_simple_menu_item(kTileMenuPin, pinned
            ? Bilingual(L"取消置顶", L"Unpin")
            : Bilingual(L"置顶", L"Pin"));
        menu->add_spacer();
        menu->add_simple_menu_item(kTileMenuHide,
                                   Bilingual(L"隐藏此应用", L"Hide this app"));
    }
    menu->add_simple_menu_item(kTileMenuRemove,
                               Bilingual(L"从最近移除", L"Remove from recent"));

    const HomeTileDef picked = def;
    menu->menu_item_click([this, picked](const event_para& p) {
        const int64_t cmd = static_cast<int64_t>(p.lp);
        if (cmd >= kDirMenuBase) {
            const size_t row = size_t(cmd - kDirMenuBase);
            if (row < picked.dirs.size()) {
                LaunchRecentCmd(picked, picked.dirs[row]);
            }
            return;
        }
        switch (cmd) {
        case kTileMenuOpen:
            LaunchTile(picked);
            break;
        case kTileMenuPin:
            TogglePin(RawTileId(picked.id));
            break;
        case kTileMenuHide:
            HideApp(RawTileId(picked.id));
            break;
        case kTileMenuRemove:
            RemoveRecent(IsRecentKey(picked.id) ? picked.id
                                                : HomeRecentStore::TileKey(picked.id));
            break;
        default:
            break;
        }
    });

    // A terminal menu carries full paths, so it needs the wider layout.
    basic_menu::show_menu(*_view, menu, pos, (shell && def.dirs.size() > 1) ? 340.f : 200.f);
}

std::vector<HomeTileDef> HomeApp::SearchApps(const std::string& text) const
{
    const std::vector<std::string> terms = SplitWords(Lower(text));
    if (terms.empty()) {
        return {};
    }

    std::vector<HomeTileDef> result;
    for (const auto& def : _catalog) {
        if (_state.hidden.count(def.id)) {
            continue;
        }
        std::string hay = Lower(def.name + " " + def.category + " " + def.id);
        for (const auto& kw : def.keywords) {
            hay += " " + Lower(kw);
        }
        bool all = true;
        for (const auto& term : terms) {
            if (hay.find(term) == std::string::npos) {
                all = false;
                break;
            }
        }
        if (all) {
            result.push_back(def);
        }
    }
    return result;
}

void HomeApp::FocusSearch()
{
    if (nullptr == _view) {
        return;
    }
    HomeSearchBox* box = AsHomeSearchBox(_searchBox);
    if (nullptr != box && nullptr != box->box()) {
        _view->set_focus(box->box(), element::focus_request::from_click);
    }
}

void HomeApp::ShowSearchResults()
{
    if (nullptr == _view) {
        return;
    }
    HomeSearchBox* search = AsHomeSearchBox(_searchBox);
    if (nullptr == search || nullptr == search->box()) {
        return;
    }
    basic_menu::check_hide_menu(*_view, nullptr);

    std::vector<std::string> items;
    std::vector<int>         itemIcons;
    items.reserve(_searchResults.size() + 1);
    itemIcons.reserve(_searchResults.size() + 1);
    for (const auto& def : _searchResults) {
        items.push_back(def.name + "  |  " + def.category);
        itemIcons.push_back(static_cast<int>(def.glyph));
    }
    items.push_back(Bilingual(L"询问 AI: ", L"Ask AI: ") + search->box()->value());
    itemIcons.push_back(static_cast<int>(icons::apps1));

    // Icon-bearing menu: basic_menu draws one icon per row only for non-text
    // menus, so build the items directly instead of make_text_menu().
    auto* menu = new basic_menu(_view, kSearchMenuId, menu_position::bottom_right, true);
    menu->set_text_menu(false);
    menu->menu_width(360.f);
    for (size_t i = 0; i < items.size(); ++i) {
        auto* item = menu->add_simple_menu_item(static_cast<int>(kSearchMenuId), items[i]);
        item->icon_id(itemIcons[i]);
    }
    // is_show_menu()/check_hide_menu() match on menu_id(), while FindControl()
    // uses the element id, so both have to move off the search-box id.
    menu->set_id(kSearchMenuId);
    menu->owner_id(kSearchBoxId);
    auto weak = GetWeakPtr();
    menu->menu_item_click([this, weak, items](const event_para& p) {
        if (weak.WasInvalidated()) {
            return;
        }
        auto it = std::find(items.begin(), items.end(), p.text);
        if (it == items.end()) {
            return;
        }
        const int index = static_cast<int>(it - items.begin());
        if (size_t(index) < _searchResults.size()) {
            ChooseSearchResult(index);
        } else {
            // "Ask AI: <text>": the drawer is gone, so this opens the AI pane with the
            // question (AskAIPane() reads and clears the box itself).
            HideSearchResults();
            AskAIPane();
        }
    });
    const rect rc = _searchBox->get_region();
    basic_menu::show_menu(*_view, menu, rc.bottom_left(), rc.width());
}

void HomeApp::HideSearchResults()
{
    if (nullptr != _view && basic_menu::is_show_menu(*_view, kSearchMenuId)) {
        basic_menu::check_hide_menu(*_view, nullptr);
    }
}

void HomeApp::OnSearchTextChange(const std::string& text)
{
    _searchResults = SearchApps(text);
    if (text.empty()) {
        HideSearchResults();
        return;
    }
    ShowSearchResults();
}

void HomeApp::OnSearchKey(const event_para& p, event_out_para& o)
{
    const key_code key = static_cast<key_code>(p.lp);
    if (key != key_code::down && key != key_code::up && key != key_code::enter
        && key != key_code::kp_enter && key != key_code::escape) {
        return;
    }
    if (nullptr == p.ctx) {
        return;
    }
    context const& ctx = *p.ctx;
    basic_menu* menu = dynamic_cast<basic_menu*>(ctx.view.FindControl(kSearchMenuId));

    switch (key) {
    case key_code::escape:
        HideSearchResults();
        o.return_code = element_ret_success;
        return;
    case key_code::down:
    case key_code::up:
        if (nullptr == menu) {
            if (key == key_code::down) {
                ShowSearchResults();
            }
        } else {
            const int64_t highlighted = menu->hight_item();
            const int count = menu->childCount();
            if (count <= 0) {
                o.return_code = element_ret_success;
                return;
            }
            // menu items share one menu_item_id, but their element ids are
            // unique, and that is what hight_item() tracks.
            int index = -1;
            for (int i = 0; i < count; ++i) {
                element* child = menu->getChild(i);
                if (nullptr != child && child->GetId() == highlighted) {
                    index = i;
                    break;
                }
            }
            if (index < 0) {
                // Nothing highlighted yet: Down enters at the first row, Up at
                // the last one.
                index = (key == key_code::down) ? -1 : 0;
            }
            index = (index + ((key == key_code::down) ? 1 : -1) + count) % count;
            if (element* child = menu->getChild(index)) {
                menu->hight_item(child->GetId());
                ctx.view.refresh(menu->get_region());
            }
        }
        o.return_code = element_ret_success;
        return;
    case key_code::enter:
    case key_code::kp_enter: {
        if (nullptr == menu) {
            return;
        }
        const int64_t highlighted = menu->hight_item();
        const int count = menu->childCount();
        int index = 0;
        for (int i = 0; i < count; ++i) {
            element* child = menu->getChild(i);
            if (nullptr != child && child->GetId() == highlighted) {
                index = i;
                break;
            }
        }
        if (element* child = menu->getChild(index)) {
            mouse_button btn{};
            btn.down = true;
            btn.state = mouse_button::left;
            child->click(ctx, btn);
        }
        o.return_code = element_ret_success;
        return;
    }
    default:
        return;
    }
}

void HomeApp::ChooseSearchResult(int index)
{
    HideSearchResults();
    if (index < 0 || size_t(index) >= _searchResults.size()) {
        return;
    }
    const HomeTileDef def = _searchResults[size_t(index)];
    HomeSearchBox* box = AsHomeSearchBox(_searchBox);
    if (nullptr != box && nullptr != box->box()) {
        box->box()->set_text("");
    }
    LaunchTile(def);
}

// ---- Step 3: drag reorder --------------------------------------------------

void HomeApp::OnTileDragStart(const std::string& id)
{
    _dragId = id;
    _dragging = true;
    _dragGrid = nullptr;
    for (element* grid : { _recentGrid, _appsGrid }) {
        if (nullptr == grid) {
            continue;
        }
        for (int i = 0; i < grid->childCount(); ++i) {
            auto* tile = dynamic_cast<HomeTile*>(grid->getChild(i));
            if (nullptr != tile && tile->id() == id) {
                _dragGrid = grid;
                break;
            }
        }
        if (nullptr != _dragGrid) {
            break;
        }
    }
}

int HomeApp::DragHitIndex(element* grid, const point& pos) const
{
    if (nullptr == grid) {
        return -1;
    }
    int best = -1;
    double best_dist = 0.0;
    for (int i = 0; i < grid->childCount(); ++i) {
        element* child = grid->getChild(i);
        if (nullptr == child || nullptr == dynamic_cast<HomeTile*>(child)) {
            continue;
        }
        // isPointInsideRect() is non-const in this fork, hence a mutable local.
        rect rc = child->get_region();
        if (rc.isPointInsideRect(pos)) {
            return i;
        }
        // Fallback: nearest tile centre (handles dropping in a gap/past the end).
        const point c{ (rc.left + rc.right) / 2.0, (rc.top + rc.bottom) / 2.0 };
        const double d = std::fabs(c.x - pos.x) + std::fabs(c.y - pos.y) * 2.0;
        if (best < 0 || d < best_dist) {
            best = i;
            best_dist = d;
        }
    }
    return best;
}

void HomeApp::OnTileDragMove(const point& pos)
{
    if (!_dragging || nullptr == _dragGrid || nullptr == _view) {
        return;
    }
    const int hit = DragHitIndex(_dragGrid, pos);
    for (int i = 0; i < _dragGrid->childCount(); ++i) {
        auto* tile = dynamic_cast<HomeTile*>(_dragGrid->getChild(i));
        if (nullptr != tile) {
            tile->drop_target(i == hit && tile->id() != _dragId);
        }
    }
    _view->refresh(*_dragGrid);
}

void HomeApp::ReorderList(std::vector<std::string>& list, const std::string& src,
                          const std::string& dst)
{
    if (src.empty() || dst.empty() || src == dst) {
        return;
    }
    auto src_it = std::find(list.begin(), list.end(), src);
    if (src_it == list.end()) {
        return;
    }
    list.erase(src_it);
    auto dst_it = std::find(list.begin(), list.end(), dst);
    if (dst_it == list.end()) {
        list.push_back(src);
    } else {
        list.insert(dst_it, src);
    }
}

void HomeApp::ReorderRecent(const std::string& src, const std::string& dst)
{
    // The strip shows one tile per shell, so a drag moves that whole group of
    // directory records while their internal (newest first) order is kept.
    const std::vector<HomeRecentItem> items = HomeRecentStore::Singleton().Items();
    const auto group_of = [](const HomeRecentItem& item) {
        return HomeRecentKind::cmd == item.kind ? HomeRecentStore::CmdKey(item.index)
                                                : item.key;
    };

    std::vector<std::string> groups;
    for (const auto& item : items) {
        const std::string group = group_of(item);
        if (std::find(groups.begin(), groups.end(), group) == groups.end()) {
            groups.push_back(group);
        }
    }
    ReorderList(groups, src, dst);

    std::vector<HomeRecentItem> ordered;
    ordered.reserve(items.size());
    for (const auto& group : groups) {
        for (const auto& item : items) {
            if (group_of(item) == group) {
                ordered.push_back(item);
            }
        }
    }
    HomeRecentStore::Singleton().SetOrder(std::move(ordered));
}

void HomeApp::OnTileDragEnd(const point& pos)
{
    if (!_dragging) {
        return;
    }
    const std::string src = _dragId;
    element* grid = _dragGrid;
    const int hit = DragHitIndex(grid, pos);
    std::string dst;
    if (hit >= 0 && nullptr != grid) {
        auto* tile = dynamic_cast<HomeTile*>(grid->getChild(hit));
        if (nullptr != tile) {
            dst = tile->id();
        }
    }
    ClearDrag();
    if (!dst.empty() && dst != src) {
        if (grid == _recentGrid) {
            ReorderRecent(src, dst);
        } else if (grid == _appsGrid) {
            ReorderList(_state.appOrder, src, dst);
            SaveState();
        }
    }
    RebuildGrids();
}

void HomeApp::ClearDrag()
{
    auto clear = [](element* grid) {
        if (nullptr == grid) {
            return;
        }
        for (int i = 0; i < grid->childCount(); ++i) {
            auto* tile = dynamic_cast<HomeTile*>(grid->getChild(i));
            if (nullptr != tile) {
                tile->drop_target(false);
                tile->dragging(false);
            }
        }
    };
    clear(_recentGrid);
    clear(_appsGrid);
    _dragId.clear();
    _dragGrid = nullptr;
    _dragging = false;
}

// ---- Step 3: toast ---------------------------------------------------------

void HomeApp::ShowToast(const std::string& text)
{
    if (nullptr == _view) {
        return;
    }
    HideToast();
    auto* toast = new HomeToast(_view, text);
    _toastLayer = toast;
    const rect vr = _view->get_region();
    const double w = 300.0, h = 40.0;
    // Whole DIPs for the origin: the layer surface is snapped outward to whole
    // physical pixels, so a fractional origin leaves an unpainted stripe along
    // the top/right/bottom of the surface. At 100% and 200% DPI an integer origin
    // makes that snap a no-op, which keeps the border crisp instead of half a
    // pixel off.
    const double x = std::round(vr.left + (vr.width() - w) / 2.0);
    const double y = std::round(vr.bottom - h - 26.0);
    const rect rc{ x, y, x + w, y + h };
    _view->push_layer(toast);
    toast->set_offset(rc.top_left());
    _view->layout(toast, nullptr, rc);

    auto weak = GetWeakPtr();
    _toastTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _toastTask, 2600, [this, weak] {
            if (weak.WasInvalidated()) {
                return;
            }
            HideToast();
        });
}

void HomeApp::HideToast()
{
    if (_toastTask >= 0) {
        TaskManager::Singleton().CancelDelayTask(_toastTask);
        _toastTask = -1;
    }
    if (nullptr != _toastLayer) {
        layer* layer_ptr = static_cast<layer*>(_toastLayer);
        if (nullptr != _view) {
            _view->remove(layer_ptr);
            // remove() only detaches; the layer itself is heap-owned here, so
            // drop it once the current paint/message pass is done (menu does
            // the same through PostDiffStackTask).
            _view->PostDiffStackTask([layer_ptr] { delete layer_ptr; });
        }
        _toastLayer = nullptr;
    }
}

// ---- AI pane ---------------------------------------------------------------

void HomeApp::AskAIPane()
{
    // Hero AI pill or the "Ask AI" menu entry: hand over whatever is typed, then open the
    // pane. The box is cleared so the same text is not sent twice.
    std::string question;
    if (auto* input = AsHomeSearchBox(_searchBox); nullptr != input && nullptr != input->box()) {
        question = Trim(input->box()->value());
        input->box()->set_text("");
    }
    AskAIPane(question);
}

void HomeApp::AskAIPane(const std::string& question)
{
    if (nullptr == _view) {
        return;
    }
    const std::string q = Trim(question);
    if (!q.empty()) {
        // The WebView page pulls this itself (on mount, or when the host pings it), so a
        // question asked before the page has finished loading is not lost.
        WebAppMsgHander::SetPendingAiAsk(q);
    }
    // The third argument has to be typed: a bare 0 also matches the `const context*`
    // and `std::string` overloads and makes the call ambiguous.
    event_para ep(EditorAppNotify_OpenAIPane, GetId(), int64_t(0));
    ep.text = q;   // non-empty tells the host to ping the page right away
    _view->notify(ep);
}

} // namespace editor_app
