#include "stdafx.h"
#include "ListHeaderView.h"

#include <algorithm>
#include <cmath>

namespace element_ui {
  namespace {
    // Half-width of the grab zone around a column boundary, and the narrowest a
    // column may become while dragging.
    constexpr float kResizeGrab     = 3.f;
    constexpr float kMinColumnWidth = 24.f;
  }

  ListHeaderView::ListHeaderView(ListData* listData):_listData(listData)
  {
    
  }

  int ListHeaderView::GetResizeColumn(float x) const
  {
    if (nullptr == _listData) return -1;
    auto& header = _listData->GetHeads();
    float right  = _region.left;
    for (int i = 0; i + 1 < (int)header.size(); i++) {
      right += header[i].calculatedWidth;
      // A divider is only draggable when both columns around it are visible.
      if (header[i].visible && header[i + 1].visible &&
          std::fabs(x - right) <= kResizeGrab) return i;
    }
    return -1;
  }
  
  view_limits ListHeaderView::limits(context const& ctx) const
  {
    return {
        {0, 20.f}
      , {full_extent, 20.f}
    };
  }

  void ListHeaderView::draw(context const& ctx)
  {
    auto &header = _listData->GetHeads();

    // Last visible column: its divider would land on the header's right edge, which the
    // owner can drop (see ListData::SetHideEdgeDivider).
    int lastVisible = -1;
    for (int i = 0; i < (int)header.size(); i++) {
      if (header[i].visible) lastVisible = i;
    }
    const bool hideEdge = _listData->HideEdgeDivider();

    rect rc = _region;

    ctx.canvas.SetColor(rgba(60, 61, 62, 255));
    ctx.canvas.FillRoundRect(_region, 1);

    ctx.canvas.SetLineWidth(0.6f);
    for (int i = 0 ; i < header.size();i++)
    {
      rc.right = rc.left + header[i].calculatedWidth;
      if (!header[i].visible)
      {
        rc.left = rc.right;
        continue;
      }
      
      if (i == hoverItem)
      {
          ctx.canvas.SetColor(rgba(70, 70, 70, 255));
          ctx.canvas.FillRoundRect(rc.inset(2.0,2.0),2.0);
      }

      ctx.canvas.SetColor(rgba(190, 190, 190, 255));
      
      rect textRc = rc;
      if (header[i].sortState != SortState::None)
      {
          rect iconRc = rc;
          iconRc.left = iconRc.right - 14; // Reserve space for icon
          // Draw Icon
          if (header[i].sortState == SortState::Asc) {
               // Assuming angle_up exists, if not will fix in verification
               ctx.canvas.DrawFontIcon(icons::angle_up, iconRc, 12); 
          } else {
               ctx.canvas.DrawFontIcon(icons::angle_down, iconRc, 12); 
          }
      }

      ctx.canvas.FillText(header[i].name.c_str(), textRc, align::middle | align::center | align::trim);
      if (i < header.size() - 1 && !(hideEdge && i == lastVisible))
      {
        // Brighter separator while the cursor is on it: that edge is draggable.
        const bool hot = (i == hoverBoundary);
        ctx.canvas.SetColor(hot ? rgba(215, 215, 215, 220) : rgba(190, 190, 190, 80));
        ctx.canvas.DrawLine(rc.top_right().move(0,2.f),rc.bottom_right().move(0,-2.f));
      }
      rc.left = rc.right;
    }
  }

  std::any ListHeaderView::get_cmd(get_cmd_id cmd) const
  {
    if (get_cmd_id::get_lineheight == cmd)
    {
      return 20.f;
    }
  
    return element::get_cmd(cmd);
  }

  

  bool ListHeaderView::click(context const& ctx, mouse_button btn)
  {
      if (!btn.down)
      {
          const bool wasResizing = (_resizeColumn >= 0);
          _resizeColumn = -1;      // the drag (if any) ended
          if (wasResizing)
          {
              // The drag ended outside the header or over another column: restore
              // the pointer right away instead of waiting for the next mouse move.
              const bool onBoundary = GetResizeColumn(btn.pos.x) >= 0;
              cycfi::elements::set_cursor(onBoundary ? cursor_type::h_resize
                                                     : cursor_type::arrow);
          }
          return false;
      }

      // Grabbing a column edge resizes it; anywhere else the header sorts.
      const int resize = GetResizeColumn(btn.pos.x);
      _resizeColumn    = resize;          // a lost mouse-up must not keep a stale drag
      _resizeStartWidths.clear();
      if (resize >= 0)
      {
          const auto& heads = _listData->GetHeads();
          _resizeStartX     = btn.pos.x;
          _resizeStartWidth = heads[resize].calculatedWidth;
          _resizeStartWidths.reserve(heads.size());
          for (const auto& head : heads) {
              _resizeStartWidths.push_back(head.calculatedWidth);
          }
          return true;
      }

      float dummy = 0;
      int index = _listData->GetHitColumn(btn.pos, _region, dummy);
      auto heads = _listData->GetHeads();
      if (index >= 0 && index < heads.size())
      {
          SortState newState = SortState::Asc;
          if (heads[index].sortState == SortState::None)
          {
              newState = SortState::Asc;
          }
          else if (heads[index].sortState == SortState::Asc)
          {
              newState = SortState::Desc;
          }
          else
          {
              newState = SortState::Asc;
          }

          _listData->SortItemByIndex(index, newState);
          ctx.view.refresh(_region);
          return true;
      }

      return false;
  }

