#include "stdafx.h"
#include "EditorStatusBar.h"
#include "EditorHelper.h"
#include "editor/EditorModel/syntax/SyntaxService.h"

namespace editor_app
{
 EditorStatusBar::EditorStatusBar(view* view_):StatusBar(view_)
 {
     // The editor items (1..7) start empty: only a text editor publishes them, and it does
     // so every time it becomes foreground. The widths reserve the slots.
     static_assert(int_log2(EditorAppStatusBar_FileSize) == 1 &&
                       int_log2(EditorAppStatusBar_Encode) == 7,
                   "the text editor items must stay the contiguous range 1..7");
     AddItem({0,  PR_STR(PR_STR_STATUS_READY), false, false});  //0 EditorAppStatusBar_Info
     AddItem({120.f, "", false, false});    //1 EditorAppStatusBar_FileSize
     AddItem({80.f, "", false, true});      //2 EditorAppStatusBar_Language
     AddItem({50.f, "", false, true}); //3 EditorAppStatusBar_Tab
     AddItem({150.f, "", false, false});     //4 EditorAppStatusBar_LineCol
     AddItem({60.f, "", false, false});     //5 EditorAppStatusBar_Unicode
     AddItem({40.f, "", false, false});  //6 EditorAppStatusBar_Enter
     AddItem({50.f, "", false, true});      //7 EditorAppStatusBar_Encode
     //8 EditorAppStatusBar_IndexService: written by ExplorerModel::OnServiceState (pushed).
     // Wide enough for "Index: ready (gen <n>)": the item draws with an ellipsis, and the
     // generation number made it a few pixels wider than the old 190. It hugs the right
     // edge of the bar, so the text is right aligned inside the slot.
     AddItem({260.f, "", false, false, align::middle | align::right | align::shorter});

    view_->RegisterEventHandler(EditorAppControlId_StatusBarLanguage, 0,
      [](const event_para& ep, event_out_para& o, bool& h) mutable {
        auto editApp = EditorSI.GetAppMgr().FindEditorApp(EditorSI.GetAppMgr().GetForegroundApp());
        if (!editApp || !IsTextEditorApp(editApp->GetAppType())) return;
        
        std::vector<std::wstring> languages;
        GetAllLanguages(languages);
        auto name = ZW_UTF2W(ep.text);

        for (auto& it : languages) {
            if (it == name) {
                editApp->GetEditModel()->SetLanguage(ZW_W2UTF(it));
                editApp->GetEditModel()->RequestHighlight();
                break;
            }
        }
        h = true;
      });

    view_->RegisterEventHandler(EditorAppControlId_StatusBarTab, 0,
      [](const event_para& ep, event_out_para& o, bool& h) mutable {
        auto editApp = EditorSI.GetAppMgr().FindEditorApp(EditorSI.GetAppMgr().GetForegroundApp());
        if (!editApp || !IsTextEditorApp(editApp->GetAppType())) return;

        auto* editorModel = editApp->GetEditModel();
        const std::string softSpace    = PR_STR(PR_STR_STATUS_SOFT_SPACE);
        const std::string displaySpace = PR_STR(PR_STR_STATUS_DISPLAY_SPACE);
        const int oldTabLen = editorModel->GetLineTrait()->_tab_len;
        if (ep.text == "2" || ep.text == "+2") {
            editorModel->GetLineTrait()->_tab_len = 2;
        } else if (ep.text == "4" || ep.text == "+4") {
            editorModel->GetLineTrait()->_tab_len = 4;
        } else if (ep.text == "8" || ep.text == "+8") {
            editorModel->GetLineTrait()->_tab_len = 8;
        } else if (ep.text == softSpace || ep.text == "+" + softSpace) {
            editorModel->GetLineTrait()->_flags.SwitchStatus(TEXTLINETRAIT_FLAGS_SOFTTAB);
        } else if (ep.text == displaySpace || ep.text == "+" + displaySpace) {
            editorModel->GetLineTrait()->_flags.SwitchStatus(TEXTLINETRAIT_FLAGS_SHOWSPACE);
        }

        const bool tabSizeChanged = editorModel->GetLineTrait()->_tab_len != oldTabLen;
        editorModel->UpdateStatusBar(EditorAppStatusBar_Tab);
        auto* editView = editApp->GetEditView();
        if (tabSizeChanged && editView) {
            editView->OnTabSizeChanged();
        } else {
            editApp->GetView()->refresh();
        }
        h = true;
      });

    view_->RegisterEventHandler(EditorAppControlId_StatusBarEnterMode, 0,
      [](const event_para& ep, event_out_para& o, bool& h) mutable {
        auto editApp = EditorSI.GetAppMgr().FindEditorApp(EditorSI.GetAppMgr().GetForegroundApp());
        if (!editApp || !IsTextEditorApp(editApp->GetAppType())) return;

        auto* editorModel = editApp->GetEditModel();
        std::string modeText = ep.text;
        if (!modeText.empty() && modeText[0] == '+') {
            modeText = modeText.substr(1);
        }
        
        for (int i = 0; i <= 2; i++) {
            auto p = editor_model::GetNewLineModeByType(i);
            if (p && ZW_W2UTF(p->name) == modeText) {
                editorModel->SetSaveEnterMode(p);
                editorModel->UpdateStatusBar(EditorAppStatusBar_Enter);
                break;
            }
        }
        h = true;
      });

    view_->RegisterEventHandler(EditorAppControlId_StatusBarEncoding,0 ,
        [](const event_para& ep, event_out_para& o, bool& h) mutable {
        auto editApp = EditorSI.GetAppMgr().FindEditorApp(EditorSI.GetAppMgr().GetForegroundApp());
        if (!editApp || !IsTextEditorApp(editApp->GetAppType())) return;

        std::vector<editor_model::CodepageInfo> codePages;
        GetAllCodepageInfos(codePages);
        auto name = ZW_UTF2W(ep.text);

        for (auto& it : codePages) {
            if (it.name == name) {
                editApp->GetEditModel()->ReloadFile(it.codePage);
                editApp->GetEditModel()->UpdateStatusBar(EditorAppStatusBar_Encode);
                break;
            }
        }
        h = true;
        });
 }

void EditorStatusBar::ClearTextItems()
{
  auto* statusBar = StatusBar::Get();
  if (nullptr != statusBar) {
    statusBar->ClearItemDisplayTexts(int_log2(EditorAppStatusBar_FileSize),
                                     int_log2(EditorAppStatusBar_Encode));
  }
}

bool EditorStatusBar::click(context const &ctx, mouse_button btn) 
{
  auto editApp = EditorSI.GetAppMgr().FindEditorApp(EditorSI.GetAppMgr().GetForegroundApp());
  if (!editApp || !IsTextEditorApp(editApp->GetAppType()))
  {
    return true;
  }
 
  if (btn.down && btn.state == mouse_button::left) {
    int index = get_hit_item(btn.pos);
    switch (index) {
    case 2: {
      std::vector<std::wstring> languages;
      GetAllLanguages(languages);
      std::vector<std::string> items;
      for (const auto& it : languages) {
          std::string text = ZW_W2UTF(it);
          // Only offer languages that can actually be highlighted, plus the
          // plain-text mode and whatever is currently active.
          if (text != DEFAULT_LANGUAGE && text != _items[2].displayText &&
              !syntax::SyntaxService::IsLanguageSupported(text)) {
              continue;
          }
          if (_items[2].displayText == text) {
              text = "+" + text;
          }
          items.push_back(text);
      }
      basic_menu::show_text_menu(ctx.view, EditorAppControlId_StatusBarLanguage, items, btn.pos.move(3.f, 0), 0, false, 100.f);
    } break;
    case 3: {
      auto* editorModel = editApp->GetEditModel();
      std::vector<std::string> items;

      if (2 == editorModel->GetLineTrait()->_tab_len) {
        items.push_back("+2");
      } else {
        items.push_back("2");
      }

      if (4 == editorModel->GetLineTrait()->_tab_len) {
        items.push_back("+4");
      } else {
        items.push_back("4");
      }

      if (8 == editorModel->GetLineTrait()->_tab_len) {
        items.push_back("+8");
      } else {
        items.push_back("8");
      }

      const std::string softSpace    = PR_STR(PR_STR_STATUS_SOFT_SPACE);
      const std::string displaySpace = PR_STR(PR_STR_STATUS_DISPLAY_SPACE);
      if (!editorModel->GetLineTrait()->_flags.GetStatus(TEXTLINETRAIT_FLAGS_SOFTTAB)) {
        items.push_back(softSpace);
      } else {
        items.push_back("+" + softSpace);
      }

      if (!editorModel->GetLineTrait()->_flags.GetStatus(TEXTLINETRAIT_FLAGS_SHOWSPACE)) {
        items.push_back(displaySpace);
      } else {
        items.push_back("+" + displaySpace);
      }

      basic_menu::show_text_menu(ctx.view, EditorAppControlId_StatusBarTab, items, btn.pos.move(3.f, 0), 0, false, 130.f);
    } break;
    case 6: {
      editor_model::EnterMode *p = nullptr;
      std::vector<std::string> items;
      for (int i = 0; i <= 2; i++) {
        p = editor_model::GetNewLineModeByType(i);
        if (p) {
          std::string text;
          if (_items[6].displayText == ZW_W2UTF(p->name)) {
            text += "+";
          }
          text += ZW_W2UTF(p->name);
          items.push_back(text);
        }
      }
      basic_menu::show_text_menu(ctx.view, EditorAppControlId_StatusBarEnterMode, items, btn.pos.move(3.f, 0), 0, false, 100.f);
    } break;
    case 7: {
      std::vector<editor_model::CodepageInfo> codePages;
      GetAllCodepageInfos(codePages);
      std::vector<std::string> items;
      auto* editorModel = editApp->GetEditModel();
      for (const auto &it : codePages) {
        std::string text = ZW_W2UTF(it.name);
        if (it.codePage == editorModel->GetCodepage()) {
            text = "+" + text;
        }
        items.push_back(text);
      }

      basic_menu::show_text_menu(ctx.view, EditorAppControlId_StatusBarEncoding, items, btn.pos.move(3.f, 0), 0, false, 230.f);
    } break;
    default: break;
    }
  }
  return true;
}

} // namespace element_ui
