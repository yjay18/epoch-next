/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/Handoff.h>
#include <Epoch/Peek/Peek.h>
#include <Epoch/Presentation.h>
#include <Epoch/TabHost.h>
#include <LibWebCommon/HTML/ColorPickerUpdateState.h>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird::Peek {
namespace {

// A preview can originate only from a real, visible browser tab. A Chat
// dock, picture-in-picture window and a running task cannot be its owner.
BrowserWindow* source_for(u64 view_id, URL::URL const& source)
{
    if (!view_id || source.includes_credentials() || !source.scheme().is_one_of("http"sv, "https"sv))
        return nullptr;
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* host = qobject_cast<BrowserWindow*>(widget);
        if (!host || !host->isVisible() || host->isMinimized() || !host->current_tab() || !host->current_tab()->is_loaded())
            continue;
        auto& view = host->view();
        if (view.view_id() == view_id && view.url() == source && view.isVisible() && host->can_change_tab_set()
            && !host->fullscreen_mode().is_api_fullscreen() && !epoch_presenting(*host))
            return host;
    }
    return nullptr;
}

JsonObject describe(BrowserWindow& host, u64 owner, URL::URL const& url, WebContentView* pane = nullptr)
{
    JsonObject request;
    request.set("owner"sv, owner);
    request.set("active"sv, host.view().view_id());
    request.set("private"sv, host.is_private() == WebView::IsPrivate::Yes);
    request.set("viewPrivate"sv, (pane ? pane->is_private() : host.view().is_private()) == WebView::IsPrivate::Yes);
    request.set("source"sv, host.view().url().serialize());
    request.set("target"sv, url.serialize());
    if (pane) {
        auto name = pane->title().utf16_view();
        auto title = name.substring_view(0, min(name.length_in_code_units(), static_cast<size_t>(480))).to_utf8(AllowLonelySurrogates::No);
        request.set("title"sv, title.is_error() ? String {} : title.release_value());
        request.set("visiting"sv, pane->url() == url);
        request.set("loading"sv, pane->is_loading() || pane->displayed_url() != url);
    }
    auto reply = Epoch::answer("peek:describe"sv, AK::move(request));
    if (reply.has_value() && reply->is_object())
        return AK::move(reply->as_object());
    return {};
}

class Identity final : public QWidget {
public:
    explicit Identity(QWidget* parent)
        : QWidget(parent)
    {
        setObjectName("epochPeekIdentity");
        setMinimumWidth(80);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    }

