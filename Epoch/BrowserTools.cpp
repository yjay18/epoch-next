/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Captions/Panel.h>
#include <Epoch/ChatDock.h>
#include <Epoch/Dictation.h>
#include <Epoch/Epoch.h>
#include <Epoch/Files.h>
#include <Epoch/Focus.h>
#include <Epoch/Ghost/Desk.h>
#include <Epoch/Highlights/Menu.h>
#include <Epoch/Handoff.h>
#include <Epoch/Logins.h>
#include <Epoch/NotesDock.h>
#include <Epoch/Outline.h>
#include <Epoch/Paper/Paper.h>
#include <Epoch/Performance/Performance.h>
#include <Epoch/Presentation.h>
#include <Epoch/VideoMenu.h>
#include <Epoch/Visualizer.h>
#include <Epoch/Voice.h>
#include <Epoch/Watch/Watch.h>
#include <Epoch/QuickFind.h>
#include <Epoch/Recall.h>
#include <Epoch/Spaces.h>
#include <Epoch/Inspector.h>
#include <Epoch/Inspector/Read.h>
#include <Epoch/Player.h>
#include <Epoch/Profiles/Profiles.h>
#include <Epoch/SpaceSwitcher.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabActions.h>
#include <Epoch/TabGroups.h>
#include <Epoch/Research.h>
#include <Epoch/TabSleep.h>
#include <Epoch/Snooze/Snooze.h>
#include <Epoch/TabVolume.h>
#include <Epoch/ToolPalette.h>
#include <Epoch/Trail.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <LibWebCommon/HTML/MuteState.h>
#include <LibWebView/ContextMenuRequest.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

void show_epoch_notice(WebContentView& view, QString const& message)
{
    auto* label = new QLabel(&view);
    label->setTextFormat(Qt::PlainText);
    label->setText(message);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    label->setStyleSheet("color:#faf9f6; background:#252526; padding:9px 16px; border-radius:9px; font-size:13px;");
    label->adjustSize();
    label->move(qMax(0, (view.width() - label->width()) / 2), qMax(0, view.height() - label->height() - 28));
    view.add_floating_surface(*label);
    label->show();
    QTimer::singleShot(2400, label, [&view, label] {
        view.remove_floating_surface(*label);
        label->deleteLater();
    });
}

static bool can_capture(WebContentView& view)
{
    auto url = view.url();
    return view.is_private() == WebView::IsPrivate::No && url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials();
}

static void capture_to_inbox(WebContentView& view, String const& selection = {})
{
    if (!can_capture(view))
        return show_epoch_notice(view, "Choose a web page in a regular window");
    if (selection.bytes().size() > 48 * KiB)
        return show_epoch_notice(view, "Choose up to 12,000 characters");
    // Saving a link never asks WebContent to extract the document.
    auto title = view.title().utf16_view();
    auto text = title.substring_view(0, min(title.length_in_code_units(), static_cast<size_t>(1000))).to_utf8(AllowLonelySurrogates::No);
    JsonObject data;
    data.set("private"sv, false);
    data.set("url"sv, view.url().serialize());
    data.set("title"sv, text.is_error() ? String {} : text.release_value());
    data.set("text"sv, selection);
    auto reply = Epoch::answer("dashboard:capturePage"sv, move(data));
    if (!reply.has_value() || !reply->is_object())
        return show_epoch_notice(view, "Inbox unavailable");
    auto const& result = reply->as_object();
    if (!result.get_bool("ok"sv).value_or(false))
        return show_epoch_notice(view, qstring_from_ak_string(result.get_string("message"sv).value_or("Couldn’t save to inbox"_string)));
    show_epoch_notice(view, result.get_bool("duplicate"sv).value_or(false) ? "Already in /inbox" : "Saved to /inbox");
}

static bool chat_enabled()
{
    auto result = Epoch::answer("chat:enabled"sv);
    return result.has_value() && result->is_object() && result->as_object().get_bool("enabled"sv).value_or(false);
}

