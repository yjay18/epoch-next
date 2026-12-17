/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Dictation.h>
#include <Epoch/Epoch.h>
#include <Epoch/FrameTheme.h>
#include <Epoch/Presentation.h>
#include <Epoch/Voice.h>
#include <LibCore/Promise.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>

namespace Ladybird {

namespace {

class DictationController final : public QObject {
public:
    static DictationController& the()
    {
        static DictationController* instance = new DictationController;
        return *instance;
    }

    bool active() const { return m_listening || m_checking; }

    void toggle(WebContentView& view)
    {
        if (m_listening && m_view == &view) {
            commit_and_stop();
            return;
        }
        if (active()) {
            bool same = m_view == &view;
            cancel();
            if (same)
                return;
        }
        start(view);
    }

    void stop(WebContentView* only_for)
    {
        if (only_for && m_view != only_for)
            return;
        cancel();
    }

private:
    DictationController()
    {
        m_silence.setSingleShot(true);
        QObject::connect(&m_silence, &QTimer::timeout, this, [this] {
            if (m_listening)
                commit_and_stop();
        });
    }

    static String bounded_title(WebContentView const& view)
    {
        auto title = view.title().utf16_view();
        auto utf8 = title.substring_view(0, min(title.length_in_code_units(), static_cast<size_t>(512))).to_utf8(AllowLonelySurrogates::No);
        return utf8.is_error() ? String {} : utf8.release_value();
    }

    static JsonObject policy_payload(WebContentView const& view, BrowserWindow const* window)
    {
        JsonObject payload;
        payload.set("url"sv, view.url().serialize());
        payload.set("title"sv, bounded_title(view));
        payload.set("private"sv, view.is_private() == WebView::IsPrivate::Yes || !window || window->is_private() == WebView::IsPrivate::Yes);
        payload.set("presenting"sv, epoch_presenting(view));
        payload.set("sensitive"sv, view.input_method_state().is_sensitive);
        payload.set("capturing"sv, view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) || view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone));
        return payload;
    }

    bool matches_session() const
    {
        if (!m_view || !m_window || !m_tab)
            return false;
        return m_window->current_tab() == m_tab
            && &m_window->view() == m_view
            && !m_view->is_loading()
            && m_view->url() == m_url
            && m_view->web_content_pid() == m_pid
            && m_view->is_private() == WebView::IsPrivate::No
            && m_window->is_private() == WebView::IsPrivate::No
            && !epoch_presenting(*m_view)
            && !m_view->input_method_state().is_sensitive
            && !m_view->tab_indicator_visible(WebView::TabIndicator::UsingCamera)
            && !m_view->tab_indicator_visible(WebView::TabIndicator::UsingMicrophone);
    }

    void start(WebContentView& view)
    {
        if (!Epoch::voice_recognition_available())
            return;

        auto* window = qobject_cast<BrowserWindow*>(view.window());
        auto* tab = window ? window->current_tab() : nullptr;
        if (!window || !tab || &window->view() != &view || !view.isVisible() || window->isMinimized() || view.is_loading())
            return;

        auto policy = Epoch::answer("voice:canDictate"sv, policy_payload(view, window));
        if (!policy.has_value() || !policy->is_object())
            return;
        if (policy->as_object().get_bool("ok"sv) != true) {
            if (auto message = policy->as_object().get_string("message"sv); message.has_value() && !message->is_empty())
                show_epoch_notice(view, qstring_from_ak_string(*message));
            return;
        }

        u32 silence_ms = policy->as_object().get_u32("silenceMs"sv).value_or(2000);
        u64 gen = ++m_generation;
        m_checking = true;
        m_view = &view;
        m_window = window;
        m_tab = tab;
        m_url = view.url();
        m_pid = view.web_content_pid();
        m_silence_ms = silence_ms;

        JsonObject check_cmd;
        check_cmd.set("kind"sv, "dictate-check"_string);
        view.request_epoch_page_tool(MUST(String::formatted("type:{}", check_cmd.serialized())))->when_resolved([this, gen](String const& raw) {
            if (!m_checking || m_generation != gen)
                return;
            m_checking = false;
            if (!matches_session())
                return clear_target();
            auto parsed = JsonValue::from_string(raw);
            if (parsed.is_error() || !parsed.value().is_object() || parsed.value().as_object().get_bool("ok"sv) != true) {
                auto reason = !parsed.is_error() && parsed.value().is_object()
                    ? parsed.value().as_object().get_string("reason"sv).value_or(String {})
                    : String {};
                if (reason == "sensitive"sv)
                    show_epoch_notice(*m_view, QStringLiteral("Dictation isn’t available in password or payment fields"));
                else if (reason == "no-field"sv)
                    show_epoch_notice(*m_view, QStringLiteral("Focus a text field first"));
                else
                    show_epoch_notice(*m_view, QStringLiteral("Dictation isn’t available here"));
                return clear_target();
            }
            begin_listening(gen);
        }).when_rejected([this, gen](Error const&) {
            if (m_checking && m_generation == gen)
                cancel();
        });
    }

