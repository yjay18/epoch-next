/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/FrameTheme.h>
#include <Epoch/Inspector/Read.h>
#include <Epoch/Watch/Source.h>
#include <LibCore/Promise.h>
#include <LibWebView/ContextMenuRequest.h>
#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <UI/Qt/Menu.h>

namespace Ladybird::TextLens {

namespace {

struct Target {
    QPointer<WebContentView> view;
    URL::URL url;
    pid_t pid;
    QSize size;
    double density;
    double zoom;

    explicit Target(WebContentView& v)
        : view(&v)
        , url(v.url())
        , pid(v.web_content_pid())
        , size(v.size())
        , density(v.device_pixel_ratio())
        , zoom(v.zoom_level())
    {
    }

    bool current() const
    {
        return view && view->url() == url && view->web_content_pid() == pid && view->size() == size
            && view->device_pixel_ratio() == density && view->zoom_level() == zoom && Watch::source(*view, true).has_value();
    }
};

using Reply = Function<void(WebContentView&, JsonObject source, JsonObject result)>;

void query(Target target, StringView kind, QPoint css, Reply then)
{
    if (!target.current())
        return;
    JsonObject request;
    request.set("kind"sv, kind);
    request.set("x"sv, css.x());
    request.set("y"sv, css.y());
    auto command = MUST(String::formatted("type:{}", request.serialized()));
    auto* timer = new QTimer(target.view);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, target] {
        timer->deleteLater();
        if (target.current())
            show_epoch_notice(*target.view, "The page took too long to check");
    });
    timer->start(3500);
    // Drop the reply if the renderer, address, selection scale or tab changed.
    // The Hub also checks the actual document on either side of the request.
    target.view->request_epoch_page_tool(AK::move(command))->when_resolved([target, timer = QPointer<QTimer>(timer), font = kind == "font"sv, then = AK::move(then)](String const& raw) {
        if (!timer || !timer->isActive())
            return;
        timer->stop();
        timer->deleteLater();
        if (!target.current())
            return;
        auto& view = *target.view;
        auto parsed = JsonValue::from_string(raw);
        if (parsed.is_error() || !parsed.value().is_object() || !parsed.value().as_object().has_object("document"sv))
            return show_epoch_notice(view, font ? "Right-click directly on a letter in regular page text" : "Choose an image or a page without sensitive fields");
        auto& result = parsed.value().as_object();
        auto source = Watch::source(view, true).release_value();
        source.set("capture"sv, false);
        source.set("document"sv, *result.get_object("document"sv));
        result.remove("document"sv);
        auto allowed = Epoch::answer("inspect:page"sv, source);
        if (!allowed.has_value() || !allowed->is_object() || !allowed->as_object().has_string("host"sv))
            return show_epoch_notice(view, "This page can’t be inspected");
        then(view, AK::move(source), AK::move(result));
    });
}

void type_card(WebContentView& view, JsonObject source, JsonObject report)
{
    report.set("source"sv, AK::move(source));
    auto type = Epoch::answer("inspect:type"sv, AK::move(report));
    if (!type.has_value() || !type->is_object() || !type->as_object().has_string("css"sv))
        return show_epoch_notice(view, "Couldn’t identify a font here");
    auto field = [&](StringView key) {
        return qstring_from_ak_string(type->as_object().get_string(key).value_or(String {}));
    };
    QApplication::clipboard()->setText(field("css"sv));
    if (view.width() < 350 || view.height() < 132)
        return show_epoch_notice(view, field("name"sv) + "  ·  Font copied");
    auto dismiss = [&view](QWidget* card) {
        card->hide();
        view.remove_floating_surface(*card);
        card->deleteLater();
    };
    if (auto* old = view.findChild<QFrame*>("epochTypeface"))
        dismiss(old);
    auto* card = new QFrame(&view);
    card->setObjectName("epochTypeface");
    auto const& c = Theme::panel();
    card->setStyleSheet(QStringLiteral(R"CSS(
      QFrame#epochTypeface { background:%1; border:1px solid %2; border-radius:14px; }
      QLabel { color:%3; font-size:12px; }
      QLabel#faceName { font-size:17px; font-weight:650; }
      QLabel#faceDetails { color:%4; }
      QLabel#faceSample { color:white; background:%5; border-radius:10px; }
      QPushButton { color:%3; font-size:12px; background:%6; padding:8px 10px; border:0; border-radius:8px; }
      QPushButton:hover { background:%7; }
    )CSS")
            .arg(c.surface.name(), c.edge.name(QColor::HexArgb), c.text.name(), c.muted.name(),
                Theme::accent_fill().name(), c.control.name(QColor::HexArgb), c.pressed.name(QColor::HexArgb)));
    auto* row = new QHBoxLayout(card);
    row->setContentsMargins(15, 14, 15, 14);
    row->setSpacing(13);
    auto* sample = new QLabel("Aa", card);
    sample->setObjectName("faceSample");
    sample->setAlignment(Qt::AlignCenter);
    sample->setFixedSize(52, 52);
    QFont font(field("name"sv));
    font.setPixelSize(27);
    sample->setFont(font);
    sample->setStyleSheet("font-size:27px;");
    row->addWidget(sample);
    auto* lines = new QVBoxLayout;
    lines->setSpacing(3);
    auto* name = new QLabel(card);
    name->setObjectName("faceName");
    name->setTextFormat(Qt::PlainText);
    auto width = qMin(460, view.width() - 24);
    name->ensurePolished();
    name->setText(name->fontMetrics().elidedText(field("name"sv), Qt::ElideRight, width - 229));
    name->setToolTip(field("name"sv));
    lines->addWidget(name);
    auto* detail = new QLabel(field("detail"sv), card);
    detail->setObjectName("faceDetails");
    lines->addWidget(detail);
    lines->addWidget(new QLabel("Font copied   ·   " + field("color"sv), card));
    row->addLayout(lines, 1);
    auto* style = new QPushButton("Copy style", card);
    style->setObjectName("copyTypeStyle");
    style->setToolTip("Copy font, letter spacing and text color");
    row->addWidget(style);
    card->resize(width, card->sizeHint().height());
    card->move((view.width() - card->width()) / 2, view.height() - card->height() - 24);
    auto finish = [card, dismiss] {
        if (card->isVisible())
            dismiss(card);
    };
    QObject::connect(style, &QPushButton::clicked, card, [card, style, text = field("styles"sv), target = Target(view), finish] {
        if (!target.current() || !card->isVisible())
            return finish();
        QApplication::clipboard()->setText(text);
        style->setText("Copied");
        QTimer::singleShot(850, card, finish);
    });
    auto* tab = qobject_cast<BrowserWindow*>(view.window())->current_tab();
    QObject::connect(tab, &Tab::loading_changed, card, finish);
    QObject::connect(tab, &Tab::url_changed, card, finish);
    QTimer::singleShot(7500, card, [card, dismiss] { dismiss(card); });
    view.add_floating_surface(*card);
    card->show();
    card->raise();
}