    void set_state(JsonObject const& state)
    {
        m_origin = qstring_from_ak_string(state.get_string("origin"sv).value());
        m_private = state.get_bool("private"sv).value_or(false);
        m_title = state.get_bool("ready"sv).value_or(false) ? qstring_from_ak_string(state.get_string("title"sv).value_or(String {})) : tr("Loading…");
        if (m_title.isEmpty())
            m_title = tr("Link preview");
        setAccessibleName(m_origin + "   " + m_title);
        setToolTip(m_origin.toHtmlEscaped());
        update();
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        auto const& colors = Theme::chrome(*this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (width() >= 230) {
            auto tint = m_private ? QColor(141, 106, 217) : QColor(231, 104, 49);
            auto copy = tint;
            copy.setAlpha(23);
            p.setPen(Qt::NoPen);
            p.setBrush(copy);
            p.drawRoundedRect(QRectF(1, (height() - 32) / 2., 32, 32), 9, 9);
            p.setPen(QPen(tint, 1.65));
            p.setBrush(Qt::NoBrush);
            auto y = height() / 2.;
            QPainterPath eye;
            eye.moveTo(7, y);
            eye.cubicTo(12, y - 9, 22, y - 9, 27, y);
            eye.cubicTo(22, y + 9, 12, y + 9, 7, y);
            p.drawPath(eye);
            p.setBrush(tint);
            p.drawEllipse(QPointF(17, y), 2.45, 2.45);
        }
        int x = width() >= 230 ? 44 : 0;
        auto font = this->font();
        font.setPixelSize(13);
        font.setWeight(QFont::DemiBold);
        p.setFont(font);
        p.setPen(colors.text);
        p.drawText(x, height() / 2 - 2, p.fontMetrics().elidedText(m_origin, Qt::ElideMiddle, width() - x));
        font.setWeight(QFont::Normal);
        font.setPixelSize(12);
        p.setFont(font);
        p.setPen(colors.muted);
        auto caption = m_private ? tr("Private  ·  ") + m_title : m_title;
        p.drawText(x, height() / 2 + 15, p.fontMetrics().elidedText(caption, Qt::ElideRight, width() - x));
    }

    QString m_origin;
    QString m_title;
    bool m_private { false };
};

class Dialog final : public QDialog {
public:
    Dialog(BrowserWindow& host, Web::HTML::PreparedNavigationDescriptor navigation, JsonObject const& initial)
        : QDialog(&host, Qt::Dialog | Qt::FramelessWindowHint)
        , m_owner(host.current_tab())
        , m_source(&host.view())
        , m_address(host.view().url())
        , m_initial(navigation.url)
    {
        setObjectName("epochLinkPreview");
        setWindowTitle(tr("Peek"));
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground);
        setWindowModality(Qt::WindowModal);
        auto* column = new QVBoxLayout(this);
        column->setContentsMargins(8, 0, 8, 8);
        column->setSpacing(0);
        auto* header = new QHBoxLayout;
        header->setContentsMargins(5, 0, 5, 0);
        header->setSpacing(6);
        auto add = [&](QString const& name, QString const& label) {
            auto* control = new QToolButton(this);
            control->setObjectName(name);
            control->setAccessibleName(label);
            control->setToolTip(label);
            control->setAutoRaise(true);
            control->setFixedSize(30, 30);
            header->addWidget(control);
            return control;
        };
        m_back = add("epochPeekBack", tr("Back"));
        m_forward = add("epochPeekForward", tr("Forward"));
        header->addSpacing(7);
        m_identity = new Identity(this);
        m_identity->setFixedHeight(62);
        m_identity->set_state(initial);
        header->addWidget(m_identity, 1);
        m_open = new QPushButton(tr("Open as tab"), this);
        m_open->setObjectName("epochPeekOpen");
#if defined(AK_OS_MACOS)
        m_open->setToolTip(tr("Open as tab (⌘ Return)"));
#else
        m_open->setToolTip(tr("Open as tab (Ctrl+Return)"));
#endif
        m_open->setFixedHeight(32);
        m_open->setEnabled(false);
        m_open->setAutoDefault(false);
        header->addWidget(m_open);
        m_close = add("epochPeekClose", tr("Close preview (Esc)"));
        column->addLayout(header);
        restyle();

