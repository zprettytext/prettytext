#pragma once
#include <elements/element/button.hpp>
#include <elements/element/modal_layer.h>
#include <elements/element/text.hpp>
#include <elements/element/tile.hpp>
#include <elements/element/label.hpp>
#include <functional>
#include <memory>
#include <string>

#include "ElementUI/include/ElementUI.h"
#include "PrettyUtils/base/auth/AuthSession.h"

namespace cycfi::elements
{
    // The account page (sign in / register) as native controls. The mask, the
    // card, dragging and the dismissal all come from the framework's
    // modal_layer; this class only builds the form and talks to the service.
    class account_overlay : public modal_layer
    {
    public:
        account_overlay(view* view_, std::function<void()> on_close,
                        std::function<void()> on_account_changed);
        ~account_overlay();

        // Shows the modal and loads the stored account state.
        void present() override;

        bool key(context const& ctx, key_info k) override;
        void notify(const event_para& ep, event_out_para& eop) override;

    protected:
        element* create_body() override;

    private:
        void reload_status();
        void apply_status();
        void apply_status_value(const prettytext_auth::AccountStatus& status);
        void set_register_mode(bool registerMode);
        void set_busy(bool busy);
        void set_message(const std::string& text, bool error);
        void submit();
        void sign_out();
        // Tab moves between the fields; the view's generic tab focus is disabled.
        void focus_next(bool forward);
        std::string field_text(int64_t id) const;

        std::function<void()> _on_account_changed;

        v_layout* _formPane  = nullptr;
        v_layout* _namePane  = nullptr;
        v_layout* _infoPane  = nullptr;
        label*    _subtitle   = nullptr;
        static_text_box* _message    = nullptr;
        static_text_box* _infoEmail  = nullptr;
        static_text_box* _infoServer = nullptr;

        element_ui::edit_box* _serverBox   = nullptr;
        element_ui::edit_box* _emailBox    = nullptr;
        element_ui::edit_box* _passwordBox = nullptr;
        element_ui::edit_box* _nameBox     = nullptr;

        basic_button_styler* _submitButton = nullptr;
        basic_button_styler* _switchButton = nullptr;
        basic_button_styler* _logoutButton = nullptr;

        int64_t _idServer = 0, _idEmail = 0, _idPassword = 0, _idName = 0;
        int64_t _idSubmit = 0, _idSwitch = 0, _idLogout = 0, _idClose = 0;

        bool _registerMode = false;
        bool _busy         = false;
        bool _signedIn     = false;
        std::shared_ptr<bool> _alive = std::make_shared<bool>(true);
    };
}
