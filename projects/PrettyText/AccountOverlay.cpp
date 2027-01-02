#include "pch.h"
#include "AccountOverlay.h"

#include "PrettyUtils/base/common/TaskManager.h"

#include <utility>
#include <vector>

namespace cycfi::elements
{
namespace
{
    // Close button drawn here instead of icon_button_styler: the font icon is
    // centred from its glyph metrics and lands a few pixels left of the hover
    // box, while two strokes around the region centre stay centred.
    class account_close_button : public element
    {
    public:
        account_close_button(int64_t id, int64_t attach)
        {
            set_id(id);
            _attach = attach;
        }

        view_limits limits(context const&) const override
        {
            return {{28.f, 28.f}, {28.f, 28.f}};
        }

        int mouse_interact() const override { return mouse_click; }

        bool click(context const& ctx, mouse_button btn) override
        {
            if (btn.state != mouse_button::left) {
                return false;
            }
            if (!btn.down) {
                event_para ep(element_click, GetId());
                ep.dest_control_id = _attach;
                ctx.view.notify(ep);
            }
            return true;
        }

        bool cursor(context const& ctx, point p, cursor_tracking status, cursor_type& type) override
        {
            const bool hilite = status != cursor_tracking::leaving;
            if (hilite != _hilite) {
                _hilite = hilite;
                ctx.view.refresh(_region);
            }
            return true;
        }

        void draw(context const& ctx) override
        {
            if (_hilite) {
                ctx.canvas.SetColor(rgba(90, 90, 90, 120));
                ctx.canvas.FillRoundRect(_region, 4.f);
            }
            ctx.canvas.SetColor(get_theme().icon_color);
            ctx.canvas.SetLineWidth(1.6f);
            const point c = _region.center();
            const float r = 6.f;
            ctx.canvas.DrawLine({c.x - r, c.y - r}, {c.x + r, c.y + r});
            ctx.canvas.DrawLine({c.x - r, c.y + r}, {c.x + r, c.y - r});
        }

    private:
        int64_t _attach = 0;
        bool    _hilite = false;
    };

    // Hides a section completely: display:none also removes it from the Yoga
    // layout, which set_visible() alone does not.
    void show_section(element* e, bool visible)
    {
        if (nullptr == e) {
            return;
        }
        e->set_visible(visible);
        e->setDisplayStyle(visible ? YGDisplayFlex : YGDisplayNone);
    }

