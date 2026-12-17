/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Captions/Panel.h>
#include <Epoch/Choice.h>
#include <Epoch/Epoch.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {
namespace Captions {

class Panel;
static QPointer<Panel> s_panel;
static u64 s_request;

static QString field(JsonObject const& data, StringView key)
{
    return qstring_from_ak_string(data.get_string(key).value_or(String {}));
}

struct Binding {
    QPointer<BrowserWindow> window;
    QPointer<Tab> tab;
    QPointer<WebContentView> view;
    URL::URL url;
    pid_t pid;

    bool valid() const
    {
        return window && window->is_private() == WebView::IsPrivate::No && tab && tab->is_loaded() && window->tab_index(tab) >= 0
            && view && &tab->view() == view && view->is_private() == WebView::IsPrivate::No && view->web_content_pid() == pid
            && pid > 0 && !view->is_loading() && view->url() == url && tab->url() == url && url.scheme().is_one_of("http"sv, "https"sv)
            && !url.includes_credentials() && !view->tab_indicator_visible(WebView::TabIndicator::UsingCamera)
            && !view->tab_indicator_visible(WebView::TabIndicator::UsingMicrophone);
    }

    JsonObject describe() const
    {
        JsonObject source;
        source.set("view"sv, view->view_id());
        source.set("url"sv, url.serialize());
        source.set("title"sv, ak_string_from_qstring(tab->title().left(400)));
        source.set("private"sv, false);
        source.set("capture"sv, false);
        return source;
    }
};

static JsonObject ask(StringView method, JsonObject request)
{
    auto reply = Epoch::answer(method, AK::move(request));
    if (reply.has_value() && reply->is_object())
        return reply->as_object();
    return {};
}

static QLabel* label(QString const& name, QString const& text = {})
{
    auto* out = new QLabel;
    out->setObjectName(name);
    out->setTextFormat(Qt::PlainText);
    out->setText(text);
    return out;
}

class RecentLines final : public QListWidget {
private:
    void keyPressEvent(QKeyEvent* event) override
    {
        // Qt's macOS item view reserves Return for editing.
        if (currentItem() && event->modifiers() == Qt::NoModifier && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
            event->accept();
            if (!event->isAutoRepeat())
                emit itemActivated(currentItem());
            return;
        }
        QListWidget::keyPressEvent(event);
    }
};

class Panel final : public QDialog {
public:
    Panel(Binding source, JsonObject const& state)
        : QDialog(source.window, Qt::Tool | Qt::WindowStaysOnTopHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint | Qt::WindowMinimizeButtonHint)
        , m_source(AK::move(source))
        , m_owner(state.get_string("owner"sv).value_or(String {}))
    {
        setObjectName("epochCaptions");
        setWindowTitle("Live captions");
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_ShowWithoutActivating);
#ifdef Q_OS_MACOS
        setAttribute(Qt::WA_MacAlwaysShowToolWindow);
#endif
        if (m_source.window->testAttribute(Qt::WA_DontShowOnScreen))
            setAttribute(Qt::WA_DontShowOnScreen);
        setStyleSheet(R"CSS(
            QDialog#epochCaptions { background: #19191d; }
            QDialog#epochCaptions QLabel { color:#fff9f3; font-size:12px; }
            QDialog#epochCaptions QLabel#ccLogo { color:#211913; background:#ff965a; padding:2px 6px; border-radius:5px; font-size:12px; font-weight:800; }
            QDialog#epochCaptions QLabel#ccHost { color:#ddd9d8; font-size:13px; font-weight:560; }
            QDialog#epochCaptions QLabel#ccStatus { color:#bdb9be; }
            QDialog#epochCaptions QLabel#ccMessage { color:#fdb278; }
            QDialog#epochCaptions QPushButton, QDialog#epochCaptions QComboBox, QDialog#epochCaptions QLineEdit {
                background: #2a2a30; border: 1px solid #39393e; border-radius: 8px; padding: 5px 9px;
                color:#faf6f4; min-height:17px; font-size:12px;
            }
            QDialog#epochCaptions QPushButton:hover, QDialog#epochCaptions QComboBox:hover {background:#3e3d44;}
            QDialog#epochCaptions QPushButton:checked, QDialog#epochCaptions QPushButton:pressed {background:#663f2a;color:#fff4ea;}
            QDialog#epochCaptions QPushButton:disabled {background:#252529;color:#929196;}
            QDialog#epochCaptions QPushButton:focus, QDialog#epochCaptions QComboBox:focus, QDialog#epochCaptions QLineEdit:focus {border:1px solid #ff965a;}
            QDialog#epochCaptions QComboBox {padding-right:21px;}
            QDialog#epochCaptions QComboBox::drop-down {border:0;width:19px;}
            QDialog#epochCaptions QListWidget {background:#202024;border:1px solid #36353a;border-radius:10px;color:#eee9e5;font-size:13px;outline:none;}
            QDialog#epochCaptions QListWidget::item {border-bottom:1px solid #35343a;padding:9px 5px;}
            QDialog#epochCaptions QListWidget::item:selected {background:#493529;color:white;}
        )CSS");
        auto* body = new QVBoxLayout(this);
        body->setContentsMargins(17, 15, 17, 15);
        body->setSpacing(10);
        auto* header = new QHBoxLayout;
        header->setSpacing(9);
        header->addWidget(label("ccLogo", "CC"));
        m_host = label("ccHost", field(state, "host"sv));
        m_host->setToolTip(m_host->text());
        m_host->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        header->addWidget(m_host, 1);
        m_status = label("ccStatus");
        m_status->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_status->setMinimumWidth(94);
        header->addWidget(m_status);
        m_choices = new EpochChoice;
        m_choices->set_chevron_color(QColor("#dad5d2"));
        m_choices->setObjectName("ccTrack");
        m_choices->setAccessibleName("Subtitle track");
        m_choices->setFixedWidth(185);
        m_choices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        header->addWidget(m_choices);
        body->addLayout(header);
        connect(m_choices, &QComboBox::activated, this, [this](int index) {
            auto key = m_choices->itemData(index).toString();
            m_choices->setCurrentIndex(m_selected);
            if (m_choices->itemData(index, Qt::UserRole + 1).toBool())
                return open_file(key);
            choose(key);
        });

