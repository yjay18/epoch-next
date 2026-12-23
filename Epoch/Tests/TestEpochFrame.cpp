/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/ScopeGuard.h>
#include <Epoch/FrameTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/ChromeLayout.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/LadybirdButton.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

namespace {

class EmptySuggestionProvider final : public WebView::OmniboxSuggestionProvider {
public:
    AK_ALLOC_WITH_KMALLOC;

    virtual void query(WebView::AutocompleteQueryID query_id, String, size_t) override
    {
        on_suggestions(query_id, {}, WebView::AutocompleteResultKind::Final);
    }

    virtual void cancel() override { }
};

struct FrameHarness {
    QWidget window;
    QWidget* tab_strip { nullptr };
    Ladybird::LadybirdButton* menu_button { nullptr };
    QToolButton* all_tabs_button { nullptr };
    Ladybird::TabBar* tab_bar { nullptr };
    QToolButton* new_tab_button { nullptr };
    QWidget* toolbar_container { nullptr };
    QWidget* nav_toolbar { nullptr };
    QToolButton* back_button { nullptr };
    QToolButton* forward_button { nullptr };
    QToolButton* reload_button { nullptr };
    Ladybird::LocationEdit* location_edit { nullptr };
    QWidget* page_surface { nullptr };

    FrameHarness(WebView::Settings& settings, int width = 1280, int height = 800)
    {
        auto* root = new QVBoxLayout(&window);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(0);

        auto palette = Ladybird::Theme::chrome_palette(window);

        tab_strip = new QWidget(&window);
        tab_strip->setObjectName("LadybirdTabStrip");
        tab_strip->setFixedHeight(Epoch::FrameMetrics::TAB_STRIP_HEIGHT);
        tab_strip->setStyleSheet(Ladybird::ChromeStyle::tab_widget_style_sheet(palette));

        auto* strip_layout = new QHBoxLayout(tab_strip);
        strip_layout->setContentsMargins(Ladybird::NATIVE_MACOS_WINDOW_CONTROLS_INSET, 0, 12, 0);
        strip_layout->setSpacing(0);

        // macOS traffic-lights room (drawn as subtle offscreen placeholder dots so geometry matches the real window).
        auto* lights = new QWidget(tab_strip);
        lights->setFixedSize(Ladybird::NATIVE_MACOS_WINDOW_CONTROLS_WIDTH + 12, Epoch::FrameMetrics::TAB_STRIP_HEIGHT);
        strip_layout->addWidget(lights);

        menu_button = new Ladybird::LadybirdButton(WebView::IsPrivate::No, tab_strip);
        strip_layout->addWidget(menu_button);
        strip_layout->addSpacing(6);

        all_tabs_button = new QToolButton(tab_strip);
        all_tabs_button->setObjectName("LadybirdAllTabsButton");
        all_tabs_button->setFixedSize(28, 26);
        all_tabs_button->setIconSize({ 14, 14 });
        all_tabs_button->setIcon(Ladybird::create_chrome_icon(Ladybird::ChromeIcon::AllTabs, palette, Ladybird::ChromeStyle::WindowActivity::Active, 14));
        strip_layout->addWidget(all_tabs_button);
        strip_layout->addSpacing(14);

        tab_bar = new Ladybird::TabBar(nullptr);
        tab_bar->setParent(tab_strip);
        tab_bar->setFixedHeight(Epoch::FrameMetrics::TAB_STRIP_HEIGHT);
        auto icon_globe = Ladybird::create_chrome_icon(Ladybird::ChromeIcon::Globe, palette, Ladybird::ChromeStyle::WindowActivity::Active, 16);
        tab_bar->addTab(icon_globe, QStringLiteral("Account settings"));
        tab_bar->addTab(icon_globe, QStringLiteral("Studio planning"));
        tab_bar->setCurrentIndex(1);
        auto close_icon = Ladybird::create_chrome_icon(Ladybird::ChromeIcon::TabClose, palette, Ladybird::ChromeStyle::WindowActivity::Active, 14);
        for (int i = 0; i < tab_bar->count(); ++i) {
            auto* close_btn = new Ladybird::TabBarButton(close_icon, Ladybird::TabBarButton::Role::Close, tab_bar);
            close_btn->set_revealed(true, Ladybird::TabBarButton::Reveal::AtOnce);
            close_btn->set_tab_emphasized(i == tab_bar->currentIndex());
            tab_bar->set_tab_close_button(i, close_btn);
        }
        tab_bar->set_available_width(width - 260);
        strip_layout->addWidget(tab_bar, 0);
        strip_layout->addSpacing(6);

        new_tab_button = new QToolButton(tab_strip);
        new_tab_button->setObjectName("LadybirdNewTabButton");
        new_tab_button->setProperty("verticalTabsButton", false);
        new_tab_button->setFixedSize(26, 26);
        new_tab_button->setIconSize({ 14, 14 });
        new_tab_button->setIcon(Ladybird::create_chrome_icon(Ladybird::ChromeIcon::NewTab, palette, Ladybird::ChromeStyle::WindowActivity::Active, 14));
        strip_layout->addWidget(new_tab_button);
        strip_layout->addStretch(1);

        root->addWidget(tab_strip);

        toolbar_container = new QWidget(&window);
        toolbar_container->setObjectName("LadybirdToolbarContainer");
        toolbar_container->setFixedHeight(Ladybird::browser_chrome_layout_policy().toolbar_height + 1);
        toolbar_container->setStyleSheet(Ladybird::ChromeStyle::toolbar_container_style_sheet(palette));

        auto* container_layout = new QHBoxLayout(toolbar_container);
        container_layout->setContentsMargins(0, 0, 0, 1);
        container_layout->setSpacing(0);

        nav_toolbar = new QWidget(toolbar_container);
        nav_toolbar->setObjectName("LadybirdNavigationToolbar");
        auto* bar_layout = new QHBoxLayout(nav_toolbar);
        bar_layout->setContentsMargins(Ladybird::TOOLBAR_HORIZONTAL_MARGIN, 0, Ladybird::TOOLBAR_HORIZONTAL_MARGIN, 0);
        bar_layout->setSpacing(2);

        auto make_nav_button = [&](Ladybird::ChromeIcon icon, QString const& tip, bool enabled) {
            auto* button = new QToolButton(nav_toolbar);
            button->setFixedSize(Epoch::FrameMetrics::TOOLBAR_BUTTON_SIZE);
            button->setIconSize({ Ladybird::TOOLBAR_ICON_SIZE, Ladybird::TOOLBAR_ICON_SIZE });
            button->setIcon(Ladybird::create_chrome_icon(icon, palette, Ladybird::ChromeStyle::WindowActivity::Active, Ladybird::TOOLBAR_ICON_SIZE));
            button->setToolTip(tip);
            button->setEnabled(enabled);
            return button;
        };

        back_button = make_nav_button(Ladybird::ChromeIcon::Back, QStringLiteral("Back"), false);
        forward_button = make_nav_button(Ladybird::ChromeIcon::Forward, QStringLiteral("Forward"), false);
        reload_button = make_nav_button(Ladybird::ChromeIcon::Reload, QStringLiteral("Reload"), true);
        bar_layout->addWidget(back_button);
        bar_layout->addWidget(forward_button);
        bar_layout->addWidget(reload_button);
        bar_layout->addSpacing(8);

        location_edit = new Ladybird::LocationEdit(nav_toolbar, settings, make<EmptySuggestionProvider>());
        location_edit->set_url(URL::Parser::basic_parse("https://docs.epoch.test/studio-planning"sv));
        auto* star_action = new QAction(Ladybird::create_chrome_icon(Ladybird::ChromeIcon::Star, palette), QStringLiteral("Bookmark"), location_edit);
        location_edit->set_trailing_action(star_action);
        bar_layout->addWidget(location_edit, 1);

        container_layout->addWidget(nav_toolbar);
        root->addWidget(toolbar_container);

        page_surface = new QWidget(&window);
        page_surface->setAutoFillBackground(true);
        auto page_pal = page_surface->palette();
        page_pal.setColor(QPalette::Window, Ladybird::Theme::panel().page);
        page_surface->setPalette(page_pal);
        root->addWidget(page_surface, 1);

        window.resize(width, height);
        window.show();
        window.activateWindow();
        QApplication::processEvents();
        location_edit->clearFocus();
        for (int i = 0; i < tab_bar->count(); ++i) {
            if (auto* btn = tab_bar->tab_close_button(i))
                btn->set_revealed(true, Ladybird::TabBarButton::Reveal::AtOnce);
        }
        QApplication::processEvents();
    }