static void open_player(WebContentView& view, String const& id = {})
{
    if (view.is_private() == WebView::IsPrivate::Yes) {
        show_epoch_notice(view, "Open Reader in a regular window");
        return;
    }
    JsonObject data;
    data.set("action"sv, "issue"_string);
    if (!id.is_empty())
        data.set("id"sv, id);
    auto answer = Epoch::answer("reading:audio"sv, move(data));
    if (!answer.has_value() || !answer->is_object())
        return;
    auto ticket = answer->as_object().get_string("ticket"sv);
    if (!ticket.has_value()) {
        show_epoch_notice(view, qstring_from_ak_string(answer->as_object().get_string("message"sv).value_or("Playback unavailable"_string)));
        return;
    }
    auto url = URL::Parser::basic_parse(MUST(String::formatted("about:reading-list#listen={}", *ticket)));
    if (url.has_value())
        view.open_url_in_new_tab(*url, Web::HTML::ActivateTab::Yes);
}

static void capture_article(WebContentView& view, String method, String quote = {}, bool summary = false, String input = {})
{
    if (!can_capture(view)) {
        show_epoch_notice(view, "Choose a web page in a regular window");
        return;
    }

    auto url = view.url();
    QPointer<WebContentView> source(&view);
    auto title = view.title().utf16_view();
    auto text = title.substring_view(0, min(title.length_in_code_units(), static_cast<size_t>(1000))).to_utf8(AllowLonelySurrogates::No);
    auto bounded_title = text.is_error() ? String {} : text.release_value();
    view.request_epoch_article()->when_resolved([source, url, method, title = move(bounded_title), quote = move(quote), summary, input = move(input)](String const& capture) {
        if (!source || !can_capture(*source) || source->url() != url)
            return;
        JsonObject payload;
        payload.set("url"sv, url.serialize());
        payload.set("title"sv, title);
        payload.set("capture"sv, capture);
        payload.set("quote"sv, quote);
        if (!input.is_empty())
            payload.set("input"sv, input);
        auto reply = Epoch::answer(method == "reading:speak"sv ? "reading:preview"sv : method.bytes_as_string_view(), move(payload));
        if (!reply.has_value() || !reply->is_object()) {
            show_epoch_notice(*source, "No article found");
            return;
        }
        auto const& result = reply->as_object();
        if (!result.get_bool("ok"sv).value_or(false)) {
            show_epoch_notice(*source, qstring_from_ak_string(result.get_string("message"sv).value_or("No article found"_string)));
            return;
        }
        if (method == "chat:capture"sv) {
            if (auto id = result.get_string("id"sv); id.has_value())
                open_chat_dock(*source, *id, summary);
        } else if (method == "reading:speak"sv) {
            if (auto id = result.get_string("id"sv); id.has_value())
                open_player(*source, *id);
        } else if (method == "reading:preview"sv) {
            if (auto id = result.get_string("id"sv); id.has_value()) {
                auto destination = URL::Parser::basic_parse(MUST(String::formatted("about:reading-list?id={}", *id)));
                if (destination.has_value())
                    source->open_url_in_new_tab(*destination, Web::HTML::ActivateTab::Yes);
            }
        } else {
            show_epoch_notice(*source, method == "reading:clip"sv ? "Highlight saved to reading list" : "Saved to reading list");
        }
    }).when_rejected([source](auto const&) {
        if (source)
            show_epoch_notice(*source, "Couldn’t read this page");
    });
}

void ask_about_page(WebContentView& view, bool summary, StringView input)
{
    if (view.is_private() == WebView::IsPrivate::Yes) {
        show_epoch_notice(view, "Chat isn’t available in private windows");
        return;
    }
    if (!chat_enabled()) {
        view.open_url_in_new_tab(URL::URL::about("chat"sv), Web::HTML::ActivateTab::Yes);
        return;
    }
    if (input.length() > 2048) {
        show_epoch_notice(view, "Question too long. Use the Chat panel instead");
        return;
    }
    capture_article(view, "chat:capture"_string, {}, summary, MUST(String::from_utf8(input)));
}