    // Field caption; a required field is marked with a red asterisk so the
    // optional display name reads differently from the rest.
    h_layout* field_label(const char* text, bool required)
    {
        auto row = new h_layout;
        row->alignItems(YGAlignCenter);
        row->marginTop(10.f);
        row->marginBottom(3.f);

        if (required) {
            auto star = new static_text_box("*");
            star->set_color(rgba(230, 80, 80, 255));
            // A fixed width keeps the star from taking the whole row: the text
            // box measures with an "at most" width, so an unconstrained one
            // fills every available pixel.
            star->width(10.f);
            star->marginRight(1.f);
            row->addChild(star);
        }
        row->addChild(new label(text));
        return row;
    }
}

account_overlay::account_overlay(view* view_, std::function<void()> on_close,
                                 std::function<void()> on_account_changed)
    : modal_layer(view_, std::move(on_close))
    , _on_account_changed(std::move(on_account_changed))
{
}

account_overlay::~account_overlay()
{
    if (_alive) {
        *_alive = false;
    }
}

element* account_overlay::create_body()
{
    auto content = new v_layout;
    content->paddingLeft(24.f);
    content->paddingRight(24.f);
    content->paddingTop(10.f);
    content->paddingBottom(20.f);

    auto title_row = new h_layout;
    title_row->alignItems(YGAlignCenter);
    title_row->justifyContent(YGJustifySpaceBetween);
    title_row->marginBottom(4.f);
    title_row->addChild(new label(PR_STR(PR_STR_APP_ACCOUNT)));

    auto btn_close = new account_close_button(_idClose = element::get_new_element_id(), GetId());
    // Sits a little outside the content padding, closer to the card corner.
    btn_close->marginTop(-4.f);
    btn_close->marginRight(-12.f);
    title_row->addChild(btn_close);

    _subtitle = new label(PR_STR(PR_STR_ACCOUNT_SUBTITLE));

    // ---- signed out ---------------------------------------------------------
    _formPane = new v_layout;
    _formPane->marginTop(8.f);

    _formPane->addChild(field_label(PR_STR(PR_STR_ACCOUNT_SERVER), true));
    _serverBox = new element_ui::edit_box(_idServer = element::get_new_element_id());
    _serverBox->attach_control(GetId());
    _serverBox->height(30.f);
    _serverBox->set_placeholder("https://prettytext.cc");
    _formPane->addChild(_serverBox);

    _formPane->addChild(field_label(PR_STR(PR_STR_ACCOUNT_EMAIL), true));
    _emailBox = new element_ui::edit_box(_idEmail = element::get_new_element_id());
    _emailBox->attach_control(GetId());
    _emailBox->height(30.f);
    _emailBox->set_placeholder("name@example.com");
    _formPane->addChild(_emailBox);

    _formPane->addChild(field_label(PR_STR(PR_STR_ACCOUNT_PASSWORD), true));
    _passwordBox = new element_ui::edit_box(_idPassword = element::get_new_element_id());
    _passwordBox->attach_control(GetId());
    _passwordBox->height(30.f);
    _passwordBox->password(true);
    _formPane->addChild(_passwordBox);

    _namePane = new v_layout;
    _namePane->addChild(field_label(PR_STR(PR_STR_ACCOUNT_DISPLAY_NAME), false));
    _nameBox = new element_ui::edit_box(_idName = element::get_new_element_id());
    _nameBox->attach_control(GetId());
    _nameBox->height(30.f);
    _namePane->addChild(_nameBox);
    _formPane->addChild(_namePane);

    _message = new static_text_box(std::string());
    _message->set_color(rgba(235, 110, 110, 255));
    _message->marginTop(10.f);
    _formPane->addChild(_message);

    auto buttons = new h_layout;
    buttons->marginTop(16.f);
    buttons->alignItems(YGAlignCenter);

    _submitButton = new basic_button_styler(PR_STR(PR_STR_ACCOUNT_SIGN_IN));
    _submitButton->attach_control(GetId());
    _submitButton->set_id(_idSubmit = element::get_new_element_id());
    _submitButton->width(110.f);
    _submitButton->flexShrink(0.f);
    _submitButton->marginRight(8.f);

    _switchButton = new basic_button_styler(PR_STR(PR_STR_ACCOUNT_SWITCH_TO_REGISTER));
    _switchButton->attach_control(GetId());
    _switchButton->set_id(_idSwitch = element::get_new_element_id());
    // Yoga does not shrink by default, and the button's own text measure is
    // wider than the space left next to the primary button: without this the
    // row overflows the card.
    _switchButton->flexShrink(1.f);

    buttons->addChild(_submitButton);
    buttons->addChild(_switchButton);
    _formPane->addChild(buttons);

    // ---- signed in ----------------------------------------------------------
    _infoPane = new v_layout;
    _infoPane->marginTop(16.f);

    _infoEmail = new static_text_box(std::string());
    _infoServer = new static_text_box(std::string());
    _infoServer->marginTop(4.f);

    _logoutButton = new basic_button_styler(PR_STR(PR_STR_ACCOUNT_SIGN_OUT));
    _logoutButton->attach_control(GetId());
    _logoutButton->set_id(_idLogout = element::get_new_element_id());
    _logoutButton->width(110.f);
    _logoutButton->marginTop(20.f);

    _infoPane->addChild(_infoEmail);
    _infoPane->addChild(_infoServer);
    _infoPane->addChild(_logoutButton);

    content->addChild(title_row);
    content->addChild(_subtitle);
    content->addChild(_formPane);
    content->addChild(_infoPane);

    // The signed-in pane stays hidden until the stored status says otherwise.
    show_section(_infoPane, false);

    return content;
}

void account_overlay::present()
{
    if (nullptr == _view) {
        return;
    }

    modal_layer::present();

    _registerMode = true;       // force the first set_register_mode to apply
    set_register_mode(false);

    // Reading the account store can open it (disk) on the very first call, so
    // the status is loaded on the worker lane like every other account access.
    reload_status();

    if (!_signedIn) {
        _view->set_focus(_emailBox, element::focus_request::from_click);
    }
}

void account_overlay::reload_status()
{
    if (nullptr == _view) {
        return;
    }

    auto alive = _alive;
    TaskManager::Singleton().PostSerialWorkerTask([this, alive]() {
        if (!alive || !*alive) {
            return;
        }
        const prettytext_auth::AccountStatus status = prettytext_auth::QueryAccountStatus();
        TaskManager::Singleton().PostUITask([this, alive, status]() {
            if (!alive || !*alive) {
                return;
            }
            apply_status_value(status);
            _view->set_focus(_signedIn ? nullptr : _emailBox,
                             element::focus_request::from_click);
        });
    });
}

void account_overlay::apply_status()
{
    apply_status_value(prettytext_auth::QueryAccountStatus());
}

void account_overlay::apply_status_value(const prettytext_auth::AccountStatus& status)
{
    if (nullptr == _formPane || nullptr == _infoPane) {
        return;
    }

    _signedIn = status.configured && !status.accountId.empty();

    show_section(_formPane, !_signedIn);
    show_section(_infoPane, _signedIn);
    _subtitle->set_text(_signedIn ? PR_STR(PR_STR_ACCOUNT_SIGNED_IN)
                                  : PR_STR(PR_STR_ACCOUNT_SUBTITLE));

    if (_signedIn) {
        _infoEmail->set_text(status.email.empty() ? status.accountId : status.email);
        _infoServer->set_text(status.serverUrl);
    }
    else if (field_text(_idServer).empty() && !status.serverUrl.empty()) {
        _view->SetControlValue(_idServer, status.serverUrl);
    }

    relayout();
}

void account_overlay::set_register_mode(bool registerMode)
{
    if (_registerMode == registerMode) {
        return;
    }
    _registerMode = registerMode;

    show_section(_namePane, registerMode);

    if (nullptr != _submitButton) {
        _submitButton->set_text(registerMode ? PR_STR(PR_STR_ACCOUNT_REGISTER)
                                             : PR_STR(PR_STR_ACCOUNT_SIGN_IN));
    }
    if (nullptr != _switchButton) {
        _switchButton->set_text(registerMode ? PR_STR(PR_STR_ACCOUNT_SWITCH_TO_LOGIN)
                                             : PR_STR(PR_STR_ACCOUNT_SWITCH_TO_REGISTER));
    }
    set_message(std::string(), false);
}

void account_overlay::set_busy(bool busy)
{
    _busy = busy;
    if (nullptr != _submitButton) {
        _submitButton->enable(!busy);
        _submitButton->set_text(busy ? PR_STR(PR_STR_ACCOUNT_WORKING)
                                     : (_registerMode ? PR_STR(PR_STR_ACCOUNT_REGISTER)
                                                      : PR_STR(PR_STR_ACCOUNT_SIGN_IN)));
    }
    if (nullptr != _switchButton) {
        _switchButton->enable(!busy);
    }
    if (nullptr != _logoutButton) {
        _logoutButton->enable(!busy);
    }
}

void account_overlay::set_message(const std::string& text, bool error)
{
    if (nullptr == _message) {
        return;
    }
    _message->set_text(text);
    _message->set_color(error ? rgba(235, 110, 110, 255) : rgba(110, 200, 140, 255));
    show_section(_message, !text.empty());
    relayout();
}

std::string account_overlay::field_text(int64_t id) const
{
    std::string text;
    if (nullptr != _view) {
        _view->GetControlValue(id, text);
    }
    return text;
}

void account_overlay::submit()
{
    if (_busy || _signedIn || nullptr == _view) {
        return;
    }

    const std::string server = field_text(_idServer);
    const std::string email = field_text(_idEmail);
    const std::string password = field_text(_idPassword);
    const std::string name = field_text(_idName);
    const bool registerMode = _registerMode;

    if (server.empty()) {
        set_message(PR_STR(PR_STR_ACCOUNT_ERR_SERVER), true);
        return;
    }
    if (email.empty()) {
        set_message(PR_STR(PR_STR_ACCOUNT_ERR_EMAIL), true);
        return;
    }
    if (password.empty()) {
        set_message(PR_STR(PR_STR_ACCOUNT_ERR_PASSWORD_EMPTY), true);
        return;
    }
    if (registerMode && password.size() < 8u) {
        set_message(PR_STR(PR_STR_ACCOUNT_ERR_PASSWORD), true);
        return;
    }

    set_message(std::string(), false);
    set_busy(true);

    auto alive = _alive;
    auto done = [this, alive, registerMode](const prettytext_auth::AccountResult& result) {
        if (!alive || !*alive) {
            return;
        }
        set_busy(false);
        if (!result.ok) {
            const std::string fallback = registerMode
                ? std::string(PR_STR(PR_STR_ACCOUNT_ERR_REGISTER))
                : std::string(PR_STR(PR_STR_ACCOUNT_ERR_LOGIN));
            set_message(result.error.empty() ? fallback : result.error, true);
            return;
        }
        if (_on_account_changed) {
            _on_account_changed();
        }
        apply_status();
    };

    TaskManager::Singleton().PostSerialWorkerTask(
        [server, email, password, name, registerMode, done]() {
            const prettytext_auth::AccountResult result =
                registerMode ? prettytext_auth::SignUp(server, email, password, name)
                             : prettytext_auth::SignIn(server, email, password);
            TaskManager::Singleton().PostUITask([done, result]() { done(result); });
        });
}

void account_overlay::sign_out()
{
    if (_busy) {
        return;
    }

    set_message(std::string(), false);
    set_busy(true);

    auto alive = _alive;
    auto done = [this, alive](const prettytext_auth::AccountResult& result) {
        if (!alive || !*alive) {
            return;
        }
        set_busy(false);
        if (!result.ok) {
            const std::string fallback(PR_STR(PR_STR_ACCOUNT_ERR_LOGOUT));
            set_message(result.error.empty() ? fallback : result.error, true);
            return;
        }
        if (_on_account_changed) {
            _on_account_changed();
        }
        apply_status();
    };

    TaskManager::Singleton().PostSerialWorkerTask([done]() {
        const prettytext_auth::AccountResult result = prettytext_auth::SignOut();
        TaskManager::Singleton().PostUITask([done, result]() { done(result); });
    });
}

void account_overlay::focus_next(bool forward)
{
    if (nullptr == _view) {
        return;
    }

    std::vector<element*> boxes{_serverBox, _emailBox, _passwordBox};
    if (_registerMode) {
        boxes.push_back(_nameBox);
    }
    if (boxes.empty()) {
        return;
    }

    element* focused = _view->FindControl(_view->get_context().focus_id);
    int index = -1;
    for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
        if (boxes[i] == focused) {
            index = i;
            break;
        }
    }

    const int count = static_cast<int>(boxes.size());
    if (forward) {
        index = (index + 1) % count;
    }
    else {
        index = (index <= 0) ? count - 1 : index - 1;
    }
    _view->set_focus(boxes[index], element::focus_request::from_click);
}

bool account_overlay::key(context const& ctx, key_info k)
{
    if (k.action == key_action::press && k.key == key_code::tab && !_signedIn) {
        focus_next((k.modifiers & mod_shift) == 0);
        return true;
    }
    // Esc and everything else are handled by the modal shell.
    return modal_layer::key(ctx, k);
}

void account_overlay::notify(const event_para& ep, event_out_para& eop)
{
    if (ep.event_code == element_click) {
        if (ep.event_src_id == _idClose) {
            close();
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_src_id == _idSubmit) {
            submit();
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_src_id == _idSwitch) {
            set_register_mode(!_registerMode);
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_src_id == _idLogout) {
            sign_out();
            eop.return_code = element_ret_success;
            return;
        }
    }
    else if (ep.event_code == key_press && ep.lp == static_cast<int64_t>(key_code::enter)) {
        submit();
        eop.return_code = element_ret_success;
        return;
    }

    modal_layer::notify(ep, eop);
}
}