    QImage render_2x()
    {
        QImage image(window.size() * 2, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(2.0);
        image.fill(Ladybird::Theme::chrome().strip);
        window.render(&image);
        return image;
    }
};

bool has_color_pixel(QImage const& image, QRect const& rect, QColor const& expected)
{
    auto dpr = image.devicePixelRatio();
    int x0 = max(0, qRound(rect.left() * dpr));
    int y0 = max(0, qRound(rect.top() * dpr));
    int x1 = min(image.width(), qRound(rect.right() * dpr));
    int y1 = min(image.height(), qRound(rect.bottom() * dpr));
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            auto c = image.pixelColor(x, y);
            if (abs(c.red() - expected.red()) <= 12 && abs(c.green() - expected.green()) <= 12 && abs(c.blue() - expected.blue()) <= 12)
                return true;
        }
    }
    return false;
}

void save_comparison_sheet(QImage const& our_grab, QString const& reference_path, QString const& output_path, QString const& label, bool dark)
{
    QImage ref(reference_path);
    if (ref.isNull())
        return;

    // Show the top 240 logical px (480 physical px at 2x) of both frames stacked cleanly at identical 1:1 scale,
    // plus a compact header bar so every icon, tab, font, and color is directly comparable pixel-for-pixel.
    constexpr int crop_h = 440;
    int width = min(ref.width(), our_grab.width());
    int header_h = 56;
    int pad = 28;
    int total_w = width + (pad * 2);
    int total_h = (pad * 3) + (header_h * 2) + (crop_h * 2);

    QImage sheet(total_w, total_h, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(dark ? QColor(0x16, 0x16, 0x18) : QColor(0xe6, 0xe4, 0xdc));

    QPainter painter(&sheet);
    painter.setRenderHint(QPainter::Antialiasing, true);
    auto font = Epoch::sans_font(24.0);
    font.setWeight(QFont::Medium);
    painter.setFont(font);
    auto fg = dark ? QColor(0xec, 0xeb, 0xe6) : QColor(0x27, 0x26, 0x22);
    auto border = dark ? QColor(255, 255, 255, 40) : QColor(0, 0, 0, 40);

    auto draw_panel = [&](int y, QString const& title, QImage const& img) {
        painter.setPen(fg);
        painter.drawText(QRect(pad, y, width, header_h), Qt::AlignVCenter | Qt::AlignLeft, title);
        QRect target(pad, y + header_h, width, crop_h);
        painter.drawImage(target, img, QRect(0, 0, width, min(crop_h, img.height())));
        painter.setPen(QPen(border, 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(target);
    };

    draw_panel(pad, QStringLiteral("Epoch Browser reference — ") + label, ref);
    draw_panel((pad * 2) + header_h + crop_h, QStringLiteral("Epoch Next (Ladybird Qt offscreen) — ") + label, our_grab);
    painter.end();

    QDir().mkpath(QFileInfo(output_path).absolutePath());
    sheet.save(output_path);
}

}

TEST_CASE(epoch_frame_fonts_load_from_bundled_files)
{
    Epoch::install_frame_fonts();
    auto const& fonts = Epoch::load_frame_fonts();
    EXPECT(!fonts.sans_family.isEmpty());
    EXPECT(!fonts.mono_family.isEmpty());
    EXPECT(!fonts.display_family.isEmpty());
    EXPECT(fonts.sans_family.contains(QStringLiteral("Geist"), Qt::CaseInsensitive));
    EXPECT(fonts.mono_family.contains(QStringLiteral("Geist Mono"), Qt::CaseInsensitive));
    EXPECT(fonts.display_family.contains(QStringLiteral("Doto"), Qt::CaseInsensitive));
    EXPECT(QFontDatabase::hasFamily(fonts.sans_family));
    EXPECT(QFontDatabase::hasFamily(fonts.mono_family));
    EXPECT(QFontDatabase::hasFamily(fonts.display_family));
    EXPECT(Ladybird::ChromeStyle::chrome_title_font().family() == fonts.sans_family);
}

TEST_CASE(epoch_frame_palette_accent_and_color_theme_setting)
{
    ScopeGuard restore = [] {
        Ladybird::Theme::set_interface_theme(WebView::ThemePreference::System);
        Ladybird::Theme::set_color_theme(WebView::ColorTheme::Neutral);
    };

    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Neutral);
    Ladybird::Theme::set_interface_theme(WebView::ThemePreference::Dark);
    EXPECT(Ladybird::Theme::chrome().strip == QColor(0x09, 0x09, 0x0a));
    EXPECT(Ladybird::Theme::chrome().toolbar == QColor(0x09, 0x09, 0x0a));
    EXPECT(Ladybird::Theme::chrome().text == QColor(0xec, 0xeb, 0xe6));
    EXPECT(Ladybird::Theme::accent() == QColor(0xff, 0x6a, 0x2b));
    EXPECT(Ladybird::Theme::logomark() == QColor(0xff, 0x6a, 0x2b));

    Ladybird::Theme::set_interface_theme(WebView::ThemePreference::Light);
    EXPECT(Ladybird::Theme::chrome().strip == QColor(0xf7, 0xf5, 0xef));
    EXPECT(Ladybird::Theme::chrome().toolbar == QColor(0xf7, 0xf5, 0xef));
    EXPECT(Ladybird::Theme::chrome().text == QColor(0x27, 0x26, 0x22));
    EXPECT(Ladybird::Theme::accent() == QColor(0xc8, 0x4f, 0x22));
    EXPECT(Ladybird::Theme::logomark() == QColor(0xc8, 0x4f, 0x22));

    // Keeping the ColorTheme setting working: selecting Harbor replaces the orange accent with Harbor blue.
    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Harbor);
    EXPECT(Ladybird::Theme::accent() != QColor(0xc8, 0x4f, 0x22));
    EXPECT(Ladybird::Theme::accent().blue() > Ladybird::Theme::accent().red());

    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Neutral);
    EXPECT(Ladybird::Theme::accent() == QColor(0xc8, 0x4f, 0x22));
}