static bool open_named_dashboard(WebContentView& view, StringView input, bool explicit_command)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return explicit_command;
    if (view.is_private() == WebView::IsPrivate::Yes) {
        if (explicit_command)
            show_epoch_notice(view, "Open dashboards in a regular window");
        return explicit_command;
    }
    if (input.length() > 4096) {
        if (explicit_command)
            show_epoch_notice(view, "Use a shorter dashboard name");
        return explicit_command;
    }
    JsonObject fields;
    fields.set("private"sv, false);
    fields.set("input"sv, MUST(String::from_utf8(input)));
    auto result = Epoch::answer("dashboard:route"sv, move(fields));
    auto address = result.has_value() && result->is_object() ? result->as_object().get_string("url"sv) : OptionalNone {};
    if (!address.has_value()) {
        if (explicit_command) {
            auto message = result.has_value() && result->is_object() ? result->as_object().get_string("message"sv) : OptionalNone {};
            show_epoch_notice(view, qstring_from_ak_string(message.value_or("Dashboard unavailable"_string)));
        }
        return explicit_command;
    }
    if (!result->as_object().get_bool("new"sv).value_or(false))
        return open_epoch_landing(*window, *address);
    if (auto url = URL::Parser::basic_parse(*address); url.has_value())
        window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    return true;
}

