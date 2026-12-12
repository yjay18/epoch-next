/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Paper/Document.h>
#include <Dot/Paper/Paper.h>

#include <LibGfx/ShareableBitmap.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStyleOptionComboBox>
#include <QVBoxLayout>

namespace Ladybird::Paper {

class Choice final : public QComboBox {
private:
    void paintEvent(QPaintEvent* event) override
    {
        QComboBox::paintEvent(event);
        // The themed field removes the system dropdown indicator.
        QStyleOptionComboBox option;
        initStyleOption(&option);
        auto arrow = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, this);
        QPainter painter(this);
        create_chrome_icon(ChromeIcon::ChevronDown, palette()).paint(&painter, arrow, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
    }
};

class Sheet final : public QWidget {
public:
    explicit Sheet(Document const& document)
        : m_document(document)
    {
        setObjectName("dotPaperSheet");
        setAccessibleName("Page preview");
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void display(int index, int available, bool zoom)
    {
        m_index = index;
        auto paper = m_document.size();
        auto height_needed = zoom && paper.width() > 0 ? qRound((available - 56) * static_cast<double>(paper.height()) / paper.width()) + 48 : 0;
        setMinimumHeight(height_needed);
        update();
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        auto colors = Theme::panel();
        p.fillRect(rect(), Theme::is_dark() ? colors.page.darker(110) : colors.control.darker(104));
        if (m_index < 0 || m_index >= m_document.count()) {
            p.setPen(colors.muted);
            p.drawText(rect(), Qt::AlignCenter, "Preview unavailable");
            return;
        }
        auto paper = m_document.size();
        auto area = rect().adjusted(24, 21, -24, -23);
        auto size = paper.scaled(area.size(), Qt::KeepAspectRatio);
        auto sheet = QRect(QPoint(), size);
        sheet.moveCenter(area.center());
        for (auto i = 9; i > 0; --i)
            p.fillRect(sheet.adjusted(-i, -i + 2, i, i + 2), QColor(15, 20, 33, i < 3 ? 9 : 2));
        p.translate(sheet.topLeft());
        p.scale(static_cast<double>(size.width()) / paper.width(), static_cast<double>(size.height()) / paper.height());
        m_document.paint(p, m_index);
    }

    Document const& m_document;
    int m_index { 0 };
};

class Preview final : public QDialog {
public:
    Preview(BrowserWindow& window, WebContentView& view, JsonObject const& data, bool prefer_print)
        : QDialog(&window)
        , m_source(&view)
        , m_url(view.url())
        , m_pid(view.web_content_pid())
        , m_document(data)
    {
        setWindowTitle("Print preview");
        setObjectName("dotPaperPreview");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowModality(Qt::WindowModal);
        setMinimumSize(686, 540);
        resize(qBound(700, window.width() - 70, 1024), qBound(570, window.height() - 58, 800));
        auto colors = Theme::panel();
        auto accent = colors.link;
        auto foreground = Theme::is_dark() ? QColor(20, 23, 30) : QColor(255, 255, 255);
        setStyleSheet(QStringLiteral(R"CSS(
            QDialog#dotPaperPreview, QWidget#dotPaperSettings, QWidget#dotPaperTools { background:%1; }
            QLabel { color:%2; background:transparent; font-size:13px; }
            QLabel[field=true] { color:%3; font-weight:550; font-size:12px; }
            QLabel#dotPaperHeading { font-size:22px; font-weight:650; letter-spacing:-0.5px; }
            QLabel#dotPaperOrigin { color:%4; font-weight:600; }
            QLabel#dotPaperPage { color:%3; }
            QLabel#dotPaperStatus { color:%8; font-size:12px; }
            QComboBox,QPushButton { color:%2; padding:6px 11px; border:1px solid %5; border-radius:8px; background:%6; min-height:18px; font-size:13px; }
            QComboBox::drop-down { width:26px; border:none; }
            QComboBox::down-arrow { image:none; }
            QComboBox QAbstractItemView { color:%2; background:%1; selection-color:%9; selection-background-color:%4; }
            QComboBox:focus,QPushButton:focus { border-color:%4; }
            QComboBox:hover,QPushButton:hover { background:%7; }
            QComboBox:disabled { color:%3; background:transparent; }
            QPushButton:disabled { color:%3; background:transparent; border-color:transparent; }
            QPushButton[primary=true] { color:%9; background:%4; border-color:%4; font-weight:600; }
            QPushButton[primary=true]:disabled { background:%6; color:%3; border-color:%5; }
            QCheckBox { color:%2; spacing:6px; font-size:13px; }
        )CSS").arg(colors.surface.name(), colors.text.name(), colors.muted.name(), accent.name(), colors.edge.name(QColor::HexArgb), colors.control.name(QColor::HexArgb), colors.pressed.name(QColor::HexArgb), colors.warning.name(), foreground.name()));

        auto* body = new QHBoxLayout(this);
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(0);
        auto* left = new QVBoxLayout;
        left->setSpacing(0);
        m_area = new QScrollArea;
        m_area->setFrameShape(QFrame::NoFrame);
        m_area->setWidgetResizable(true);
        m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_area->setMinimumWidth(280);
        m_sheet = new Sheet(m_document);
        m_area->setWidget(m_sheet);
        left->addWidget(m_area, 1);
        auto* tools = new QWidget;
        tools->setObjectName("dotPaperTools");
        auto* navigation = new QHBoxLayout(tools);
        navigation->setContentsMargins(15, 10, 15, 10);
        navigation->setSpacing(9);
        auto button = [](QString text, char const* name) {
            auto* result = new QPushButton(text);
            result->setObjectName(name);
            result->setAutoDefault(false);
            result->setCursor(Qt::PointingHandCursor);
            return result;
        };
        m_previous = button("‹", "dotPaperPrevious");
        m_next = button("›", "dotPaperNext");
        m_previous->setAccessibleName("Previous page");
        m_next->setAccessibleName("Next page");
        for (auto* arrow : { m_previous, m_next }) {
            arrow->setFixedWidth(36);
            arrow->setStyleSheet("font-size:20px; padding:2px 6px;");
        }
        m_page = new QLabel;
        m_page->setObjectName("dotPaperPage");
        navigation->addWidget(m_previous);
        navigation->addWidget(m_page);
        navigation->addWidget(m_next);
        navigation->addStretch();
        m_zoom = button("Fit width", "dotPaperZoom");
        m_zoom->setCheckable(true);
        navigation->addWidget(m_zoom);
        left->addWidget(tools);
        body->addLayout(left, 1);
        auto* settings = new QWidget;
        settings->setObjectName("dotPaperSettings");
        settings->setFixedWidth(267);
        body->addWidget(settings);
        auto* fields = new QVBoxLayout(settings);
        fields->setContentsMargins(21, 22, 21, 19);
        fields->setSpacing(7);
        auto* heading = new QLabel("Print preview");
        heading->setObjectName("dotPaperHeading");
        auto* origin = new QLabel;
        origin->setObjectName("dotPaperOrigin");
        origin->setTextFormat(Qt::PlainText);
        origin->setText(origin->fontMetrics().elidedText(m_document.source, Qt::ElideMiddle, 220));
        fields->addWidget(heading);
        fields->addWidget(origin);
        fields->addSpacing(11);
        auto combo = [&](QString const& name, char const* key, QStringList const& values) {
            auto* box = new Choice;
            box->setObjectName(key);
            box->setAccessibleName(name);
            box->addItems(values);
            auto* label = new QLabel(name);
            label->setProperty("field", true);
            label->setBuddy(box);
            fields->addWidget(label);
            fields->addWidget(box);
            fields->addSpacing(4);
            return box;
        };
        if (m_document.web && m_document.has_text()) {
            m_content = combo("Content", "dotPaperContent", { "Article text", "Full page image" });
        }
        m_size = combo("Paper size", "dotPaperSize", { "A4", "US Letter" });
        m_orientation = combo("Orientation", "dotPaperOrientation", { "Portrait", "Landscape" });
        if (m_document.drawing && m_document.image.width() > m_document.image.height())
            m_orientation->setCurrentIndex(1);
        if (m_document.has_text()) {
            m_font = combo("Text size", "dotPaperText", { "Small", "Standard", "Large" });
            m_font->setCurrentIndex(1);
        }
        m_footer = new QCheckBox("Title and page numbers");
        m_footer->setChecked(!m_document.drawing);
        m_footer->setObjectName("dotPaperFooter");
        fields->addWidget(m_footer);
        if (m_document.has_marks) {
            m_marks = new QCheckBox("Show highlights");
            m_marks->setObjectName("dotPaperMarks");
            m_marks->setChecked(true);
            fields->addWidget(m_marks);
            connect(m_marks, &QCheckBox::toggled, this, [this] { rebuild(); });
        }
        m_status = new QLabel;
        m_status->setObjectName("dotPaperStatus");
        m_status->setWordWrap(true);
        m_status->setTextFormat(Qt::PlainText);
        fields->addWidget(m_status);
        fields->addStretch();
        m_save = button("Save as PDF…", "dotPaperSave");
        m_print = button("Print…", "dotPaperPrint");
        auto* cancel = button("Cancel", "dotPaperCancel");
        auto* primary = prefer_print ? m_print : m_save;
        auto* secondary = prefer_print ? m_save : m_print;
#if !defined(AK_OS_MACOS)
        m_print->hide();
        primary = m_save;
        secondary = m_print;
#endif
        primary->setProperty("primary", true);
        primary->setDefault(true);
        fields->addWidget(primary);
        auto* others = new QHBoxLayout;
        others->addWidget(cancel, 1);
        others->addWidget(secondary, 1);
        fields->addLayout(others);
        for (auto* control : { m_size, m_font, m_orientation, m_content }) {
            if (control)
                connect(control, &QComboBox::currentIndexChanged, this, [this] { rebuild(); });
        }
        connect(m_footer, &QCheckBox::toggled, this, [this] { rebuild(); });
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_save, &QPushButton::clicked, this, [this] { save(); });
        connect(m_print, &QPushButton::clicked, this, [this] { print(); });
        connect(m_previous, &QPushButton::clicked, this, [this] { turn(-1); });
        connect(m_next, &QPushButton::clicked, this, [this] { turn(1); });
        connect(m_zoom, &QPushButton::toggled, this, [this](bool full) {
            m_zoom->setText(full ? "Fit page" : "Fit width");
            refresh();
        });
        new QShortcut(QKeySequence(Qt::Key_PageDown), this, [this] { turn(1); });
        new QShortcut(QKeySequence(Qt::Key_PageUp), this, [this] { turn(-1); });
        connect(window.current_tab(), &Tab::url_changed, this, [this] { if (!current()) reject(); });
        connect(window.current_tab(), &Tab::loading_changed, this, [this] { if (!current()) reject(); });
        connect(&window.tab_widget(), &TabWidget::current_tab_changed, this, [this] { if (!current()) reject(); });
        connect(&view, &QObject::destroyed, this, &QDialog::reject);
        rebuild();
    }

