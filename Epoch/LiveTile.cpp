/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/LiveTile.h>
#include <Epoch/PlayerControls.h>
#include <LibCore/Promise.h>
#include <LibGfx/ShareableBitmap.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QCloseEvent>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QHash>
#include <QPointer>
#include <QScreen>
#include <QShortcut>
#include <QTimer>
#include <QWindow>

namespace Ladybird {

namespace {

class LiveTile;
QHash<RemoteView*, LiveTile*> tiles;

bool capture_in_use(WebContentView& view)
{
    return view.input_method_state().is_sensitive || view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) || view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone);
}

// The tile is another visible presentation of one existing view. It owns
// neither a page nor a navigation. A frame notification marks it dirty.
// Coalesce changes while the single crop is in flight or the timer is armed.
class LiveTile final : public QWidget {
public:
    LiveTile(BrowserWindow& window, Tab& tab, WebContentView& view, QString const& site, Gfx::IntSize frame, Gfx::IntRect rect, int interval)
        : QWidget(&window, Qt::Tool | Qt::WindowStaysOnTopHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint | Qt::WindowMinimizeButtonHint)
        , m_owner(&window)
        , m_tab(&tab)
        , m_view(&view)
        , m_key(&view)
        , m_url(view.url())
        , m_pid(view.web_content_pid())
        , m_density(view.device_pixel_ratio())
        , m_zoom(view.zoom_level())
        , m_size(view.size())
        , m_frame(frame)
        , m_region(rect)
        , m_interval(interval)
    {
        setObjectName("epochLiveTile");
        setWindowTitle("Live tile");
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAttribute(Qt::WA_ShowWithoutActivating);
#ifdef Q_OS_MACOS
        setAttribute(Qt::WA_MacAlwaysShowToolWindow);
#endif
        setMinimumSize(218, bar_height + 50);
        auto* bar = new QHBoxLayout(this);
        bar->setContentsMargins(12, 0, 7, 0);
        bar->setSpacing(6);
        bar->setAlignment(Qt::AlignBottom);
        auto* site_label = new PlayerUI::Line(12, QFont::DemiBold);
        site_label->display(site);
        site_label->setFixedHeight(bar_height);
        bar->addWidget(site_label, 1, Qt::AlignVCenter);
        auto* visit = new PlayerUI::Button(PlayerUI::Symbol::Visit, "epochTileVisit", "Show source tab", 30);
        m_pause = new PlayerUI::Button(PlayerUI::Symbol::Pause, "epochTilePause", "Pause tile", 32);
        bar->addWidget(visit, 0, Qt::AlignVCenter);
        bar->addWidget(m_pause, 0, Qt::AlignVCenter);
        apply_palette();
        connect(visit, &QAbstractButton::clicked, this, [this] {
            if (!valid())
                return close_tile();
            m_owner->activate_tab(m_owner->tab_index(m_tab));
            if (m_owner->isMinimized())
                m_owner->showNormal();
            m_owner->raise();
            m_owner->activateWindow();
        });
        connect(m_pause, &QAbstractButton::clicked, this, [this] {
            m_paused = !m_paused;
            m_pause->change(m_paused ? PlayerUI::Symbol::Play : PlayerUI::Symbol::Pause, m_paused ? "Resume tile" : "Pause tile");
            update_observation();
        });
        connect(new QShortcut(QKeySequence(Qt::Key_Escape), this), &QShortcut::activated, this, &QWidget::close);
        connect(&tab, &Tab::loading_changed, this, &LiveTile::close_tile);
        connect(&tab, &Tab::url_changed, this, &LiveTile::close_tile);
        connect(&tab, &Tab::capture_in_use_changed, this, &LiveTile::close_tile);
        connect(&view, &WebContentView::crash_overlay_changed, this, &LiveTile::close_tile);
        connect(&view, &QObject::destroyed, this, &LiveTile::close_tile);
        connect(&tab, &QObject::destroyed, this, &LiveTile::close_tile);
        view.installEventFilter(this);
        tab.installEventFilter(this);
        m_timer.setSingleShot(true);
        m_timer.setTimerType(Qt::PreciseTimer);
        m_timeout.setSingleShot(true);
        connect(&m_timer, &QTimer::timeout, this, &LiveTile::read);
        connect(&m_timeout, &QTimer::timeout, this, &LiveTile::close_tile);
        auto available = view.screen()->availableGeometry().adjusted(20, 32, -20, -20);
        auto area = QSize(qRound(rect.width() / m_density), qRound(rect.height() / m_density));
        auto bound = QSize(qMin(700, available.width()), qMin(460, available.height() - bar_height));
        if (area.width() > bound.width() || area.height() > bound.height())
            area.scale(bound, Qt::KeepAspectRatio);
        resize(area.width(), area.height() + bar_height);
        move(available.right() - width(), available.bottom() - height());
        tiles.insert(&view, this);
    }