bool handle_epoch_command(WebContentView& view, StringView input)
{
    auto text = input.trim_whitespace();
    // A selected omnibox suggestion commits its resolved URL. Only the location bar can run
    // these commands. Navigating to the same URL from a web page never initiates a capture.
    if (text.starts_with('/')) {
        auto command = Epoch::resolve_bar_input(text);
        if (!command.has_value())
            return open_named_dashboard(view, text, false);
        if (command->url == "about:epoch?action=dashboard"sv)
            return open_named_dashboard(view, text, true);
        if (command->url == "about:visualizer"sv) {
            open_epoch_visualizer(view, text);
            return true;
        }
        if (command->url == "about:epoch?action=lab"sv) {
            open_epoch_lab(view, text);
            return true;
        }
        if (command->url == "about:epoch?action=profiles"sv) {
            manage_epoch_profiles(view, text);
            return true;
        }
        if (command->url == "about:epoch?action=watch"sv) {
            Watch::begin(view, text);
            return true;
        }
        if (command->url.starts_with_bytes("about:epoch?action=lookup."sv)) {
            show_epoch_quick_find(view, text);
            return true;
        }
        if (command->url == "about:epoch?action=recall"sv) {
            show_epoch_recall(view, text);
            return true;
        }
        if (command->url == "about:epoch?action=ghosts"sv) {
            show_epoch_ghosts(view, "ghosts"sv, text);
            return true;
        }
        if (command->url == "about:research"sv) {
            open_epoch_research(view, text);
            return true;
        }
        if (command->url == "about:chat?action=ask"sv) {
            ask_about_page(view, false, text);
            return true;
        }
        return handle_epoch_command(view, command->url);
    }
    if (text == "about:reading-list?action=reader"sv)
        capture_article(view, "reading:preview"_string);
    else if (text == "about:reading-list?action=speak"sv)
        capture_article(view, "reading:speak"_string);
    else if (text == "about:reading-list?action=listen"sv)
        open_player(view);
    else if (text == "about:reading-list?action=save"sv)
        capture_article(view, "reading:capture"_string);
    else if (text.is_one_of("about:chat?action=ask"sv, "about:chat?action=tldr"sv))
        ask_about_page(view, text.ends_with("=tldr"sv));
    else if (text == "about:chat?action=panel"sv)
        toggle_chat_dock(view);
    else if (text == "about:notes?action=panel"sv)
        toggle_notes_dock(view);
    else if (text == "about:research"sv)
        open_epoch_research(view, {});
    else if (text == "about:research?view=routines"sv) {
        if (view.is_private() == WebView::IsPrivate::Yes)
            show_epoch_notice(view, "Use a regular window for routines");
        else if (auto* window = qobject_cast<BrowserWindow*>(view.window()); window && window->current_tab() && &window->view() == &view) {
            auto url = URL::Parser::basic_parse(text).value();
            if (!window->activate_tab_with_url(url, URL::ExcludeFragment::Yes))
                window->new_tab_from_url(url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
            else
                Epoch::broadcast_event("research:openLibrary"sv, JsonObject {});
        }
    }
    else
        return handle_epoch_tab_command(view, text);
    return true;
}

bool handle_epoch_tab_command(WebContentView& view, StringView address)
{
    constexpr auto prefix = "about:epoch?action="sv;
    bool landing = address.is_one_of("about:newtab"sv, "about:dashboard"sv) || address.starts_with("about:dashboard?id="sv);
    if (!landing && !address.is_one_of("about:epoch"sv, "about:spaces"sv, "about:compare"sv, "about:visualizer"sv, "about:files"sv, "about:passwords"sv) && !address.starts_with(prefix))
        return false;
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return false;
    if (landing)
        return open_epoch_landing(*window, address);
    auto& tab = *window->current_tab();
    auto action = address.starts_with(prefix) ? address.substring_view(prefix.length()) : address.substring_view("about:"sv.length());
    if (action.is_one_of("files"sv, "spaces"sv, "passwords"sv, "collect"sv, "compare"sv, "visualizer"sv, "group"sv, "sites"sv, "expand"sv, "sleep"sv, "duplicates"sv, "capture"sv, "inbox"sv, "new-note"sv, "performance"sv, "fill"sv, "electron"sv, "dictate"sv) && window->is_private() == WebView::IsPrivate::Yes) {
        show_epoch_notice(view, "Use this command in a regular window");
        return true;
    }
    if (action == "focus"sv) {
        Focus::open(*window);
    } else if (action == "lab"sv) {
        open_epoch_lab(view, "/lab"sv);
    } else if (action == "profiles"sv) {
        manage_epoch_profiles(view, "/profiles"sv);
    } else if (action == "watch"sv) {
        Watch::begin(view, "/watch"sv);
    } else if (action.is_one_of("ghosts"sv, "pause-task"sv, "take-task"sv, "agents"sv)) {
        show_epoch_ghosts(view, action);
    } else if (action == "visualizer"sv) {
        open_epoch_visualizer(view, "/viz"sv);
    } else if (action.is_one_of("epoch"sv, "spaces"sv, "compare"sv, "files"sv, "passwords"sv)) {
        auto url = URL::URL::about(action);
        if (!window->activate_tab_with_url(url, URL::ExcludeFragment::Yes))
            window->new_tab_from_url(url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    } else if (action == "capture"sv) {
        capture_to_inbox(view);
    } else if (action == "inbox"sv) {
        return open_epoch_landing(*window, "about:dashboard#inbox"sv);
    } else if (action == "new-note"sv) {
        JsonObject fields;
        fields.set("title"sv, "Untitled"_string);
        fields.set("markdown"sv, ""_string);
        auto reply = Epoch::answer("docs:create"sv, move(fields));
        if (reply.has_value() && reply->is_object()) {
            auto doc = reply->as_object().get_object("doc"sv);
            if (doc.has_value()) {
                if (auto id = doc->get_string("id"sv); id.has_value()) {
                    if (auto url = URL::Parser::basic_parse(MUST(String::formatted("about:notes?id={}", *id))); url.has_value()) {
                        window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
                        return true;
                    }
                }
            }
        }
        show_epoch_notice(view, "Couldn’t create a note");
    } else if (action.is_one_of("snooze"sv, "snoozed"sv)) {
        if (window->is_private() == WebView::IsPrivate::Yes)
            show_epoch_notice(view, "Use this command in a regular window");
        else if (action == "snooze"sv)
            Snooze::pick(tab);
        else
            Snooze::manage(*window);
    } else if (action.is_one_of("sleep"sv, "duplicates"sv)) {
        show_epoch_sleep_review(*window, action == "duplicates"sv);
    } else if (action == "group"sv) {
        if (tab.is_pinned())
            show_epoch_notice(view, "Unpin the tab before grouping it");
        else
            ask_for_epoch_group(tab);
    } else if (action.is_one_of("sites"sv, "expand"sv)) {
        if (auto error = epoch_group_action(*window, action); !error.isEmpty())
            show_epoch_notice(view, error);
    } else if (action == "collect"sv) {
        auto payload = epoch_window_tabs(*window);
        payload.set("date"sv, ak_string_from_qstring(QDateTime::currentDateTime().toString(QStringLiteral("d MMM · HH:mm"))));
        auto reply = Epoch::answer("spaces:collect"sv, move(payload));
        if (reply.has_value() && reply->is_object()) {
            if (auto id = reply->as_object().get_string("id"sv); id.has_value()) {
                auto url = URL::Parser::basic_parse(MUST(String::formatted("about:notes?id={}", *id)));
                if (url.has_value())
                    window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
            } else {
                show_epoch_notice(view, qstring_from_ak_string(reply->as_object().get_string("message"sv).value_or("Couldn’t save tab links"_string)));
            }
        }
    } else if (action.is_one_of("split"sv, "swap"sv, "other"sv, "unsplit"sv)) {
        auto operation = action == "split"sv ? "join"sv : action == "unsplit"sv ? "leave"sv : action;
        if (auto error = epoch_split_action(tab, operation); !error.isEmpty())
            show_epoch_notice(view, error);
    } else if (action == "pin"sv) {
        window->pin_tab(tab);
    } else if (action == "unpin"sv) {
        window->unpin_tab(tab);
    } else if (action == "outline"sv) {
        show_epoch_outline(view);
    } else if (action == "recall"sv) {
        show_epoch_recall(view);
    } else if (action == "trail"sv) {
        show_epoch_trail(tab);
    } else if (action == "ocr"sv) {
        TextLens::begin(view);
    } else if (action.is_one_of("eyedropper"sv, "ruler"sv, "tile"sv, "screenshot"sv)) {
        show_epoch_inspector(view, action);
    } else if (action.is_one_of("print"sv, "pdf"sv)) {
        open_epoch_paper(view, action == "print"sv);
    } else if (action == "pip"sv) {
        show_epoch_videos(view);
    } else if (action == "fill"sv) {
        show_epoch_logins(view);
#if defined(AK_OS_MACOS)
    } else if (action == "electron"sv) {
        open_in_electron_epoch(view, view.url());
    } else if (action == "dictate"sv) {
        toggle_epoch_dictation(view);
#endif
    } else if (action == "captions"sv) {
        show_epoch_captions(tab);
    } else if (action == "player"sv) {
        open_epoch_player(*window);
    } else if (action == "volume"sv) {
        show_epoch_volume(tab);
    } else if (action.starts_with("volume."sv)) {
        auto level = action.substring_view("volume."sv.length()).to_number<unsigned>();
        if (level.has_value() && *level <= 100) {
            set_epoch_tab_volume(tab, static_cast<u8>(*level));
            auto message = QString("Tab volume   %1%").arg(*level);
            if (view.page_mute_state() == Web::HTML::MuteState::Muted)
                message += "   ·   Muted";
            show_epoch_notice(view, message);
        } else {
            show_epoch_volume(tab);
        }
    } else if (action.is_one_of("mute"sv, "unmute"sv)) {
        if ((view.page_mute_state() == Web::HTML::MuteState::Muted) != (action == "mute"sv))
            view.toggle_page_mute_state();
    } else if (action == "bookmark"sv) {
        view.toggle_bookmark_action().trigger();
    } else if (action == "duplicate"sv) {
        window->duplicate_tab(tab);
    } else if (action == "reopen"sv) {
        Application::the().reopen_recently_closed_tab(window);
    } else if (action == "tabs"sv) {
        QTimer::singleShot(0, window, &BrowserWindow::show_all_tabs);
    } else if (action == "sidebar"sv) {
        window->toggle_sidebar();
    } else if (action == "new"sv) {
        window->open_new_tab();
    } else if (action == "tools"sv) {
        show_epoch_tools(*window);
    } else if (action.is_one_of("window"sv, "private"sv)) {
        Application::the().open_new_window(action == "private"sv ? WebView::IsPrivate::Yes : window->is_private());
    } else if (action == "close"sv) {
        if (tab.is_pinned())
            show_epoch_notice(view, "Unpin this tab first");
        else
            QTimer::singleShot(0, &tab, [&tab, owner = QPointer<BrowserWindow>(window), url = view.url()] {
                if (owner && owner->current_tab() == &tab && !tab.is_pinned() && tab.is_loaded() && tab.view().url() == url)
                    tab.request_close();
            });
    } else if (action == "reload"sv) {
        view.reload();
    } else if (action == "tasks"sv) {
        Application::the().show_process_manager();
    } else if (action == "performance"sv) {
        Performance::show(*window);
    } else if (action == "find"sv) {
        tab.show_find_in_page();
    } else if (action == "location"sv) {
        QTimer::singleShot(0, &tab, [&tab] { tab.focus_location_editor(); });
    } else if (action == "copy"sv) {
        if (view.url().scheme().is_one_of("http"sv, "https"sv) && !view.url().includes_credentials()) {
            QApplication::clipboard()->setText(qstring_from_ak_string(view.url().serialize()));
            show_epoch_notice(view, "Link copied");
        } else {
            show_epoch_notice(view, "Open a web page to copy its link");
        }
    } else if (action == "zoom-in"sv) {
        view.zoom_in();
    } else if (action == "zoom-out"sv) {
        view.zoom_out();
    } else if (action == "zoom-reset"sv) {
        view.reset_zoom();
    } else if (action == "next"sv) {
        window->open_next_tab();
    } else if (action == "previous"sv) {
        window->open_previous_tab();
    } else {
        return handle_epoch_window_action(*window, tab, action);
    }
    return true;
}

void add_epoch_tools_menu(QMenu& menu, BrowserWindow& window)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return;
    install_epoch_print(window);
    install_visualizer_shortcut(window);
    install_epoch_logins_shortcut(window);
#if defined(AK_OS_MACOS)
    install_epoch_dictation_shortcut(window);
#endif
    Watch::schedule();
    Snooze::schedule();
    Focus::schedule(window);
    Performance::schedule();
    auto* tools = menu.addMenu(QStringLiteral("Epoch Next tools"));
    // Build on demand to reflect the current tab and the profile's Chat switch.
    QObject::connect(tools, &QMenu::aboutToShow, &window, [tools, &window] {
        tools->clear();
        if (!window.current_tab())
            return;
        auto add = [tools, &window](StringView command) {
            auto resolved = Epoch::resolve_bar_input(command);
            if (!resolved.has_value())
                return;
            auto* action = tools->addAction(qstring_from_ak_string(resolved->title));
            if (command == "/routines"sv) {
                if (auto info = Epoch::answer("research:due"sv); info.has_value() && info->is_object()) {
                    if (auto count = info->as_object().get_u32("due"sv).value_or(0); count)
                        action->setText(QStringLiteral("Research routines (%1 due)").arg(count));
                }
            }
            action->setToolTip(qstring_from_ak_string(command));
            QObject::connect(action, &QAction::triggered, &window, [&window, address = resolved->url] {
                if (!window.current_tab() || handle_epoch_command(window.view(), address))
                    return;
                if (auto url = URL::Parser::basic_parse(address); url.has_value() && !window.activate_tab_with_url(*url, URL::ExcludeFragment::Yes))
                    window.new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
            });
        };
        add("/tools"sv);
        add("/profiles"sv);
        add("/performance"sv);
        add("/temporary"sv);
        add("/present"sv);
        tools->addSeparator();
        for (auto command : { "/dash"sv, "/focus"sv, "/spaces"sv, "/tabs"sv, "/split"sv, "/compare"sv, "/do"sv, "/ghosts"sv, "/routines"sv, "/collect"sv, "/group"sv, "/organize"sv, "/expand groups"sv, "/sleep"sv, "/duplicates"sv, "/snooze"sv, "/snoozed"sv, "/visualizer"sv })
            add(command);
        tools->addSeparator();
        for (auto command : { "/recall"sv, "/inbox"sv, "/files"sv, "/lab"sv, "/notes"sv, "/notes panel"sv, "/new doc"sv, "/draw"sv, "/reading"sv, "/highlights"sv })
            add(command);
        add("/listen"sv);
        add("/player"sv);
        add("/captions"sv);
        add("/print"sv);
        add("/pdf"sv);
        add("/screenshot"sv);
        if (can_capture(window.view())) {
            add("/capture"sv);
            add("/watch"sv);
            add("/eyedropper"sv);
            add("/ruler"sv);
#if defined(AK_OS_MACOS)
            add("/ocr"sv);
            if (!epoch_presenting(window.view()) && Epoch::voice_recognition_available()) {
                auto* dictate = tools->addAction(QStringLiteral("Dictate"));
                dictate->setObjectName(QStringLiteral("epochDictateMenuAction"));
                dictate->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
                dictate->setShortcutContext(Qt::WidgetShortcut);
                dictate->setToolTip(QStringLiteral("/dictate"));
                QObject::connect(dictate, &QAction::triggered, &window, [&window] {
                    if (window.current_tab())
                        toggle_epoch_dictation(window.view());
                });
            }
#endif
            add("/tile"sv);
            add("/pip"sv);
            add("/fill"sv);
#if defined(AK_OS_MACOS)
            if (electron_epoch_installed())
                add("/electron"sv);
#endif
            add("/reader"sv);
#if defined(AK_OS_MACOS)
            add("/read aloud"sv);
#endif
            add("/reading save"sv);
        }
        if (chat_enabled()) {
            tools->addSeparator();
            add("/chat"sv);
            add("/panel"sv);
#if defined(AK_OS_MACOS) || defined(AK_OS_LINUX)
            add("/agents"sv);
#endif
            if (can_capture(window.view())) {
                add("/ask"sv);
                add("/tldr"sv);
            }
        }
        tools->addSeparator();
        if (window.is_private() == WebView::IsPrivate::No && !Application::the().profile_is_temporary() && Epoch::secret_store_available())
            add("/passwords"sv);
        add("/looks"sv);
        add("/tour"sv);
        add("/guide"sv);
        add("/epoch"sv);
    });
}

void add_epoch_page_actions(QMenu& menu, WebContentView& view, WebView::ContextMenuRequest const& request)
{
    if (!can_capture(view) || request.is_editable)
        return;
    add_epoch_highlight_actions(menu, view, request);
    QPointer<WebContentView> source(&view);
    auto url = view.url();
    auto action = [source, url](String method, String quote = {}) {
        return [source, url, method = move(method), quote = move(quote)] {
            if (source && source->url() == url)
                capture_article(*source, method, quote);
        };
    };
    if (request.selected_text.has_value()) {
        add_menu_action(menu, "Save selection to inbox"sv, [source, url, selection = *request.selected_text] {
            if (source && source->url() == url)
                capture_to_inbox(*source, selection);
        });
        add_menu_action(menu, "Save highlight in Reader"sv, action("reading:clip"_string, *request.selected_text));
        if (chat_enabled()) {
            add_menu_action(menu, "Ask about selection"sv, [source, url, selection = *request.selected_text] {
                if (!source || !can_capture(*source) || source->url() != url)
                    return;
                JsonObject data;
                data.set("url"sv, url.serialize());
                if (source->title().length_in_code_units() > 1000 || selection.bytes().size() > 128 * KiB) {
                    show_epoch_notice(*source, "Choose a shorter passage or use Ask about page");
                    return;
                }
                auto title = source->title().utf16_view().to_utf8(AllowLonelySurrogates::No);
                if (title.is_error())
                    return;
                data.set("title"sv, title.release_value());
                data.set("selection"sv, selection);
                auto result = Epoch::answer("chat:capture"sv, move(data));
                if (result.has_value() && result->is_object() && result->as_object().get_string("id"sv).has_value())
                    open_chat_dock(*source, *result->as_object().get_string("id"sv));
                else if (result.has_value() && result->is_object() && result->as_object().get_string("message"sv).has_value())
                    show_epoch_notice(*source, qstring_from_ak_string(*result->as_object().get_string("message"sv)));
                else
                    show_epoch_notice(*source, "Choose a shorter passage");
            });
        }
    } else {
        add_menu_action(menu, "Save page to inbox"sv, [source, url] {
            if (source && source->url() == url)
                capture_to_inbox(*source);
        });
        add_menu_action(menu, "Reader mode"sv, action("reading:preview"_string));
#if defined(AK_OS_MACOS)
        add_menu_action(menu, "Read aloud"sv, action("reading:speak"_string));
#endif
        add_menu_action(menu, "Save to reading list"sv, action("reading:capture"_string));
        add_menu_action(menu, "Reading list"sv, [source] {
            if (source)
                source->open_url_in_new_tab(URL::URL::about("reading-list"sv), Web::HTML::ActivateTab::Yes);
        });
        if (chat_enabled()) {
            menu.addSeparator();
            add_menu_action(menu, "Ask about page"sv, action("chat:capture"_string));
            add_menu_action(menu, "Summarize page"sv, [source, url] {
                if (source && source->url() == url)
                    ask_about_page(*source, true);
            });
        }
    }
}

}
