/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Presentation.h>
#include <Epoch/Profiles/Profiles.h>
#include <Epoch/Profiles/Routing.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QDialog>
#include <QPainter>
#include <QProcess>
#include <QToolButton>

namespace Ladybird {

void bind_epoch_profiles(StringView identifier, bool temporary)
{
    if (temporary)
        return;
    auto data = Epoch::profile_defaults();
    data.set("identifier"sv, MUST(String::from_utf8(identifier)));
    (void)Epoch::answer("profiles:bind"sv, move(data));
}

namespace Profiles {

QString text(JsonObject const& data, StringView key)
{
    return qstring_from_ak_string(data.get_string(key).value_or(String {}));
}

QIcon medallion(QString const& color, QString const& initials, int size)
{
    QIcon result;
    for (auto scale : ICON_DEVICE_PIXEL_RATIOS) {
        QPixmap pixmap(size * scale, size * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        QRectF circle(.5, .5, size - 1, size - 1);
        painter.setBrush(QColor(color));
        painter.setPen(QPen(QColor(32, 24, 21, 33), 1));
        painter.drawEllipse(circle);
        painter.setPen(QColor(35, 29, 27));
        auto font = painter.font();
        font.setPixelSize(qRound(size * (initials.size() > 1 ? .39 : .46)));
        font.setWeight(QFont::DemiBold);
        painter.setFont(font);
        painter.drawText(circle, Qt::AlignCenter, initials);
        painter.end();
        result.addPixmap(pixmap);
    }
    return result;
}

static void update_button(QToolButton& button, JsonObject const& data)
{
    auto items = data.get_array("items"sv);
    if (!items.has_value())
        return;
    for (auto const& row : items->values()) {
        auto const& item = row.as_object();
        if (item.get_bool("current"sv) != true)
            continue;
        auto name = text(item,"name"sv);
        auto color = text(item,"color"sv);
        if (button.property("profileName").toString() == name && button.property("profileColor").toString() == color)
            return;
        button.setProperty("profileName", name);
        button.setProperty("profileColor", color);
        button.setIcon(medallion(color, text(item,"initials"sv), 24));
        button.setToolTip(QString("Profiles · ") + name.toHtmlEscaped());
        button.setAccessibleName("Switch profiles, currently " + name);
        return;
    }
}

void refresh_buttons(JsonObject const& data)
{
    for (auto* object : QApplication::topLevelWidgets()) {
        if (auto* owner = qobject_cast<BrowserWindow*>(object); owner && owner->is_private() == WebView::IsPrivate::No) {
            if (auto* button = owner->findChild<QToolButton*>("epochProfileBadge"))
                update_button(*button, data);
        }
    }
}

class Badge final : public QToolButton {
public:
    Badge(QWidget* parent, JsonObject const& data)
        : QToolButton(parent)
    {
        setObjectName("epochProfileBadge");
        setFixedSize(30, 30);
        setIconSize(QSize(24, 24));
        setAutoRaise(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setStyleSheet("QToolButton#epochProfileBadge{border:none;background:transparent;padding:0;border-radius:15px;}QToolButton#epochProfileBadge:hover,QToolButton#epochProfileBadge:focus{background:rgba(127,127,127,0.22);}");
        update_button(*this,data);
        connect(this, &QToolButton::clicked, this, [this] {
            auto* host = qobject_cast<BrowserWindow*>(window());
            if (host && host->current_tab())
                manage_epoch_profiles(host->view(),"/profiles"sv);
        });
    }

private:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::WindowActivate) {
            auto* host = qobject_cast<BrowserWindow*>(window());
            if (host && host->is_private() == WebView::IsPrivate::No && !epoch_presenting(*host)) {
                if (auto updated = Epoch::answer("profiles:activated"sv); updated.has_value() && updated->is_object())
                    update_button(*this,updated->as_object());
            }
        }
        return QToolButton::event(event);
    }
};

QStringList arguments(JsonObject const& plan)
{
    auto id = plan.get_string("open"sv);
    if (plan.get_bool("ok"sv) != true || plan.get_bool("current"sv) != false || !id.has_value() || !WebView::Profile::is_valid_name(*id) || id->starts_with('-'))
        return {};
    return { "--profile", qstring_from_ak_string(*id) };
}

bool launch(BrowserWindow& window, JsonObject const& plan)
{
    if (window.is_private() == WebView::IsPrivate::Yes || epoch_presenting(window) || !window.current_tab())
        return false;
    if (plan.get_bool("current"sv) == true)
        return true;
    auto args = arguments(plan);
    if (args.isEmpty() || QGuiApplication::platformName() == "offscreen")
        return false;
    // The existing Hub handles an already running identity. Nothing from
    // the originating tab, command line or search box is carried over.
    return QProcess::startDetached(QCoreApplication::applicationFilePath(), args);
}

}

QToolButton* create_epoch_profile_button(QWidget& parent)
{
    auto result = Epoch::answer("profiles:list"sv);
    if (!result.has_value() || !result->is_object() || !result->as_object().has_array("items"sv))
        return nullptr;
    return new Profiles::Badge(&parent,result->as_object());
}

void manage_epoch_profiles(WebContentView& view, StringView input)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || view.is_private() == WebView::IsPrivate::Yes || !window->current_tab() || &window->view() != &view || epoch_presenting(*window))
        return;
    if (auto* existing=window->findChild<QDialog*>("epochProfiles"); existing && existing->isVisible()) {
        existing->raise();
        existing->activateWindow();
        return;
    }
    JsonObject request;
    request.set("input"sv, String::from_utf8_with_replacement_character(input));
    auto result = Epoch::answer("profiles:manage"sv, move(request));
    if (!result.has_value() || !result->is_object())
        return;
    auto const& plan = result->as_object();
    if (plan.has_string("open"sv)) {
        if (!Profiles::launch(*window, plan))
            show_epoch_notice(view, "Couldn’t open this profile");
        else if (plan.get_bool("current"sv) == true)
            show_epoch_notice(view, "You’re already in this profile");
    } else if (plan.has_array("items"sv)) {
        Profiles::show_manager(*window, plan);
    } else {
        show_epoch_notice(view, Profiles::text(plan,"message"sv));
    }
}

}
