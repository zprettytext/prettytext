#include "stdafx.h"
#include "StatusBar.h"

namespace element_ui {
static StatusBar *_statusBar = nullptr;
StatusBar *StatusBar::Create(view *view_)
{
  if (_statusBar == nullptr) {
    _statusBar = new StatusBar(view_);
  }
  return _statusBar;
}

void StatusBar::Set(StatusBar *bar)
{
  _statusBar = bar;
}

StatusBar *StatusBar::Get()
{
  return _statusBar;
}

void StatusBar::CheckUpdateItemDisplayText(int index, const std::string &displayText)
{
  auto statusBar = element_ui::StatusBar::Get();
  if (statusBar) {
    statusBar->UpdateItemDisplayText(index, displayText);
  }
}

void StatusBar::AddItem(const StatusBarItem &it)
{
  _items.emplace_back(it);
}

void StatusBar::UpdateItemDisplayText(int index, const std::string &displayText)
{
  if (index >= 0 && index < _items.size()) {
    auto &item = _items[index];
    if (item.displayText == displayText) {
      return;
    }

    // An empty slot reserves no width, so filling or emptying it moves the other items.
    const bool widthChanged = item.displayText.empty() != displayText.empty();
    item.displayText        = displayText;

    if (widthChanged) {
      RecalcItemPositions();
      _view->refresh(_region);
      return;
    }

    if (index < _itemPosInfo.size())
    {
      rect rc = _region;
      rc.left += _itemPosInfo[index].computerStart;
      rc.right = rc.left + _itemPosInfo[index].computerWidth;
      _view->refresh(rc);
    }
  }
}

void StatusBar::ClearItemDisplayTexts(int firstIndex, int lastIndex)
{
  if (firstIndex < 0) {
    firstIndex = 0;
  }
  if (lastIndex >= (int)_items.size()) {
    lastIndex = (int)_items.size() - 1;
  }
  for (int i = firstIndex; i <= lastIndex; i++) {
    UpdateItemDisplayText(i, "");
  }
}

view_limits StatusBar::limits(context const &ctx) const
{
  return {{0, 23.f}, {full_extent, 23.f}};
}

void StatusBar::set_region(const rect &val)
{
  element::set_region(val);
  RecalcItemPositions();
}

void StatusBar::RecalcItemPositions()
{
  _itemPosInfo.resize(_items.size());
  float leftWidth = _region.width();
  for (int i = (int)_items.size() - 1; i >= 0; i--) {
    auto &item    = _items[i];
    auto &itemPos = _itemPosInfo[i];

    float width = 0.f;
    if (0 == i) {
      // The left slot takes whatever the other slots leave.
      width = leftWidth - 5.f;
    } else if (!item.displayText.empty()) {
      width = item.isPercent ? leftWidth * item.width : item.width;
    }

    leftWidth -= width;
    itemPos.computerStart = leftWidth;
    itemPos.computerWidth = width;
  }
}

bool StatusBar::cursor(context const &ctx, point p, cursor_tracking status, cursor_type &cursorType)
{
  /*if (status == cursor_tracking::leaving) {
      rect rc;
      if (_hoverIndex >= 0 && GetItemRect(_hoverIndex, rc)) {
          _hoverIndex = -1;
          ctx.view.refresh(rc);
      }
      popup_tooltip::hide_tooltip(ctx.view);
      return true;
  }

  int hoverIndex = GetItemIndex(p);
  if (_hoverIndex != hoverIndex) {
      rect rc;
      if (GetItemRect(_hoverIndex, rc)) {
          ctx.view.refresh(rc);
      }
      if (GetItemRect(hoverIndex, rc)) {
          ctx.view.refresh(rc);
      }
      _hoverIndex = hoverIndex;
  }
  if (status == cursor_tracking::hovering) {
      float columnStart = 0.f;
      int index         = _listData->GetHitColumn(p, ctx.bounds, columnStart);
      auto &itemList    = _listData->GetItemList();
      auto item         = itemList.GetItemByPosition(_hoverIndex);

      std::string text = _client->GetToottipText(index, item);
      if (!text.empty()) {
          rect rc;
          StatusBar::GetItemRect(_hoverIndex, rc);
          popup_tooltip::show_tooltip(ctx, GetId(), {columnStart + 3.f, rc.bottom + 10.f}, text);
      } else {
          popup_tooltip::hide_tooltip(ctx.view);
      }
  }

  cursorType = cursor_type::arrow;*/
  return true;
}

int StatusBar::get_hit_item(const point &pt)
{
  auto rc = get_region();
  if (pt.x < rc.left) {
    return -1;
  }

  for (int i = 0; i < _items.size(); i++) {
    float right = rc.left + _itemPosInfo[i].computerWidth + _itemPosInfo[i].computerStart;
    if (right > pt.x) {
      return i;
    }
  }
  return -1;
}

void StatusBar::draw(context const &ctx)
{
  ctx.canvas.SetColor(rgba(60, 61, 62, 255));
  ctx.canvas.FillRect(_region);


  ctx.canvas.SetColor(rgba(200, 200, 200, 255));
  for (int i = 0; i < _items.size(); i++) {
    rect rc  =_region.move(_itemPosInfo[i].computerStart, 0);
    rc.right = rc.left + _itemPosInfo[i].computerWidth;
    if (!_items[i].displayText.empty()) {
      ctx.canvas.FillText(_items[i].displayText.c_str(), rc, _items[i].textAlign);
    }
  }

  ///*ctx.canvas.SetColor(rgba(236, 118, 0, 128));
  // ctx.canvas.FillRoundRect(ctx.bounds, 3);*/

  // auto &itemList    = _listData->GetItemList();
  // auto columnWidths = _listData->GetColumnWidths(ctx.bounds.width());

  // if (itemList._size > 0) {
  //     int startDrawItem = GetItemIndex(ctx.bounds.top_left());

  //    rect rc;
  //    GetItemRect(startDrawItem, rc);

  //    for (int i = startDrawItem; i < itemList._size; i++) {
  //        auto it = std::find(_selItems.begin(), _selItems.end(), i);
  //        if (it != _selItems.end()) {
  //            ctx.canvas.SetColor(rgba(0, 0, 99, 255));
  //            ctx.canvas.FillRect(rc);
  //        } else if (_hoverIndex == i) {
  //            ctx.canvas.SetColor(rgba(33, 33, 33, 255));
  //            ctx.canvas.FillRect(rc);
  //        }

  //        auto item   = itemList.GetItemByPosition(i);
  //        rect rcDraw = rc;
  //        for (int j = 0; j < columnWidths.size(); j++) {
  //            rcDraw.right = rcDraw.left + columnWidths[j];
  //            _client->DrawListItem(ctx, j, rcDraw, item);
  //            rcDraw.left = rcDraw.right;
  //        }
  //        rc = rc.move(0, _itemHeight);
  //        if (rc.top >= ctx.bounds.bottom) {
  //            break;
  //        }
  //    }
  //}

  // rect rc = ctx.bounds;
  // ctx.canvas.SetColor(rgba(128, 128, 128, 255));
  // ctx.canvas.SetLineWidth(0.6f);
  // for (int i = 0; i < columnWidths.size(); i++) {
  //     rc.right = rc.left + columnWidths[i];
  //     ctx.canvas.DrawLine(rc.top_right(), rc.bottom_right());
  //     rc.left = rc.right;
  // }
}

std::any StatusBar::get_cmd(get_cmd_id cmd) const
{
  return element::get_cmd(cmd);
}

bool StatusBar::click(context const &ctx, mouse_button btn)
{
  return true;
}
} // namespace element_ui
