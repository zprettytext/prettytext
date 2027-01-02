#include "stdafx.h"
#include "ListData.h"
#include "ListView.h"


namespace element_ui {
  int ListData::cbListOrder(int nType, ListItemBase* p1, ListItemBase* p2)
  {
      if (_listView && _listView->_client)
      {
          int ret = _listView->_client->CompareItem(nType, p1, p2);
          if (nType >= 0 && nType < _heads.size())
          {
              if (_heads[nType].sortState == SortState::Desc)
              {
                  return -ret;
              }
          }
          return ret;
      }
      return 0;
  }
void ListData::DeleteItem(int index)
{
    if (index < 0 || index >= _orderFileList._size) return;

    _orderFileList.DeleteItem(index);
    if (nullptr != _listView) {
        _listView->OnRowsRemoved(index, 1);
        _listView->reflesh();
    }
}

 void ListData::InsertItemAt(int index, ListItemBase* pItem, int len)
 {
   // The container owns the node list and the bucket table; the view only learns which row
   // appeared. An out-of-range index appends, so its row is the last one.
   const bool appended = (index < 0 || index >= _orderFileList._size);
   if (!_orderFileList.InsertItemBefore(index, pItem, len)) return;
   if (nullptr == _listView) return;
   _listView->OnRowsInserted(appended ? _orderFileList._size - 1 : index, 1);
   _listView->reflesh();
 }

 int ListData::GetHitColumn(const point &p, const rect& rc, float& columnStart) const
 {
     columnStart = 0.f;
     float width = rc.left;
     for (int i = 0; i < _heads.size(); i++)
     {
         if (!_heads[i].visible)
         {
             width += _heads[i].calculatedWidth;
             continue;
         }
         if (p.x < width + _heads[i].calculatedWidth)
         {
             columnStart = width;
             return i;
         }
         width += _heads[i].calculatedWidth;
     }
     return 0;
 }

void ListData::CalculateColumnWidths(float totalWidth)
{
  std::vector<float> ret;
  float usedWidth = 0.f;

  // 1. Base calculation
  for (int i = 0; i < _heads.size(); i++)
  {
    if (!_heads[i].visible)
    {
      // Keep the index stable for the row renderer / sort keys; it just takes no space.
      ret.push_back(0.f);
      continue;
    }

    float colWidth = 0.f;
    if (_heads[i].isPercent)
    {
      colWidth = _heads[i].width * totalWidth / 100.f;
    }
    else
    {
      colWidth = _heads[i].width;
    }

    if (_heads[i].maxWidth > 0 && colWidth > _heads[i].maxWidth)
    {
      colWidth = _heads[i].maxWidth;
    }
    ret.push_back(colWidth);
    usedWidth += colWidth;
  }

  float remaining = totalWidth - usedWidth;
 
  // 2. Distribute remaining
  if (remaining > 0.1f) {
      while (remaining > 0.1f) {
          float currentTotalPercent = 0.f;
          std::vector<int> candidates;

          for (int i = 0; i < _heads.size(); ++i) {
              if (_heads[i].visible && _heads[i].isPercent) {
                  // Check if it can expand
                  if (_heads[i].maxWidth <= 0.001f || ret[i] < _heads[i].maxWidth) {
                      candidates.push_back(i);
                      currentTotalPercent += _heads[i].width;
                  }
              }
          }

          if (candidates.empty() || currentTotalPercent <= 0.001f) break;

          float distributedThisRound = 0.f;
          for (int idx : candidates) {
              float ratio = _heads[idx].width / currentTotalPercent;
              float toAdd = remaining * ratio;

              float newWidth = ret[idx] + toAdd;

              if (_heads[idx].maxWidth > 0.001f && newWidth > _heads[idx].maxWidth) {
                  toAdd = _heads[idx].maxWidth - ret[idx];
              }

              ret[idx] += toAdd;
              distributedThisRound += toAdd;
          }

          remaining -= distributedThisRound;

          if (distributedThisRound < 0.001f) break;
      }
  }

  // 3. Wide lists: the loop above stops once every flexible column reached its
  //    maxWidth, so the columns' sum can stay below the list width and the
  //    header (with every row) ends in a blank gap. The widest percentage
  //    column is the one meant to carry the extra room (the name column in the
  //    explorer and search lists), so it takes the rest past its own cap. A
  //    layout made only of fixed widths keeps exactly the widths it declared.
  if (remaining > 0.1f) {
      int   target = -1;
      float widest = 0.f;
      for (int i = 0; i < (int)_heads.size(); ++i) {
          if (!_heads[i].visible || !_heads[i].isPercent) continue;
          if (target < 0 || _heads[i].width > widest) {
              target = i;
              widest = _heads[i].width;
          }
      }
      if (target >= 0) {
          ret[target] += remaining;
          remaining = 0.f;
      }
  }

  for (int i = 0; i < _heads.size(); i++)
  {
      _heads[i].calculatedWidth = ret[i];
  }
}


int ListData::FindColumn(const std::string& key) const
{
    for (int i = 0; i < (int)_heads.size(); ++i) {
        if (ColumnKey(_heads[i]) == key) return i;
    }
    return -1;
}

int ListData::AddColumn(const ListHeaderItem& item, int index)
{
    if (index < 0 || index > (int)_heads.size()) index = (int)_heads.size();
    _heads.insert(_heads.begin() + index, item);
    return index;
}

bool ListData::RemoveColumn(int index)
{
    if (index < 0 || index >= (int)_heads.size()) return false;
    _heads.erase(_heads.begin() + index);
    return true;
}

bool ListData::RemoveColumn(const std::string& key)
{
    const int index = FindColumn(key);
    return index >= 0 && RemoveColumn(index);
}

void ListData::SaveHeaderLayout(const std::string& name)
{
    std::vector<HeaderLayoutColumn> columns;
    columns.reserve(_heads.size());
    for (const auto& head : _heads) {
        HeaderLayoutColumn col;
        col.key       = ColumnKey(head);
        col.width     = head.width;
        col.isPercent = head.isPercent;
        col.maxWidth  = head.maxWidth;
        columns.push_back(std::move(col));
    }
    _headerLayouts[name] = std::move(columns);
}

bool ListData::RestoreHeaderLayout(const std::string& name)
{
    auto it = _headerLayouts.find(name);
    if (it == _headerLayouts.end()) return false;

    bool applied = false;
    for (auto& head : _heads) {
        const std::string key = ColumnKey(head);
        for (const auto& col : it->second) {
            if (col.key != key) continue;
            head.width     = col.width;
            head.isPercent = col.isPercent;
            head.maxWidth  = col.maxWidth;
            applied        = true;
            break;
        }
    }

    if (applied && _listView && _listView->get_region().width() > 0.f)
        CalculateColumnWidths(_listView->get_region().width());
    return applied;
}

 void ListData::SortItemByIndex(int index, SortState state)
  {
      if (index < 0 || index >= _heads.size())
      {
          return;
      }

      for (int i = 0; i < _heads.size(); i++)
      {
          if (i == index)
          {
              _heads[i].sortState = state;
          }
          else
          {
              _heads[i].sortState = SortState::None;
          }
      }

      if (state != SortState::None)
      {
          _orderFileList.OrderItems(index);
          _listView->reflesh();
      }
  }

}
