/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/ChatAgent.h>
#include <Epoch/Ghost/View.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

namespace Ladybird {
namespace {

static Vector<ChatAgent::Impl*>& agent_registry()
{
    static Vector<ChatAgent::Impl*> registry;
    return registry;
}

static Tab* find_tab_by_view(BrowserWindow* preferred, u64 view_id)
{
    auto scan = [&](BrowserWindow* w) -> Tab* {
        if (!w || w->is_private() == WebView::IsPrivate::Yes)
            return nullptr;
        for (int i = 0; i < w->tab_count(); ++i) {
            auto* tab = w->tab_at(i);
            if (tab->is_loaded() && tab->view().view_id() == view_id)
                return tab;
        }
        return nullptr;
    };
    if (auto* t = scan(preferred))
        return t;
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* t = scan(qobject_cast<BrowserWindow*>(widget)))
            return t;
    }
    return nullptr;
}

static QFrame* create_indicator_banner(WebContentView& view, Function<void()> on_take_control, Function<void()> on_stop)
{
    auto* banner = new QFrame(&view);
    banner->setObjectName(QStringLiteral("epochAgentBanner"));
    banner->setStyleSheet(QStringLiteral(R"CSS(
        QFrame#epochAgentBanner {
            background: #232220;
            color: #faf9f6;
            border: 1px solid #3c3a36;
            border-radius: 12px;
        }
        QFrame#epochAgentBanner QLabel {
            color: #faf9f6;
            font-size: 13px;
            font-weight: 500;
            padding: 0 4px 0 2px;
        }
        QFrame#epochAgentBanner QPushButton {
            background: #363430;
            color: #faf9f6;
            border: 0;
            border-radius: 8px;
            padding: 5px 11px;
            font-size: 12px;
            font-weight: 500;
        }
        QFrame#epochAgentBanner QPushButton:hover {
            background: #47443f;
        }
        QFrame#epochAgentBanner QPushButton#epochAgentStop {
            background: #b53125;
        }
    )CSS"));
    auto* layout = new QHBoxLayout(banner);
    layout->setContentsMargins(12, 7, 10, 7);
    layout->setSpacing(8);
    auto* label = new QLabel(QStringLiteral("Chat is using this tab"));
    label->setObjectName(QStringLiteral("epochAgentLabel"));
    auto* take = new QPushButton(QStringLiteral("Take control"));
    take->setObjectName(QStringLiteral("epochAgentTakeControl"));
    auto* stop = new QPushButton(QStringLiteral("Stop"));
    stop->setObjectName(QStringLiteral("epochAgentStop"));
    layout->addWidget(label);
    layout->addWidget(take);
    layout->addWidget(stop);
    banner->adjustSize();
    banner->move(qMax(12, (view.width() - banner->width()) / 2), 12);
    view.add_floating_surface(*banner, WebContentView::FloatingSurfaceStay::UntilDismissed);
    banner->show();
    banner->raise();
    QObject::connect(take, &QPushButton::clicked, banner, [cb = move(on_take_control)]() mutable { cb(); });
    QObject::connect(stop, &QPushButton::clicked, banner, [cb = move(on_stop)]() mutable { cb(); });
    return banner;
}

static Optional<URL::URL> parse_action_url(JsonObject const& action)
{
    auto raw = action.get_string("url"sv);
    if (!raw.has_value())
        return {};
    return URL::Parser::basic_parse(*raw);
}

struct BoolFlag final : public RefCounted<BoolFlag> {
    bool value { false };
};

struct LoadWaiter final : public RefCounted<LoadWaiter> {
    bool finished { false };
    Function<void(bool ok)> on_done;
    QMetaObject::Connection conn;
};

} // namespace

struct ControlledTab {
    u64 view_id { 0 };
    QPointer<Tab> tab;
    QPointer<QFrame> banner;
    QMetaObject::Connection url_conn;
    QMetaObject::Connection destroy_conn;
};

struct GhostTab {
    u64 view_id { 0 };
    QPointer<WebContentView> view;
};

