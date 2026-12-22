/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Memory.h>
#include <AK/ScopeGuard.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Keychain.h>
#include <Epoch/Logins.h>
#include <Epoch/PasswordsAuth.h>
#include <Epoch/Presentation.h>
#include <LibCore/Promise.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>

namespace Ladybird {

namespace {

static Optional<int> s_prompt_timeout_ms_for_testing;

int prompt_timeout_ms()
{
    if (QGuiApplication::platformName() == QStringLiteral("offscreen") && s_prompt_timeout_ms_for_testing.has_value())
        return *s_prompt_timeout_ms_for_testing;
    return 60000;
}

class PromptResizeFilter final : public QObject {
public:
    PromptResizeFilter(QWidget& target, QFrame& card)
        : QObject(&card)
        , m_target(&target)
        , m_card(&card)
    {
        target.installEventFilter(this);
        reposition();
    }

    void reposition() const
    {
        if (!m_target || !m_card)
            return;
        m_card->adjustSize();
        m_card->move(qMax(12, m_target->width() - m_card->width() - 16), 14);
    }

private:
    virtual bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == m_target && event->type() == QEvent::Resize)
            reposition();
        return false;
    }

    QPointer<QWidget> m_target;
    QPointer<QFrame> m_card;
};

static bool can_fill(WebContentView& view)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    return window && window == Application::the().active_window_if_any() && window->current_tab()
        && &window->view() == &view && view.isVisible() && !window->isMinimized() && !view.is_loading()
        && view.is_private() == WebView::IsPrivate::No && window->is_private() == WebView::IsPrivate::No
        && view.view_id() && view.web_content_pid() > 0 && !epoch_presenting(view)
        && view.url().scheme().is_one_of("http"sv, "https"sv) && !view.url().includes_credentials();
}

static WebContentView* find_prompt_view(u64 view_id)
{
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* window = qobject_cast<BrowserWindow*>(widget);
        if (!window || window->is_private() == WebView::IsPrivate::Yes || window->isMinimized())
            continue;
        for (int i = 0; i < window->tab_count(); ++i) {
            auto* tab = window->tab_at(i);
            if (!tab->is_loaded())
                continue;
            auto& view = tab->view();
            if (view.view_id() == view_id && view.isVisible() && view.is_private() == WebView::IsPrivate::No && !epoch_presenting(view))
                return &view;
        }
    }
    return nullptr;
}