        m_text = label("ccText");
        m_text->setWordWrap(true);
        m_text->setAlignment(Qt::AlignCenter);
        m_text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        m_text->setMinimumHeight(98);
        m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        body->addWidget(m_text, 1);
        m_message = label("ccMessage");
        m_message->setWordWrap(true);
        m_message->hide();
        body->addWidget(m_message);
        auto* controls = new QHBoxLayout;
        controls->setSpacing(5);
        auto button = [this](QHBoxLayout& row, QString const& name, QString const& title, QString const& hint, auto action) {
            auto* control = new QPushButton(title);
            control->setObjectName(name);
            control->setAccessibleName(hint);
            control->setToolTip(hint);
            control->setAutoDefault(false);
            row.addWidget(control);
            connect(control, &QPushButton::clicked, this, action);
            return control;
        };
        m_earlier = button(*controls, "ccEarlier", "−", "Show 250 ms earlier", [this] { shift(-250); });
        m_delay = button(*controls, "ccOffset", "In sync", "Reset timing", [this] { shift(0); });
        m_later = button(*controls, "ccLater", "+", "Show 250 ms later", [this] { shift(250); });
        m_delay->setFixedWidth(77);
        controls->addSpacing(7);
        button(*controls, "ccSmaller", "A−", "Smaller captions", [this] { resize_type(-2); });
        button(*controls, "ccLarger", "A+", "Larger captions", [this] { resize_type(2); });
        controls->addStretch();
        button(*controls, "ccVisit", "Visit tab", "Visit the source tab", [this] {
            if (!m_source.valid())
                return close_source();
            auto& host = *m_source.window;
            host.activate_tab(host.tab_index(m_source.tab));
            if (host.isMinimized())
                host.showNormal();
            host.raise();
            host.activateWindow();
        });
        m_recent = button(*controls, "ccRecent", "Recent", "Show recently displayed captions", [this] { toggle_history(); });
        m_recent->setCheckable(true);
        body->addLayout(controls);
        m_drawer = new QWidget;
        auto* history = new QVBoxLayout(m_drawer);
        history->setContentsMargins(0, 4, 0, 0);
        auto* filter = new QHBoxLayout;
        m_query = new QLineEdit;
        m_query->setObjectName("ccSearch");
        m_query->setPlaceholderText("Search up to 120 recent lines");
        m_query->setClearButtonEnabled(true);
        connect(m_query, &QLineEdit::textChanged, this, [this] { render_history(); });
        filter->addWidget(m_query, 1);
        m_save = button(*filter, "ccSave", "Save to Notes", "Save all recent lines to a new note", [this] { save(); });
        history->addLayout(filter);
        m_rows = new RecentLines;
        m_rows->setObjectName("ccLines");
        m_rows->setWordWrap(true);
        m_rows->setTextElideMode(Qt::ElideNone);
        m_rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_rows->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_rows->setMinimumHeight(115);
        connect(m_rows, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
            if (item)
                seek(*item);
        });
        history->addWidget(m_rows, 1);
        auto* detail = label("ccInfo", "Double-click a line to jump back. Closing clears recent lines.");
        detail->setWordWrap(true);
        history->addWidget(detail);
        body->addWidget(m_drawer, 2);
        m_drawer->hide();
        m_timer.setSingleShot(true);
        m_timer.setTimerType(Qt::PreciseTimer);
        m_timeout.setSingleShot(true);
        connect(&m_timer, &QTimer::timeout, this, [this] { sample(); });
        connect(&m_timeout, &QTimer::timeout, this, [this] { close_source(); });
        connect(m_source.view, &QObject::destroyed, this, &QWidget::close);
        connect(m_source.tab, &Tab::url_changed, this, [this] {if(!m_source.valid()) close_source(); });
        connect(m_source.tab, &Tab::loading_changed, this, [this] {if(!m_source.valid()) close_source(); });
        setMinimumWidth(440);
        resize(574, 218);
        auto area = screen()->availableGeometry();
        move(area.center().x() - width() / 2, area.bottom() - height() - 65);
        apply(state);
    }

    ~Panel() override
    {
        JsonObject p;
        p.set("owner"sv, m_owner);
        (void)Epoch::answer("captions:close"sv, AK::move(p));
    }

    bool follows(WebContentView& view) const { return m_source.view == &view && m_source.valid(); }