        WebContentViewInitialState state;
        state.is_private = host.is_private();
        state.maximum_frames_per_second = host.refresh_rate();
        state.display_id = host.display_id();
        state.high_dynamic_range_headroom = host.high_dynamic_range_headroom();
        m_pane = new WebContentView(this, {}, state);
        m_pane->setObjectName("epochPeekContent");
        m_pane->setAcceptDrops(false);
        m_pane->installEventFilter(this);
        column->addWidget(m_pane, 1);
        connect(&host.tab_widget(), &TabWidget::current_tab_changed, this, [this](int) {
            if (m_pane && !current())
                reject();
        });
        connect(m_source, &QObject::destroyed, this, &QDialog::reject);
        connect(m_owner, &Tab::url_changed, this, [this] {
            if (m_pane && !current())
                reject();
        });
        m_listener = m_source->add_navigation_listener({
            .on_load_start = [this](auto const&) {
                if (m_pane)
                    reject();
            },
            .on_load_finish = {},
        });
        connect(m_close, &QToolButton::clicked, this, &QDialog::reject);
        connect(m_open, &QPushButton::clicked, this, [this] { promote(); });
        connect(m_back, &QToolButton::clicked, &m_pane->navigate_back_action(), &QAction::trigger);
        connect(m_forward, &QToolButton::clicked, &m_pane->navigate_forward_action(), &QAction::trigger);
        m_back->setEnabled(false);
        m_forward->setEnabled(false);
        connect(&m_pane->navigate_back_action(), &QAction::changed, this, [this] { refresh_later(); });
        connect(&m_pane->navigate_forward_action(), &QAction::changed, this, [this] { refresh_later(); });
        // No popup, file chooser, permission UI or JS sheet may appear on
        // top of the source. Normal tab callbacks replace these on adoption.
        m_pane->on_request_alert = [this](auto const&) { m_pane->alert_closed(); };
        m_pane->on_request_confirm = [this](auto const&) { m_pane->confirm_closed(false); };
        m_pane->on_request_prompt = [this](auto const&, auto const&) { m_pane->prompt_closed({}); };
        m_pane->on_request_file_picker = [this](auto const&, auto) { m_pane->file_picker_closed({}); };
        m_pane->on_request_date_picker = [this](auto const&, auto const&, auto const&, auto const&) { m_pane->date_picker_closed({}); };
        m_pane->on_request_color_picker = [this](auto) { m_pane->color_picker_update({}, Web::HTML::ColorPickerUpdateState::Closed); };
        m_pane->on_close = [this] { reject(); };
        m_pane->on_loading_state_change = [this](bool) { refresh_later(); };
        m_pane->on_url_change = [this](auto const&) { refresh_later(); };
        m_pane->on_title_change = [this](auto const&) { refresh_later(); };
        m_pane->on_load_finish = [this](auto const&) { refresh_later(); };
        auto bounds = host.geometry();
        resize(qBound(420, bounds.width() - 108, 988), qBound(330, bounds.height() - 104, 792));
        move(bounds.center() - rect().center());
        show();
        m_pane->set_window_position({ x(), y() });
        m_pane->set_window_size({ width(), height() });
        m_pane->load(AK::move(navigation));
        m_pane->setFocus();
    }

    ~Dialog() override
    {
        if (m_source)
            m_source->remove_navigation_listener(m_listener);
    }

private:
    BrowserWindow* current() const
    {
        if (!m_owner || !m_source || !m_pane)
            return nullptr;
        auto* host = source_for(m_source->view_id(), m_address);
        if (!host || host->current_tab() != m_owner || &host->view() != m_source || host->is_private() != m_pane->is_private())
            return nullptr;
        return host;
    }

    void restyle()
    {
        auto const& colors = Theme::chrome(*this);
        m_back->setIcon(create_chrome_icon(ChromeIcon::Back, colors.icon));
        m_forward->setIcon(create_chrome_icon(ChromeIcon::Forward, colors.icon));
        m_close->setIcon(create_chrome_icon(ChromeIcon::Close, colors.icon));
        auto style = QStringLiteral("QToolButton{background:transparent;border:0;border-radius:7px;}"
                                    "QToolButton:hover,QToolButton:focus{background:%1;}")
                         .arg(colors.hover.name(QColor::HexArgb));
        for (auto* control : { m_close, m_back, m_forward })
            control->setStyleSheet(style);
        auto fill = Theme::accent_fill();
        m_open->setStyleSheet(QStringLiteral("QPushButton{border-radius:8px;border:0;background:%1;color:white;font-size:13px;font-weight:600;padding:0 15px;}"
                                             "QPushButton:hover,QPushButton:focus{background:%2;}"
                                             "QPushButton:disabled{background:%3;color:%4;}")
                                  .arg(fill.name(), fill.darker(110).name(), colors.hover.name(QColor::HexArgb), colors.muted.name()));
    }

    void paintEvent(QPaintEvent*) override
    {
        auto const& colors = Theme::chrome(*this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(colors.toolbar);
        p.setPen(colors.divider);
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 15, 15);
        if (m_pane)
            p.drawRect(m_pane->geometry().adjusted(-1, -1, 0, 0));
    }

    void changeEvent(QEvent* e) override
    {
        QDialog::changeEvent(e);
        if (e->type() == QEvent::PaletteChange && m_close)
            restyle();
    }

