/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Choice.h>
#include <Epoch/Epoch.h>
#include <Epoch/Profiles/Profiles.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

#include <QCheckBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

namespace Ladybird::Profiles {

namespace {

enum Role {
    Identifier = Qt::UserRole,
    Current,
    Startup,
    Hidden,
};

// The popup remains keyboard navigable and exposes row names through Qt's
// standard list accessibility bridge. Only the avatar and badges are custom.
class ProfileRow final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const&) const override
    {
        return { 300, 58 };
    }

    void paint(QPainter* painter, QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        auto const& palette = Theme::panel();
        auto rect = option.rect.adjusted(0, 2, -3, -2);
        auto selected = option.state.testFlag(QStyle::State_Selected);
        auto hovered = option.state.testFlag(QStyle::State_MouseOver);
        if (selected || hovered) {
            painter->setBrush(selected ? palette.pressed : palette.control);
            painter->setPen(selected ? QPen(palette.edge, 1) : QPen(Qt::NoPen));
            painter->drawRoundedRect(rect.adjusted(1, 1, -1, -1), 11, 11);
        }
        auto icon = index.data(Qt::DecorationRole).value<QIcon>();
        icon.paint(painter, QRect(rect.left() + 12, rect.center().y() - 17, 36, 36));
        auto font = option.font;
        font.setPixelSize(12);
        font.setWeight(QFont::Medium);
        painter->setFont(font);
        auto label = index.data(Hidden).toBool() ? QString("Hidden")
            : index.data(Current).toBool()       ? QString("In use")
                                                 : QString {};
        auto end = rect.right() - 14;
        if (!label.isEmpty()) {
            auto width = painter->fontMetrics().horizontalAdvance(label) + 20;
            auto badge = QRect(end - width, rect.center().y() - 11, width, 24);
            painter->setPen(Qt::NoPen);
            painter->setBrush(palette.surface);
            painter->drawRoundedRect(badge, 12, 12);
            painter->setPen(index.data(Hidden).toBool() ? palette.muted : palette.link);
            painter->drawText(badge, Qt::AlignCenter, label);
            end = badge.left() - 9;
        }
        auto name_area = QRect(rect.left() + 61, rect.top(), qMax(1, end - rect.left() - 61), rect.height());
        auto startup = index.data(Startup).toBool();
        font.setWeight(QFont::DemiBold);
        font.setPixelSize(14);
        painter->setFont(font);
        painter->setPen(palette.text);
        painter->drawText(name_area.translated(0, startup ? -8 : 0), Qt::AlignLeft | Qt::AlignVCenter,
            painter->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, name_area.width()));
        if (startup) {
            font.setWeight(QFont::Normal);
            font.setPixelSize(12);
            painter->setFont(font);
            painter->setPen(palette.muted);
            painter->drawText(name_area.translated(0, 10), Qt::AlignLeft | Qt::AlignVCenter, "Opens at startup");
        }
        painter->restore();
    }
};