    void begin_listening(u64 gen)
    {
        if (!matches_session() || !Epoch::voice_recognition_available())
            return clear_target();

        // Stop any active Chat voice recognition so only one microphone stream runs at once.
        Epoch::broadcast_event("chat:voiceStopExternal"sv, JsonObject {});

        auto recogniser = Epoch::create_speech_recogniser();
        if (!recogniser || recogniser->availability() != Epoch::VoiceAvailability::Available)
            return clear_target();

        m_recogniser = move(recogniser);
        m_listening = true;
        m_transcript = {};
        m_view->setFocus();
        show_indicator(*m_view);
        install_watchers();

        m_recogniser->start({
            .on_partial = [this, gen](String const& partial) {
                if (!m_listening || m_generation != gen)
                    return;
                m_transcript = partial;
                update_indicator_text(partial);
                m_silence.start(static_cast<int>(m_silence_ms));
            },
            .on_final = [this, gen](String const& final_text) {
                if (!m_listening || m_generation != gen)
                    return;
                m_transcript = final_text;
                commit_and_stop();
            },
            .on_error = [this, gen](bool) {
                if (!m_listening || m_generation != gen)
                    return;
                cancel();
            },
            .on_ready = [this, gen] {
                if (m_listening && m_generation == gen)
                    m_silence.start(static_cast<int>(m_silence_ms));
            },
        });
    }

    void commit_and_stop()
    {
        if (!m_listening)
            return;
        m_listening = false;
        ++m_generation;
        m_silence.stop();
        if (m_recogniser) {
            m_recogniser->stop();
            m_recogniser.clear();
        }
        hide_indicator();
        remove_watchers();

        auto transcript = exchange(m_transcript, {});
        auto view = m_view;
        auto window = m_window;
        auto url = m_url;
        auto pid = m_pid;
        clear_target();

        if (transcript.bytes_as_string_view().trim_whitespace().is_empty())
            return;
        if (!view || !window || !window->current_tab() || &window->view() != view
            || view->is_loading() || view->url() != url || view->web_content_pid() != pid
            || epoch_presenting(*view) || view->input_method_state().is_sensitive)
            return;

        auto payload = policy_payload(*view, window);
        payload.set("text"sv, move(transcript));
        auto prepared = Epoch::answer("voice:prepareDictation"sv, move(payload));
        if (!prepared.has_value() || !prepared->is_object())
            return;
        auto const& fields = prepared->as_object();
        if (fields.get_bool("ok"sv) != true || fields.get_bool("empty"sv).value_or(true))
            return;
        auto cleaned = fields.get_string("text"sv).value_or(String {});
        if (cleaned.is_empty())
            return;

        JsonObject dictate_cmd;
        dictate_cmd.set("kind"sv, "dictate"_string);
        dictate_cmd.set("text"sv, move(cleaned));
        view->request_epoch_page_tool(MUST(String::formatted("type:{}", dictate_cmd.serialized())))->when_resolved([view](String const& raw) {
            if (!view)
                return;
            auto parsed = JsonValue::from_string(raw);
            if (!parsed.is_error() && parsed.value().is_object()
                && parsed.value().as_object().get_bool("ok"sv) != true
                && parsed.value().as_object().get_string("reason"sv) == "sensitive"sv)
                show_epoch_notice(*view, QStringLiteral("Dictation isn’t available in password or payment fields"));
        });
    }

    void cancel()
    {
        if (!m_listening && !m_checking)
            return;
        m_checking = false;
        m_listening = false;
        ++m_generation;
        m_silence.stop();
        if (m_recogniser) {
            m_recogniser->stop();
            m_recogniser.clear();
        }
        m_transcript = {};
        hide_indicator();
        remove_watchers();
        clear_target();
    }

    void clear_target()
    {
        m_view.clear();
        m_window.clear();
        m_tab.clear();
        m_url = {};
        m_pid = 0;
    }

    void show_indicator(WebContentView& view)
    {
        hide_indicator();
        auto* frame = new QFrame(&view);
        frame->setObjectName(QStringLiteral("epochDictationIndicator"));
        frame->setFocusPolicy(Qt::NoFocus);
        auto const& c = Theme::panel();
        frame->setStyleSheet(QStringLiteral(R"CSS(
            QFrame#epochDictationIndicator { background:%1; border:1px solid %2; border-radius:12px; }
            QLabel#epochDictationDot { background:#f65b23; border-radius:4px; }
            QLabel#epochDictationText { color:%3; font-size:12px; font-weight:520; }
            QPushButton#epochDictationStop { color:%3; background:%4; border:0; border-radius:7px; padding:4px 10px; font-size:12px; font-weight:540; }
            QPushButton#epochDictationStop:hover { background:%5; }
        )CSS")
                .arg(c.surface.name(), c.edge.name(QColor::HexArgb), c.text.name(),
                    c.control.name(QColor::HexArgb), c.pressed.name(QColor::HexArgb)));

        auto* row = new QHBoxLayout(frame);
        row->setContentsMargins(12, 8, 9, 8);
        row->setSpacing(8);

        auto* dot = new QLabel(frame);
        dot->setObjectName(QStringLiteral("epochDictationDot"));
        dot->setFixedSize(8, 8);
        row->addWidget(dot);

        m_label = new QLabel(QStringLiteral("Listening…"), frame);
        m_label->setObjectName(QStringLiteral("epochDictationText"));
        m_label->setTextFormat(Qt::PlainText);
        row->addWidget(m_label);

        auto* stop = new QPushButton(QStringLiteral("Stop"), frame);
        stop->setObjectName(QStringLiteral("epochDictationStop"));
        stop->setFocusPolicy(Qt::NoFocus);
        stop->setCursor(Qt::PointingHandCursor);
        QObject::connect(stop, &QPushButton::clicked, this, [this] { commit_and_stop(); });
        row->addWidget(stop);

        m_indicator = frame;
        position_indicator();
        view.add_floating_surface(*frame);
        frame->show();
        frame->raise();
    }

