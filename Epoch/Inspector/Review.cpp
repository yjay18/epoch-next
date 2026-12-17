/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Epoch.h>
#include <Epoch/FrameTheme.h>
#include <Epoch/Inspector/Read.h>
#include <Epoch/Watch/Source.h>
#include <LibURL/Parser.h>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#ifdef AK_OS_MACOS
namespace Ladybird::TextLens {

namespace {

// The crop is already detached from the page snapshot. Keep the mapping
// in device pixels, independent of display scale and dialog resizing.
class Crop final : public QWidget {
public:
    Crop(QImage image, QPlainTextEdit& text, QWidget* parent)
        : QWidget(parent)
        , m_image(AK::move(image))
        , m_text(text)
    {
        setObjectName("textCrop");
        setAccessibleName("Selected image. Click a line to select its text.");
        setMinimumHeight(96);
        setMouseTracking(true);
        connect(&text, &QPlainTextEdit::cursorPositionChanged, this, [this] { update(); });
        connect(&text, &QPlainTextEdit::selectionChanged, this, [this] { update(); });
        connect(&text, &QPlainTextEdit::textChanged, this, [this] {
            m_boxes.clear();
            unsetCursor();
            update();
        });
    }

    QImage const& image() const { return m_image; }

    void mark(JsonArray const& boxes)
    {
        for (auto const& item : boxes.values()) {
            auto const& box = item.as_object();
            auto rect = box.get_array("rect"sv);
            if (!rect.has_value() || rect->size() != 4)
                continue;
            auto at = [&](int i) { return rect->at(i).get_double_with_precision_loss().value_or(0.); };
            m_boxes.append({ { at(0), at(1), at(2), at(3) }, box.get_integer<int>("start"sv).value_or(0), box.get_integer<int>("length"sv).value_or(0), box.get_bool("review"sv).value_or(false) });
        }
        update();
    }

private:
    struct Box {
        QRectF rect;
        int start;
        int length;
        bool check;
    };

    QRectF frame() const
    {
        auto size = QSizeF(m_image.size()).scaled(width() - 24., height() - 24., Qt::KeepAspectRatio);
        return { QPointF((width() - size.width()) / 2., (height() - size.height()) / 2.), size };
    }

    QRectF mapped(Box const& box) const
    {
        auto image = frame();
        auto scale = image.width() / m_image.width();
        return QRectF(image.topLeft() + box.rect.topLeft() * scale, box.rect.size() * scale).adjusted(-3, -2, 3, 2);
    }

