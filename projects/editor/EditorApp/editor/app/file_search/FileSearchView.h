#pragma once
#include "ElementUI/include/ElementUI.h"
#include "SearchFileList.h"

namespace editor_app {
  class FileSearchViewRoot : public v_layout {
  public:
      int get_event_ability() override;
      void set_cmd(set_cmd_id cmd, std::any data)  override;
      void notify(const event_para& ep, event_out_para& eop);
      element* hit_test(context const& ctx, const point& p, int event_type = event_mouse) override;
      int mouse_interact() const override;

      void start_loading_animation();
      void stop_loading_animation();
      void set_region(const rect &val) override;
      bool GetLoading() const { return _loading; }
      void SetLoading(bool val) { _loading = val; }
  protected:
      std::unique_ptr<loading_animation> _loadingAnimation;
      bool _loading = false;
  };

  class FileSearchView {
    friend class FileSearchApp;
  private:
    int64_t _fileTypeSelectBtnId= 0;
    int64_t _checkboxCaseId     = 0;
    int64_t _checkSkipGitId     = 0;
    int64_t _checkWordId        = 0;
    int64_t _checkSkipBinId     = 0;
    int64_t _optionNameSearchId = 0;
    FileSearchViewRoot* _rootElement = nullptr;
  public:
    bool GetSearchParas(view& view_, FileSearchParas& paras);
    int make_controls(element& parent,view& view_,element_ui::ListView *listView);
    FileSearchViewRoot* RootElement() const { return _rootElement; }
    void StartSearch();
    void StopSearch();
  };
}