class ColorButton final : public QToolButton {
public:
    ColorButton(QColor color, QWidget* parent)
        : QToolButton(parent)
        , m_color(color)
    {
        setFixedSize(38, 38);
        setCheckable(true);
        setAutoExclusive(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto const& palette = Theme::panel();
        if (isChecked() || hasFocus() || underMouse()) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(isChecked() ? palette.text : palette.muted, isChecked() ? 1.8 : 1));
            painter.drawEllipse(QRectF(1.5, 1.5, 35, 35));
        }
        painter.setPen(QPen(QColor(31, 28, 24, 44), 1));
        painter.setBrush(m_color);
        painter.drawEllipse(QRectF(5.5, 5.5, 27, 27));
        if (isChecked()) {
            painter.setPen(QPen(QColor(38, 32, 28), 2, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(QPointF(13.5, 19), QPointF(17.5, 23));
            painter.drawLine(QPointF(17.5, 23), QPointF(24.5, 15));
        }
    }

    QColor m_color;
};

class Manager final : public QDialog {
public:
    Manager(BrowserWindow& window, JsonObject list)
        : QDialog(&window)
        , m_window(window)
        , m_list(AK::move(list))
    {
        setObjectName("epochProfiles");
        setWindowTitle("Profiles");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowModality(Qt::WindowModal);
        setFixedWidth(454);
        auto const& c = Theme::panel();
        auto solid = Theme::is_dark() ? QColor(20, 23, 30) : QColor(255, 255, 255);
        setStyleSheet(QStringLiteral(R"CSS(
            QDialog { background: %1 }
            QLabel { color:%2; background:transparent; font-size:13px }
            QLabel[quiet=true] { color:%3; font-size:12px }
            QLabel#epochProfileHeading { font-size:23px; letter-spacing:-.5px; font-weight:630 }
            QLabel#epochProfileError { color:%7 }
            QListWidget { outline:none; background:transparent; border:none; padding:0 }
            QLineEdit,QComboBox,QPushButton { color:%2; padding:7px 11px; border:1px solid %5; border-radius:9px; background:%6; min-height:18px; font-size:13px; }
            QComboBox { padding-right:29px }
            QComboBox::drop-down { width:27px; border:none }
            QComboBox::down-arrow { image:none }
            QComboBox QAbstractItemView { color:%2; background:%1; selection-color:%8; selection-background-color:%4; }
            QLineEdit:focus,QComboBox:focus,QPushButton:focus { border-color:%4 }
            QPushButton:hover,QComboBox:hover { background:%9 }
            QPushButton[primary=true] { color:%8; background:%4; border-color:%4; font-weight:600; padding:7px 15px }
            QPushButton[flat=true] { background:transparent; color:%3; border-color:transparent; padding:6px 3px }
            QPushButton[flat=true]:hover,QPushButton[flat=true]:focus { color:%4 }
            QPushButton:disabled { background:%6; color:%3; border-color:%5 }
        )CSS")
                .arg(c.surface.name(), c.text.name(), c.muted.name(), c.link.name(), c.edge.name(QColor::HexArgb), c.control.name(QColor::HexArgb), c.warning.name(), solid.name(), c.pressed.name(QColor::HexArgb)));

        auto* body = new QVBoxLayout(this);
        body->setContentsMargins(23, 21, 23, 21);
        body->setSpacing(13);
        auto* head = new QHBoxLayout;
        m_title = label("Profiles");
        m_title->setObjectName("epochProfileHeading");
        m_add = button("New profile", "epochProfileNew");
        head->addWidget(m_title, 1);
        head->addWidget(m_add);
        body->addLayout(head);
        m_hint = label({}, true);
        m_hint->setWordWrap(true);
        body->addWidget(m_hint);

        m_select = new QWidget(this);
        auto* options = new QVBoxLayout(m_select);
        options->setContentsMargins(0, 0, 0, 0);
        options->setSpacing(12);
        m_search = new QLineEdit(m_select);
        m_search->setObjectName("epochProfileSearch");
        m_search->setClearButtonEnabled(true);
        m_search->setAccessibleName("Find a profile");
        m_search->setPlaceholderText("Find a profile");
        m_search->setMaxLength(32);
        options->addWidget(m_search);
        m_rows = new QListWidget(m_select);
        m_rows->setObjectName("epochProfileRows");
        m_rows->setAccessibleName("Profiles");
        m_rows->setItemDelegate(new ProfileRow(m_rows));
        m_rows->setMouseTracking(true);
        m_rows->setSelectionMode(QAbstractItemView::SingleSelection);
        m_rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_rows->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        options->addWidget(m_rows);
        m_empty = label("No matching profiles.", true);
        options->addWidget(m_empty);
        auto* startup = new QHBoxLayout;
        startup->addWidget(label("At startup"));
        startup->addStretch();
        m_startup = new EpochChoice(m_select);
        m_startup->setObjectName("epochProfileStartup");
        m_startup->setAccessibleName("Open at startup");
        m_startup->setFixedWidth(213);
        m_startup->setToolTip("Applies to a normal launch without a link. Private and temporary launches stay separate.");
        startup->addWidget(m_startup);
        options->addLayout(startup);
        body->addWidget(m_select);
        build_editor(body);

        m_error = label({});
        m_error->setObjectName("epochProfileError");
        m_error->setWordWrap(true);
        m_error->hide();
        body->addWidget(m_error);
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(9);
        m_hidden = button("Show hidden", "epochProfileHidden");
        m_hidden->setFlat(true);
        m_hide = button("Hide profile", "epochProfileHide");
        m_hide->setFlat(true);
        m_edit = button("Edit", "epochProfileEdit");
        m_cancel = button("Cancel", "epochProfileCancel");
        m_submit = button("Open", "epochProfileSubmit");
        m_submit->setProperty("primary", true);
        buttons->addWidget(m_hidden);
        buttons->addWidget(m_hide);
        buttons->addStretch();
        buttons->addWidget(m_edit);
        buttons->addWidget(m_cancel);
        buttons->addWidget(m_submit);
        body->addLayout(buttons);

        connect(m_search, &QLineEdit::textChanged, this, [this] { rebuild(); });
        connect(m_rows, &QListWidget::currentRowChanged, this, [this] { availability(); });
        connect(m_rows, &QListWidget::itemActivated, this, [this] { submit(); });
        connect(m_add, &QPushButton::clicked, this, [this] { editor({}); });
        connect(m_edit, &QPushButton::clicked, this, [this] { editor(selected()); });
        connect(m_cancel, &QPushButton::clicked, this, [this] { if (editing()) browse(); else reject(); });
        connect(m_submit, &QPushButton::clicked, this, [this] { submit(); });
        connect(m_hidden, &QPushButton::clicked, this, [this] { m_show_hidden=!m_show_hidden; m_search->clear(); browse(); });
        connect(m_hide, &QPushButton::clicked, this, [this] { change_visibility(m_editing, true); });
        connect(m_startup, &QComboBox::activated, this, [this](int) {
            auto id = m_startup->currentData().toString();
            if (id == text(m_list, "startup"sv))
                return;
            if (apply("profiles:prefer"sv, params(id)))
                rebuild();
            else
                m_startup->setCurrentIndex(m_startup->findData(text(m_list, "startup"sv)));
        });
        auto query = text(m_list, "query"sv);
        if (!query.isEmpty())
            m_search->setText(query);
        if (m_list.has_string("draft"sv) && m_list.get_bool("full"sv) != true)
            editor({}, text(m_list, "draft"sv));
        else
            browse();
    }

private:
    QLabel* label(QString const& title, bool quiet = false)
    {
        auto* result = new QLabel(this);
        result->setProperty("quiet", quiet);
        result->setTextFormat(Qt::PlainText);
        result->setText(title);
        return result;
    }