#ifdef AK_OS_MACOS
void image_selection(WebContentView& view, JsonObject source, JsonObject report)
{
    auto bounds = report.get_object("bounds"sv);
    if (!bounds.has_value())
        return;
    auto scale = view.zoom_level() * view.device_pixel_ratio();
    auto edge = [&](StringView key) {
        return qBound(-1000000, bounds->get_integer<int>(key).value_or(0), 1000000) * scale;
    };
    auto image = QRectF(edge("x"sv), edge("y"sv), edge("w"sv), edge("h"sv)).toAlignedRect();
    QRect frame(0, 0, qRound(view.width() * view.device_pixel_ratio()), qRound(view.height() * view.device_pixel_ratio()));
    auto visible = image.intersected(frame);
    if (visible.isEmpty())
        return show_epoch_notice(view, "Scroll the image into view first");
    overlay(view, AK::move(source), visible);
}
#endif

}

void add_menu(QMenu& menu, WebView::ContextMenuRequest const& request)
{
    auto* view = qobject_cast<WebContentView*>(menu.parentWidget());
    if (!view || request.is_editable || !Watch::source(*view, true).has_value())
        return;
    auto target = Target(*view);
    auto scale = target.density * target.zoom;
    QPoint point(qFloor(request.widget_position.x() / scale), qFloor(request.widget_position.y() / scale));
    if (request.kind == WebView::ContextMenuKind::Page || request.kind == WebView::ContextMenuKind::Link) {
        menu.addSeparator();
        add_menu_action(menu, "Identify font"sv, [target, point] { query(target, "font"sv, point, type_card); });
    }
#ifdef AK_OS_MACOS
    if (request.kind == WebView::ContextMenuKind::Image) {
        menu.addSeparator();
        add_menu_action(menu, "Read text from image"sv, [target, point] { query(target, "image"sv, point, image_selection); });
    }
#endif
}

void begin(WebContentView& view)
{
#ifdef AK_OS_MACOS
    if (!Watch::source(view, true).has_value() || view.width() < 260 || view.height() < 160)
        return show_epoch_notice(view, "Choose a regular web tab to read text");
    query(Target(view), "area"sv, {}, [](WebContentView& view, JsonObject source, JsonObject) {
        overlay(view, AK::move(source), {});
    });
#else
    show_epoch_notice(view, "Text recognition is available on macOS");
#endif
}

void recognize(WebContentView& view, JsonObject source, QImage image)
{
#ifdef AK_OS_MACOS
    auto document = source.get_object("document"sv);
    if (!document.has_value() || image.isNull())
        return;
    auto id = document->get_integer<u64>("doc"sv);
    // Re-check the document and sensitive fields after a potentially long drag.
    query(Target(view), "area"sv, {}, [id, image = AK::move(image)](WebContentView& view, JsonObject fresh, JsonObject) mutable {
        auto updated = fresh.get_object("document"sv);
        if (!id.has_value() || !updated.has_value() || updated->get_integer<u64>("doc"sv) != id)
            return show_epoch_notice(view, "The page changed. Select the text again.");
        review(view, AK::move(fresh), AK::move(image));
    });
#else
    (void)view;
    (void)source;
    (void)image;
#endif
}

}
