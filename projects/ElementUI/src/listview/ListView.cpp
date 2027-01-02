#include "stdafx.h"
#include "ListView.h"
#include "ListHeaderView.h"
#include "common/DropHelper.h"
#include "PrettyUtils/helper/ZwFileClipboard.h"
#include "PrettyUtils/ui/dragdrop/ZwDropSource.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"
#include <algorithm>
#include <cmath>

namespace element_ui
{

void ListView::InitView(element &parent, bool showHeader)
{
  auto listViewCombo  = new ListViewCombo;
  if (showHeader)
  {
      auto header = new ListHeaderView(_listData);
      listViewCombo->addChild(header);
  }
  listViewCombo->addChild(this);
  YGNodeStyleSetFlexShrink(node(), 1.0f);
  YGNodeStyleSetFlexShrink(listViewCombo->node(), 1.0f);
  parent.addChild(listViewCombo);
}

void ListView::set_region(const rect &val)
{
    scroller_base::set_region(val);
    if (_listData) {
        _listData->CalculateColumnWidths(val.width());
    }
}

ListView::ListView(ListData *listData) : _listData(listData)
{
    // Scrolling moves rows away from a tip anchored to one of them.
    set_on_scroll([this](point, bool, bool) { HideItemTooltip(); });
}

ListView::~ListView()
{
    _pTooltipPendingItem = nullptr;
    _pTooltipItem        = nullptr;
    cycfi::elements::tooltip::hide(GetId());
    ZwWeakPtr::Cancel();
}

int ListView::mouse_interact() const
{
    return mouse_click | mouse_focus;
}

int ListView::RowCount() const
{
    if (_client != nullptr) {
        const int n = _client->GetRowCount();
        if (n >= 0) return n;
    }
    return _listData ? _listData->GetItemCount() : 0;
}

void ListView::MakeSelectionVisible()
{
    MakeIndexVisible(GetSelection());
}

void ListView::MakeIndexVisible(int index)
{
    if (index < 0 || _itemHeight <= 0.f || _region.height() <= 0.f || RowCount() <= 0) return;

    float selTop = index * _itemHeight;
    float selBottom = selTop + _itemHeight;
    float scrollPos = get_v_scroll_line() * _itemHeight;
    float scrollHeight = _region.height();

    if (selTop < scrollPos) {
        set_v_line(index);
    } else if (selBottom > scrollPos + scrollHeight) {
        set_v_line(index - static_cast<int>(scrollHeight / _itemHeight) + 1);
    }
}

float ListView::GetScrollRange() const
{
    return RowCount() * _itemHeight;
}

view_limits ListView::limits(context const &ctx) const
{
    return full_limits;
}

point ListView::get_doc_range()
{
    return {0.f, GetScrollRange()};
}

bool ListView::GetItemRect(int index, rect &rc)
{
    rect rcTmp(_region.left, _region.top, _region.right - pretty_theme::ThemeManager::Instance().GetStyle(pretty_theme::kGlobalStyle).metrics.scrollbarWidth, _region.top + _itemHeight);
    rc = rcTmp.move(0.f, (index - get_v_scroll_line()) * _itemHeight);
    return true;
}

int ListView::GetItemIndex(const point &p)
{
    int index = (get_v_scroll_line()* _itemHeight + p.y - _region.top) / _itemHeight;
    if (index >= RowCount()) {
        index = -1;
    }
    return index;
}

bool ListView::cursor(context const &ctx, point p, cursor_tracking status, cursor_type& cursorType)
{
    if (scroller_base::cursor(ctx, p, status, cursorType)) {
        return false;
    }

    if (status == cursor_tracking::leaving) {
        rect rc;
        if (_hoverIndex >= 0 && GetItemRect(_hoverIndex, rc)) {
            _hoverIndex = -1;
            ctx.view.refresh(rc);
        }
        HideItemTooltip();
        return true;
    }

    int hoverIndex = GetItemIndex(p);
    if (_hoverIndex != hoverIndex) {
        rect rc;
        if (_hoverIndex >= 0 && GetItemRect(_hoverIndex, rc)) {
            ctx.view.refresh(rc);
        }
        if (GetItemRect(hoverIndex, rc)) {
            ctx.view.refresh(rc);
        }
        _hoverIndex = hoverIndex;
    }

    // Tooltip: the client returns the full text of a cell, which is worth showing
    // whenever the cell itself only renders an abbreviated version of it. This runs
    // for every cursor event (not just cursor_tracking::hovering): the host only
    // delivers hovering once per window entry, the 400ms delay below provides the
    // actual hover semantics. Virtual rows have no item object, so the tooltip is
    // keyed by (row, column) and the text comes from ListViewClient::GetRowTooltip.
    if (_client != nullptr && _listData != nullptr && _hoverIndex >= 0) {
        const auto &heads = _listData->GetHeads();
        float columnStart = _region.left;
        int column        = 0;
        bool insideColumn = true;
        if (!heads.empty()) {
            column = _listData->GetHitColumn(p, _region, columnStart);
            // GetHitColumn falls back to column 0 with a zero offset for points
            // outside every column (e.g. the gap right of the last column).
            insideColumn = column >= 0 && column < static_cast<int>(heads.size()) &&
                           columnStart >= _region.left && p.x >= columnStart &&
                           p.x < columnStart + heads[column].calculatedWidth;
        }
        if (insideColumn) {
            rect rc;
            GetItemRect(_hoverIndex, rc);
            const ListItemBase* item = nullptr;
            if (!IsVirtualMode()) {
                item = _listData->GetItemList().GetItemByPosition(_hoverIndex);
            }
            UpdateItemTooltip(ctx, item, _hoverIndex, column,
                              {columnStart + 3.f, rc.bottom + 10.f});
        } else {
            UpdateItemTooltip(ctx, nullptr, -1, -1, {0.f, 0.f});
        }
    }

    cursorType = cursor_type::arrow;
    return true;
}

void ListView::HideItemTooltip()
{
    _pTooltipPendingItem  = nullptr;
    _tooltipPendingRow    = -1;
    _tooltipPendingColumn = -1;
    _pTooltipItem         = nullptr;
    _tooltipRow           = -1;
    _tooltipColumn        = -1;
    cycfi::elements::tooltip::hide(GetId());
}

void ListView::UpdateItemTooltip(context const &ctx, const ListItemBase *hoverItem, int row,
                                int column, point tipPos)
{
    // Already showing this cell, or still waiting for its delayed tip.
    if (row >= 0 &&
        ((hoverItem == _pTooltipItem && row == _tooltipRow && column == _tooltipColumn) ||
         (hoverItem == _pTooltipPendingItem && row == _tooltipPendingRow &&
          column == _tooltipPendingColumn))) {
        return;
    }

    // A different target (or none): cancel the pending tip and drop the visible one.
    _pTooltipPendingItem  = nullptr;
    _tooltipPendingRow    = -1;
    _tooltipPendingColumn = -1;
    if (hoverItem != _pTooltipItem || row != _tooltipRow || column != _tooltipColumn) {
        _pTooltipItem  = nullptr;
        _tooltipRow    = -1;
        _tooltipColumn = -1;
        cycfi::elements::tooltip::hide(GetId());
    }
    if (row < 0) {
        return;
    }

    // Virtual rows have no item object: address them by index instead.
    const std::string text = IsVirtualMode() ? _client->GetRowTooltip(column, row)
                                             : _client->GetToottipText(column, hoverItem);
    if (text.empty()) {
        return;
    }

    _pTooltipPendingItem  = hoverItem;
    _tooltipPendingRow    = row;
    _tooltipPendingColumn = column;
    base::WeakPtr<bool> weakPtr = GetWeakPtr();
    TaskManager::Singleton().PostDelayUITask(400,
        [this, weakPtr, hoverItem, row, column, text, tipPos, viewPtr = &ctx.view]() {
            if (weakPtr.WasInvalidated() || _pTooltipPendingItem != hoverItem ||
                _tooltipPendingRow != row || _tooltipPendingColumn != column) {
                return;
            }
            _pTooltipItem  = hoverItem;
            _tooltipRow    = row;
            _tooltipColumn = column;
            cycfi::elements::tooltip::show(*viewPtr, GetId(), tipPos, text);
        });
}

void ListView::draw(context const &ctx)
{
    // Rows may have been deleted since the last paint; keep the selection valid.
    SyncSelectionState();
    rect rcDraw = get_region();
    ctx.canvas.save();
    ctx.canvas.ClipRect(_region);

    auto &itemList    = _listData->GetItemList();
    auto& heads = _listData->GetHeads();
    /* ctx.canvas.SetColor(rgba(255,255,255, 255));
     ctx.canvas.FillRect(_region);*/

    const int  rowCount    = RowCount();
    const bool virtualMode = IsVirtualMode();
    (void)itemList;
    if (rowCount > 0) {

        int startDrawItem = GetItemIndex(_region.top_left());

        rect rc;
        GetItemRect(startDrawItem, rc);
        
        for (int i = startDrawItem; i < rowCount; i++) {
            const bool selected = std::binary_search(_selItems.begin(), _selItems.end(), i);
            if (selected) {
                ctx.canvas.SetColor(rgba(236, 118, 0, 128));
                ctx.canvas.FillRect(rc);
            } else if (_hoverIndex == i) {
                ctx.canvas.SetColor(colors::dark_slate_blue);
                ctx.canvas.FillRect(rc);
            }

            rect rcDraw = rc;
            if (!heads.empty())
            {
                for (int j = 0; j < heads.size(); j++) {
                    rcDraw.right = rcDraw.left + heads[j].calculatedWidth;
                    if (heads[j].visible) {
                        if (virtualMode) {
                            _client->DrawListRow(ctx, j, rcDraw, i);
                        } else {
                            _client->DrawListItem(ctx, j, rcDraw, itemList.GetItemByPosition(i));
                        }
                    }
                    rcDraw.left = rcDraw.right;
                }
            }
            else
            {
                if (virtualMode) {
                    _client->DrawListRow(ctx, 0, rcDraw, i);
                } else {
                    _client->DrawListItem(ctx, 0, rcDraw, itemList.GetItemByPosition(i));
                }
            }

            // Stroked, not filled, so a row that is both selected and the drop target keeps
            // its selection colour.
            if (i == _pDropRow) {
                ctx.canvas.save();
                ctx.canvas.SetColor(rgba(0, 122, 204, 255));
                ctx.canvas.SetLineWidth(1.f);
                ctx.canvas.DrawRect(rc);
                ctx.canvas.restore();
            }

            rc = rc.move(0, _itemHeight);
            if (rc.top >= _region.bottom) {
                break;
            }
        }
    }

    // The divider right of the last visible column sits on the list's own right edge; the
    // owner can drop it when another pane continues there (see ListData::SetHideEdgeDivider).
    int lastVisible = -1;
    for (int i = 0; i < (int)heads.size(); i++) {
        if (heads[i].visible) lastVisible = i;
    }

    rect rc = _region;
    ctx.canvas.SetColor(rgba(128, 128, 128, 255));
    ctx.canvas.SetLineWidth(0.6f);
    for (int i = 0; i < heads.size(); i++) {
        rc.right = rc.left + heads[i].calculatedWidth;
        const bool edge = (i == lastVisible) && _listData->HideEdgeDivider();
        if (heads[i].visible && !edge) ctx.canvas.DrawLine(rc.top_right(), rc.bottom_right());
        rc.left = rc.right;
    }
    ctx.canvas.restore();
    scroller_base::draw(ctx);
}

std::any ListView::get_cmd(get_cmd_id cmd) const
{
    if (get_cmd_id::get_lineheight == cmd) {
        return _itemHeight;
    }

    if (get_cmd_id::get_vscroll_lines == cmd) {
      return int(RowCount() - (int)(_region.height() / _itemHeight));
    }

    if (get_cmd_id::scrolllines == cmd) {
        return 3U;
    }

    return element::get_cmd(cmd);
}


bool ListView::click(context const &ctx, mouse_button btn)
{
    // A drag only ever starts from the press recorded below; every click (down or up,
    // row or scrollbar) retires the previous one.
    _dragRow = -1;
    if (!btn.down && _client) {
        _client->OnScrollEnd();          // scrollbar drag / scroll finished
    }
    if (scroller_base::click(ctx, btn)) {
        return true;
    }

    int index = GetItemIndex(btn.pos);
    if (index < 0) {
        return true;
    }

    if (!btn.down) {
        return true;
    }
    SyncSelectionState();
    event_para p(0, GetId(), &ctx);
    p.pt           = btn.pos;
    HideItemTooltip();
    if (IsVirtualMode()) {
        p.event_code = (btn.state == mouse_button::right)
                           ? EuiListViewNotify_RButtonClick
                           : (btn.num_clicks > 1 ? EuiListViewNotify_LButtonDoubleClick
                                                 : EuiListViewNotify_LButtonClick);
        _client->OnRowNotify(p, index);
        if (btn.state == mouse_button::right) return true;
    } else {
        auto &itemList = _listData->GetItemList();
        auto item      = itemList.GetItemByPosition(index);
        if (btn.state == mouse_button::right) {
            p.event_code = EuiListViewNotify_RButtonClick;
            _client->OnNotify(p, item);
            return true;
        } else if (btn.num_clicks > 1) {
            p.event_code = EuiListViewNotify_LButtonDoubleClick;
            _client->OnNotify(p, item);
            return true;
        } else {
            p.event_code = EuiListViewNotify_LButtonClick;
            _client->OnNotify(p, item);
        }
    }

    // Snapshot for repainting rows whose selection state changes below.
    const std::vector<int> oldSelection = _selItems;

    if (btn.modifiers & mod_shift) {
        // Range selection from the anchor (last plain/Ctrl click) to this row.
        int anchor = _selAnchor;
        if (anchor < 0 || anchor >= RowCount()) {
            anchor = (_selCursor >= 0 && _selCursor < RowCount()) ? _selCursor : index;
        }
        ApplyRangeSelection(anchor, index, (btn.modifiers & mod_control) != 0);
    } else if (btn.modifiers & mod_control) {
        auto it = std::lower_bound(_selItems.begin(), _selItems.end(), index);
        if (it != _selItems.end() && *it == index) {
            _selItems.erase(it);
        } else {
            _selItems.insert(it, index);
        }
        _selAnchor = index;
        _selCursor = index;
    } else {
        _selItems.assign(1, index);
        _selAnchor = index;
        _selCursor = index;
    }

    RefreshRows(ctx, oldSelection);
    RefreshRows(ctx, _selItems);
    if (nullptr != _client) _client->OnSelectionChanged();

    // Remember the press: a mouse move past the drag threshold turns it into an OLE drag
    // of the (now selected) rows.
    _dragRow   = index;
    _dragStart = btn.pos;
    return true;
}

void ListView::drag(context const& ctx, mouse_button btn)
{
    scroller_base::drag(ctx, btn);   // scrollbar thumb dragging
    // The host passes the move with `indrag` set and `down` clear: `down` only describes
    // the button messages, not the move events that drive the drag.
    if (_dragActive || _dragRow < 0 || btn.state != mouse_button::left || !btn.indrag) {
        return;
    }

    // A press only becomes a drag once it leaves the system drag rectangle.
    const float thresholdX = (float)::GetSystemMetrics(SM_CXDRAG);
    const float thresholdY = (float)::GetSystemMetrics(SM_CYDRAG);
    if (std::fabs(btn.pos.x - _dragStart.x) < thresholdX &&
        std::fabs(btn.pos.y - _dragStart.y) < thresholdY) {
        return;
    }

    _dragRow = -1;
    if (nullptr == _client) return;

    std::vector<std::wstring> paths = _client->GetDragPaths();
    if (paths.empty()) return;

    // The shell data object carries CF_HDROP and the other file formats, so Explorer and
    // the desktop can copy the items without any code on the drop side.
    IDataObject* data = CreateFileDataObject(paths, false);
    if (nullptr == data) return;

    IDropSource* source = nullptr;
    if (FAILED(::CreateDropSource(&source)) || nullptr == source) {
        data->Release();
        return;
    }

    // Both effects are allowed: the data object's preferred drop effect is COPY, so a plain
    // drop copies, Ctrl keeps copying and Shift moves (the shell then removes the source).
    _dragActive       = true;
    DWORD       effect  = DROPEFFECT_COPY;
    const DWORD allowed = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    ::DoDragDrop(data, source, allowed, &effect);
    _dragActive = false;

    source->Release();
    data->Release();

    // DoDragDrop runs its own modal loop and swallows the button release, so the host window
    // never sees WM_LBUTTONUP and keeps its "dragging" flag set: every later mouse move would
    // be routed to element::drag() instead of the hover path and the whole window would stop
    // reacting to hover. Feed the release back so that flag is cleared.
    view *hostView = get_view();
    if (nullptr != hostView) {
        const HWND hwnd = hostView->GetHostWindow();
        if (nullptr != hwnd) {
            POINT cursor{};
            ::GetCursorPos(&cursor);
            ::ScreenToClient(hwnd, &cursor);
            ::PostMessage(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(cursor.x, cursor.y));
        }
    }

    if (nullptr != _client) _client->OnDragFinished(effect);
}

int ListView::get_event_ability()
{
    return element::get_event_ability() | element::event_drop;
}

void ListView::SetDropRow(int row)
{
    if (_pDropRow == row) return;
    _pDropRow = row;
    // Whole region on purpose: the row rects are document coordinates, refresh() wants window
    // coordinates, and invalidating the wrong band leaves the previous drop frames behind.
    auto view_ = get_view();
    if (nullptr != view_) view_->refresh(_region);
}

void ListView::notify(const event_para &ep, event_out_para &eop)
{
    switch (ep.event_code) {
    case drag_enter:
    case drag_over:
    case drag_leave:
    case notify_code::drop:
        HandleDropEvent(ep, eop);
        return;
    default: break;
    }
    element::notify(ep, eop);
}

void ListView::HandleDropEvent(const event_para &ep, event_out_para &eop)
{
    // drag_leave carries no drop parameters (view::on_drag_leave builds the event without
    // one), so it is handled before the payload is inspected.
    if (ep.event_code == drag_leave) {
        SetDropRow(-1);
        _dropPaths.clear();
        eop.return_code = element_ret_success;
        return;
    }

    auto *params = static_cast<Win32DragDropParams *>(ep.point);
    if (nullptr == params || nullptr == _client || nullptr == _listData) return;

    if (ep.event_code == drag_enter) {   // extracted once per drag
        _dropPaths = FilePathsFromDataObject(static_cast<IDataObject *>(params->pDataObj));
    }
    if (_dropPaths.empty()) {
        *params->pdwEffect = DROPEFFECT_NONE;
        return;
    }

    // POINTL arrives in screen pixels; the list works in DIP.
    POINT p{ (LONG)params->pt_x, (LONG)params->pt_y };
    ::ScreenToClient(get_view()->GetHostWindow(), &p);
    const float scale = get_view()->get_scale();

    const point local{ p.x / scale, p.y / scale };
    const int   hitRow = GetItemIndex(local);
    ListViewClient::DropTarget target = _client->GetDropTarget(hitRow, _dropPaths);
    SetDropRow(target.row);

    const DWORD effect = PickDropEffect(*params->pdwEffect, params->grfKeyState);
    if (!target.accepted || 0 == effect) {
        *params->pdwEffect = DROPEFFECT_NONE;
        // Still "handled": the window fallback would accept the drop at window level and the
        // cursor would show a copy for a target that cannot take it.
        eop.return_code = element_ret_success;
        return;
    }

    if (ep.event_code != notify_code::drop) {
        *params->pdwEffect = effect;   // cursor: copy or move
        eop.return_code    = element_ret_success;
        return;
    }

    // The target performs the operation (the source only refreshes), which is what the shell
    // does for its own drops. On failure the effect goes back to NONE and the event stays
    // unhandled so the window fallback can still open the file: leaving the value drag_over
    // set would tell the source that a move it never performed had succeeded.
    if (_client->OnDropFiles(hitRow, _dropPaths, 0 != (effect & DROPEFFECT_MOVE))) {
        *params->pdwEffect = effect;
        eop.return_code    = element_ret_success;
    }
    else {
        *params->pdwEffect = DROPEFFECT_NONE;
    }
    _dropPaths.clear();
    SetDropRow(-1);
}

bool ListView::key(context const& ctx, key_info k)
{
    // The owner gets the first look: it may act on keys the list itself ignores (e.g. delete).
    if ((k.action == key_action::press || k.action == key_action::repeat) &&
        nullptr != _client && _client->OnKey(k)) {
        return true;
    }
    if (k.action == key_action::press || k.action == key_action::repeat) {
        if (k.key == key_code::up || k.key == key_code::down) {
            SyncSelectionState();
            const int rowCount = RowCount();
            if (rowCount > 0) {
                const bool down   = (k.key == key_code::down);
                const bool extend = (k.modifiers & mod_shift) != 0;
                if (extend) {
                    // Move the range focus and keep the anchor fixed.
                    int cursor = _selCursor;
                    if (cursor < 0 || cursor >= rowCount) cursor = GetSelection();
                    if (cursor < 0) cursor = down ? -1 : rowCount;
                    cursor = down ? std::min(cursor + 1, rowCount - 1)
                                  : std::max(cursor - 1, 0);
                    int anchor = _selAnchor;
                    if (anchor < 0 || anchor >= rowCount) anchor = cursor;
                    ApplyRangeSelection(anchor, cursor, false);
                    MakeIndexVisible(cursor);
                } else {
                    // Continue from the focus row so a Shift range collapses to the
                    // neighbor of its moving end, not to its first row.
                    int sel = (_selCursor >= 0 && _selCursor < rowCount) ? _selCursor
                                                                        : GetSelection();
                    if (down) {
                        SetSelection((sel < 0 || sel >= rowCount - 1) ? 0 : sel + 1);
                    } else {
                        SetSelection(sel <= 0 ? rowCount - 1 : sel - 1);
                    }
                    MakeSelectionVisible();
                }
                ctx.view.refresh(*this);
                if (nullptr != _client) _client->OnSelectionChanged();
                return true;
            }
        }
    }
    return scroller_base::key(ctx, k);
}

void ListView::ClearSelection()
{
    _selItems.clear();
    _selAnchor = -1;
    _selCursor = -1;
    if (nullptr != _client) _client->OnSelectionChanged();
}

void ListView::SetSelection(int index)
{
    _selItems.clear();
    if (index >= 0) {
        _selItems.push_back(index);
    }
    _selAnchor = index;
    _selCursor = index;
    if (nullptr != _client) _client->OnSelectionChanged();
}

int ListView::GetSelection() const
{
    if (_selItems.empty()) {
        return -1;
    }
    return _selItems[0];
}

void ListView::SelectRange(int first, int last, bool add)
{
    if (last < first) {
        std::swap(first, last);
    }
    ApplyRangeSelection(first, last, add);
    if (nullptr != _client) _client->OnSelectionChanged();
}

void ListView::OnRowsRemoved(int first, int count)
{
    if (first < 0 || count <= 0) return;
    std::vector<int> removed(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        removed[static_cast<size_t>(i)] = first + i;
    }
    ApplyRemovedRows(removed);
}

void ListView::OnRowsRemoved(const std::vector<int>& removedRows)
{
    if (removedRows.empty()) return;
    std::vector<int> removed = removedRows;
    std::sort(removed.begin(), removed.end());
    removed.erase(std::unique(removed.begin(), removed.end()), removed.end());
    ApplyRemovedRows(removed);
}

void ListView::OnRowsInserted(int first, int count)
{
    if (first < 0 || count <= 0) return;

    // Rows at and after the insertion point - and the hovered row, so the pointer
    // keeps hovering the same item - move down by `count`.
    auto shift = [first, count](int index) -> int {
        return (index >= first) ? index + count : index;
    };

    for (int& index : _selItems) {
        index = shift(index);
    }
    // Shifting preserves the ascending order of the selection.
    _selAnchor = (_selAnchor >= 0) ? shift(_selAnchor) : -1;
    _selCursor = (_selCursor >= 0) ? shift(_selCursor) : -1;
    _hoverIndex = (_hoverIndex >= 0) ? shift(_hoverIndex) : -1;
    if (_tooltipRow >= 0) _tooltipRow = shift(_tooltipRow);
    if (_tooltipPendingRow >= 0) _tooltipPendingRow = shift(_tooltipPendingRow);

    _rowCountSeen = RowCount();
}

void ListView::ApplyRangeSelection(int anchor, int cursor, bool add)
{
    const int rowCount = RowCount();
    if (rowCount <= 0) return;

    int first = std::min(anchor, cursor);
    int last  = std::max(anchor, cursor);
    first = std::max(first, 0);
    last  = std::min(last, rowCount - 1);
    if (first > last) return;

    if (!add) {
        _selItems.clear();
    }
    _selItems.reserve(_selItems.size() + static_cast<size_t>(last - first + 1));
    for (int i = first; i <= last; ++i) {
        _selItems.push_back(i);
    }
    SortSelection();

    _selAnchor = std::max(std::min(anchor, rowCount - 1), 0);
    _selCursor = std::max(std::min(cursor, rowCount - 1), 0);
}

void ListView::ApplyRemovedRows(const std::vector<int>& removedRows)
{
    if (removedRows.empty()) return;

    const int rowCount = RowCount();
    const int firstRemoved = std::max(removedRows.front(), 0);
    const bool hadSelection = !_selItems.empty();

    auto isRemoved = [&removedRows](int index) {
        return std::binary_search(removedRows.begin(), removedRows.end(), index);
    };
    // Old row index -> index after the removal (-1 when the row itself is gone).
    auto remap = [&removedRows, &isRemoved](int index) -> int {
        if (index < 0 || isRemoved(index)) return -1;
        const auto it = std::lower_bound(removedRows.begin(), removedRows.end(), index);
        return index - static_cast<int>(it - removedRows.begin());
    };

    std::vector<int> kept;
    kept.reserve(_selItems.size());
    for (int index : _selItems) {
        const int mapped = remap(index);
        if (mapped >= 0) {
            kept.push_back(mapped);
        }
    }

    int anchor = remap(_selAnchor);
    int cursor = remap(_selCursor);
    if (anchor < 0) {
        anchor = (cursor >= 0) ? cursor : remap(firstRemoved);
    }

    // The whole selection was deleted: keep a neighbor selected instead of
    // leaving the list without a selection.
    if (hadSelection && kept.empty() && rowCount > 0) {
        int target = (anchor >= 0) ? anchor : firstRemoved;
        target = std::min(target, rowCount - 1);
        kept.push_back(target);
        anchor = target;
        if (cursor < 0) cursor = target;
    }

    _selItems.swap(kept);
    if (_selItems.empty() || rowCount <= 0) {
        if (rowCount <= 0) {
            _selItems.clear();
        }
        _selAnchor = -1;
        _selCursor = -1;
    } else {
        if (anchor < 0 || anchor >= rowCount) anchor = _selItems.front();
        if (cursor < 0 || cursor >= rowCount) cursor = _selItems.back();
        _selAnchor = anchor;
        _selCursor = cursor;
    }
    _hoverIndex = remap(_hoverIndex);
    // A tooltip anchored to a removed row would describe the wrong item now.
    const int tooltipRow = (_tooltipRow >= 0) ? remap(_tooltipRow) : -1;
    const int pendingRow = (_tooltipPendingRow >= 0) ? remap(_tooltipPendingRow) : -1;
    if ((_tooltipRow >= 0 && tooltipRow < 0) ||
        (_tooltipPendingRow >= 0 && pendingRow < 0)) {
        HideItemTooltip();
    } else {
        _tooltipRow        = tooltipRow;
        _tooltipPendingRow = pendingRow;
    }
    _rowCountSeen = rowCount;
}

void ListView::SyncSelectionState()
{
    const int rowCount = RowCount();
    if (rowCount == _rowCountSeen) return;
    _rowCountSeen = rowCount;

    if (_hoverIndex >= rowCount) {
        _hoverIndex = -1;
    }
    if (_tooltipRow >= rowCount || _tooltipPendingRow >= rowCount) {
        HideItemTooltip();
    }

    const bool hadSelection = !_selItems.empty();
    std::vector<int> kept;
    kept.reserve(_selItems.size());
    for (int index : _selItems) {
        if (index >= 0 && index < rowCount) {
            kept.push_back(index);
        }
    }
    const bool allGone = hadSelection && kept.empty();
    _selItems.swap(kept);

    if (rowCount <= 0) {
        _selItems.clear();
        _selAnchor = -1;
        _selCursor = -1;
        return;
    }

    if (allGone) {
        // Every selected row was removed (e.g. the tail of the list): stay on the
        // row that took the place of the anchor.
        int fallback = (_selAnchor >= 0) ? _selAnchor : ((_selCursor >= 0) ? _selCursor : 0);
        fallback = std::min(fallback, rowCount - 1);
        _selItems.push_back(fallback);
        _selAnchor = fallback;
        _selCursor = fallback;
        return;
    }

    if (_selAnchor < 0 || _selAnchor >= rowCount) {
        _selAnchor = _selItems.empty() ? -1 : _selItems.front();
    }
    if (_selCursor < 0 || _selCursor >= rowCount) {
        _selCursor = _selItems.empty() ? -1 : _selItems.back();
    }
}

void ListView::SortSelection()
{
    std::sort(_selItems.begin(), _selItems.end());
    _selItems.erase(std::unique(_selItems.begin(), _selItems.end()), _selItems.end());
}

void ListView::RefreshRows(context const& ctx, const std::vector<int>& rows)
{
    if (rows.empty() || _region.is_empty()) return;

    bool hasArea = false;
    rect invalid;
    for (int row : rows) {
        rect rc;
        if (!GetItemRect(row, rc) || !intersects(rc, _region)) continue;
        invalid = hasArea ? invalid.merge(rc) : rc;
        hasArea = true;
    }
    if (hasArea) {
        ctx.view.refresh(invalid);
    }
}

} // namespace element_ui
