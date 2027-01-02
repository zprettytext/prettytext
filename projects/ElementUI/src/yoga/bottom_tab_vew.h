#pragma once

namespace element_ui
{
class ELEMENTUI_CLASS bottom_tab_vew:public v_layout
{
public:
    bottom_tab_vew(view* view_);

    void add_item(const element_ptr relview, bool select = false, bool hide = false, bool closable = true)
    {
        _head->AddTabView(false, relview, closable);
        auto exe = _card_view->add_tab();
        exe->addChild(relview);

        int index = _card_view->childCount() - 1;
        if (select)
        {
            _head->select(index);
            _card_view->select(index);   
        }

        if (hide)
        {
            _head->set_item_visible(index + 1, false);
            _card_view->hide_item(index);
        }
    }

    void select(int index)
    {
        _card_view->select(index);
        _head->select(index);
    }

    // Reorder a tab: both the header item and its card move, and the current
    // selection follows so the same tab stays active.
    // from/to are tab indices; yoga_tab::move_child applies its own offset for
    // the hidden leading 'start' item.
    void move_tab(int from, int to)
    {
        int count = child_tab_count();
        if (from < 0 || to < 0 || from >= count || to >= count || from == to)
        {
            return;
        }

        // The first visible tab (the output tab) is pinned to the leftmost slot:
        // it cannot be dragged away, and no other tab may land in front of it.
        int first = _head->first_visible_tab();
        if (first >= 0)
        {
            if (from == first)
            {
                return;
            }
            if (to <= first)
            {
                to = first + 1;
            }
            if (from == to || to >= count)
            {
                return;
            }
        }

        int selected     = (int)_card_view->selected();
        int new_selected = selected;
        if (selected == from)
        {
            new_selected = to;
        }
        else if (from < selected && selected <= to)
        {
            --new_selected;
        }
        else if (to <= selected && selected < from)
        {
            ++new_selected;
        }

        _head->move_child(from, to);
        _card_view->moveChild(from, to);

        if (selected >= 0)
        {
            _head->select(new_selected);
            _card_view->select(new_selected, false);
        }
        layout();
    }

    void hide_item(int index)
    {
        int new_select_index = _head->get_new_select_index_when_hide(index);
        if(new_select_index >= 0)
        {
            _head->select(new_select_index);
            _card_view->select(new_select_index);
        }

        _head->set_item_visible(index + 1,false);
        _card_view->hide_item(index);
    }

    int selected() const
    {
        return _card_view->selected();
    }

    element_ptr get_tab_item_relview(int index)
    {
        return _card_view->get_rel_view(index);
    }   

    int child_tab_count() const
    {
        return _card_view->size(); 
    } 

    bool is_item_closable(int index)
    {
        return _head->is_item_closable(index + 1);
    }

    void delete_tab_item(int index, int new_select_index)
    {
        _head->delete_item(index);
        _card_view->erase(index);

        if (new_select_index >= 0)
        {
            _head->select(new_select_index);
            _card_view->select(new_select_index);
        }
        layout();
    }


private: 
    yoga_tab* _head = nullptr;
    card_view *_card_view = nullptr;
};


} // namespace element_ui
