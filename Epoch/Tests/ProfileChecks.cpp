/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "WindowChecks.h"
#include <Epoch/BrowserTools.h>
#include <Epoch/CommandSuggestions.h>
#include <Epoch/Epoch.h>
#include <Epoch/Profiles/Profiles.h>
#include <Epoch/Profiles/Routing.h>
#include <LibCore/EventLoop.h>
#include <LibCore/StandardPaths.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Autocomplete.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/Profile.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/Bookmarks.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <unistd.h>

namespace Ladybird {

static void settle_profile(int ms = 80)
{
    bool done = false;
    QTimer::singleShot(ms, [&] { done = true; });
    Core::EventLoop::current().spin_until([&] { return done; });
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

static JsonObject registry()
{
    auto result = Epoch::answer("profiles:list"sv);
    if (result.has_value() && result->is_object() && !result->as_object().has_array("items"sv))
        dbgln("Registry error: {}", result->serialized());
    VERIFY(result.has_value() && result->is_object() && result->as_object().has_array("items"sv));
    return result->as_object();
}

static void manage_test_identities(Application& app, BrowserWindow& window)
{
    auto* badge = window.findChild<QToolButton*>("epochProfileBadge");
    VERIFY(badge && badge->isVisible());
    EXPECT(badge->property("profileName").toString() == "Personal");
    EXPECT(handle_epoch_command(window.view(), "/profile new Field Notes"sv));
    settle_profile();
    QPointer<QDialog> panel = window.findChild<QDialog*>("epochProfiles");
    VERIFY(panel && panel->isVisible());
    auto button = [&](char const* id) {
        auto* result = panel->findChild<QPushButton*>(id);
        VERIFY(result && result->isVisible() && result->isEnabled());
        return result;
    };
    auto submit = [&] {
        button("epochProfileSubmit")->click();
        settle_profile();
    };
    auto* field = panel->findChild<QLineEdit*>("epochProfileName");
    auto* error = panel->findChild<QLabel*>("epochProfileError");
    auto* rows = panel->findChild<QListWidget*>("epochProfileRows");
    auto* preference = panel->findChild<QComboBox*>("epochProfileStartup");
    auto* after = panel->findChild<QCheckBox*>("epochProfileOpenAfter");
    VERIFY(field && error && rows && preference && after && after->isChecked());
    VERIFY(field->text() == "Field Notes" && registry().get_array("items"sv)->size() == 1);
    auto shots = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    auto save = [&](QString const& name) {
        if (shots.isEmpty())
            return;
        EXPECT(panel->grab().save(shots + "/" + name + ".png"));
        EXPECT(panel->rect().contains(button("epochProfileSubmit")->geometry()));
    };
    after->click();
    panel->findChild<QToolButton*>("epochProfileColor1")->click();
    field->setText("personal");
    submit();
    EXPECT(error->isVisible() && error->text().contains("already"));
    EXPECT(registry().get_array("items"sv)->size() == 1);
    field->setText("Field Notes");
    submit();
    VERIFY(panel && !field->isVisible() && rows->count() == 2 && rows->currentRow() == 1);
    button("epochProfileEdit")->click();
    field->setText("Field Lab");
    settle_profile();
    save("profile-edit");
    submit();
    VERIFY(rows->currentItem() && rows->currentItem()->text() == "Field Lab");
    button("epochProfileEdit")->click();
    button("epochProfileHide")->click();
    VERIFY(rows->count() == 1 && preference->count() == 2);
    button("epochProfileHidden")->click();
    VERIFY(rows->count() == 1 && rows->currentItem()->text() == "Field Lab");
    submit();
    VERIFY(rows->count() == 2 && preference->count() == 3);
    auto identities = registry();
    auto const& lab = identities.get_array("items"sv)->at(1).as_object();
    EXPECT(lab.get_string("name"sv) == "Field Lab"sv && lab.get_string("color"sv) == "#5aa9e6"sv);
    auto id = Profiles::text(lab, "id"sv);
    auto idx = preference->findData(id);
    VERIFY(idx > 0);
    preference->setCurrentIndex(idx);
    VERIFY(QMetaObject::invokeMethod(preference, "activated", Qt::DirectConnection, Q_ARG(int, idx)));
    EXPECT(Profiles::text(registry(), "startup"sv) == id);
    settle_profile();
    save("profile-switcher");
    JsonObject request;
    request.set("input"sv, "/profile field lab"_string);
    auto target = Epoch::answer("profiles:manage"sv, move(request));
    VERIFY(target.has_value() && target->is_object());
    EXPECT(Profiles::arguments(target->as_object()) == QStringList({ "--profile", id }));
    button("epochProfileCancel")->click();
    settle_profile();
    VERIFY(!panel);
    badge->click();
    settle_profile();
    panel = window.findChild<QDialog*>("epochProfiles");
    VERIFY(panel && panel->isVisible());
    button("epochProfileNew")->click();
    auto* name = panel->findChild<QLineEdit*>("epochProfileName");
    name->setText("Museum");
    settle_profile();
    save("profile-new");
    button("epochProfileCancel")->click();
    panel->reject();
    settle_profile();
    EXPECT(registry().get_array("items"sv)->size() == 2);
    auto& private_window = app.new_window({ URL::URL::about("blank"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    EXPECT(!private_window.findChild<QToolButton*>("epochProfileBadge"));
    EXPECT(handle_epoch_command(private_window.view(), "/profile new Forbidden"sv));
    EXPECT(!private_window.findChild<QDialog*>("epochProfiles"));
    auto suggestions = Epoch::command_suggestions("/profile Field Lab"_string, 8, WebView::IsPrivate::Yes);
    EXPECT(suggestions.has_value() && suggestions->is_empty());
    private_window.close();
    settle_profile();
    app.set_active_window(window);
    window.activateWindow();
    EXPECT(!handle_epoch_command(window.view(), "/profile/directory"sv));
    EXPECT(handle_epoch_command(window.view(), "/profile Personal"sv));
    EXPECT(!window.findChild<QDialog*>("epochProfiles"));
}

void check_named_profiles()
{
    alarm(80);
    auto phase = qEnvironmentVariable("EPOCH_PROFILES_PHASE");
    auto port = qEnvironmentVariableIntValue("EPOCH_PROFILES_PORT");
    auto work = qgetenv("EPOCH_PROFILES_WORK");
    auto root = QDir::current();
    VERIFY(root.dirName().startsWith("epoch-identities-") && port > 0 && port <= 65535 && qgetenv("QT_QPA_PLATFORM") == "offscreen");
    // All four roots must be below the disposable directory before creating
    // Settings, a Hub or an actual persistent browser profile.
    auto scratch = [&](QString const& path) { return ak_byte_string_from_qbytearray(root.absoluteFilePath(path).toUtf8()); };
    VERIFY(Core::StandardPaths::user_data_directory() == scratch("data"));
    VERIFY(Core::StandardPaths::config_directory() == scratch("config"));
    VERIFY(Core::StandardPaths::cache_directory() == scratch("cache"));
    VERIFY(MUST(Core::StandardPaths::runtime_directory()) == scratch("run"));

    bool owner = phase == "personal";
    bool secondary = phase == "work" || phase == "reopen-work";
    bool focus = phase == "focus";
    bool link = phase == "external-link";
    bool seed = owner || phase == "work";
    VERIFY(owner || secondary || focus || link || phase == "reopen-personal");
    VERIFY(owner || (work.size() == 34 && work.startsWith("p-") && WebView::Profile::is_valid_name(ak_byte_string_from_qbytearray(work))));
    auto primary = qstring_from_ak_string(WebView::DEFAULT_PROFILE_NAME).toUtf8();
    auto expected = secondary ? work : primary;
    if (seed) {
        auto config = QString("config/EpochNext/Profiles/") + QString::fromUtf8(expected);
        VERIFY(root.mkpath(config));
        auto settings = WebView::Settings::create(scratch(config + "/Settings.json"));
        MUST(settings.complete_first_run());
        settings.set_background_networking_enabled(false);
        settings.set_restore_previous_session(false);
    }
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    auto page = [&](StringView action, StringView name) {
        return URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/{}/{}", port, action, name))).value();
    };
    auto address = page("reopen"sv, "personal"sv).serialize().to_byte_string();
    QByteArray first = link ? QByteArray(address.characters(), static_cast<int>(address.length())) : QByteArray("--profile");
    auto explicit_id = phase == "reopen-work" ? work : primary;
    char name[] = "TestEpochWindow";
    int count = phase == "work" ? 1 : link ? 2
                                           : 3;
    char* argv[] = { name, first.data(), explicit_id.data(), nullptr };
    argv[count] = nullptr;
    Vector<StringView> arguments;
    for (int i = 0; i < count; ++i)
        arguments.append(StringView { argv[i], strlen(argv[i]) });
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    dbgln("Profiles: start {} with {} arguments", phase.toStdString().c_str(), count - 1);
    auto app = MUST(Application::create({ .argc = count, .argv = argv, .strings = arguments.span() }));
    VERIFY(QGuiApplication::platformName() == "offscreen");
    if (focus) {
        VERIFY(app->exit_status_if_done() == 0);
        alarm(0);
        return;
    }
    VERIFY(!app->profile_is_temporary() && !app->exit_status_if_done().has_value());
    VERIFY(!Application::settings().background_networking_enabled());
    auto data = registry();
    VERIFY(Profiles::text(data, "current"sv) == QString::fromUtf8(expected));
    bool forwarded = false;
    app->on_new_tab = [&](auto const& urls) {
        EXPECT(urls.is_empty());
        forwarded = true;
    };
    auto identity = secondary ? "work"sv : "personal"sv;
    auto other = secondary ? "personal"sv : "work"sv;
    auto first_page = page(seed ? "seed"sv : "reopen"sv, identity);
    if (link) {
        auto const& options = Application::browser_options();
        VERIFY(options.urls.size() == 1 && options.urls.first() == first_page);
    }
    auto& window = app->new_window({ first_page });
    window.resize(1150, 770);
    app->set_active_window(window);
    HubConnection::the().async_ui_did_start();
    auto& loop = Core::EventLoop::current();
    auto ready = [&](StringView step) {
        auto expected_title = MUST(String::formatted("{} {}", step, identity));
        QTimer timer;
        timer.setSingleShot(true);
        timer.start(9000);
        loop.spin_until([&] {
            auto const& title = window.view().title();
            return !timer.isActive() || (!window.view().is_loading() && title == expected_title) || title.utf16_view().starts_with("Failure"sv);
        });
        dbgln("Profiles: document reports {}", window.view().title());
        VERIFY(timer.isActive() && window.view().title() == expected_title);
    };
    ready(seed ? "seed"sv : "reopen"sv);
    auto badge = window.findChild<QToolButton*>("epochProfileBadge");
    VERIFY(badge && badge->property("profileName").toString() == (secondary ? "Field Lab" : "Personal"));
    auto preference = [&] {
        return Epoch::preferred_profile(scratch("data/EpochNext"));
    };
    auto prefer = [&](StringView id) {
        JsonObject request;
        request.set("id"sv, MUST(String::from_utf8(id)));
        request.set("revision"sv, *registry().get_string("revision"sv));
        auto result = Epoch::answer("profiles:prefer"sv, move(request));
        VERIFY(result.has_value() && result->as_object().get_bool("ok"sv) == true);
    };
    if (phase == "work") {
        prefer("recent"sv);
        EXPECT(preference() == ak_byte_string_from_qbytearray(work));
        window.resize(680, 690);
        settle_profile();
        EXPECT(badge->isVisible());
        auto shots = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
        if (!shots.isEmpty())
            EXPECT(window.grab(QRect(0, 0, window.width(), 114)).save(shots + "/profile-toolbar.png"));
    }
    auto library = [] {
        auto result = Epoch::answer("docs:list"sv, JsonObject {});
        VERIFY(result.has_value() && result->is_object() && result->as_object().has_array("docs"sv));
        return *result->as_object().get_array("docs"sv);
    };
    auto ours = page("saved"sv, identity);
    auto theirs = page("saved"sv, other);
    auto check = [&] {
        auto notes = library();
        auto bookmarks = Application::bookmarks().suggestions_for("Directory"sv, 8);
        VERIFY(notes.size() == 1 && notes[0].as_object().get_string("title"sv) == identity);
        EXPECT_EQ(bookmarks.size(), 1u);
        EXPECT(Application::bookmarks().suggestions_for(other, 8).is_empty());
        EXPECT(Application::history_store().entry_for_url(ours).has_value());
        EXPECT(!Application::history_store().entry_for_url(theirs).has_value());
    };
    if (seed) {
        VERIFY(library().is_empty() && Application::bookmarks().suggestions_for("Directory"sv, 8).is_empty());
        JsonObject note;
        note.set("title"sv, MUST(String::from_utf8(identity)));
        note.set("markdown"sv, "A local entry"_string);
        auto saved = Epoch::answer("docs:create"sv, move(note));
        VERIFY(saved.has_value() && saved->as_object().has_object("doc"sv));
        Application::bookmarks().add_bookmark({ .url = ours, .title = MUST(String::formatted("Directory {}", identity)), .favicon_hash = {}, .favicon_is_site_fallback = false });
        Application::history_store().record_visit(ours, MUST(String::from_utf8(identity)));
        check();
        if (owner) {
            manage_test_identities(*app, window);
            // This process created the second ID. Only the later processes
            // have that ID in their initial environment.
            auto work_id = registry().get_array("items"sv)->at(1).as_object().get_string("id"sv).value();
            QFile ready_file("personal-ready");
            VERIFY(ready_file.open(QIODevice::WriteOnly));
            ready_file.close();
            QTimer wake;
            wake.start(75);
            loop.spin_until([&] { return QFile::exists("release"); });
            EXPECT(forwarded);
            EXPECT_EQ(window.tab_count(), 1);
            EXPECT(preference() == work_id.to_byte_string());
            QEvent activate(QEvent::WindowActivate);
            QApplication::sendEvent(&window, &activate);
            EXPECT(!preference().has_value());
            prefer(work_id);
            EXPECT(preference() == work_id.to_byte_string());
        }
        window.current_tab()->navigate(page("check"sv, identity));
        ready("check"sv);
    }
    check();
    settle_profile(450);
    window.session().application_quitting();
    QPointer<BrowserWindow> weak = &window;
    window.close();
    loop.spin_until([&] { return !weak || weak->isHidden(); });
    settle_profile(100);
    alarm(0);
}

}
