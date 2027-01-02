#pragma once
namespace element_ui
{
    class edit_box : public basic_input_box
    {
    public:
        edit_box(edit_box&& rhs) = default;
        edit_box(edit_box& rhs) = default;
        edit_box(int64_t id = 0) :basic_input_box()
        {
            set_id(id);
        }
        inline view_limits limits(context const& ctx) const override
        {
            return { {60, 24}, {1000, 24} };
        }

        void draw(context const& ctx) override
        {
            auto& cnv = ctx.canvas; // The canvas
            auto stat = cnv.new_state();
            cnv.SetColor(rgba(120, 120, 120, 255));
            cnv.SetLineWidth(1.f);
            rect rc = _region;
            cnv.DrawRoundRect(rc, 3.0f);

            basic_input_box::draw(ctx);
        }
    };

}