    QPushButton* button(QString const& title, QString const& id)
    {
        auto* result = new QPushButton(title, this);
        result->setObjectName(id);
        result->setAutoDefault(false);
        result->setCursor(Qt::PointingHandCursor);
        return result;
    }

    void build_editor(QVBoxLayout* body)
    {
        m_editor = new QWidget(this);
        auto* fields = new QVBoxLayout(m_editor);
        fields->setContentsMargins(0, 6, 0, 6);
        fields->setSpacing(10);
        auto* name = new QHBoxLayout;
        name->setSpacing(14);
        m_avatar = label({});
        m_avatar->setFixedSize(52, 52);
        name->addWidget(m_avatar);
        m_name = new QLineEdit(m_editor);
        m_name->setObjectName("epochProfileName");
        m_name->setAccessibleName("Profile name");
        m_name->setMaxLength(32);
        m_name->setPlaceholderText("Profile name");
        name->addWidget(m_name, 1);
        fields->addLayout(name);
        fields->addWidget(label("Color", true));
        auto* colors = new QHBoxLayout;
        colors->setSpacing(8);
        int index = 0;
        QStringList names { "Orange", "Blue", "Green", "Purple", "Gold", "Coral", "Stone" };
        for (auto const& value : m_list.get_array("colors"sv)->values()) {
            auto hex = qstring_from_ak_string(value.as_string());
            auto* color = new ColorButton(QColor(hex), m_editor);
            color->setObjectName(QString("epochProfileColor%1").arg(index));
            color->setProperty("color", hex);
            color->setToolTip(names.value(index, hex));
            color->setAccessibleName(color->toolTip());
            colors->addWidget(color);
            connect(color, &QToolButton::clicked, this, [this, hex] {
                m_color = hex;
                preview();
            });
            ++index;
        }
        colors->addStretch();
        fields->addLayout(colors);
        m_open = new QCheckBox("Open in a new window after creating", m_editor);
        m_open->setStyleSheet(QString("color:%1;font-size:13px").arg(Theme::panel().text.name()));
        m_open->setObjectName("epochProfileOpenAfter");
        m_open->setChecked(true);
        fields->addWidget(m_open);
        m_info = label({}, true);
        m_info->setWordWrap(true);
        fields->addWidget(m_info);
        body->addWidget(m_editor);
        connect(m_name, &QLineEdit::textChanged, this, [this] {
            preview();
            availability();
        });
    }

    void preview()
    {
        JsonObject request;
        request.set("name"sv, ak_string_from_qstring(m_name->text()));
        auto value = Epoch::answer("profiles:initials"sv, AK::move(request));
        auto initials = value.has_value() && value->is_string() ? qstring_from_ak_string(value->as_string()) : QString {};
        m_avatar->setPixmap(medallion(m_color, initials, 52).pixmap(QSize(52, 52), devicePixelRatioF()));
    }