struct ChatAgent::Impl {
    AK_MAKE_NONCOPYABLE(Impl);

public:
    AK_ALLOC_WITH_KMALLOC;

    explicit Impl(ChatAgent::Host host)
        : host(move(host))
        , anchor(new QObject)
    {
        agent_registry().append(this);
    }

    ~Impl()
    {
        agent_registry().remove_all_matching([this](Impl* entry) { return entry == this; });
        release_all();
        delete anchor;
        anchor = nullptr;
    }

    ChatAgent::Host host;
    QObject* anchor { nullptr };
    u64 generation { 0 };
    HashMap<u64, GhostTab> ghost_tabs;
    HashMap<u64, ControlledTab> controlled_tabs;

    static JsonObject error_result(StringView msg)
    {
        JsonObject err;
        err.set("failed"sv, true);
        err.set("message"sv, MUST(String::from_utf8(msg)));
        return err;
    }

    void send_tool_payload(String step, String const& raw)
    {
        if (raw.is_empty()) {
            host.action_done(move(step), error_result("The page tool failed."sv));
            return;
        }
        auto parsed = JsonValue::from_string(raw);
        if (parsed.is_error() || !parsed.value().is_object()) {
            host.action_done(move(step), error_result("Invalid page response."sv));
            return;
        }
        host.action_done(move(step), parsed.release_value().as_object());
    }

    void wait_tab_load(Tab& tab, u64 gen, Function<void(bool ok)> on_done)
    {
        auto waiter = make_ref_counted<LoadWaiter>();
        waiter->on_done = move(on_done);
        auto* timer = new QTimer(anchor);
        timer->setSingleShot(true);
        QPointer<Tab> tab_guard(&tab);
        QPointer<QObject> alive(anchor);
        auto finish = [this, alive, gen, waiter, timer, tab_guard](bool ok) mutable {
            if (!alive || gen != generation || waiter->finished)
                return;
            waiter->finished = true;
            QObject::disconnect(waiter->conn);
            timer->stop();
            timer->deleteLater();
            if (waiter->on_done)
                waiter->on_done(ok && tab_guard && tab_guard->is_loaded());
        };
        waiter->conn = QObject::connect(&tab, &Tab::loading_changed, anchor, [tab_guard, finish]() mutable {
            if (tab_guard && !tab_guard->view().is_loading())
                finish(true);
        });
        QObject::connect(timer, &QTimer::timeout, anchor, [finish]() mutable { finish(false); });
        timer->start(8000);
    }

    void wait_post_action_settle(Tab& tab, u64 gen, Function<void()> on_done)
    {
        QPointer<Tab> tab_guard(&tab);
        QPointer<QObject> alive(anchor);
        QTimer::singleShot(140, anchor, [this, alive, gen, tab_guard, on_done = move(on_done)]() mutable {
            if (!alive || gen != generation)
                return;
            if (!tab_guard || !tab_guard->is_loaded() || !tab_guard->view().is_loading()) {
                on_done();
                return;
            }
            wait_tab_load(*tab_guard, gen, [on_done = move(on_done)](bool) mutable { on_done(); });
        });
    }