    ~LiveTile() override { detach(); }

    bool observing() const { return m_observing; }
    u64 reads() const { return m_reads; }

    void ready()
    {
        if (!m_observing)
            return;
        if (!valid())
            return close_tile();
        m_dirty = true;
        schedule();
    }

private:
    static constexpr int bar_height = 44;

    void apply_palette()
    {
        auto p = palette();
        p.setColor(QPalette::WindowText, Theme::chrome(*this).text);
        setPalette(p);
    }

    void paintEvent(QPaintEvent* event) override
    {
        QRect content(0, 0, width(), height() - bar_height);
        QPainter p(this);
        p.fillRect(content, QColor(22, 23, 24));
        if (m_observing && m_image.has_value()) {
            auto* bitmap = m_image->bitmap();
            QImage source(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), bitmap->pitch(), QImage::Format_RGB32);
            auto display = source.size().scaled(content.size(), Qt::KeepAspectRatio);
            QRect target(QPoint(), display);
            target.moveCenter(content.center());
            p.setRenderHint(QPainter::SmoothPixmapTransform, display.width() * devicePixelRatioF() < bitmap->width());
            p.drawImage(target, source);
        } else {
            p.setPen(QColor(220, 220, 220));
            p.drawText(content, Qt::AlignCenter, m_paused ? "Tile paused" : "Waiting for the page…");
        }
        auto const& colors = Theme::chrome(*this);
        if (event->rect().bottom() >= content.height()) {
            p.fillRect(0, content.height(), width(), bar_height, colors.toolbar);
            p.setPen(colors.divider);
            p.drawLine(0, content.height(), width(), content.height());
        }
    }

    void showEvent(QShowEvent* event) override
    {
        QWidget::showEvent(event);
        update_observation();
    }

    void hideEvent(QHideEvent* event) override
    {
        stop();
        QWidget::hideEvent(event);
    }

    void changeEvent(QEvent* event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange)
            update_observation();
        if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange)
            apply_palette();
    }

    bool eventFilter(QObject* object, QEvent* e) override
    {
        if ((object == m_view && (e->type() == QEvent::Resize || e->type() == QEvent::DevicePixelRatioChange))
            || (object == m_tab && e->type() == QEvent::ParentChange && !valid()))
            close_tile();
        return QWidget::eventFilter(object, e);
    }

    bool valid() const
    {
        return !m_closed && m_view && m_owner && m_tab && m_tab->is_loaded() && &m_tab->view() == m_view
            && m_view->window() == m_owner && !m_view->is_loading() && m_view->url() == m_url
            && m_view->web_content_pid() == m_pid && m_view->size() == m_size && m_view->device_pixel_ratio() == m_density
            && m_view->zoom_level() == m_zoom && !capture_in_use(*m_view) && m_owner->tab_index(m_tab) != -1;
    }

    void close_tile() { close(); }

    void closeEvent(QCloseEvent* event) override
    {
        detach();
        QWidget::closeEvent(event);
    }

    void detach()
    {
        if (m_closed)
            return;
        m_closed = true;
        if (tiles.value(m_key) == this)
            tiles.remove(m_key);
        stop();
        m_timeout.stop();
        if (m_view)
            m_view->removeEventFilter(this);
        if (m_tab)
            m_tab->removeEventFilter(this);
    }

    void stop()
    {
        if (!m_observing)
            return;
        ++m_epoch;
        m_timer.stop();
        m_observing = m_dirty = false;
        m_image.clear();
        if (m_view) {
            m_view->remove_frame_notification_interest();
            if (!m_view->isVisible())
                m_view->set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
        }
        update();
    }

    void update_observation()
    {
        if (m_closed || !isVisible() || isMinimized() || m_paused)
            return stop();
        if (!valid())
            return close_tile();
        if (!m_observing) {
            m_observing = true;
            m_view->add_frame_notification_interest();
            if (!m_view->isVisible())
                m_view->set_system_visibility_state(Web::HTML::VisibilityState::Visible);
            ready();
        }
    }

    void schedule()
    {
        if (!m_observing || !m_dirty || m_pending || m_timer.isActive())
            return;
        int delay = m_last.isValid() ? qMax<qint64>(0, m_interval - m_last.elapsed()) : 0;
        m_timer.start(delay);
    }

    void read()
    {
        if (!valid())
            return close_tile();
        m_dirty = false;
        m_pending = true;
        ++m_reads;
        m_last.start();
        m_timeout.start(3000);
        m_view->take_epoch_tile(m_frame, m_region, [self = QPointer<LiveTile>(this), epoch = m_epoch](Optional<Gfx::ShareableBitmap> image) {
            if (!self || self->m_closed)
                return;
            self->m_pending = false;
            self->m_timeout.stop();
            if (!self->valid())
                return self->close_tile();
            if (self->m_observing && self->m_epoch == epoch) {
                if (!image.has_value() || !image->is_valid() || image->bitmap()->size() != self->m_region.size()) {
                    if (++self->m_missing > 2)
                        return self->close_tile();
                    self->m_dirty = true;
                } else {
                    self->m_missing = 0;
                    self->m_image = AK::move(image);
                    self->update(0, 0, self->width(), self->height() - bar_height);
                }
            }
            self->schedule();
        });
    }

    QPointer<BrowserWindow> m_owner;
    QPointer<Tab> m_tab;
    QPointer<WebContentView> m_view;
    RemoteView* const m_key;
    URL::URL m_url;
    pid_t m_pid;
    double m_density;
    double m_zoom;
    QSize m_size;
    Gfx::IntSize m_frame;
    Gfx::IntRect m_region;
    int m_interval;
    QTimer m_timer;
    QTimer m_timeout;
    QElapsedTimer m_last;
    PlayerUI::Button* m_pause { nullptr };
    Optional<Gfx::ShareableBitmap> m_image;
    int m_missing { 0 };
    u64 m_epoch { 0 };
    u64 m_reads { 0 };
    bool m_dirty { false };
    bool m_pending { false };
    bool m_paused { false };
    bool m_closed { false };
    bool m_observing { false };
};

}