    Box const* hit(QPointF point) const
    {
        for (auto const& box : m_boxes)
            if (mapped(box).contains(point))
                return &box;
        return nullptr;
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        setCursor(hit(event->position()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        auto* box = hit(event->position());
        if (!box || event->button() != Qt::LeftButton)
            return;
        auto cursor = m_text.textCursor();
        cursor.setPosition(box->start);
        cursor.setPosition(box->start + box->length, QTextCursor::KeepAnchor);
        m_text.setTextCursor(cursor);
        m_text.setFocus(Qt::MouseFocusReason);
        m_text.ensureCursorVisible();
        event->accept();
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::panel().page);
        p.drawRoundedRect(rect(), 12, 12);
        p.drawImage(frame(), m_image);
        auto cursor = m_text.textCursor();
        for (auto const& box : m_boxes) {
            bool active = cursor.selectionStart() < box.start + box.length && cursor.selectionEnd() >= box.start;
            QColor ink = box.check ? QColor("#d97b1a") : QColor("#09867e");
            p.setPen(QPen(ink, active ? 2 : 1));
            ink.setAlpha(active ? 45 : 15);
            p.setBrush(ink);
            p.drawRoundedRect(mapped(box), 4, 4);
        }
    }

    QImage m_image;
    QPlainTextEdit& m_text;
    Vector<Box> m_boxes;
};

class Review final : public QDialog {
public:
    Review(WebContentView& view, JsonObject source, QImage image)
        : QDialog(&view)
        , m_view(&view)
        , m_url(view.url())
        , m_pid(view.web_content_pid())
        , m_source(AK::move(source))
    {
        setObjectName("epochTextLens");
        setWindowTitle("Text lens");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowModality(Qt::WindowModal);
        auto const& c = Theme::panel();
        setStyleSheet(QStringLiteral(R"CSS(
          QDialog#epochTextLens { background:%1; }
          QLabel, QPlainTextEdit, QPushButton { font-size:13px; color:%2; }
          QLabel#lensHeading { font-size:21px; font-weight:650; }
          QLabel#lensHint { color:%3; font-size:12px; }
          QLabel#lensLocal { color:%3; font-size:12px; background:%7; border-radius:8px; padding:5px 9px; }
          QPlainTextEdit { background:%4; padding:9px; border:1px solid %5; border-radius:9px; font-size:15px; }
          QPlainTextEdit:focus { border-color:%6; }
          QPushButton { background:%7; min-height:18px; padding:8px 13px; border-radius:8px; border:0; }
          QPushButton:hover, QPushButton:focus { background:%8; }
          QPushButton#copyLens { color:white; background:%6; font-weight:600; }
          QPushButton:disabled, QPushButton#copyLens:disabled {background:%7; color:%3;}
        )CSS")
                .arg(c.surface.name(), c.text.name(), c.muted.name(), c.page.name(), c.edge.name(QColor::HexArgb),
                    Theme::accent_fill().name(), c.control.name(QColor::HexArgb), c.pressed.name(QColor::HexArgb)));
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(21, 20, 21, 18);
        layout->setSpacing(13);
        auto* header = new QHBoxLayout;
        auto* title = new QLabel("Text lens", this);
        title->setObjectName("lensHeading");
        header->addWidget(title, 1);
        auto* local = new QLabel("On this Mac", this);
        local->setObjectName("lensLocal");
        header->addWidget(local);
        layout->addLayout(header);
        m_text = new QPlainTextEdit(this);
        m_text->setObjectName("readText");
        m_text->setAccessibleName("Review and edit text");
        m_text->setPlaceholderText("Reading the selection…");
        m_text->setReadOnly(true);
        m_text->setMinimumHeight(100);
        m_crop = new Crop(AK::move(image), *m_text, this);
        layout->addWidget(m_crop, 5);
        m_hint = new QLabel("The image stays on this Mac.", this);
        m_hint->setObjectName("lensHint");
        m_hint->setWordWrap(true);
        layout->addWidget(m_hint);
        layout->addWidget(m_text, 4);
        auto* buttons = new QHBoxLayout;
        auto* close = new QPushButton("Cancel", this);
        auto* note = new QPushButton("Save to Notes", this);
        auto* copy = new QPushButton("Copy text", this);
        note->setObjectName("noteLens");
        copy->setObjectName("copyLens");
        buttons->addWidget(close);
        buttons->addStretch();
        buttons->addWidget(note);
        buttons->addWidget(copy);
        layout->addLayout(buttons);
        for (auto* button : { close, note, copy })
            button->setAutoDefault(false);
        note->setEnabled(false);
        copy->setEnabled(false);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(copy, &QPushButton::clicked, this, [this] {
            if (current()) {
                QApplication::clipboard()->setText(m_text->toPlainText());
                accept();
            }
        });
        connect(note, &QPushButton::clicked, this, [this] { save(); });
        connect(m_text, &QPlainTextEdit::textChanged, this, [this, copy, note] {
            auto text = m_text->toPlainText();
            auto present = !text.trimmed().isEmpty();
            bool fits = text.toUtf8().size() <= 24 * 1024;
            copy->setEnabled(present);
            note->setEnabled(present && fits);
            if (!m_text->isReadOnly())
                m_hint->setText(fits ? "Edited text   ·   Only the text below will be copied or saved." : "Shorten the text to 24 KB to save it in Notes.");
        });
        auto* tab = qobject_cast<BrowserWindow*>(view.window())->current_tab();
        connect(tab, &Tab::url_changed, this, &QDialog::reject);
        connect(tab, &Tab::loading_changed, this, &QDialog::reject);
        connect(&view, &WebContentView::crash_overlay_changed, this, &QDialog::reject);
        view.installEventFilter(this);
        connect(this, &QDialog::finished, this, [this] { stop(); });
        resize(574, 542);
    }

