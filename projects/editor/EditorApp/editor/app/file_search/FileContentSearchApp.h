#pragma once
#define  MAX_SEARCH_FILE_SIZE   (1024*1024*1024)
namespace editor_app {
    enum SAERCHREPLACE_STATUS
    {
        SAERCHREPLACE_FILE_START = 1 << 3
        , SAERCHREPLACE_FILE_DATA = 1 << 5
    };

    typedef struct _tagContentSearchFile {
        int           type;
        unsigned char path[4096];
        int           posLen;
        int           pos[1];
    } ContentSearchFile;

    typedef struct _tagContentSearchLine {
        int           type;
        int           occureOffset;
        int           count;
        int           dispayOffset;
        int           textLen;
        unsigned char text[1];
    } ContentSearchLine;

    typedef struct _tagContentSearchItem {
        std::wstring  path;
        element_ui::TreeBaseItem* treeItem;
    } ContentSearchItem;

  class FileContentSearchApp:public EditorApp
  {
  public:
    static void GetSearchAppContext(TextDrawContext& drawContext);

    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;

  private:
    ZwVirtuallLinearMemBuf   _contentPosArray;
    ZwBoyerMooreWrapper _bmSearch;
    std::unique_ptr<ZwBlockBuffer> _searchResultCache;
    int64_t         _lastUpdateStatusTick = 0;
    std::wstring    _searchText;
    bool            _isSkipBin = false;
    ZwVirtuallLinearMemBuf       _fileContentCache;
    ZwVirtuallLinearMemBuf       _cacheBuf;
    editor_model::FileContentSearchResult* _curFileCententResult = nullptr;
    ZwKmpSearch<unsigned char>   _kmpSearch;
    std::map<std::wstring, editor_model::FileContentSearchResult*> _searchFileResults;
    std::unique_ptr<ZwThreadRunner> _threadRunner;
    std::unique_ptr<ThreadSafeQueue<ContentSearchItem>> _queue;
    element_ui::TreeData* _treeData = nullptr;
    bool  _isEndInputFilePath = false;
    std::atomic<bool>* _isExitProc = nullptr;
    // UI thread only: per-file progress is published only while this (when set) is true.
    std::function<bool()> _statusForegroundGate;
  public:
    FileContentSearchApp(view* _view);
    ~FileContentSearchApp();
    std::string GetName() override { return "FileContentSearchApp"; }

    // Foreground gate for the per-file progress on the status bar. The shared app serves
    // both the file-search tab (no gate, legacy behaviour) and the Explorer content
    // search; the host sets a predicate that returns true only while it owns the info
    // slot, so a background search never overwrites what the foreground view shows.
    // Called on the UI thread only. nullptr (the default) keeps publishing progress.
    void SetStatusForegroundGate(std::function<bool()> gate) { _statusForegroundGate = std::move(gate); }

    void LoadSetting() override;
    bool Create(const EditorAppInitParas& paras)  override;
    bool TokenizerLine(editor_app::TextDrawContext& drawContext) override;
    bool click(context const& ctx,const mouse_button& btn, editor_app::LinePointInfo& linePointInfo)  override;
    std::any GetCmd(EditorAppGetCmd cmd) override;
    void Clear();
    bool SetSearchParas(const FileSearchParas& searchParas);
    void EndInputFilePath();
    void EndSearch();
    //void AddSearchResult(editor_model::TextModel* model,editor_model::SearchLineResult* res, std::vector<SearchResultSegout>& segmentResults);
    void OnIdle(int64_t idleCnt) override;
    bool GotoSearchOccurPos(EditorApp* app, int occurPos);
    void GetViewSearchPosInfo(EditorApp* app, editor_model::FileContentSearchResult* res);
    bool HasSearchResult(const std::wstring& path) const;
    //int  GetNearestItem(ZwEditorView* pEditorView, POINT& pt, int nCloumn, int& adjustLen);
    //BOOL GetPosInfoByOccurIndex(ZwEditorView* pEditorView, int nOccurIndex, POINT& pt);
    //int  Search(editor_model::TextModel* model,int64_t appid, const  editor_model::SearchInputPara& inPara);
    //std::unique_ptr<editor_app::SearchAppContext> GetSearchAppContext(int64_t appid);
    void TokenizerHostApp(TextDrawContext& drawContext);
    int OnFindFile(std::wstring& path, WIN32_FIND_DATA& pFindData);
    int SearchContent(const wchar_t* path);
    void AddContentSearchPath(const std::wstring& path, element_ui::TreeBaseItem* treeItem);
    int SearchFileData(int fileLen);
    int CacheSearchResult(const wchar_t* path,int totalCount, int* posArr, int fileSize);
    void CacheSearchFile(const std::string& path, int occureCount);
    void CacheSearchLine(int occurOffset, int occurCount, int displayStart, const unsigned char* data, int len);
    void AddSearchFileInfo(ContentSearchFile* p);
    void AddSearchLineInfo(ContentSearchLine* p);
    void FileContentSearchProc(std::atomic<bool>& stopFlag);
  };
}