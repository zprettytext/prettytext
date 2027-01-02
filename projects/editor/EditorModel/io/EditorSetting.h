#pragma once

namespace editor_model {
struct Font {
  std::string name;
  std::string defaultName;
  short _size;
  int _style;
};

struct Color {
  unsigned color;
  operator COLORREF() const { return color; }
};

struct NameValue {
  std::string name;
  std::string value;
};

struct AppCmd {
  std::vector<NameValue> items;
};

struct Language {
  std::string name;
  std::string ext;
  std::string allExt;
  std::string trait;
  std::string setEnvironment;
  std::string compileCommand;
  std::string runCommand;
  std::string formatCommand;
  std::string syntaxFile;
  std::string lineNote;
  std::string blockNote;
  int tabWidth = 4;
  int flags    = 0;
};

struct NoteConfig {
  std::string dbsrv;
  std::string dbuser;
  std::string dbpassword;
  bool softTab = true;
  int  tabLen = 4;
};

struct ClipConfig {
  bool softTab = true;
  int  tabLen = 4;
};

// crFront/crBack are packed as bytes r,g,b,a (little-endian => 0xAABBGGRR).
typedef struct _tagTextAttribute {
  uint32_t crFront = 0;
  uint32_t crBack  = 0;
  int nDrawMode    = 0;
} TEXTATTRIBUTE;

class EDITOR_MODEL_EXPORT EditorSetting : public ZwSingleton<EditorSetting>
{
public:
    void LoadSettingCache();
    void ReleaseSettingCache();
    bool LoadSettingFromJson(const std::wstring &path);

    void ReadSetting(void *data);

    void LoadCodePagesFromJson();
    void UpdateSetting();
    const std::vector<CodepageInfo> &GetCodePages() { return _codePages; }
    Language *GetLanguage(const std::string &name);
    std::vector<NameValue> GetAllLanguageFileTypes();
    std::string DetectFileLanguageFromPath(ZwStringW &filePath);
    bool GetKey(const std::string &key, void *res);
    bool SetKey(const std::string &key, const void *value);
    const std::string& GetThemeName() const { return _themeName; }
    void SetThemeName(const std::string& name) { _themeName = name; }
    const std::string& GetLanguage() const { return _language; }
    bool KeepRawDump() const { return _keepRawDump; }
    bool SidebarCollapsed() const { return _sidebarCollapsed; }
    bool BottombarCollapsed() const { return _bottombarCollapsed; }
    // ConPTY backend selected in the settings page ("terminal.backend"):
    // "wt" | "inproc". Empty means "not configured".
    const std::string& TerminalBackend() const { return _terminalBackend; }
    void SetSettingChangeFn(std::function<void()> fn) { _settingChangeFn = std::move(fn); }

public:
    std::vector<NameValue> _customCmds;
    std::vector<Language> _languages;
    std::string _pickColorShortcut;
    std::string _screenshotColorShortcut;
    AppCmd _cmd;

private:
    std::vector<CodepageInfo> _codePages;
    int64_t _upSettingFileTask = -1;
    std::string _themeName;
    std::string _language;
    std::string _terminalBackend;
    int _jsonSettingReferCount = 0;
    bool _sidebarCollapsed     = false;
    bool _bottombarCollapsed   = false;
    bool _keepRawDump          = false;
    std::function<void()> _settingChangeFn;
};

} // namespace 