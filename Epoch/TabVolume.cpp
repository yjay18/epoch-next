/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/TabVolume.h>
#include <LibWebCommon/HTML/MuteState.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

namespace Ladybird {

u8 epoch_tab_volume(Tab const& tab)
{
    auto level = tab.property("epochVolume");
    return level.isValid() ? level.toUInt() : 100;
}

static void send_level(Tab& tab, u8 percent)
{
    if (tab.is_loaded()) {
        if (auto* hub = HubConnection::the_if_connected())
            hub->async_epoch_set_volume(tab.view().view_id(), percent);
    }
}

bool epoch_tab_muted(Tab const& tab)
{
    return tab.is_loaded() ? tab.view().page_mute_state() == Web::HTML::MuteState::Muted : tab.property("epochDeferredMute").toBool();
}

void set_epoch_tab_muted(Tab& tab, bool muted)
{
    if (!tab.is_loaded()) {
        tab.setProperty("epochDeferredMute", muted ? QVariant(true) : QVariant {});
        return;
    }
    if (epoch_tab_muted(tab) != muted)
        tab.view().toggle_page_mute_state();
}

void restore_epoch_tab_volume(Tab& tab)
{
    if (tab.property("epochDeferredMute").toBool()) {
        tab.setProperty("epochDeferredMute", {});
        set_epoch_tab_muted(tab, true);
    }
    if (auto percent = epoch_tab_volume(tab); percent != 100)
        send_level(tab, percent);
}

void set_epoch_tab_volume(Tab& tab, u8 percent)
{
    if (percent > 100 || epoch_tab_volume(tab) == percent)
        return;
    tab.setProperty("epochVolume", percent == 100 ? QVariant {} : QVariant(static_cast<int>(percent)));
    send_level(tab, percent);
    if (auto* slider = tab.findChild<QSlider*>("epochVolumeSlider"))
        slider->setValue(percent);
}

void show_epoch_volume(Tab& tab)
{
    if (auto* existing = tab.findChild<QDialog*>("epochVolumeDialog"); existing && existing->isVisible()) {
        existing->raise();
        existing->activateWindow();
        return;
    }

    auto* dialog = new QDialog(&tab);
    dialog->setObjectName("epochVolumeDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Tab volume");
    dialog->setFixedWidth(360);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(13);
    auto* row = new QHBoxLayout;
    auto* heading = new QLabel("Tab volume", dialog);
    heading->setStyleSheet("font-weight:600; font-size:17px");
    auto* amount = new QLabel(dialog);
    amount->setStyleSheet("font-weight:600; font-size:21px");
    row->addWidget(heading);
    row->addStretch();
    row->addWidget(amount);
    layout->addLayout(row);
    auto* site = new QLabel(dialog);
    site->setTextFormat(Qt::PlainText);
    site->setText(site->fontMetrics().elidedText(tab.title().simplified(), Qt::ElideRight, 310));
    layout->addWidget(site);
    auto* slider = new QSlider(Qt::Horizontal, dialog);
    slider->setObjectName("epochVolumeSlider");
    slider->setAccessibleName("Tab volume in percent");
    slider->setRange(0, 100);
    slider->setPageStep(10);
    slider->setValue(epoch_tab_volume(tab));
    slider->setMinimumHeight(26);
    slider->setStyleSheet(
        "QSlider::groove:horizontal{border-radius:3px;height:6px;background:rgba(127,127,127,60)}"
        "QSlider::sub-page:horizontal{background:#e2653a;border-radius:3px}"
        "QSlider::handle:horizontal{width:16px;margin:-6px 0;border-radius:9px;background:#fff;border:1px solid #98948d}"
        "QSlider:focus::handle:horizontal{border:1px solid #de5125}");
    auto update = [&tab, amount](int percent) {
        set_epoch_tab_volume(tab, static_cast<u8>(percent));
        amount->setText(QString::number(percent) + "%");
    };
    QObject::connect(slider, &QSlider::valueChanged, dialog, update);
    update(slider->value());
    layout->addWidget(slider);
    if (tab.is_loaded() && tab.view().page_mute_state() == Web::HTML::MuteState::Muted)
        layout->addWidget(new QLabel("This tab stays muted until you unmute it.", dialog));
    auto* actions = new QHBoxLayout;
    auto* reset = new QPushButton("Reset to 100%", dialog);
    reset->setAutoDefault(false);
    auto* done = new QPushButton("Done", dialog);
    done->setDefault(true);
    actions->addWidget(reset);
    actions->addStretch();
    actions->addWidget(done);
    layout->addLayout(actions);
    QObject::connect(reset, &QPushButton::clicked, slider, [slider] { slider->setValue(100); });
    QObject::connect(done, &QPushButton::clicked, dialog, &QDialog::accept);
    slider->setFocus();
    dialog->show();
}

void add_epoch_volume_action(QMenu& menu, Tab& tab)
{
    auto* action = menu.addAction("Tab Volume…");
    QObject::connect(action, &QAction::triggered, &tab, [&tab] { show_epoch_volume(tab); });
    QObject::connect(&menu, &QMenu::aboutToShow, &tab, [&tab, action] {
        action->setText(QString("Tab Volume   %1%…").arg(epoch_tab_volume(tab)));
    });
}

}