static void show_password_prompt(WebContentView& view, JsonObject const& staged)
{
    auto action = staged.get_string("action"sv).value_or(String {});
    auto token = staged.get_string("token"sv).value_or(String {});
    auto host = staged.get_string("host"sv).value_or(String {});
    auto username = staged.get_string("username"sv).value_or(String {});
    if (!action.is_one_of("save"sv, "update"sv) || token.is_empty())
        return;

    if (auto* existing = view.findChild<QFrame*>(QStringLiteral("epochPasswordPrompt"))) {
        view.remove_floating_surface(*existing);
        existing->setObjectName({});
        existing->hide();
        existing->deleteLater();
    }

    bool is_update = action == "update"sv;
    auto* card = new QFrame(&view);
    card->setObjectName(QStringLiteral("epochPasswordPrompt"));
    card->setStyleSheet(QStringLiteral(R"CSS(
        QFrame#epochPasswordPrompt {
            background: #232220;
            color: #faf9f6;
            border: 1px solid #3c3a36;
            border-radius: 12px;
        }
        QFrame#epochPasswordPrompt QLabel#epochPasswordPromptTitle {
            color: #faf9f6;
            font-size: 13px;
            font-weight: 600;
        }
        QFrame#epochPasswordPrompt QLabel#epochPasswordPromptUser {
            color: #b7b5ae;
            font-size: 12px;
        }
        QFrame#epochPasswordPrompt QPushButton {
            background: #363430;
            color: #faf9f6;
            border: 0;
            border-radius: 8px;
            padding: 6px 12px;
            font-size: 12px;
            font-weight: 500;
        }
        QFrame#epochPasswordPrompt QPushButton:hover {
            background: #47443f;
        }
        QFrame#epochPasswordPrompt QPushButton#epochPasswordSaveButton {
            background: #d94815;
            color: #fff;
        }
        QFrame#epochPasswordPrompt QPushButton#epochPasswordSaveButton:hover {
            background: #c84f22;
        }
    )CSS"));

    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(8);

    auto qhost = qstring_from_ak_string(host);
    auto* title = new QLabel(is_update
            ? QStringLiteral("Update password for %1?").arg(qhost)
            : QStringLiteral("Save password for %1?").arg(qhost),
        card);
    title->setObjectName(QStringLiteral("epochPasswordPromptTitle"));
    title->setTextFormat(Qt::PlainText);

    auto* user_label = new QLabel(username.is_empty() ? QStringLiteral("No username") : qstring_from_ak_string(username), card);
    user_label->setObjectName(QStringLiteral("epochPasswordPromptUser"));
    user_label->setTextFormat(Qt::PlainText);

    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 2, 0, 0);
    buttons->setSpacing(6);

    auto* save_button = new QPushButton(is_update ? QStringLiteral("Update password") : QStringLiteral("Save password"), card);
    save_button->setObjectName(QStringLiteral("epochPasswordSaveButton"));
    auto* not_now_button = new QPushButton(QStringLiteral("Not now"), card);
    not_now_button->setObjectName(QStringLiteral("epochPasswordNotNowButton"));

    buttons->addWidget(save_button);
    buttons->addWidget(not_now_button);

    QPushButton* never_button = nullptr;
    if (!is_update) {
        never_button = new QPushButton(QStringLiteral("Never for this site"), card);
        never_button->setObjectName(QStringLiteral("epochPasswordNeverButton"));
        buttons->addWidget(never_button);
    }

    layout->addWidget(title);
    layout->addWidget(user_label);
    layout->addLayout(buttons);

    auto* timer = new QTimer(card);
    timer->setSingleShot(true);

    auto handled = std::make_shared<bool>(false);
    QPointer<WebContentView> view_guard(&view);
    QPointer<QFrame> card_guard(card);

    auto close_card = [view_guard, card_guard, timer] {
        timer->stop();
        if (card_guard) {
            if (view_guard)
                view_guard->remove_floating_surface(*card_guard);
            card_guard->setObjectName({});
            card_guard->hide();
            card_guard->deleteLater();
        }
    };

    auto dismiss = [handled, token, close_card] {
        if (*handled)
            return;
        *handled = true;
        Epoch::passwords_dismiss(token);
        close_card();
    };

    QObject::connect(card, &QObject::destroyed, card, [handled, token, view_guard, card] {
        if (view_guard)
            view_guard->remove_floating_surface(*card);
        if (!*handled) {
            *handled = true;
            Epoch::passwords_dismiss(token);
        }
    });

    QObject::connect(timer, &QTimer::timeout, card, dismiss);
    QObject::connect(not_now_button, &QPushButton::clicked, card, dismiss);

    auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), card);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(esc, &QShortcut::activated, card, dismiss);

    auto finish_unlock_choice = [handled, token, view_guard, card_guard, close_card](bool is_never) {
        if (*handled)
            return;
        *handled = true;
        Epoch::ensure_passwords_unlocked_async(true, [token, view_guard, card_guard, close_card, is_never](bool unlocked) {
            if (!card_guard) {
                Epoch::passwords_dismiss(token);
                return;
            }
            if (!unlocked) {
                Epoch::passwords_dismiss(token);
                close_card();
                if (view_guard)
                    show_epoch_notice(*view_guard, QStringLiteral("Could not unlock saved passwords"));
                return;
            }
            auto outcome = is_never ? Epoch::passwords_never(token) : Epoch::passwords_commit(token);
            close_card();
            if (outcome.get_bool("ok"sv) == true)
                Epoch::broadcast_event("passwords:changed"sv, JsonObject {});
            else if (view_guard)
                show_epoch_notice(*view_guard, qstring_from_ak_string(outcome.get_string("message"sv).value_or(is_never ? "Could not update site list"_string : "Could not save password"_string)));
        });
    };

    QObject::connect(save_button, &QPushButton::clicked, card, [timer, save_button, never_button, not_now_button, finish_unlock_choice] {
        // Stop the timeout before keyring interaction so any OS consent prompt cannot expire the action.
        timer->stop();
        save_button->setEnabled(false);
        not_now_button->setEnabled(false);
        if (never_button)
            never_button->setEnabled(false);
        finish_unlock_choice(false);
    });

    if (never_button) {
        QObject::connect(never_button, &QPushButton::clicked, card, [timer, save_button, never_button, not_now_button, finish_unlock_choice] {
            timer->stop();
            save_button->setEnabled(false);
            not_now_button->setEnabled(false);
            never_button->setEnabled(false);
            finish_unlock_choice(true);
        });
    }

    auto* filter = new PromptResizeFilter(view, *card);
    view.add_floating_surface(*card, WebContentView::FloatingSurfaceStay::UntilDismissed);
    filter->reposition();
    card->show();
    card->raise();
    timer->start(prompt_timeout_ms());
}