    void acquire_tab(Tab& tab, String step, String expected_origin)
    {
        u64 view_id = tab.view().view_id();
        auto cur_url = tab.url();
        if (cur_url.origin().serialize() != expected_origin) {
            host.action_done(move(step), error_result("The tab moved to another site."sv));
            return;
        }
        if (auto existing = controlled_tabs.get(view_id); existing.has_value()) {
            JsonObject ok;
            ok.set("ok"sv, true);
            ok.set("view"sv, view_id);
            ok.set("url"sv, cur_url.serialize());
            host.action_done(move(step), move(ok));
            return;
        }
        tab.setProperty("epochAgentActive", true);
        u64 gen = ++generation;
        QPointer<Tab> tab_guard(&tab);
        QPointer<QObject> alive(anchor);
        tab.view().request_epoch_page_tool("agent:control:on"_string)->when_resolved([this, alive, gen, tab_guard, view_id, step = move(step)](String const& raw) mutable {
            if (!alive || gen != generation || !tab_guard || !tab_guard->is_loaded() || raw.is_empty()) {
                if (tab_guard)
                    tab_guard->setProperty("epochAgentActive", false);
                if (alive && gen == generation)
                    host.action_done(move(step), error_result("Couldn't take control of that tab."sv));
                return;
            }
            auto* banner = create_indicator_banner(tab_guard->view(),
                [this, alive, view_id] {
                    if (!alive)
                        return;
                    auto* t = find_tab_by_view(host.window(), view_id);
                    String url = t ? t->url().serialize() : String {};
                    String title = t ? ak_string_from_qstring(t->title().left(400)) : String {};
                    release_tab(view_id);
                    host.tab_event(view_id, "takeover"_string, move(url), move(title));
                },
                [this, alive] {
                    if (alive)
                        host.stop();
                });
            ControlledTab entry;
            entry.view_id = view_id;
            entry.tab = tab_guard;
            entry.banner = banner;
            entry.url_conn = QObject::connect(tab_guard.data(), &Tab::url_changed, anchor, [this, alive, tab_guard, view_id] {
                if (!alive || !tab_guard)
                    return;
                host.tab_event(view_id, "navigated"_string, tab_guard->url().serialize(), ak_string_from_qstring(tab_guard->title().left(400)));
            });
            entry.destroy_conn = QObject::connect(tab_guard.data(), &QObject::destroyed, anchor, [this, alive, view_id] {
                if (!alive)
                    return;
                controlled_tabs.remove(view_id);
                host.tab_event(view_id, "closed"_string, {}, {});
            });
            controlled_tabs.set(view_id, move(entry));
            JsonObject ok;
            ok.set("ok"sv, true);
            ok.set("view"sv, view_id);
            ok.set("url"sv, tab_guard->url().serialize());
            ok.set("title"sv, ak_string_from_qstring(tab_guard->title().left(1200)));
            host.action_done(move(step), move(ok));
        }).when_rejected([this, alive, gen, tab_guard, step](auto const&) {
            if (tab_guard)
                tab_guard->setProperty("epochAgentActive", false);
            if (alive && gen == generation)
                host.action_done(step, error_result("Couldn't take control of that tab."sv));
        });
    }

    void release_tab(u64 view_id)
    {
        auto maybe = controlled_tabs.take(view_id);
        if (!maybe.has_value())
            return;
        auto entry = maybe.release_value();
        QObject::disconnect(entry.url_conn);
        QObject::disconnect(entry.destroy_conn);
        if (entry.tab) {
            entry.tab->setProperty("epochAgentActive", false);
            if (entry.tab->is_loaded()) {
                if (entry.banner)
                    entry.tab->view().remove_floating_surface(*entry.banner);
                (void)entry.tab->view().request_epoch_page_tool("agent:control:off"_string);
            }
        }
        if (entry.banner) {
            entry.banner->hide();
            entry.banner->setParent(nullptr);
            entry.banner->deleteLater();
        }
    }

    void close_ghost(u64 view_id)
    {
        auto maybe = ghost_tabs.take(view_id);
        if (!maybe.has_value())
            return;
        if (maybe->view) {
            maybe->view->on_load_finish = {};
            maybe->view->deleteLater();
        }
    }

    void release_all()
    {
        ++generation;
        Vector<u64> tab_ids;
        for (auto const& it : controlled_tabs)
            tab_ids.append(it.key);
        for (auto id : tab_ids)
            release_tab(id);
        Vector<u64> ghost_ids;
        for (auto const& it : ghost_tabs)
            ghost_ids.append(it.key);
        for (auto id : ghost_ids)
            close_ghost(id);
    }

