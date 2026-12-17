/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/ChatAgent.h>
#include <Epoch/Epoch.h>
#include <Epoch/Focus.h>
#include <Epoch/LiveTile.h>
#include <Epoch/Presentation.h>
#include <Epoch/SpaceSwitcher.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

namespace Ladybird::Focus {

namespace {

JsonObject native(StringView method, JsonObject request = {})
{
    request.set("private"sv, false);
    auto result = Epoch::answer(method, AK::move(request));
    if (!result.has_value() || !result->is_object())
        return {};
    return result->as_object();
}

// This is a sibling of the page, never an injected layer in its document.
// Hiding the WebContentView also gives the engine its normal hidden-page
// lifecycle. The URL, form state and scroll position stay with the view.
class Intermission final : public QWidget {
public:
    explicit Intermission(Tab& tab, String session, String host, String rule, QString board, QString until)
        : QWidget(&tab)
        , m_tab(&tab)
        , m_session(AK::move(session))
        , m_host(AK::move(host))
        , m_rule(AK::move(rule))
        , m_board(AK::move(board))
        , m_until(AK::move(until))
        , m_return("Return to dashboard", this)
        , m_allow("Allow 5 minutes", this)
        , m_end("End focus", this)
    {
        setObjectName("epochFocusCover");
        setMinimumSize(0, 0);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAccessibleName(QString("Focusing until %1. %2 is paused.").arg(m_until, qstring_from_ak_string(m_rule)));
        m_return.setObjectName("epochFocusBack");
        m_return.setAutoDefault(false);
        m_return.setCursor(Qt::PointingHandCursor);
        m_allow.setObjectName("epochFocusAllow");
        m_end.setObjectName("epochFocusEnd");
        m_allow.setAutoDefault(false);
        m_end.setAutoDefault(false);
        m_allow.setCursor(Qt::PointingHandCursor);
        m_end.setCursor(Qt::PointingHandCursor);
        connect(&m_return, &QPushButton::clicked, this, [this] {
            if (auto* host = qobject_cast<BrowserWindow*>(window()); host && m_tab && host->current_tab() == m_tab && isVisible() && !epoch_presenting(*host))
                Focus::open(*host);
        });
        connect(&m_allow, &QPushButton::clicked, this, [this] { respond(false); });
        connect(&m_end, &QPushButton::clicked, this, [this] { respond(true); });
        theme();
        auto* layout = static_cast<QBoxLayout*>(tab.layout());
        layout->insertWidget(1, this, 7);
        close_epoch_tile(tab.view());
        tab.view().hide();
        show();
    }

    bool matches(String const& session, StringView host) const
    {
        return m_session == session && m_host == host;
    }

    void remove()
    {
        setObjectName({});
        hide();
        if (m_tab && m_tab->is_loaded()) {
            m_tab->layout()->removeWidget(this);
            m_tab->view().show();
        }
        deleteLater();
    }

private:
    void respond(bool end)
    {
        if (!m_tab || !m_tab->is_loaded() || !isVisible() || m_tab->view().is_private() == WebView::IsPrivate::Yes)
            return;
        auto* host = qobject_cast<BrowserWindow*>(window());
        auto url = m_tab->url();
        if (!host || host->current_tab() != m_tab || !url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value() || url.serialized_host() != m_host || epoch_presenting(*host))
            return;
        JsonObject query;
        query.set("session"sv, m_session);
        query.set("host"sv, m_host);
        query.set("rule"sv, m_rule);
        auto reply = native(end ? "dashboard:focusEnd"sv : "dashboard:focusAllow"sv, AK::move(query));
        if (reply.get_bool("ok"sv) != true) {
            m_message = qstring_from_ak_string(reply.get_string("message"sv).value_or("Review this timer on its dashboard."_string));
            update();
            schedule(*host);
        }
    }

    void theme()
    {
        auto c = Theme::panel();
        auto fg = Theme::is_dark() ? QStringLiteral("#10141a") : QStringLiteral("#ffffff");
        setStyleSheet(QStringLiteral(R"CSS(
            QPushButton { color:%1; background:transparent; font-size:13px; font-weight:550; border:1px solid %2; border-radius:9px; }
            QPushButton:hover { background:%5; }
            QPushButton#epochFocusBack { color:%4; background:%3; border-color:%3; }
            QPushButton:focus { border:2px solid %1; }
        )CSS")
                .arg(c.text.name(), c.edge.name(QColor::HexArgb), c.link.name(), fg, c.pressed.name(QColor::HexArgb)));
    }

    void changeEvent(QEvent* event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::PaletteChange)
            update();
    }