bool epoch_tile_visible(RemoteView& view)
{
    auto* tile = tiles.value(&view);
    return tile && tile->observing();
}

void epoch_tile_frame_ready(WebContentView& view)
{
    if (auto* tile = tiles.value(&view))
        tile->ready();
}

u64 epoch_tile_frame_count_for_testing(WebContentView& view)
{
    auto* tile = tiles.value(&view);
    return tile ? tile->reads() : 0;
}

void close_epoch_tile(WebContentView& view)
{
    if (auto* tile = tiles.value(&view))
        tile->close();
}

bool show_existing_epoch_tile(WebContentView& view)
{
    auto* tile = tiles.value(&view);
    if (!tile)
        return false;
    tile->showNormal();
    tile->raise();
    tile->activateWindow();
    return true;
}

void pin_epoch_tile(WebContentView& view, Gfx::IntSize frame, JsonObject const& crop)
{
    Gfx::IntRect rect {
        crop.get_integer<int>("x"sv).value_or(-1), crop.get_integer<int>("y"sv).value_or(-1),
        crop.get_integer<int>("width"sv).value_or(0), crop.get_integer<int>("height"sv).value_or(0)
    };
    auto interval = crop.get_integer<int>("interval"sv).value_or(0);
    if (rect.is_empty() || interval < 100 || interval > 1000 || view.is_private() == WebView::IsPrivate::Yes)
        return;
    view.request_epoch_page_tool("tile"_string)->when_resolved([source = QPointer<WebContentView>(&view), url = view.url(), pid = view.web_content_pid(), size = view.size(), zoom = view.zoom_level(), density = view.device_pixel_ratio(), frame, rect, interval](String const& result) {
        if (!source || !source->isVisible() || source->is_loading() || source->url() != url || source->web_content_pid() != pid
            || source->size() != size || source->zoom_level() != zoom || source->device_pixel_ratio() != density)
            return;
        auto* host = qobject_cast<BrowserWindow*>(source->window());
        if (!host || !host->current_tab() || &host->view() != source || show_existing_epoch_tile(*source))
            return;
        auto document = JsonValue::from_string(result);
        JsonObject query;
        query.set("url"sv, url.serialize());
        query.set("title"sv, ak_string_from_qstring(host->current_tab()->title().left(1000)));
        query.set("private"sv, source->is_private() == WebView::IsPrivate::Yes);
        query.set("capture"sv, capture_in_use(*source));
        query.set("active"sv, static_cast<int>(tiles.size()));
        if (!document.is_error())
            query.set("document"sv, document.release_value());
        auto reply = Epoch::answer("inspect:tile"sv, AK::move(query));
        if (!reply.has_value() || !reply->is_object())
            return show_epoch_notice(*source, "Live tiles are unavailable on this page");
        auto const& data = reply->as_object();
        if (auto error = data.get_string("error"sv); error.has_value())
            return show_epoch_notice(*source, qstring_from_ak_string(*error));
        auto site = data.get_string("host"sv);
        if (!site.has_value())
            return;
        auto* tile = new LiveTile(*host, *host->current_tab(), *source, qstring_from_ak_string(*site), frame, rect, interval);
        tile->show();
    });
}

}
