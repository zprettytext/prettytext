#pragma  once
#pragma warning(disable:4275)

namespace editor_app {
    class AppMgr
    {
    public:
        AppMgr();
        ~AppMgr() {};
        void Reset();
        void AddApp(BaseApp* pView);
        void UpdateSetting();
        int OnViewClose(BaseApp* pView);
        void OnViewDestroy(BaseApp* pView);
        BOOL CheckSwitchToFileView(const TCHAR* lpszFilePath);
        BOOL UpdateViewFilePath(const TCHAR* lpszOldPath, const TCHAR* lpszNewPath);
        BOOL SetCurrentViewByFilePath(const wchar_t* lpszPath, int gotoOccurPos = -1);
        BOOL CloseViewByFilePath(const wchar_t* lpszPath);
        //ZwBoyerMooreWrapper *GetSingleSelSearchByView(EditorApp* pView);
        BaseApp* FindApp(int64_t id);
        void CheckFileSaveOnExit(const std::function<void()>& exitClosure);
        void CheckDeleteApp(int64_t id, const std::function<void(bool)>& cb);
        bool DeleteApp(int64_t id);
        EditorApp* FindEditorApp(int64_t id);
        void OnIdle(int64_t idleCnt);
        std::vector<std::string> GetAllAppURI();
        BaseApp* GetSpecialEditApp(int appType);
        BOOL IsForegroundApp(EditorApp* pView) { return pView->GetId() == _foregroundAppId; }
        BaseApp* FindApp(const std::string& uri);
        int  CheckFileModify();
        int  CheckSaveOnExitApp();
        int  OnFileModify(EditorModel* pModel, int reloadOption);
        void OnChangeTheme();
        void SetForegroundApp(EditorApp* pView) {
            _foregroundAppId = pView->GetId();
        }
        int64_t GetForegroundApp(){return _foregroundAppId;}
        void ClearSearchInfo(int searchIndex);
        void SaveAll();
        void IterateALlEditorApp(const std::function<bool(BaseApp*)>& cb);
        bool GetLastWindowPlacement(WINDOWPLACEMENT& wp);
    public:
        std::map<int64_t, BaseApp*> _appViewList;
        int64_t _foregroundAppId = 0;

    private:
        int64_t    _lastCheckModfyTime = 0;
    };
}