static void trigger_fill(QPointer<WebContentView> const& source, JsonObject payload)
{
    if (!source)
        return;
    if (payload.get_bool("ok"sv) != true) {
        show_epoch_notice(*source, qstring_from_ak_string(payload.get_string("message"sv).value_or(""_string)));
        return;
    }
    payload.remove("ok"sv);
    auto command = MUST(String::formatted("login:{}", payload.serialized()));
    payload = {};
    source->request_epoch_page_tool(move(command))->when_resolved([source](String const& result) {
        if (source && result == R"({"filled":"none"})"sv)
            show_epoch_notice(*source, "No sign-in fields found on this page");
    });
}

static void offer_logins(WebContentView& view, bool include_linked)
{
    auto temporary = Application::the().profile_is_temporary();
    auto url = view.url();
    auto page = url.serialize();

    JsonArray own_rows;
    String host = url.serialized_host().is_empty() ? String {} : MUST(String::from_utf8(url.serialized_host()));
    if (!temporary) {
        auto own = Epoch::passwords_for_page(page);
        if (auto own_host = own.get_string("host"sv); own_host.has_value() && !own_host->is_empty())
            host = *own_host;
        if (auto arr = own.get_array("logins"sv); arr.has_value())
            own_rows = *arr;
    }

    JsonArray linked_rows;
    Optional<String> link_error;
    if (include_linked) {
        auto found = Epoch::link_logins(page, temporary);
        if (auto message = found.get_string("message"sv); message.has_value()) {
            link_error = *message;
        } else {
            if (auto found_host = found.get_string("host"sv); found_host.has_value() && !found_host->is_empty())
                host = *found_host;
            if (auto logins = found.get_array("logins"sv); logins.has_value())
                linked_rows = *logins;
        }
    }

    if (own_rows.is_empty() && linked_rows.is_empty()) {
        if (link_error.has_value()) {
            show_epoch_notice(view, qstring_from_ak_string(*link_error));
        } else if (temporary) {
            show_epoch_notice(view, QStringLiteral("No login saved in Epoch Browser for %1").arg(qstring_from_ak_string(host)));
        } else {
            show_epoch_notice(view, QStringLiteral("No saved login for %1").arg(qstring_from_ak_string(host)));
        }
        return;
    }

    QPointer<WebContentView> source(&view);
    // A pick fills only the same tab, address and renderer the menu was opened for.
    auto current = [source, url, pid = view.web_content_pid()] {
        return source && can_fill(*source) && source->web_content_pid() == pid && source->url() == url;
    };
    auto* menu = new QMenu(&view);
    menu->setObjectName("epochLoginMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QObject::connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    menu->addSection(qstring_from_ak_string(host));

    for (auto const& row : own_rows.values()) {
        auto id = row.as_object().get_string("id"sv).value_or(String {});
        auto name = row.as_object().get_string("username"sv).value_or(String {});
        auto* action = menu->addAction(name.is_empty() ? QStringLiteral("No username") : qstring_from_ak_string(name));
        QObject::connect(action, &QAction::triggered, &view, [source, current, id, page] {
            if (!current())
                return;
            trigger_fill(source, Epoch::passwords_fill(id, page));
        });
    }

    if (!own_rows.is_empty() && !linked_rows.is_empty())
        menu->addSection(QStringLiteral("Epoch Browser"));

    for (auto const& row : linked_rows.values()) {
        auto id = row.as_object().get_string("id"sv).value_or(String {});
        auto name = row.as_object().get_string("username"sv).value_or(String {});
        auto* action = menu->addAction(name.is_empty() ? QStringLiteral("No username") : qstring_from_ak_string(name));
        QObject::connect(action, &QAction::triggered, &view, [source, current, id, page, temporary] {
            if (!current())
                return;
            trigger_fill(source, Epoch::link_fill(id, page, temporary));
        });
    }

    menu->popup(view.mapToGlobal(QPoint(50, 0)));
}

} // namespace