TEST_CASE(epoch_frame_renders_dark_and_light_with_compact_geometry_fonts_and_accent)
{
    ScopeGuard restore = [] {
        Ladybird::Theme::set_interface_theme(WebView::ThemePreference::System);
        Ladybird::Theme::set_color_theme(WebView::ColorTheme::Neutral);
    };

    Epoch::install_frame_fonts();
    Ladybird::Theme::set_color_theme(WebView::ColorTheme::Neutral);
    auto settings = WebView::Settings::create_from_json(JsonObject {});
    auto shot_dir = qEnvironmentVariable("EPOCH_FRAME_SHOT_DIR");
    auto reference_dir = qEnvironmentVariable("EPOCH_FRAME_REFERENCE_DIR");

    struct Mode {
        WebView::ThemePreference pref;
        bool dark;
        QColor strip;
        QColor accent;
        QString name;
        QString ref_file;
    };
    Array<Mode, 2> const modes { {
        { WebView::ThemePreference::Dark, true, QColor(0x09, 0x09, 0x0a), QColor(0xff, 0x6a, 0x2b), QStringLiteral("dark"),
            QStringLiteral("reference-dark.png") },
        { WebView::ThemePreference::Light, false, QColor(0xf7, 0xf5, 0xef), QColor(0xc8, 0x4f, 0x22), QStringLiteral("light"),
            QStringLiteral("reference-light.png") },
    } };

    for (auto const& mode : modes) {
        Ladybird::Theme::set_interface_theme(mode.pref);
        FrameHarness harness(settings);

        // Compact bar metrics from shell.css.
        EXPECT_EQ(harness.tab_strip->height(), Epoch::FrameMetrics::TAB_STRIP_HEIGHT);
        EXPECT_EQ(harness.toolbar_container->height(), Epoch::FrameMetrics::TOOLBAR_HEIGHT + 1);
        EXPECT_EQ(harness.location_edit->height(), Epoch::FrameMetrics::LOCATION_EDIT_HEIGHT);

        // Address bar font is Geist Mono; menu button carries Epoch Next name, never Ladybird.
        EXPECT(harness.location_edit->font().family().contains(QStringLiteral("Geist Mono"), Qt::CaseInsensitive));
        EXPECT(harness.menu_button->toolTip().contains(QStringLiteral("Epoch Next")));
        EXPECT(!harness.menu_button->toolTip().contains(QStringLiteral("Ladybird"), Qt::CaseInsensitive));
        EXPECT(!harness.menu_button->accessibleName().contains(QStringLiteral("Ladybird"), Qt::CaseInsensitive));

        auto grab = harness.render_2x();
        EXPECT(grab.pixelColor(4, 4) == mode.strip);
        // The icon has a fixed light plate in both modes. The active tab is a plain fill, without the frame accent.
        auto logo = harness.menu_button->geometry();
        EXPECT(has_color_pixel(grab, logo, QColor(0xec, 0xeb, 0xe6)));
        EXPECT(has_color_pixel(grab, logo, QColor(0x09, 0x09, 0x0a)));
        EXPECT(has_color_pixel(grab, logo, QColor(0xff, 0x6a, 0x2b)));
        EXPECT(!has_color_pixel(grab, harness.tab_bar->geometry(), mode.accent));
        auto active = mode.dark ? QColor(0x24, 0x24, 0x24) : QColor(0xde, 0xdc, 0xd6);
        EXPECT(has_color_pixel(grab, harness.tab_bar->geometry(), active));

        if (!shot_dir.isEmpty()) {
            QDir().mkpath(shot_dir);
            grab.save(shot_dir + QStringLiteral("/epoch-next-frame-") + mode.name + QStringLiteral(".png"));
            if (!reference_dir.isEmpty()) {
                save_comparison_sheet(grab, reference_dir + QStringLiteral("/") + mode.ref_file,
                    shot_dir + QStringLiteral("/frame-") + mode.name + QStringLiteral(".png"),
                    mode.dark ? QStringLiteral("Dark") : QStringLiteral("Light"), mode.dark);
            }
        }
    }
}
