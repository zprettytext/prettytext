#include "stdafx.h"
#include "CommonUI.h"

namespace element_ui
{
namespace {
// Installed by the shell once at startup, read while the account button paints. Both sides run
// on the UI thread, so the provider needs no lock of its own.
std::function<bool()>& AccountSignedInProvider()
{
    static std::function<bool()> provider;
    return provider;
}

std::function<std::string()>& AccountTooltipProvider()
{
    static std::function<std::string()> provider;
    return provider;
}
} // namespace

void SetAccountSignedInProvider(std::function<bool()> provider)
{
    AccountSignedInProvider() = std::move(provider);
}

bool AccountSignedIn()
{
    const auto& provider = AccountSignedInProvider();
    return provider ? provider() : false;
}

void SetAccountTooltipProvider(std::function<std::string()> provider)
{
    AccountTooltipProvider() = std::move(provider);
}

std::string AccountTooltipText()
{
    const auto& provider = AccountTooltipProvider();
    return provider ? provider() : std::string();
}

//void CommonUI::ShowInfoBox(view &view_, const point &pos, const std::string &text, int timeout_ms)
//{
//  /*if (nullptr == _infobox) {
//    auto label_ = share(label(text));
//    _infobox.reset(share(make_infobox(layer(margin({3, 1, 3, 3}, hold(label_)), panel{}))));
//    _infobox->set_label(label_);
//  }
//
//  _infobox->get_label()->set_text(text);
//  context ctx(view_, canvas(view_.GetNativeCanvas()));
//
//  auto pu_limits = _infobox->limits(ctx);
//  rect bounds    = rect{pos.x, pos.y, pos.x + pu_limits.min.x, pos.y + pu_limits.min.y};
//  bounds         = make_visiable_in_region(bounds, ctx.view.get_region());
//  context new_ctx{ctx.view, ctx.canvas, _infobox.get(), bounds};
//  _infobox->set_disappear_time(timeout_ms);
//  _infobox->bounds(bounds);
//  _infobox->layout(new_ctx);
//  _infobox->open(ctx.view);*/
//}

void CommonUI::DeInit()
{
 /* _menu.reset();
  _infobox.reset();*/
}

} // namespace element_ui