    int mid() const { return height() / 2 - (height() >= 370 ? 20 : 0); }

    void resizeEvent(QResizeEvent*) override
    {
        int y = qBound(0, mid() + (height() >= 310 ? 95 : 39), qMax(0, height() - 46));
        int left = qMax(0, (width() - 249) / 2);
        int a = qMin(136, width() * 54 / 100);
        int b = qMin(104, qMax(0, width() - a - 9));
        m_return.setVisible(height() >= 370);
        if (height() >= 370) {
            m_return.setGeometry(left, y, a + b + 9, 36);
            y += 44;
        }
        m_allow.setGeometry(left, y, a, 36);
        m_end.setGeometry(left + a + 9, y, b, 36);
    }

    void paintEvent(QPaintEvent*) override
    {
        auto c = Theme::panel();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), c.surface);
        int x = width() / 2;
        int y = mid();
        if (height() >= 310) {
            p.save();
            p.translate(x, y - 82);
            p.setPen(Qt::NoPen);
            QPainterPath disc;
            disc.addEllipse(QRectF(-60, -60, 120, 120));
            p.setClipPath(disc);
            QLinearGradient sky(0, -60, 0, 45);
            sky.setColorAt(0, QColor("#727da0"));
            sky.setColorAt(.55, QColor("#f4b1a1"));
            sky.setColorAt(.79, QColor("#ffdcac"));
            p.fillPath(disc, sky);
            p.setBrush(QColor("#fff6ca"));
            p.drawEllipse(QPoint(12, -5), 20, 20);
            auto coast = [&](QColor color, QPointF start, QPointF first, QPointF second, QPointF end) {
                QPainterPath path;
                path.moveTo(start);
                path.cubicTo(first, second, end);
                path.lineTo(66, 66);
                path.lineTo(-66, 66);
                path.closeSubpath();
                p.fillPath(path, color);
            };
            coast(QColor("#a46a74"), { -66, -1 }, { -6, -9 }, { -16, 38 }, { 66, 6 });
            coast(QColor("#664f6e"), { -66, 33 }, { 0, 33 }, { 12, -4 }, { 66, -7 });
            coast(QColor("#393759"), { -66, 10 }, { -28, 10 }, { 28, 48 }, { 66, 42 });
            p.setPen(QPen(QColor("#513d57"), 1.4, Qt::SolidLine, Qt::RoundCap));
            for (auto at : { QPointF(-19, -24), QPointF(-8, -30) }) {
                QPainterPath wing(at);
                wing.quadTo(at + QPointF(3, 0), at + QPointF(5, 3));
                wing.quadTo(at + QPointF(7, 0), at + QPointF(10, 0));
                p.drawPath(wing);
            }
            p.restore();
        }
        auto label = [&](QString const& text, int top, int size, QColor color, QFont::Weight weight) {
            auto f = font();
            f.setPixelSize(size);
            f.setWeight(weight);
            p.setFont(f);
            p.setPen(color);
            auto clipped = p.fontMetrics().elidedText(text, Qt::ElideMiddle, qMax(0, width() - 28));
            p.drawText(QRect(0, top, width(), size + 12), Qt::AlignCenter, clipped);
        };
        auto shift = height() >= 310 ? 0 : -55;
        label(m_board + QStringLiteral("  ·  Focus"), y - 9 + shift, 13, c.link, QFont::DemiBold);
        label("Back at " + m_until, y + 14 + shift, width() >= 350 ? 32 : 25, c.text, QFont::DemiBold);
        label(qstring_from_ak_string(m_rule) + " is paused", y + 56 + shift, 14, c.muted, QFont::Normal);
        if (!m_message.isEmpty())
            label(m_message, m_end.geometry().bottom() + 7, 12, c.warning, QFont::Normal);
    }

    QPointer<Tab> m_tab;
    String m_session;
    String m_host;
    String m_rule;
    QString m_board;
    QString m_until;
    QString m_message;
    QPushButton m_return;
    QPushButton m_allow;
    QPushButton m_end;
};