    QByteArray pdf() const { return m_ok && current() ? m_document.pdf() : QByteArray {}; }

private:
    bool current() const
    {
        if (!m_source || m_source->url() != m_url || m_source->web_content_pid() != m_pid || m_source->is_loading())
            return false;
        auto* window = qobject_cast<BrowserWindow*>(parentWidget());
        return window && window->current_tab() && &window->view() == m_source;
    }


    bool use_image() const
    {
        return !m_document.has_text() || (m_content && m_content->currentIndex() == 1);
    }

    void fetch_image()
    {
        if (m_pending || !current())
            return;
        m_pending = true;
        m_source->take_dot_document([guard = QPointer<Preview>(this)](Optional<Gfx::ShareableBitmap> frame) {
            if (!guard)
                return;
            guard->m_pending = false;
            if (!guard->current()) {
                guard->reject();
                return;
            }
            if (frame.has_value() && frame->is_valid()) {
                guard->m_surface = frame.release_value();
                auto const* bitmap = guard->m_surface.bitmap();
                // QImage borrows the shared pixels. Keep the surface alive until
                // the document closes. Do not copy the full page into Qt.
                guard->m_document.image = QImage(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), bitmap->pitch(), QImage::Format_ARGB32_Premultiplied);
            }
            guard->m_failed = guard->m_document.image.isNull();
            guard->rebuild();
        });
    }