    bool editing() const { return !m_editor->isHidden(); }

    QString selected() const
    {
        auto* row = m_rows->currentItem();
        return row ? row->data(Identifier).toString() : QString {};
    }

    void browse(QString const& choose = {})
    {
        m_error->hide();
        m_editor->hide();
        m_select->show();
        m_title->setText(m_show_hidden ? "Hidden profiles" : "Profiles");
        m_hint->setText(m_show_hidden ? "Restore a profile to bring it back to the switcher." : "Each profile keeps its own sign-ins, history, notes and settings.");
        m_add->setVisible(!m_show_hidden && m_list.get_bool("full"sv) != true);
        m_cancel->setText("Close");
        m_hide->hide();
        m_edit->setVisible(!m_show_hidden);
        rebuild(choose);
        if (!m_search->isHidden() && !m_search->text().isEmpty())
            m_search->setFocus();
        else
            m_rows->setFocus();
    }

    void rebuild(QString const& choose = {})
    {
        auto previous = choose.isEmpty() ? selected() : choose;
        auto initial = text(m_list, "startup"sv);
        auto filter = m_search->text().trimmed();
        auto const& items = *m_list.get_array("items"sv);
        int hidden = 0;
        int target = -1;
        m_rows->clear();
        m_startup->clear();
        m_startup->addItem("Last used profile", "recent");
        for (auto const& raw : items.values()) {
            auto const& item = raw.as_object();
            auto id = text(item, "id"sv);
            auto title = text(item, "name"sv);
            bool excluded = item.get_bool("hidden"sv) == true;
            bool current = item.get_bool("current"sv) == true;
            if (excluded)
                ++hidden;
            else
                m_startup->addItem(title, id);
            if (m_show_hidden != excluded || !title.contains(filter, Qt::CaseInsensitive))
                continue;
            auto* row = new QListWidgetItem(medallion(text(item, "color"sv), text(item, "initials"sv), 36), title, m_rows);
            row->setData(Identifier, id);
            row->setData(Current, current);
            row->setData(Startup, initial == id);
            row->setData(Hidden, excluded);
            row->setData(Qt::AccessibleDescriptionRole, current ? "In use" : initial == id ? "Opens at startup"
                    : excluded                                                             ? "Hidden"
                                                                                           : "");
            if (id == previous || (target < 0 && current))
                target = m_rows->row(row);
        }
        m_startup->setCurrentIndex(m_startup->findData(initial));
        m_rows->setVisible(m_rows->count() > 0);
        m_rows->setFixedHeight(qBound(1, m_rows->count(), 5) * 58);
        m_rows->setCurrentRow(m_rows->count() ? qMax(0, target) : -1);
        m_empty->setVisible(!m_rows->count());
        m_search->setVisible(items.size() > 5 || !m_search->text().isEmpty() || m_search->hasFocus());
        m_hidden->setText(m_show_hidden ? "Back to profiles" : QString("Hidden (%1)").arg(hidden));
        m_hidden->setVisible(hidden > 0 || m_show_hidden);
        availability();
        fit();
    }

    void editor(QString const& id, QString const& draft = {})
    {
        auto creating = id.isEmpty();
        QString name = draft;
        m_color = text(m_list, "nextColor"sv);
        for (auto const& raw : m_list.get_array("items"sv)->values()) {
            auto const& item = raw.as_object();
            if (text(item, "id"sv) == id) {
                name = text(item, "name"sv);
                m_color = text(item, "color"sv);
                break;
            }
        }
        m_editing = id;
        m_select->hide();
        m_error->hide();
        m_editor->show();
        m_add->hide();
        m_edit->hide();
        m_hidden->hide();
        auto can_hide = !creating && id != text(m_list, "current"sv) && id != text(m_list, "primary"sv);
        m_hide->setVisible(can_hide);
        m_title->setText(creating ? "New profile" : "Edit profile");
        m_hint->setText(creating ? "Start with an empty library and a separate browsing session." : "Change the name and color. Your files stay in place.");
        m_info->setText(creating ? "The name and color appear in the switcher. Tabs, site data and Chat keys stay separate."
                : can_hide       ? "Hiding removes this profile from the switcher. Its windows stay open and you can restore it later."
                                 : "Your Dock badge updates the next time this profile opens.");
        m_open->setVisible(creating);
        m_cancel->setText("Cancel");
        m_name->setText(name);
        for (auto* swatch : m_editor->findChildren<QToolButton*>()) {
            if (swatch->property("color").toString() == m_color)
                swatch->setChecked(true);
        }
        preview();
        availability();
        fit();
        m_name->setFocus();
        m_name->selectAll();
    }