private:
    bool awake() const { return isVisible() && !isMinimized() && !m_request.is_empty(); }

    void visibility()
    {
        ++m_epoch;
        m_timer.stop();
        m_timeout.stop();
        if (awake())
            m_timer.start(0);
    }
    void showEvent(QShowEvent* event) override
    {
        QDialog::showEvent(event);
        visibility();
    }
    void hideEvent(QHideEvent* event) override
    {
        QDialog::hideEvent(event);
        visibility();
    }
    void changeEvent(QEvent* event) override
    {
        QDialog::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange)
            visibility();
    }

    void close_source()
    {
        if (m_source.view && m_source.view->isVisible())
            show_epoch_notice(*m_source.view, "The media changed. Open captions again.");
        close();
    }

    JsonObject call(StringView method, JsonObject p = {}) const
    {
        if (!m_source.valid())
            return {};
        p.set("source"sv, m_source.describe());
        p.set("owner"sv, m_owner);
        p.set("revision"sv, m_revision);
        return ask(method, AK::move(p));
    }

    void message(QString const& text)
    {
        m_message->setText(text);
        m_message->setVisible(!text.isEmpty());
    }

    void render_text()
    {
        // Keep the entire line in Recent. Fit unusually long or overlapping
        // text without letting a subtitle move the window's controls.
        auto title = m_line.isEmpty() ? (m_request.is_empty() ? QStringLiteral("Open a subtitle file or enable captions on the site.") : QStringLiteral("Waiting for the next line…")) : m_line;
        auto size = m_line.isEmpty() ? 17 : m_size;
        auto fits = [this](QString const& text) {
            return QFontMetrics(m_text->font()).boundingRect(m_text->rect().adjusted(3, 3, -3, -3), Qt::AlignCenter | Qt::TextWordWrap | Qt::TextWrapAnywhere, text).height() <= m_text->height() - 6;
        };
        do {
            m_text->setStyleSheet(QString("QLabel#ccText { font-size:%1px; color:%2; font-weight:540; }").arg(size).arg(m_line.isEmpty() ? "#bbb8bf" : "#fffaf5"));
        } while (!fits(title) && --size >= 16);
        if (!fits(title)) {
            int lo = 0, hi = title.size();
            while (lo + 1 < hi) {
                auto middle = (lo + hi) / 2;
                if (fits(title.left(middle) + "…"))
                    lo = middle;
                else
                    hi = middle;
            }
            if (lo > 0 && title[lo - 1].isHighSurrogate())
                --lo;
            title = title.left(lo) + "…";
        }
        m_text->setText(title);
    }

    void resize_type(int step)
    {
        m_size = qBound(16, m_size + step, 36);
        render_text();
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QDialog::resizeEvent(event);
        if (m_host)
            m_host->setText(m_host->fontMetrics().elidedText(m_host->toolTip(), Qt::ElideMiddle, m_host->width()));
        if (m_text)
            render_text();
    }

    void apply(JsonObject const& state)
    {
        if (state.get_bool("ok"sv) != true)
            return message(field(state, "message"sv));
        message({});
        m_revision = state.get_u64("revision"sv).value_or(0);
        m_request = state.get_string("request"sv).value_or(String {});
        m_choices->clear();
        m_selected = 0;
        auto selected = field(state, "selected"sv);
        auto list = state.get_array("choices"sv);
        if (!list.has_value())
            return close_source();
        for (auto const& row : list->values()) {
            if (!row.is_object())
                continue;
            auto const& item = row.as_object();
            auto key = field(item, "key"sv);
            if (key == selected)
                m_selected = m_choices->count();
            m_choices->addItem(field(item, "title"sv), key);
            m_choices->setItemData(m_choices->count() - 1, item.get_bool("file"sv).value_or(false), Qt::UserRole + 1);
        }
        m_choices->setCurrentIndex(m_selected);
        m_delay->setText(field(state, "offset"sv));
        for (auto* control : { m_earlier, m_delay, m_later })
            control->setEnabled(!m_request.is_empty());
        m_line.clear();
        m_status->clear();
        m_changed = 0;
        render_text();
        if (m_recent->isChecked())
            render_history();
        visibility();
    }

    void choose(QString const& key, QString const& path = {})
    {
        JsonObject data;
        data.set("key"sv, ak_string_from_qstring(key));
        if (!path.isEmpty())
            data.set("path"sv, ak_string_from_qstring(path));
        apply(call("captions:select"sv, AK::move(data)));
    }
    void shift(int step)
    {
        JsonObject data;
        data.set("step"sv, step);
        apply(call("captions:adjust"sv, AK::move(data)));
    }

    void open_file(QString const& key)
    {
        if (m_picker || !m_source.valid())
            return;
        auto* picker = new QFileDialog(this, "Open local subtitles");
        picker->setObjectName("ccPicker");
        m_picker = picker;
        if (QGuiApplication::platformName() == "offscreen")
            picker->setOption(QFileDialog::DontUseNativeDialog);
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setOption(QFileDialog::DontResolveSymlinks);
        picker->setOption(QFileDialog::ReadOnly);
        picker->setFileMode(QFileDialog::ExistingFile);
        picker->setNameFilter("WebVTT or SRT subtitles (*.vtt *.srt)");
        connect(picker, &QDialog::finished, this, [this, picker, key](int status) {
            m_picker.clear();
            auto paths = picker->selectedFiles();
            if (status == QDialog::Accepted && paths.size() == 1 && m_source.valid())
                choose(key, paths.first());
        });
        picker->open();
    }

    void sample()
    {
        request(m_request, false);
    }

    void seek(QListWidgetItem const& item)
    {
        JsonObject data;
        data.set("at"sv, static_cast<i64>(item.data(Qt::UserRole).toLongLong()));
        auto reply = call("captions:seek"sv, AK::move(data));
        auto command = reply.get_string("request"sv);
        if (!command.has_value())
            return message("That line is no longer available.");
        request(*command, true);
    }

    void request(String const& command, bool seeking)
    {
        if (!awake())
            return;
        if (!m_source.valid())
            return close_source();
        auto epoch = ++m_epoch;
        m_timer.stop();
        m_timeout.start(6000);
        auto promise = m_source.view->request_epoch_page_tool(command);
        auto guard = QPointer<Panel>(this);
        promise->when_resolved([guard, epoch, seeking](String const& raw) {
            if (!guard || guard->m_epoch != epoch || !guard->awake())
                return;
            if (!seeking)
                return guard->receive(raw);
            guard->m_timeout.stop();
            if (!raw.is_one_of("moved"sv, "unavailable"sv))
                return guard->close_source();
            guard->message(raw == "moved"sv ? QString {} : QStringLiteral("This part of the recording is unavailable."));
            guard->m_timer.start(70);
        });
        promise->when_rejected([guard, epoch](Error const&) {
            if (guard && guard->m_epoch == epoch)
                guard->close_source();
        });
    }

    void receive(String const& raw)
    {
        m_timeout.stop();
        auto result = JsonValue::from_string(raw);
        if (result.is_error() || !result.value().is_object())
            return close_source();
        JsonObject data;
        data.set("report"sv, result.release_value());
        auto reply = call("captions:tick"sv, AK::move(data));
        if (reply.get_bool("ok"sv) != true)
            return close_source();
        auto line = field(reply, "line"sv);
        if (m_line != line) {
            m_line = line;
            render_text();
        }
        auto position = field(reply, "position"sv);
        auto status = (reply.get_bool("playing"sv) == true ? QStringLiteral("Playing  ") : QStringLiteral("Paused  ")) + position;
        if (m_status->text() != status)
            m_status->setText(status);
        auto changed = reply.get_u64("changed"sv).value_or(0);
        if (changed != m_changed) {
            m_changed = changed;
            if (m_recent->isChecked())
                render_history();
        }
        m_timer.start(reply.get_integer<int>("delay"sv).value_or(420));
    }

    void toggle_history()
    {
        auto opened = m_recent->isChecked();
        if (opened)
            m_closed_height = height();
        m_drawer->setVisible(opened);
        auto bottom = frameGeometry().bottom();
        layout()->activate();
        resize(width(), opened ? qMin(screen()->availableGeometry().height() - 60, height() + 270) : m_closed_height);
        move(x(), qMax(screen()->availableGeometry().top() + 38, y() + bottom - frameGeometry().bottom()));
        if (opened) {
            render_history();
            m_query->setFocus();
        }
    }

    void render_history()
    {
        JsonObject query;
        query.set("query"sv, ak_string_from_qstring(m_query->text().left(160)));
        auto result = call("captions:history"sv, AK::move(query));
        auto rows = result.get_array("rows"sv);
        if (!rows.has_value())
            return close_source();
        m_rows->clear();
        for (auto const& value : rows->values()) {
            auto const& row = value.as_object();
            auto* item = new QListWidgetItem(field(row, "time"sv) + "     " + field(row, "line"sv), m_rows);
            item->setData(Qt::UserRole, static_cast<qlonglong>(row.get_integer<i64>("at"sv).value_or(-1)));
        }
        m_history_revision = result.get_u64("changed"sv).value_or(0);
        m_save->setEnabled(m_rows->count() && m_query->text().isEmpty());
        m_save->setText(m_query->text().isEmpty() ? QStringLiteral("Save to Notes") : QStringLiteral("Clear search to save"));
    }

    void save()
    {
        if (!m_query->text().isEmpty())
            return;
        JsonObject data;
        data.set("changed"sv, m_history_revision);
        auto reply = call("captions:note"sv, AK::move(data));
        auto id = reply.get_string("id"sv);
        if (!id.has_value())
            return message(field(reply, "message"sv));
        auto url = URL::Parser::basic_parse(MUST(String::formatted("about:notes?id={}", *id)));
        if (url.has_value() && m_source.valid()) {
            auto& host = *m_source.window;
            host.new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
            message("Saved to a new note");
        }
    }

    Binding m_source;
    String m_owner;
    u64 m_revision { 0 };
    u64 m_changed { 0 };
    u64 m_history_revision { 0 };
    u64 m_epoch { 0 };
    int m_size { 24 };
    int m_selected { 0 };
    int m_closed_height { 218 };
    String m_request;
    QString m_line;
    QTimer m_timer;
    QTimer m_timeout;
    EpochChoice* m_choices {};
    QLabel* m_host {};
    QLabel* m_text {};
    QLabel* m_status {};
    QLabel* m_message {};
    QPushButton* m_earlier {};
    QPushButton* m_later {};
    QPushButton* m_delay {};
    QPushButton* m_recent {};
    QPushButton* m_save {};
    QWidget* m_drawer {};
    QLineEdit* m_query {};
    QListWidget* m_rows {};
    QPointer<QFileDialog> m_picker;
};

}