    void run_tab_tool(u64 view_id, String step, JsonObject tool_cmd, bool allow_post_wait)
    {
        auto entry = controlled_tabs.get(view_id);
        if (!entry.has_value() || !entry->tab || !entry->tab->is_loaded()) {
            host.action_done(move(step), error_result("Controlled tab is no longer available."sv));
            return;
        }
        auto* tab = entry->tab.data();
        u64 gen = ++generation;
        QPointer<Tab> tab_guard(tab);
        QPointer<QObject> alive(anchor);
        auto cmd = MUST(String::formatted("agent:{}", tool_cmd.serialized()));
        tab->view().request_epoch_page_tool(move(cmd))->when_resolved([this, alive, gen, tab_guard, step, allow_post_wait](String const& raw) mutable {
            if (!alive || gen != generation)
                return;
            if (!allow_post_wait || !tab_guard || !tab_guard->is_loaded()) {
                send_tool_payload(move(step), raw);
                return;
            }
            auto parsed = JsonValue::from_string(raw);
            if (!parsed.is_error() && parsed.value().is_object() && parsed.value().as_object().get_bool("ok"sv).value_or(false)) {
                wait_post_action_settle(*tab_guard, gen, [this, alive, gen, tab_guard, step, raw]() mutable {
                    if (!alive || gen != generation)
                        return;
                    auto obj = JsonValue::from_string(raw).release_value().as_object();
                    if (tab_guard && tab_guard->is_loaded())
                        obj.set("url"sv, tab_guard->url().serialize());
                    host.action_done(move(step), move(obj));
                });
                return;
            }
            send_tool_payload(move(step), raw);
        }).when_rejected([this, alive, gen, step](auto const&) {
            if (alive && gen == generation)
                host.action_done(step, error_result("Page tool timed out or failed."sv));
        });
    }
};

ChatAgent::ChatAgent(Host host)
    : m_impl(make<Impl>(move(host)))
{
}

ChatAgent::~ChatAgent() = default;

void ChatAgent::pause_all(StringView reason)
{
    Vector<Impl*> list;
    for (auto* item : agent_registry())
        list.append(item);
    for (auto* impl : list) {
        if (impl->controlled_tabs.is_empty() && impl->ghost_tabs.is_empty())
            continue;
        impl->release_all();
        impl->host.pause(reason);
    }
}

bool ChatAgent::any_active()
{
    for (auto* item : agent_registry()) {
        if (!item->controlled_tabs.is_empty() || !item->ghost_tabs.is_empty())
            return true;
    }
    return false;
}

void ChatAgent::cancel_pending()
{
    ++m_impl->generation;
}

void ChatAgent::release_views(Vector<u64> const& views)
{
    for (auto id : views)
        m_impl->release_tab(id);
}

void ChatAgent::release_all()
{
    m_impl->release_all();
}