    void rebuild()
    {
        if (!current()) {
            reject();
            return;
        }
        m_ok = false;
        m_status->clear();
        bool image = use_image();
        if (m_font)
            m_font->setEnabled(!image);
        if (m_marks)
            m_marks->setEnabled(!image);
        m_document.footer = m_footer->isChecked();
        if (image && m_document.image.isNull()) {
            if (!m_document.web)
                m_status->setText("This drawing is too large to preview. Try a smaller selection.");
            else if (m_failed)
                m_status->setText(m_content ? "This page image is unavailable. Switch to article text or reduce page zoom." : "This image is unavailable. Reduce page zoom and try again.");
            else {
                m_status->setText("Preparing page image…");
                fetch_image();
            }
        } else {
            if (!image)
                m_failed = false;
            int text_size = m_font ? 20 + 3 * m_font->currentIndex() : 23;
            m_ok = m_document.layout(image, m_size->currentIndex() == 1, m_orientation->currentIndex() == 1, text_size, m_marks && m_marks->isChecked());
            if (!m_ok)
                m_status->setText("This document is too long for the preview.");
            else if (!image && m_document.partial)
                m_status->setText("Only part of this article was available. Review the last page before saving.");
            else if (!image && m_document.omitted)
                m_status->setText(m_document.omitted == 1 ? "One image was omitted." : QString("%1 images were omitted.").arg(m_document.omitted));
        }
        m_save->setEnabled(m_ok);
        m_print->setEnabled(m_ok);
        m_zoom->setEnabled(m_ok);
        m_index = qBound(0, m_index, qMax(0, m_document.count() - 1));
        refresh();
    }