    void update_indicator_text(String const& transcript)
    {
        if (!m_label)
            return;
        auto qtext = qstring_from_ak_string(transcript).simplified();
        if (qtext.isEmpty())
            m_label->setText(QStringLiteral("Listening…"));
        else
            m_label->setText(m_label->fontMetrics().elidedText(qtext, Qt::ElideLeft, 220));
        position_indicator();
    }

    void position_indicator()
    {
        if (!m_indicator || !m_view)
            return;
        m_indicator->adjustSize();
        int max_w = qMax(140, m_view->width() - 24);
        int w = qMin(m_indicator->sizeHint().width(), max_w);
        int h = m_indicator->sizeHint().height();
        m_indicator->resize(w, h);
        m_indicator->move(qMax(12, (m_view->width() - w) / 2), qMax(12, m_view->height() - h - 22));
    }

    void hide_indicator()
    {
        if (m_indicator) {
            if (m_view)
                m_view->remove_floating_surface(*m_indicator);
            m_indicator->hide();
            m_indicator->setParent(nullptr);
            m_indicator->deleteLater();
            m_indicator.clear();
        }
        m_label.clear();
    }

    void install_watchers()
    {
        remove_watchers();
        m_watchers = new QObject(this);
        if (qApp)
            qApp->installEventFilter(this);
        if (m_view) {
            QObject::connect(m_view, &QObject::destroyed, m_watchers, [this] { cancel(); });
            QObject::connect(m_view, &WebContentView::crash_overlay_changed, m_watchers, [this] { cancel(); });
        }
        if (m_tab) {
            QObject::connect(m_tab, &Tab::loading_changed, m_watchers, [this] { cancel(); });
            QObject::connect(m_tab, &Tab::url_changed, m_watchers, [this] { cancel(); });
            QObject::connect(m_tab, &Tab::capture_in_use_changed, m_watchers, [this] { cancel(); });
        }
        if (m_window) {
            QObject::connect(&m_window->tab_widget(), &TabWidget::current_tab_changed, m_watchers, [this] { cancel(); });
        }
    }

    void remove_watchers()
    {
        if (qApp)
            qApp->removeEventFilter(this);
        if (m_watchers) {
            m_watchers->deleteLater();
            m_watchers.clear();
        }
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (m_listening && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Escape && key->modifiers() == Qt::NoModifier) {
                auto* widget = qobject_cast<QWidget*>(watched);
                if (!m_window || (widget && widget->window() == m_window)) {
                    event->accept();
                    if (event->type() == QEvent::KeyPress)
                        cancel();
                    return true;
                }
            }
        }
        if (m_listening && watched == m_view && event->type() == QEvent::Resize)
            position_indicator();
        return QObject::eventFilter(watched, event);
    }

    bool m_checking { false };
    bool m_listening { false };
    u64 m_generation { 0 };
    u32 m_silence_ms { 2000 };
    QTimer m_silence;
    OwnPtr<Epoch::SpeechRecogniser> m_recogniser;
    String m_transcript;
    QPointer<WebContentView> m_view;
    QPointer<BrowserWindow> m_window;
    QPointer<Tab> m_tab;
    URL::URL m_url;
    pid_t m_pid { 0 };
    QPointer<QFrame> m_indicator;
    QPointer<QLabel> m_label;
    QPointer<QObject> m_watchers;
};

}

void toggle_epoch_dictation(WebContentView& view)
{
    DictationController::the().toggle(view);
}

void stop_epoch_dictation(WebContentView* only_for)
{
    DictationController::the().stop(only_for);
}

void install_epoch_dictation_shortcut(BrowserWindow& window)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return;
    if (window.findChild<QShortcut*>(QStringLiteral("epochDictateShortcut"), Qt::FindDirectChildrenOnly))
        return;
    auto* key = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L), &window);
    key->setObjectName(QStringLiteral("epochDictateShortcut"));
    QObject::connect(key, &QShortcut::activated, &window, [&window] {
        if (window.current_tab())
            toggle_epoch_dictation(window.view());
    });
}

bool epoch_dictation_active()
{
    return DictationController::the().active();
}

}