void ChatAgent::execute(String step, String kind, JsonObject action)
{
    auto* window = m_impl->host.window();
    if (!window || window->is_private() == WebView::IsPrivate::Yes) {
        m_impl->host.action_done(move(step), Impl::error_result("Agent actions require a regular window."sv));
        return;
    }
    u64 gen = ++m_impl->generation;
    QPointer<QObject> alive(m_impl->anchor);

    if (kind == "agent_ghost_open"sv) {
        auto url = parse_action_url(action);
        if (!url.has_value()) {
            m_impl->host.action_done(move(step), Impl::error_result("Invalid URL."sv));
            return;
        }
        auto* view = Ghost::create_view(*window);
        if (!view) {
            m_impl->host.action_done(move(step), Impl::error_result("Couldn't create ghost tab."sv));
            return;
        }
        view->resize(1024, 720);
        view->set_window_size({ 1024, 720 });
        view->push_viewport_size();
        view->hide();
        u64 vid = view->view_id();
        m_impl->ghost_tabs.set(vid, { vid, view });
        QPointer<WebContentView> view_guard(view);
        auto done = make_ref_counted<BoolFlag>();
        auto* timer = new QTimer(m_impl->anchor);
        timer->setSingleShot(true);
        auto finish_open = [this, alive, gen, view_guard, vid, step, done, timer](bool ok) mutable {
            if (!alive || gen != m_impl->generation || done->value)
                return;
            done->value = true;
            timer->stop();
            timer->deleteLater();
            if (!ok || !view_guard) {
                m_impl->close_ghost(vid);
                m_impl->host.action_done(move(step), Impl::error_result("Ghost tab failed to load."sv));
                return;
            }
            JsonObject res;
            res.set("ok"sv, true);
            res.set("view"sv, vid);
            res.set("url"sv, view_guard->url().serialize());
            res.set("title"sv, view_guard->title().to_utf8());
            m_impl->host.action_done(move(step), move(res));
        };
        view->on_load_finish = [alive, finish_open](auto const&) mutable {
            QTimer::singleShot(50, alive, [finish_open]() mutable { finish_open(true); });
        };
        QObject::connect(timer, &QTimer::timeout, m_impl->anchor, [finish_open]() mutable { finish_open(false); });
        timer->start(8000);
        view->load(*url);
        return;
    }

    if (kind == "agent_ghost_nav"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        auto url = parse_action_url(action);
        auto g = m_impl->ghost_tabs.get(vid);
        if (!url.has_value() || !g.has_value() || !g->view) {
            m_impl->host.action_done(move(step), Impl::error_result("Ghost tab unavailable."sv));
            return;
        }
        QPointer<WebContentView> view_guard(g->view);
        auto done = make_ref_counted<BoolFlag>();
        auto* timer = new QTimer(m_impl->anchor);
        timer->setSingleShot(true);
        auto finish_nav = [this, alive, gen, view_guard, step, done, timer](bool ok) mutable {
            if (!alive || gen != m_impl->generation || done->value)
                return;
            done->value = true;
            timer->stop();
            timer->deleteLater();
            if (!ok || !view_guard) {
                m_impl->host.action_done(move(step), Impl::error_result("Ghost navigation failed."sv));
                return;
            }
            JsonObject res;
            res.set("ok"sv, true);
            res.set("url"sv, view_guard->url().serialize());
            m_impl->host.action_done(move(step), move(res));
        };
        g->view->on_load_finish = [alive, finish_nav](auto const&) mutable {
            QTimer::singleShot(50, alive, [finish_nav]() mutable { finish_nav(true); });
        };
        QObject::connect(timer, &QTimer::timeout, m_impl->anchor, [finish_nav]() mutable { finish_nav(false); });
        timer->start(8000);
        g->view->load(*url);
        return;
    }

    if (kind == "agent_ghost_read"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        auto g = m_impl->ghost_tabs.get(vid);
        if (!g.has_value() || !g->view) {
            m_impl->host.action_done(move(step), Impl::error_result("Ghost tab closed."sv));
            return;
        }
        JsonObject op;
        op.set("op"sv, "read"sv);
        op.set("includeText"sv, true);
        if (auto origin = action.get_string("origin"sv); origin.has_value())
            op.set("expectedOrigin"sv, *origin);
        auto cmd = MUST(String::formatted("agent:{}", op.serialized()));
        g->view->request_epoch_page_tool(move(cmd))->when_resolved([this, alive, gen, step](String const& raw) {
            if (alive && gen == m_impl->generation)
                m_impl->send_tool_payload(step, raw);
        }).when_rejected([this, alive, gen, step](auto const&) {
            if (alive && gen == m_impl->generation)
                m_impl->host.action_done(step, Impl::error_result("Ghost read failed."sv));
        });
        return;
    }

    if (kind == "agent_ghost_click"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        auto g = m_impl->ghost_tabs.get(vid);
        if (!g.has_value() || !g->view) {
            m_impl->host.action_done(move(step), Impl::error_result("Ghost tab closed."sv));
            return;
        }
        JsonObject op;
        op.set("op"sv, "click"sv);
        op.set("ref"sv, action.get_integer<i64>("ref"sv).value_or(-1));
        op.set("allowSubmit"sv, false);
        if (auto origin = action.get_string("origin"sv); origin.has_value())
            op.set("expectedOrigin"sv, *origin);
        auto cmd = MUST(String::formatted("agent:{}", op.serialized()));
        QPointer<WebContentView> view_guard(g->view);
        g->view->request_epoch_page_tool(move(cmd))->when_resolved([this, alive, gen, view_guard, step](String const& raw) {
            if (!alive || gen != m_impl->generation)
                return;
            auto reply_with_url = [this, alive, gen, view_guard, step, raw]() {
                if (!alive || gen != m_impl->generation)
                    return;
                auto parsed = JsonValue::from_string(raw);
                if (parsed.is_error() || !parsed.value().is_object()) {
                    m_impl->send_tool_payload(step, raw);
                    return;
                }
                auto obj = parsed.release_value().as_object();
                if (view_guard)
                    obj.set("url"sv, view_guard->url().serialize());
                m_impl->host.action_done(step, move(obj));
            };
            auto initial = JsonValue::from_string(raw);
            if (!initial.is_error() && initial.value().is_object()) {
                auto const& obj = initial.value().as_object();
                if (obj.get_bool("ok"sv) == false || obj.get_bool("needsSubmitApproval"sv) == true) {
                    reply_with_url();
                    return;
                }
            }
            QTimer::singleShot(120, alive, [this, alive, gen, view_guard, reply_with_url]() mutable {
                if (!alive || gen != m_impl->generation)
                    return;
                if (!view_guard || !view_guard->is_loading()) {
                    reply_with_url();
                    return;
                }
                auto done = make_ref_counted<BoolFlag>();
                auto* timer = new QTimer(m_impl->anchor);
                timer->setSingleShot(true);
                auto finish_click = [alive, gen, this, view_guard, reply_with_url, done, timer]() mutable {
                    if (!alive || gen != m_impl->generation || done->value)
                        return;
                    done->value = true;
                    timer->stop();
                    timer->deleteLater();
                    if (view_guard)
                        view_guard->on_load_finish = nullptr;
                    reply_with_url();
                };
                view_guard->on_load_finish = [alive, finish_click](auto const&) mutable {
                    QTimer::singleShot(50, alive, [finish_click]() mutable { finish_click(); });
                };
                QObject::connect(timer, &QTimer::timeout, m_impl->anchor, [finish_click]() mutable { finish_click(); });
                timer->start(10000);
            });
        }).when_rejected([this, alive, gen, step](auto const&) {
            if (alive && gen == m_impl->generation)
                m_impl->host.action_done(step, Impl::error_result("Ghost click failed."sv));
        });
        return;
    }

    if (kind == "agent_ghost_close"sv) {
        m_impl->close_ghost(action.get_integer<u64>("view"sv).value_or(0));
        JsonObject ok;
        ok.set("ok"sv, true);
        m_impl->host.action_done(move(step), move(ok));
        return;
    }

    if (kind == "agent_tab_open"sv) {
        auto url = parse_action_url(action);
        auto origin = action.get_string("origin"sv).value_or(String {});
        if (!url.has_value()) {
            m_impl->host.action_done(move(step), Impl::error_result("Invalid URL."sv));
            return;
        }
        auto& tab = window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        QPointer<Tab> tab_guard(&tab);
        m_impl->wait_tab_load(tab, gen, [this, alive, gen, tab_guard, step, origin](bool ok) mutable {
            if (!alive || gen != m_impl->generation)
                return;
            if (!ok || !tab_guard || !tab_guard->is_loaded()) {
                m_impl->host.action_done(move(step), Impl::error_result("Tab failed to load."sv));
                return;
            }
            m_impl->acquire_tab(*tab_guard, move(step), move(origin));
        });
        return;
    }

    if (kind == "agent_tab_acquire"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        auto origin = action.get_string("origin"sv).value_or(String {});
        auto* tab = find_tab_by_view(window, vid);
        if (!tab || !tab->is_loaded()) {
            m_impl->host.action_done(move(step), Impl::error_result("That tab is no longer open."sv));
            return;
        }
        m_impl->acquire_tab(*tab, move(step), move(origin));
        return;
    }

    if (kind == "agent_tab_nav"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        auto url = parse_action_url(action);
        auto entry = m_impl->controlled_tabs.get(vid);
        if (!url.has_value() || !entry.has_value() || !entry->tab || !entry->tab->is_loaded()) {
            m_impl->host.action_done(move(step), Impl::error_result("Controlled tab is unavailable."sv));
            return;
        }
        QPointer<Tab> tab_guard(entry->tab);
        m_impl->wait_tab_load(*tab_guard, gen, [this, alive, gen, tab_guard, step](bool ok) mutable {
            if (!alive || gen != m_impl->generation)
                return;
            if (!ok || !tab_guard || !tab_guard->is_loaded()) {
                m_impl->host.action_done(move(step), Impl::error_result("Navigation failed."sv));
                return;
            }
            JsonObject res;
            res.set("ok"sv, true);
            res.set("url"sv, tab_guard->url().serialize());
            m_impl->host.action_done(move(step), move(res));
        });
        tab_guard->navigate(*url);
        return;
    }

    if (kind == "agent_tab_read"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        JsonObject op;
        op.set("op"sv, "read"sv);
        op.set("includeText"sv, action.get_bool("includeText"sv).value_or(false));
        if (auto origin = action.get_string("origin"sv); origin.has_value())
            op.set("expectedOrigin"sv, *origin);
        m_impl->run_tab_tool(vid, move(step), move(op), false);
        return;
    }

    if (kind == "agent_tab_click"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        JsonObject op;
        op.set("op"sv, "click"sv);
        op.set("ref"sv, action.get_integer<i64>("ref"sv).value_or(-1));
        op.set("allowSubmit"sv, action.get_bool("allowSubmit"sv).value_or(false));
        if (auto origin = action.get_string("origin"sv); origin.has_value())
            op.set("expectedOrigin"sv, *origin);
        m_impl->run_tab_tool(vid, move(step), move(op), true);
        return;
    }

    if (kind == "agent_tab_type"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        JsonObject op;
        op.set("op"sv, "type"sv);
        op.set("ref"sv, action.get_integer<i64>("ref"sv).value_or(-1));
        op.set("text"sv, action.get_string("text"sv).value_or(String {}));
        if (auto origin = action.get_string("origin"sv); origin.has_value())
            op.set("expectedOrigin"sv, *origin);
        m_impl->run_tab_tool(vid, move(step), move(op), false);
        return;
    }

    if (kind == "agent_tab_submit"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        JsonObject op;
        op.set("op"sv, "submit"sv);
        op.set("ref"sv, action.get_integer<i64>("ref"sv).value_or(-1));
        op.set("allowSubmit"sv, action.get_bool("allowSubmit"sv).value_or(false));
        if (auto origin = action.get_string("origin"sv); origin.has_value())
            op.set("expectedOrigin"sv, *origin);
        m_impl->run_tab_tool(vid, move(step), move(op), true);
        return;
    }

    if (kind == "agent_tab_release"sv) {
        m_impl->release_tab(action.get_integer<u64>("view"sv).value_or(0));
        JsonObject ok;
        ok.set("ok"sv, true);
        m_impl->host.action_done(move(step), move(ok));
        return;
    }

    if (kind == "agent_tab_close"sv) {
        auto vid = action.get_integer<u64>("view"sv).value_or(0);
        bool close_tab = action.get_bool("closeTab"sv).value_or(false);
        m_impl->release_tab(vid);
        if (close_tab) {
            if (auto* tab = find_tab_by_view(window, vid)) {
                int idx = window->tab_index(tab);
                if (idx >= 0)
                    window->definitely_close_tab(idx);
            }
        }
        JsonObject ok;
        ok.set("ok"sv, true);
        m_impl->host.action_done(move(step), move(ok));
        return;
    }

    m_impl->host.action_done(move(step), Impl::error_result("Unknown agent action."sv));
}

}