    bool eventFilter(QObject* object, QEvent* e) override
    {
        if (object == m_pane) {
            if (e->type() == QEvent::ShortcutOverride || e->type() == QEvent::KeyPress) {
                auto* key = static_cast<QKeyEvent*>(e);
                bool command = key->modifiers() == Qt::ControlModifier;
                bool close = key->key() == Qt::Key_Escape || (command && key->key() == Qt::Key_W);
                bool open = command && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter);
                if (close || open) {
                    e->accept();
                    if (e->type() == QEvent::KeyPress) {
                        if (open)
                            promote();
                        else
                            reject();
                    }
                    return true;
                }
            }
            if (e->type() == QEvent::ContextMenu || ((e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease)
                    && static_cast<QMouseEvent*>(e)->button() == Qt::RightButton))
                return true;
        }
        return QDialog::eventFilter(object, e);
    }

    void refresh_later()
    {
        if (m_refreshing)
            return;
        m_refreshing = true;
        // RemoteView can notify before it updates the URL cached in Qt.
        QTimer::singleShot(0, this, [this] {
            m_refreshing = false;
            if (!m_pane || !isVisible())
                return;
            auto* host = current();
            if (!host)
                return reject();
            auto url = m_pane->url();
            bool blank = url == URL::URL::about("blank"sv);
            if (blank && !m_committed)
                url = m_initial;
            auto state = describe(*host, m_source->view_id(), url, m_pane);
            if (!state.has("origin"sv))
                return reject();
            m_committed |= !blank;
            m_displayed = url;
            m_identity->set_state(state);
            m_open->setEnabled(state.get_bool("ready"sv).value_or(false));
            m_back->setEnabled(m_pane->can_navigate_back());
            m_forward->setEnabled(m_pane->can_navigate_forward());
        });
    }

    void promote()
    {
        auto* host = current();
        if (!host || !isVisible() || !m_open->isEnabled() || !m_displayed.has_value() || m_pane->session_tab_id().has_value())
            return;
        auto state = describe(*host, m_source->view_id(), *m_displayed, m_pane);
        if (state.get_bool("ready"sv) != true)
            return refresh_later();
        auto* pane = exchange(m_pane, nullptr);
        pane->removeEventFilter(this);
        pane->setObjectName({});
        layout()->removeWidget(pane);
        // Release modality before restoring keyboard focus in the window.
        hide();
        setObjectName({});
        EpochTabHost::adopt(*host, *pane);
        accept();
    }

    QPointer<Tab> m_owner;
    QPointer<WebContentView> m_source;
    URL::URL m_address;
    URL::URL m_initial;
    Optional<URL::URL> m_displayed;
    u64 m_listener { 0 };
    bool m_committed { false };
    bool m_refreshing { false };
    WebContentView* m_pane { nullptr };
    Identity* m_identity { nullptr };
    QToolButton* m_back { nullptr };
    QToolButton* m_forward { nullptr };
    QPushButton* m_open { nullptr };
    QToolButton* m_close { nullptr };
};

void open(u64 view_id, URL::URL const& source, Web::HTML::PreparedNavigationDescriptor navigation)
{
    auto* host = source_for(view_id, source);
    if (!host || host->findChild<QDialog*>("epochLinkPreview") || QApplication::activeModalWidget())
        return;
    auto card = describe(*host, view_id, navigation.url);
    if (!card.has("origin"sv))
        return;
    new Dialog(*host, AK::move(navigation), card);
}

}

// The link menu's one hook, so every Epoch Next link item is added here.
void add_menu(QMenu& menu, RemoteView& view, Web::HTML::PreparedNavigationDescriptor const& navigation)
{
#if defined(AK_OS_MACOS)
    add_electron_epoch_action(menu, view, navigation.url);
#endif
    auto source = view.url();
    auto id = view.view_id();
    auto* host = source_for(id, source);
    if (!host || !describe(*host, id, navigation.url).has("origin"sv))
        return;
    auto* action = menu.addAction("Peek at link");
    action->setToolTip("Shift-click a link to preview it");
    QObject::connect(action, &QAction::triggered, &menu, [source, id, navigation] { open(id, source, navigation); });
}

}

namespace Ladybird {

void HubConnection::epoch_peek_link(u64 view_id, URL::URL source, Web::HTML::PreparedNavigationDescriptor navigation)
{
    Peek::open(view_id, source, AK::move(navigation));
}

}