static void continue_show_logins(WebContentView& view, bool temporary)
{
    auto status = Epoch::link_status(temporary);
    bool link_on = status.get_bool("on"sv) == true;
    if (!link_on) {
        if (temporary) {
            show_epoch_notice(view, Epoch::electron_link_available() ? "Turn on Epoch Browser logins in Epoch Next settings" : "Saved passwords aren’t available in a temporary profile");
            return;
        }
        return offer_logins(view, false);
    }
    if (status.get_bool("unlocked"sv) == true)
        return offer_logins(view, true);

    QPointer<WebContentView> source(&view);
    Epoch::begin_link_unlock(temporary, false, Epoch::Keychain::read_other, [source, url = view.url(), temporary](JsonObject result) {
        if (!source || !can_fill(*source) || source->url() != url)
            return;
        if (result.get_bool("ok"sv) != true) {
            if (!temporary) {
                auto own = Epoch::passwords_for_page(url.serialize());
                if (auto rows = own.get_array("logins"sv); rows.has_value() && !rows->is_empty())
                    return offer_logins(*source, false);
            }
            show_epoch_notice(*source, qstring_from_ak_string(result.get_string("message"sv).value_or("Epoch Browser’s logins could not be read"_string)));
            return;
        }
        offer_logins(*source, true);
    });
}

void show_epoch_logins(WebContentView& view)
{
    if (!can_fill(view)) {
        show_epoch_notice(view, view.is_private() == WebView::IsPrivate::Yes ? "Use this command in a regular window" : "Open a regular web page first");
        return;
    }
    auto temporary = Application::the().profile_is_temporary();
    if (temporary) {
        continue_show_logins(view, true);
        return;
    }
    if (!Epoch::secret_store_available() && !Epoch::has_password_key_store_for_testing() && !Epoch::electron_link_available()) {
        show_epoch_notice(view, "Saved passwords require a system keyring");
        return;
    }
    QPointer<WebContentView> source(&view);
    Epoch::ensure_passwords_unlocked_async(false, [source, url = view.url()](bool) {
        if (!source || !can_fill(*source) || source->url() != url)
            return;
        continue_show_logins(*source, false);
    });
}

void install_epoch_logins_shortcut(BrowserWindow& window)
{
    auto* key = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Backslash), &window);
    key->setObjectName("epochLoginShortcut");
    QObject::connect(key, &QShortcut::activated, &window, [&window] {
        if (window.current_tab())
            show_epoch_logins(window.view());
    });
}

void dismiss_epoch_password_prompts(BrowserWindow& window)
{
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        if (!tab->is_loaded())
            continue;
        auto& view = tab->view();
        Epoch::passwords_dismiss_view(view.view_id());
        if (auto* prompt = view.findChild<QFrame*>(QStringLiteral("epochPasswordPrompt"))) {
            view.remove_floating_surface(*prompt);
            prompt->setObjectName({});
            prompt->hide();
            prompt->deleteLater();
        }
    }
}

void set_password_prompt_timeout_ms_for_testing(Optional<int> timeout_ms)
{
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        return;
    s_prompt_timeout_ms_for_testing = timeout_ms;
}

void HubConnection::epoch_password_submitted(u64 view_id, URL::URL url, String username, ByteBuffer password)
{
    auto wipe_buffer = [](ByteBuffer* buffer) {
        if (buffer && !buffer->is_empty())
            secure_zero(buffer->data(), buffer->size());
        delete buffer;
    };
    std::shared_ptr<ByteBuffer> secret(new ByteBuffer(move(password)), wipe_buffer);
    if (Application::the().profile_is_temporary() || (!Epoch::secret_store_available() && !Epoch::has_password_key_store_for_testing()))
        return;
    QPointer<WebContentView> view_guard = find_prompt_view(view_id);
    if (!view_guard)
        return;
    Epoch::ensure_passwords_unlocked_async(false, [view_guard, view_id, url_str = url.serialize(), origin_str = url.origin().serialize(), username = move(username), secret = move(secret)](bool unlocked) {
        if (!unlocked || !view_guard || view_guard != find_prompt_view(view_id) || view_guard->url().origin().serialize() != origin_str)
            return;
        auto staged = Epoch::passwords_stage_prompt(view_id, url_str, username, secret->bytes());
        secure_zero(secret->data(), secret->size());
        show_password_prompt(*view_guard, staged);
    });
}

}