    void availability()
    {
        if (editing()) {
            m_submit->setEnabled(!m_name->text().trimmed().isEmpty());
            m_submit->setText(m_editing.isEmpty() ? "Create" : "Save");
        } else {
            auto current = selected();
            m_submit->setEnabled(!current.isEmpty());
            bool active = current == text(m_list, "current"sv);
            m_submit->setText(m_show_hidden ? "Restore" : active ? "Done"
                                                                 : "Open");
            m_cancel->setVisible(!active || m_show_hidden);
            m_edit->setEnabled(!current.isEmpty());
        }
        if (editing())
            m_cancel->show();
    }

    void fit()
    {
        layout()->activate();
        auto height = qMax(layout()->totalMinimumSize().height(), layout()->totalHeightForWidth(width()));
        resize(width(), height);
    }

    void fail(QString const& message)
    {
        m_error->setText(message.isEmpty() ? "Couldn’t update profiles." : message);
        m_error->show();
        fit();
    }

    JsonObject params(QString const& id) const
    {
        JsonObject data;
        data.set("revision"sv, *m_list.get_string("revision"sv));
        if (!id.isEmpty())
            data.set("id"sv, ak_string_from_qstring(id));
        return data;
    }

    bool apply(StringView method, JsonObject data)
    {
        auto updated = Epoch::answer(method, AK::move(data));
        if (!updated.has_value() || !updated->is_object() || !updated->as_object().has_array("items"sv)) {
            fail(updated.has_value() && updated->is_object() ? text(updated->as_object(), "message"sv) : QString {});
            return false;
        }
        m_list = updated->as_object();
        refresh_buttons(m_list);
        m_error->hide();
        return true;
    }

    void change_visibility(QString id, bool hide)
    {
        if (id.isEmpty() || !apply(hide ? "profiles:hide"sv : "profiles:restore"sv, params(id)))
            return;
        m_search->clear();
        m_show_hidden = false;
        browse(hide ? QString {} : id);
    }

    void open_target(QString const& id)
    {
        auto target = Epoch::answer("profiles:open"sv, params(id));
        if (!target.has_value() || !target->is_object() || !target->as_object().has_string("open"sv)) {
            fail(target.has_value() && target->is_object() ? text(target->as_object(), "message"sv) : QString {});
            return;
        }
        if (launch(m_window, target->as_object()))
            accept();
        else
            fail("Couldn’t open this profile. Choose it again to retry.");
    }

    void submit()
    {
        if (!isVisible() || !m_submit->isEnabled())
            return;
        if (editing()) {
            bool creating = m_editing.isEmpty();
            auto data = params(m_editing);
            data.set("name"sv, ak_string_from_qstring(m_name->text()));
            data.set("color"sv, ak_string_from_qstring(m_color));
            if (!apply(creating ? "profiles:create"sv : "profiles:save"sv, AK::move(data)))
                return;
            auto id = creating ? text(m_list, "created"sv) : m_editing;
            m_search->clear();
            browse(id);
            if (creating && m_open->isChecked())
                open_target(id);
        } else if (m_show_hidden) {
            change_visibility(selected(), false);
        } else {
            open_target(selected());
        }
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape && editing()) {
            browse();
            return;
        }
        if (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return) {
            submit();
            return;
        }
        QDialog::keyPressEvent(event);
    }

    BrowserWindow& m_window;
    JsonObject m_list;
    QString m_editing;
    QString m_color;
    bool m_show_hidden { false };
    QWidget* m_select;
    QWidget* m_editor;
    QLabel* m_title;
    QLabel* m_hint;
    QLabel* m_empty;
    QLabel* m_avatar;
    QLabel* m_error;
    QLabel* m_info;
    QListWidget* m_rows;
    QLineEdit* m_search;
    QLineEdit* m_name;
    QCheckBox* m_open;
    EpochChoice* m_startup;
    QPushButton* m_add;
    QPushButton* m_edit;
    QPushButton* m_hide;
    QPushButton* m_hidden;
    QPushButton* m_cancel;
    QPushButton* m_submit;
};

}

void show_manager(BrowserWindow& window, JsonObject list)
{
    auto* dialog = new Manager(window, AK::move(list));
    dialog->open();
}

}