    ~Review() override { stop(); }

    void start()
    {
        open();
        m_reading = true;
        m_cancel = scan(m_crop->image(), [self = QPointer<Review>(this)](JsonArray parts, bool partial, bool success) {
            if (self && self->m_reading && self->current())
                self->received(AK::move(parts), partial, success);
        });
        QTimer::singleShot(20000, this, [this] {
            if (!m_reading)
                return;
            stop();
            fail("Reading took too long. Try a smaller area.");
        });
    }

private:
    bool current() const
    {
        return isVisible() && m_view && m_view->url() == m_url && m_view->web_content_pid() == m_pid && Watch::source(*m_view, true).has_value();
    }

    void stop()
    {
        m_reading = false;
        if (m_cancel) {
            m_cancel();
            m_cancel = {};
        }
    }

    bool eventFilter(QObject* object, QEvent* e) override
    {
        if (object == m_view && e->type() == QEvent::Hide)
            reject();
        return QDialog::eventFilter(object, e);
    }

    void fail(QString const& message)
    {
        m_text->setPlaceholderText(message);
        m_hint->setText("Close this window to try another selection.");
    }

    void received(JsonArray parts, bool partial, bool success)
    {
        m_reading = false;
        m_cancel = {};
        if (!success)
            return fail("macOS couldn’t read this selection.");
        JsonObject query;
        query.set("source"sv, m_source);
        query.set("parts"sv, AK::move(parts));
        query.set("width"sv, m_crop->image().width());
        query.set("height"sv, m_crop->image().height());
        query.set("partial"sv, partial);
        auto reply = Epoch::answer("inspect:read"sv, AK::move(query));
        if (!reply.has_value() || !reply->is_object())
            return fail("Try a smaller selection with clearer text.");
        auto const& data = reply->as_object();
        auto text = data.get_string("text"sv);
        auto boxes = data.get_array("boxes"sv);
        if (!text.has_value() || text->is_empty() || !boxes.has_value())
            return fail("No text found. Try a larger selection.");
        m_text->setPlainText(qstring_from_ak_string(*text));
        m_text->setPlaceholderText("Edit the text before saving");
        m_crop->mark(*boxes);
        m_text->setReadOnly(false);
        m_text->setFocus(Qt::OtherFocusReason);
        if (data.get_bool("partial"sv) == true)
            m_hint->setText("Only part of this selection fit. Check the last line before saving.");
        else if (data.get_integer<int>("uncertain"sv).value_or(0) > 0)
            m_hint->setText("Check the amber boxes. Click a box to select its text.");
        else
            m_hint->setText("Click a box to select its text. You can edit the result below.");
    }

    void save()
    {
        if (!current() || m_text->isReadOnly())
            return;
        JsonObject query;
        query.set("source"sv, m_source);
        query.set("text"sv, ak_string_from_qstring(m_text->toPlainText()));
        auto reply = Epoch::answer("inspect:saveText"sv, AK::move(query));
        if (reply.has_value() && reply->is_object()) {
            if (auto id = reply->as_object().get_string("id"sv); id.has_value()) {
                auto url = URL::Parser::basic_parse(MUST(String::formatted("about:notes?id={}", *id)));
                if (url.has_value()) {
                    auto* host = qobject_cast<BrowserWindow*>(m_view->window());
                    accept();
                    host->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
                    return;
                }
            }
        }
        m_hint->setText("Couldn’t save this text. Check the length and any invisible characters.");
    }

    QPointer<WebContentView> m_view;
    URL::URL m_url;
    pid_t m_pid;
    JsonObject m_source;
    QPlainTextEdit* m_text {};
    Crop* m_crop {};
    QLabel* m_hint {};
    Function<void()> m_cancel;
    bool m_reading { false };
};

}

void review(WebContentView& view, JsonObject source, QImage image)
{
    (new Review(view, AK::move(source), AK::move(image)))->start();
}

}
#endif