class Session final : public QObject {
public:
    Session()
        : QObject(qApp)
    {
        m_timer.setSingleShot(true);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this] { refresh(); });
        connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive && !m_session.is_empty())
                soon();
        });
        m_sender = Epoch::register_page_sender([this](auto const& event, JsonValue const& message) {
            if (event == "epoch:event"sv && message.is_object() && message.as_object().get_string("event"sv) == "dashboard:focusChanged"sv)
                soon();
        });
    }

    ~Session() override
    {
        Epoch::unregister_page_sender(m_sender);
        if (!m_quiet.is_empty())
            epoch_finish_presentation(m_quiet);
    }

    void soon() { m_timer.start(0); }
    bool panels() const { return m_panels; }

    void refresh()
    {
        auto state = native("dashboard:focusState"sv);
        bool was_active = !m_session.is_empty();
        m_session = state.get_string("session"sv).value_or(String {});
        m_panels = state.get_bool("panels"sv).value_or(false);
        m_sites = state.get_bool("sites"sv).value_or(false);
        bool quiet = state.get_bool("quiet"sv).value_or(false);
        if (quiet && m_quiet.is_empty()) {
            auto result = native("present:begin"sv);
            m_quiet = result.get_string("session"sv).value_or(String {});
        } else if (!quiet && !m_quiet.is_empty()) {
            epoch_finish_presentation(exchange(m_quiet, String {}));
        }
        m_name = qstring_from_ak_string(state.get_string("name"sv).value_or(String {}));
        m_until = qstring_from_ak_string(state.get_string("until"sv).value_or(String {}));
        if (!m_session.is_empty())
            m_timer.start(state.get_integer<int>("delay"sv).value_or(60000));
        if (!m_session.is_empty())
            ChatAgent::pause_all("Focus"sv);
        if (!was_active && m_session.is_empty())
            return;
        for (auto* object : QApplication::topLevelWidgets()) {
            auto* host = qobject_cast<BrowserWindow*>(object);
            if (host && host->is_private() == WebView::IsPrivate::No)
                host->for_each_tab([this](Tab& tab) { apply(tab); });
        }
    }

    void changed(Tab& tab)
    {
        if (m_session.is_empty() || (!m_sites && !m_panels))
            return;
        apply(tab);
    }

    void apply(Tab& tab)
    {
        if (!tab.is_loaded() || tab.view().is_private() == WebView::IsPrivate::Yes)
            return;
        for (auto name : { "EpochChatDock", "EpochNotesDock" }) {
            auto* panel = tab.findChild<QWidget*>(name, Qt::FindDirectChildrenOnly);
            if (panel && m_panels && !panel->isHidden()) {
                panel->setProperty("epochFocusHidden", true);
                panel->hide();
            } else if (panel && !m_panels && panel->property("epochFocusHidden").toBool() && !epoch_presenting(tab)) {
                panel->setProperty("epochFocusHidden", false);
                panel->show();
            }
        }
        auto* cover = static_cast<Intermission*>(tab.findChild<QWidget*>("epochFocusCover", Qt::FindDirectChildrenOnly));
        if (!cover && !m_sites)
            return;
        auto url = tab.url();
        // A newly inserted tab can still be on hostless about:blank.
        auto host = url.scheme().is_one_of("http"sv, "https"sv) && url.host().has_value() ? url.serialized_host() : StringView {};
        Optional<String> rule;
        if (m_sites && !host.is_empty() && host.length() <= 254) {
            JsonObject query;
            query.set("host"sv, MUST(String::from_utf8(host)));
            query.set("session"sv, m_session);
            auto result = native("dashboard:focusMatch"sv, AK::move(query));
            if (auto match = result.get_string("rule"sv); match.has_value())
                rule = *match;
        }
        if (cover) {
            if (rule.has_value() && cover->matches(m_session, host))
                return;
            cover->remove();
        }
        if (rule.has_value())
            new Intermission(tab, m_session, MUST(String::from_utf8(host)), rule.release_value(), m_name, m_until);
    }

private:
    u64 m_sender { 0 };
    QTimer m_timer;
    String m_session;
    String m_quiet;
    QString m_name;
    QString m_until;
    bool m_panels { false };
    bool m_sites { false };
};

QPointer<Session> current;

}

void schedule(BrowserWindow& window)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return;
    if (!current)
        current = new Session;
    current->soon();
}

void open(BrowserWindow& window)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return;
    auto state = native("dashboard:focusState"sv);
    auto id = state.get_string("id"sv);
    if (!id.has_value())
        return show_epoch_notice(window.view(), "Focus is unavailable");
    open_epoch_landing(window, MUST(String::formatted("about:dashboard?id={}#focus", *id)));
}

void changed(Tab& tab)
{
    if (current)
        current->changed(tab);
}

void restore(BrowserWindow& window)
{
    if (current && window.is_private() == WebView::IsPrivate::No)
        window.for_each_tab([](Tab& tab) { current->apply(tab); });
}

bool hides_chat(WebContentView const& view)
{
    return current && current->panels() && view.is_private() == WebView::IsPrivate::No;
}

}