void show_epoch_captions(Tab& tab)
{
    using namespace Captions;
    auto* host = qobject_cast<BrowserWindow*>(tab.window());
    if (!host || !host->current_tab() || host->is_private() != WebView::IsPrivate::No || !tab.is_loaded())
        return;
    Binding source { host, &tab, &tab.view(), tab.url(), tab.view().web_content_pid() };
    if (!source.valid())
        return show_epoch_notice(host->view(), "Choose a regular media tab without camera or microphone use");
    if (s_panel && s_panel->follows(tab.view())) {
        s_panel->showNormal();
        s_panel->raise();
        s_panel->activateWindow();
        return;
    }
    auto generation = ++s_request;
    tab.view().request_epoch_page_tool("captions:list"_string)->when_resolved([source, generation](String const& raw) {
        if (!source.valid() || s_request != generation)
            return;
        auto report = JsonValue::from_string(raw);
        if (report.is_error() || !report.value().is_object())
            return show_epoch_notice(*source.view, "Captions are unavailable for this page");
        JsonObject data;
        data.set("source"sv, source.describe());
        data.set("report"sv, report.release_value());
        auto state = ask("captions:open"sv, AK::move(data));
        if (state.get_bool("ok"sv) != true)
            return show_epoch_notice(*source.view, field(state, "message"sv));
        if (s_panel)
            s_panel->close();
        s_panel = new Panel(source, state);
        s_panel->show();
    });
}

}