    void refresh()
    {
        auto count = m_ok ? m_document.count() : 0;
        m_previous->setEnabled(m_index > 0 && m_ok);
        m_next->setEnabled(m_index + 1 < count);
        m_page->setText(count ? QString("%1 of %2").arg(m_index + 1).arg(count) : QStringLiteral("—"));
        m_sheet->display(m_ok ? m_index : -1, m_area->width(), m_zoom->isChecked());
        m_area->verticalScrollBar()->setValue(0);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QDialog::resizeEvent(event);
        if (m_zoom && m_area)
            refresh();
    }

    void turn(int by)
    {
        if (m_ok && m_index + by >= 0 && m_index + by < m_document.count()) {
            m_index += by;
            refresh();
        }
    }

    void save()
    {
        if (!m_ok || !current())
            return;
        auto* picker = new QFileDialog(this, "Save PDF", m_document.filename, "PDF document (*.pdf)");
        if (QGuiApplication::platformName() == "offscreen")
            picker->setOption(QFileDialog::DontUseNativeDialog);
        picker->setObjectName("dotPaperFile");
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setAcceptMode(QFileDialog::AcceptSave);
        picker->setDefaultSuffix("pdf");
        picker->setWindowModality(Qt::WindowModal);
        connect(picker, &QFileDialog::fileSelected, this, [this](QString const& path) {
            if (!current() || !m_ok)
                return;
            auto bytes = pdf();
            auto destination = ak_string_from_qstring(path);
            if (bytes.isEmpty() || !Dot::save_pdf(destination, { reinterpret_cast<u8 const*>(bytes.constData()), static_cast<size_t>(bytes.size()) })) {
                m_status->setText("Could not save this PDF. Choose another filename or folder.");
                return;
            }
            accept();
        });
        picker->open();
    }

    void print()
    {
#if defined(AK_OS_MACOS)
        if (!current() || !m_ok)
            return;
        if (!print_pdf(*this, pdf()))
            m_status->setText("Printing is unavailable. You can still save a PDF.");
#endif
    }

    QPointer<WebContentView> m_source;
    URL::URL m_url;
    pid_t m_pid;
    Gfx::ShareableBitmap m_surface;
    Document m_document;
    bool m_ok { false };
    bool m_pending { false };
    bool m_failed { false };
    int m_index { 0 };
    QScrollArea* m_area { nullptr };
    Sheet* m_sheet { nullptr };
    QComboBox* m_content { nullptr };
    QComboBox* m_orientation { nullptr };
    QComboBox* m_size { nullptr };
    QComboBox* m_font { nullptr };
    QCheckBox* m_marks { nullptr };
    QCheckBox* m_footer { nullptr };
    QLabel* m_page { nullptr };
    QLabel* m_status { nullptr };
    QPushButton* m_previous { nullptr };
    QPushButton* m_next { nullptr };
    QPushButton* m_zoom { nullptr };
    QPushButton* m_print { nullptr };
    QPushButton* m_save { nullptr };
};

void preview(WebContentView& view, JsonObject plan, bool prefer_print)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return;
    auto* dialog = new Preview(*window, view, plan, prefer_print);
    dialog->open();
}

QByteArray make_pdf(QDialog& dialog)
{
    if (dialog.objectName() != "dotPaperPreview")
        return {};
    return static_cast<Preview&>(dialog).pdf();
}

}