  void ListHeaderView::drag(context const& ctx, mouse_button btn)
  {
      if (_resizeColumn < 0 || nullptr == _listData) return;

      ListView* listView = _listData->GetListView();
      float totalWidth   = _region.width();
      if (nullptr != listView && listView->get_region().width() > 0.f)
      {
          totalWidth = listView->get_region().width();
      }

      auto& heads = _listData->Heads();
      const int column = _resizeColumn;
      if (column + 1 >= (int)heads.size()) return;
      if (!heads[column].visible || !heads[column + 1].visible) return;
      if (_resizeStartWidths.size() != heads.size()) return;

      ListHeaderItem& head = heads[column];
      ListHeaderItem& next = heads[column + 1];

      // The two columns on either side of the dragged divider exchange width: the
      // pair keeps its total width, so the overall layout (and every other
      // divider) stays where it is.
      const float pairWidth = _resizeStartWidths[column] + _resizeStartWidths[column + 1];
      const float minDragWidth = kMinColumnWidth;
      const float maxDragWidth = std::max(minDragWidth, pairWidth - kMinColumnWidth);

      float width = _resizeStartWidth + (btn.pos.x - _resizeStartX);
      if (width < minDragWidth) width = minDragWidth;
      if (width > maxDragWidth) width = maxDragWidth;
      const float nextWidth = pairWidth - width;

      if (std::fabs(head.calculatedWidth - width) < 0.01f) return;

      // The widths the user dragged win over the declared caps.
      head.maxWidth = 0.f;
      if (next.maxWidth > 0.f && nextWidth > next.maxWidth) next.maxWidth = 0.f;

      for (int i = 0; i < (int)heads.size(); ++i) {
          heads[i].calculatedWidth = (i == column)       ? width
                                     : (i == column + 1) ? nextWidth
                                                         : _resizeStartWidths[i];
      }

      // Keep the stored width mode (percent ratio or pixels) for the two dragged
      // columns and bake the visible widths of the other percent columns, so a
      // later layout pass (window resize) reproduces this layout instead of
      // redistributing the space and moving dividers.
      auto commitWidth = [totalWidth](ListHeaderItem& item, float pixels) {
          item.width = (item.isPercent && totalWidth > 0.f)
                           ? pixels * 100.f / totalWidth
                           : pixels;
      };
      commitWidth(head, width);
      commitWidth(next, nextWidth);
      if (totalWidth > 0.f) {
          for (int i = 0; i < (int)heads.size(); ++i) {
              if (i == column || i == column + 1) continue;
              if (heads[i].isPercent) {
                  heads[i].width = heads[i].calculatedWidth * 100.f / totalWidth;
              }
          }
      }

      // Rows are drawn with the same widths, so both regions have to be repainted.
      ctx.view.refresh(_region);
      if (nullptr != listView) ctx.view.refresh(listView->get_region());
  }

  bool ListHeaderView::cursor(context const& ctx, point p, cursor_tracking status, cursor_type& cursorType)
  {
      if (status == cursor_tracking::leaving)
      {
          if (hoverItem != -1 || hoverBoundary != -1)
          {
              hoverItem     = -1;
              hoverBoundary = -1;
              ctx.view.refresh(_region);
          }
          // `view` only applies a type that was set explicitly, so reset it here
          // instead of letting the resize cursor stick after leaving the header.
          cursorType = cursor_type::arrow;
          return true;
      }

      auto& header = _listData->GetHeads();
      rect rc = _region;
      int newHoverItem = -1;

      for (int i = 0; i < header.size(); i++)
      {
          rc.right = rc.left + header[i].calculatedWidth;
          if (rc.includes(p))
          {
              newHoverItem = i;
              break;
          }
          rc.left = rc.right;
      }

      const int newBoundary = GetResizeColumn(p.x);
      if (hoverItem != newHoverItem || hoverBoundary != newBoundary)
      {
          hoverItem     = newHoverItem;
          hoverBoundary = newBoundary;
          ctx.view.refresh(_region);
      }

      // On an edge the pointer advertises the drag; anywhere else it must go back
      // to the normal arrow explicitly (an unset type keeps the previous cursor).
      cursorType = (newBoundary >= 0) ? cursor_type::h_resize : cursor_type::arrow;

      return true;
  }
}
