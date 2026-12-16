/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <LibWebView/SidebarItems.h>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QVBoxLayout>
#include <UI/Qt/Application.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/GXModState.h>
#include <UI/Qt/GXSidebar.h>
#include <UI/Qt/SidebarSiteGlyphs.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

namespace Ladybird {

static constexpr int BUTTON_SIZE = 32;
static constexpr int ICON_SIZE = 18;
// NB: As in GX, the buttons of a group stand a pixel apart, and the groups a little more.
static constexpr int ITEM_SPACING = 1;
static constexpr int GROUP_GAP = 10;
// How quickly the bars follow the music, as the share of the way that they go each frame.
static constexpr float METER_EASING = 0.35f;
static constexpr int METER_FRAME_MS = 33;

static constexpr auto MUSIC_FEATURE = "background_music"sv;
static constexpr auto SHADERS_FEATURE = "shaders"sv;
// NB: Less than the room below the GX button, so that the popover ends inside the window.
static constexpr int BOTTOM_SHADOW_MARGIN = 6;

// The buttons are rounded squares with no outline, which fill in under the pointer, as those of the tab strip are. The
// button of the item whose panel is open is filled with the accent, as in GX, and a site's shows how many of its
// messages are unread.
class SidebarButton final : public QToolButton {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit SidebarButton(QWidget* parent)
        : QToolButton(parent)
    {
        setFixedSize(BUTTON_SIZE, BUTTON_SIZE);
        setIconSize(QSize(ICON_SIZE, ICON_SIZE));
        setAutoRaise(true);
        setFocusPolicy(Qt::TabFocus);
    }

    bool is_marked() const { return m_marked; }
    void set_marked(bool marked)
    {
        if (m_marked == marked)
            return;
        m_marked = marked;
        setProperty("ladybirdSidebarItemShown", marked);
        update();
    }

    Optional<u32> badge() const { return m_badge; }
    void set_badge(Optional<u32> badge)
    {
        if (m_badge == badge)
            return;
        m_badge = badge;
        update();
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QStyleOptionToolButton option;
        initStyleOption(&option);
        QStylePainter painter(this);
        if (m_marked) {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(Theme::accent());
            painter.drawRoundedRect(QRectF(rect()).adjusted(2, 2, -2, -2), 5, 5);
        } else {
            ChromeStyle::paint_control_frame(painter, *this);
        }
        painter.drawComplexControl(QStyle::CC_ToolButton, option);

        // A dot in the corner with the count, which keeps to two digits.
        if (m_badge.has_value()) {
            painter.setRenderHint(QPainter::Antialiasing);
            auto text = *m_badge > 99 ? QStringLiteral("99+") : QString::number(*m_badge);
            auto font = this->font();
            font.setPixelSize(9);
            font.setBold(true);
            auto text_width = QFontMetrics(font).horizontalAdvance(text);
            auto badge_width = max(13, text_width + 6);
            QRectF badge(width() - badge_width, 0, badge_width, 13);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0xe5, 0x2b, 0x50));
            painter.drawRoundedRect(badge, 6.5, 6.5);
            painter.setPen(Qt::white);
            painter.setFont(font);
            painter.drawText(badge, Qt::AlignCenter, text);
        }
    }

    bool m_marked { false };
    Optional<u32> m_badge;
};

MusicMeterButton::MusicMeterButton(QWidget* parent)
    : QAbstractButton(parent)
{
    setObjectName("LadybirdGXSidebarMusicButton");
    setFixedSize(sizeHint());
    setCursor(Qt::PointingHandCursor);
    m_shown_levels.resize(bar_count);
    m_target_levels.resize(bar_count);
    m_animation_timer.setInterval(METER_FRAME_MS);
    QObject::connect(&m_animation_timer, &QTimer::timeout, this, [this] { step(); });
    QObject::connect(&GXModState::the(), &GXModState::music_levels_changed, this, [this] { levels_changed(); });
    QObject::connect(&GXModState::the(), &GXModState::features_changed, this, [this] { update_state(); });
    QObject::connect(this, &QAbstractButton::clicked, this, [] {
        auto feature = GXModState::the().feature(MUSIC_FEATURE);
        if (feature.has_value() && feature->available)
            GXModState::the().set_feature_enabled(MUSIC_FEATURE, !feature->enabled);
    });
    update_state();
}

void MusicMeterButton::update_state()
{
    auto feature = GXModState::the().feature(MUSIC_FEATURE);
    auto available = feature.has_value() && feature->available;
    auto enabled = available && feature->enabled;
    setEnabled(available);
    setToolTip(!available ? QStringLiteral("No installed mod has music") : enabled ? QStringLiteral("Turn off the music")
                                                                                   : QStringLiteral("Turn on the music"));
    update();
}

// NB: The Hub measures 16 bands, from low to high, which the button shows as they are, or spread over its bars.
void MusicMeterButton::levels_changed()
{
    auto const& levels = GXModState::the().music_levels();
    for (size_t bar = 0; bar < bar_count; ++bar) {
        float level = 0;
        if (!levels.is_empty()) {
            auto first = bar * levels.size() / bar_count;
            auto last = max(first + 1, (bar + 1) * levels.size() / bar_count);
            for (auto band = first; band < last && band < levels.size(); ++band)
                level = max(level, levels[band]);
        }
        m_target_levels[bar] = level;
    }
    if (!m_animation_timer.isActive())
        m_animation_timer.start();
}

void MusicMeterButton::step()
{
    auto settled = true;
    for (size_t bar = 0; bar < bar_count; ++bar) {
        auto distance = m_target_levels[bar] - m_shown_levels[bar];
        if (fabsf(distance) < 0.01f) {
            m_shown_levels[bar] = m_target_levels[bar];
            continue;
        }
        m_shown_levels[bar] += distance * METER_EASING;
        settled = false;
    }
    if (settled)
        m_animation_timer.stop();
    update();
}

// The size of the waveform, which stands in the middle of the button as a solid block, as GX's does.
static constexpr int WAVEFORM_WIDTH = 16;
static constexpr int WAVEFORM_HEIGHT = 10;
static constexpr int MUSIC_OFF_ICON_SIZE = 16;

void MusicMeterButton::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    auto feature = GXModState::the().feature(MUSIC_FEATURE);
    auto playing = isEnabled() && feature.has_value() && feature->enabled;
    auto color = isEnabled() ? Theme::accent() : Theme::chrome(*this).disabled;
    if (underMouse() && isEnabled())
        color = color.lighter(120);

    // NB: Music that is off, or that no mod has, shows as a note struck through.
    if (!playing) {
        auto icon = create_chrome_icon(ChromeIcon::MusicOff, color);
        QRect icon_rect(0, 0, MUSIC_OFF_ICON_SIZE, MUSIC_OFF_ICON_SIZE);
        icon_rect.moveCenter(rect().center());
        icon.paint(&painter, icon_rect);
        return;
    }

    // NB: The bars stand side by side with no gap, each a pixel wide, rising from a line that stays as the music is
    //     quiet.
    QRect waveform(0, 0, WAVEFORM_WIDTH, WAVEFORM_HEIGHT);
    waveform.moveCenter(rect().center());
    auto const bar_width = static_cast<qreal>(WAVEFORM_WIDTH) / bar_count;
    for (size_t bar = 0; bar < bar_count; ++bar) {
        auto bar_height = max(1.0, static_cast<qreal>(m_shown_levels[bar]) * WAVEFORM_HEIGHT);
        QRectF rect(waveform.left() + (bar * bar_width), waveform.bottom() + 1 - bar_height, bar_width, bar_height);
        painter.fillRect(rect, color);
    }
}

GXSidebar::GXSidebar(QWidget* parent, bool is_private)
    : QWidget(parent)
    , WebView::SettingsObserver(Application::settings())
    , m_is_private(is_private)
{
    setObjectName("LadybirdGXSidebar");
    setFixedWidth(width);
    setAttribute(Qt::WA_StyledBackground, false);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins((width - BUTTON_SIZE) / 2, 8, (width - BUTTON_SIZE) / 2, 8);
    layout->setSpacing(4);

    auto add = [&](QToolButton* button) { layout->addWidget(button, 0, Qt::AlignHCenter); };
    // NB: The buttons stand in the middle of the sidebar, as GX's do, with the music and the GX button at its bottom.
    layout->addStretch(1);
    // NB: The settings say which items show, and in what order. See rebuild_items().
    m_items_layout = new QVBoxLayout;
    m_items_layout->setContentsMargins(0, 0, 0, 0);
    m_items_layout->setSpacing(ITEM_SPACING);
    layout->addLayout(m_items_layout);
    m_item_buttons.set("mods"_string, add_button(ChromeIcon::Mods, "LadybirdGXSidebarModsButton", "Mods", on_mods));
    m_on_shaders = [this] { show_shaders(); };
    m_shaders_button = add_button(ChromeIcon::Shaders, "LadybirdGXSidebarShadersButton", "Shaders", m_on_shaders);
    m_item_buttons.set("shaders"_string, m_shaders_button);
    m_item_buttons.set("downloads"_string, add_button(ChromeIcon::Download, "LadybirdGXSidebarDownloadsButton", "Downloads", on_downloads));
    m_item_buttons.set("extensions"_string, add_button(ChromeIcon::Extensions, "LadybirdGXSidebarExtensionsButton", "Extensions", on_extensions));
    m_item_buttons.set("history"_string, add_button(ChromeIcon::History, "LadybirdGXSidebarHistoryButton", "History", on_history));
    m_item_buttons.set("bookmarks"_string, add_button(ChromeIcon::Bookmarks, "LadybirdGXSidebarBookmarksButton", "Bookmarks", on_bookmarks));
    m_item_buttons.set("settings"_string, add_button(ChromeIcon::Settings, "LadybirdGXSidebarSettingsButton", "Settings", on_settings));
    layout->addStretch(1);

    m_music_meter = new MusicMeterButton(this);
    layout->addWidget(m_music_meter, 0, Qt::AlignHCenter);
    layout->addSpacing(6);

    m_gx_button = new SidebarButton(this);
    m_gx_button->setObjectName("LadybirdGXSidebarGXButton");
    m_gx_button->setText("GX");
    m_gx_button->setToolTip("Features of mods");
    m_gx_button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    QObject::connect(m_gx_button, &QToolButton::clicked, this, [this] { show_features(); });
    add(m_gx_button);

    m_setup_button = new SidebarButton(this);
    m_setup_button->setObjectName("LadybirdGXSidebarSetupButton");
    m_setup_button->setToolTip("Sidebar setup");
    m_setup_button->setAccessibleName("Sidebar setup");
    QObject::connect(m_setup_button, &QToolButton::clicked, this, [this] {
        if (on_setup)
            on_setup();
    });
    add(m_setup_button);

    QObject::connect(&GXModState::the(), &GXModState::features_changed, this, [this] {
        update_music_meter_state();
        update_shaders_button();
    });
    update_shaders_button();
    rebuild_items();
}

void GXSidebar::sidebar_settings_changed()
{
    rebuild_items();
}

QToolButton* GXSidebar::button_for_item(StringView id) const
{
    return m_item_buttons.get(id).value_or(nullptr);
}

QToolButton& GXSidebar::ensure_site_button(String const& id)
{
    if (auto* button = button_for_item(id))
        return *button;
    auto* button = new SidebarButton(this);
    auto qid = qstring_from_ak_string(id);
    button->setObjectName(QStringLiteral("LadybirdGXSidebarPanelButton_%1").arg(qid));
    QObject::connect(button, &QToolButton::clicked, this, [this, id] {
        if (on_panel_requested)
            on_panel_requested(id);
    });
    m_item_buttons.set(id, button);
    return *button;
}

// The items show in the order of the settings, with room between the sections of the setup, and those that the user
// turned off don't show. A private window shows the browser's own items alone, as its sites would forget the user.
void GXSidebar::rebuild_items()
{
    // NB: Deleting a layout item leaves its widget, which is shown again below if it still belongs.
    while (auto* item = m_items_layout->takeAt(0))
        delete item;
    for (auto const& [id, button] : m_item_buttons)
        button->hide();

    auto const& sidebar = Application::settings().sidebar();
    // NB: The settings keep the items in the order of their sections: GX's own features, the sites and the player, and
    //     the browser's tools last, as in GX.
    Optional<WebView::SidebarSection> previous_section;
    Vector<String> gone;
    for (auto const& item : sidebar.items) {
        auto catalogue_item = WebView::sidebar_catalogue_item(item.id);
        auto is_site = sidebar.custom_site(item.id) || (catalogue_item.has_value() && catalogue_item->is_web_panel());
        if (!item.enabled || (is_site && m_is_private))
            continue;
        auto section = catalogue_item.has_value() ? catalogue_item->section : WebView::SidebarSection::CustomWebsites;
        QToolButton* button = is_site ? &ensure_site_button(item.id) : button_for_item(item.id);
        if (!button)
            continue;
        // NB: The player heads the browser's tools, with no room between, as in GX.
        auto continues_group = previous_section == WebView::SidebarSection::Music && section == WebView::SidebarSection::Browser;
        if (previous_section.has_value() && *previous_section != section && !continues_group)
            m_items_layout->addSpacing(GROUP_GAP);
        previous_section = section;
        m_items_layout->addWidget(button, 0, Qt::AlignHCenter);
        button->show();
        if (is_site) {
            auto name = sidebar.custom_site(item.id) ? qstring_from_ak_string(sidebar.custom_site(item.id)->name) : qstring_from_ak_string(catalogue_item->name);
            button->setToolTip(name);
            button->setAccessibleName(name);
            update_site_icon(item.id);
        }
    }

    // A site that left the sidebar takes its button along.
    for (auto const& [id, button] : m_item_buttons) {
        if (!WebView::sidebar_catalogue_item(id).has_value() && !sidebar.custom_site(id))
            gone.append(id);
    }
    for (auto const& id : gone) {
        if (auto* button = m_item_buttons.take(id).value_or(nullptr))
            button->deleteLater();
    }
    if (m_shown_item.has_value() && !m_item_buttons.contains(*m_shown_item))
        m_shown_item.clear();
}

void GXSidebar::set_shown_item(Optional<String> const& id)
{
    m_shown_item = id;
    for (auto const& [item_id, button] : m_item_buttons)
        static_cast<SidebarButton*>(button)->set_marked(id == item_id);
    if (m_setup_button)
        static_cast<SidebarButton*>(m_setup_button)->set_marked(id == "setup"sv);
    update_icons();
}

static Optional<ChromeIcon> chrome_icon_of_item(StringView id)
{
    if (id == "mods"sv)
        return ChromeIcon::Mods;
    if (id == "shaders"sv)
        return ChromeIcon::Shaders;
    if (id == "downloads"sv)
        return ChromeIcon::Download;
    if (id == "extensions"sv)
        return ChromeIcon::Extensions;
    if (id == "history"sv)
        return ChromeIcon::History;
    if (id == "bookmarks"sv)
        return ChromeIcon::Bookmarks;
    if (id == "settings"sv)
        return ChromeIcon::Settings;
    return {};
}

QIcon gx_sidebar_item_icon(StringView id, QColor const& color, int logical_size, QIcon const& favicon)
{
    if (auto icon = chrome_icon_of_item(id); icon.has_value())
        return create_chrome_icon(*icon, color);
    for (auto const& glyph : SIDEBAR_SITE_GLYPHS) {
        if (glyph.item_id == id)
            return create_filled_svg_path_icon(glyph.path, 24, color, logical_size);
    }
    if (!favicon.isNull())
        return favicon;
    return create_chrome_icon(ChromeIcon::Globe, color);
}

void GXSidebar::item_appearance_changed(StringView id)
{
    update_site_icon(id);
}

// A site shows its brand's glyph in the accent, as GX's do, or white on the accent while its panel is open. A site
// with none shows its favicon, once its panel has opened, and a globe until then.
void GXSidebar::update_site_icon(StringView id)
{
    auto* button = static_cast<SidebarButton*>(button_for_item(id));
    if (!button)
        return;
    auto color = button->is_marked() ? QColor(Qt::white) : Theme::accent();
    button->setIcon(gx_sidebar_item_icon(id, color, ICON_SIZE, favicon_of_item ? favicon_of_item(id) : QIcon {}));
    button->set_badge(unread_count_of_item ? unread_count_of_item(id) : Optional<u32> {});
}

// NB: The button picks among the shaders of mods, so it does nothing while none has one.
void GXSidebar::update_shaders_button()
{
    auto shaders = GXModState::the().feature(SHADERS_FEATURE);
    auto available = shaders.has_value() && !shaders->variants.is_empty();
    m_shaders_button->setEnabled(available);
    auto tooltip = available ? QStringLiteral("Shaders") : QStringLiteral("No installed mod has shaders");
    m_shaders_button->setToolTip(tooltip);
    m_shaders_button->setAccessibleName(QStringLiteral("Shaders"));
    if (!available && m_shader_popover)
        m_shader_popover->close();
    update_icons();
}

void GXSidebar::show_shaders()
{
    if (!m_shader_popover) {
        m_shader_popover = new GXShaderPopover(this);
        m_shader_popover->on_open_mods = [this] {
            if (on_mods)
                on_mods();
        };
    }
    m_shader_popover->show_beside(*m_shaders_button);
}

GXSidebar::~GXSidebar()
{
    GXModState::the().set_music_meter_wanted(*this, false);
}

QToolButton* GXSidebar::add_button(ChromeIcon icon, char const* object_name, QString const& tooltip, Function<void()>& on_click)
{
    auto* button = new SidebarButton(this);
    button->setObjectName(object_name);
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    // NB: The callbacks are set after the sidebar is made, so the button calls whatever is set when it is clicked.
    QObject::connect(button, &QToolButton::clicked, this, [&on_click] {
        if (on_click)
            on_click();
    });
    m_icon_buttons.append({ button, icon });
    return button;
}

// NB: The icons take the accent, which follows the theme of the active mod, as GX's do.
void GXSidebar::update_icons()
{
    auto accent = Theme::accent();
    auto disabled = Theme::chrome(*this).disabled;
    for (auto const& [button, icon] : m_icon_buttons) {
        auto marked = static_cast<SidebarButton*>(button)->is_marked();
        button->setIcon(create_chrome_icon(icon, marked ? QColor(Qt::white) : (button->isEnabled() ? accent : disabled)));
    }
    for (auto const& [id, button] : m_item_buttons) {
        if (!WebView::sidebar_catalogue_item(id).has_value() || WebView::sidebar_catalogue_item(id)->is_web_panel())
            update_site_icon(id);
    }
    if (m_setup_button) {
        auto setup_marked = static_cast<SidebarButton*>(m_setup_button)->is_marked();
        m_setup_button->setIcon(create_chrome_icon(ChromeIcon::More, setup_marked ? QColor(Qt::white) : accent));
    }

    auto font = m_gx_button->font();
    font.setBold(true);
    font.setPixelSize(13);
    m_gx_button->setFont(font);
    auto palette = m_gx_button->palette();
    palette.setColor(QPalette::ButtonText, accent);
    m_gx_button->setPalette(palette);
    update();
}

void GXSidebar::show_features()
{
    if (!m_features_popover) {
        m_features_popover = new GXFeaturesPopover(this);
        m_features_popover->on_open_mods = [this] {
            if (on_mods)
                on_mods();
        };
    }
    m_features_popover->show_beside(*m_gx_button);
}

void GXSidebar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), Theme::chrome(*this).sidebar);
    // NB: A line parts the sidebar from the page, as it does the toolbar.
    painter.fillRect(QRect(width - 1, 0, 1, height()), Theme::chrome(*this).divider);
}

void GXSidebar::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange)
        update_icons();
    QWidget::changeEvent(event);
}

void GXSidebar::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (m_watched_window != window()) {
        if (m_watched_window)
            m_watched_window->removeEventFilter(this);
        m_watched_window = window();
        m_watched_window->installEventFilter(this);
    }
    update_music_meter_wanted();
}

void GXSidebar::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    update_music_meter_wanted();
}

bool GXSidebar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_watched_window && (event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowDeactivate))
        update_music_meter_wanted();
    return QWidget::eventFilter(watched, event);
}

// NB: The music is measured only for a meter that someone sees: in the active window, which is not private, as no
//     sounds play there.
void GXSidebar::update_music_meter_wanted()
{
    auto music = GXModState::the().feature(MUSIC_FEATURE);
    auto wanted = !m_is_private && isVisible() && window()->isActiveWindow() && music.has_value() && music->enabled;
    GXModState::the().set_music_meter_wanted(*this, wanted);
}

void GXSidebar::update_music_meter_state()
{
    update_music_meter_wanted();
    if (m_features_popover && m_features_popover->isVisible())
        m_features_popover->show_beside(*m_gx_button);
}

GXFeaturesPopover::GXFeaturesPopover(QWidget* parent)
    : Popover(parent)
{
    setObjectName("LadybirdGXFeaturesPopover");
    // NB: The popover stands level with the GX button at the bottom of the window, so the room for its shadow below its
    //     card is small: a Wayland compositor slides a popup that reaches past the screen's edge, shadow and all, and
    //     the card would no longer meet the button.
    auto margins = layout()->contentsMargins();
    margins.setBottom(BOTTOM_SHADOW_MARGIN);
    layout()->setContentsMargins(margins);
    card().setObjectName("LadybirdMessagePopover");
    setStyleSheet(ChromeStyle::message_popover_style_sheet(palette()));

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);

    auto* header = new QHBoxLayout;
    auto* title = new QLabel("Features", &card());
    title->setObjectName("LadybirdMessagePopoverTitle");
    header->addWidget(title, 1);
    auto* mods_button = new QPushButton("Open Mods", &card());
    mods_button->setObjectName("LadybirdGXFeaturesOpenModsButton");
    mods_button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    QObject::connect(mods_button, &QPushButton::clicked, this, [this] {
        close();
        if (on_open_mods)
            on_open_mods();
    });
    header->addWidget(mods_button);
    layout->addLayout(header);

    m_grid = new QGridLayout;
    m_grid->setHorizontalSpacing(12);
    m_grid->setVerticalSpacing(6);
    layout->addLayout(m_grid);

    QObject::connect(&GXModState::the(), &GXModState::features_changed, this, [this] { rebuild(); });
    rebuild();
}

static QString category_title(String const& category)
{
    if (category == "interface"sv)
        return "Interface";
    if (category == "sounds"sv)
        return "Sounds";
    if (category == "effects"sv)
        return "Effects";
    return QString::fromUtf8(category.bytes_as_string_view().characters_without_null_termination(), category.bytes_as_string_view().length());
}

// NB: The features come by category, in the order of about:mods, which the popover keeps as a column for each.
void GXFeaturesPopover::rebuild()
{
    while (auto* item = m_grid->takeAt(0)) {
        if (auto* widget = item->widget())
            widget->deleteLater();
        delete item;
    }

    auto muted = Theme::panel().muted;
    String current_category;
    int column = -1;
    int row = 0;
    for (auto const& feature : GXModState::the().features()) {
        if (column < 0 || feature.category != current_category) {
            current_category = feature.category;
            column += 1;
            row = 0;
            auto* heading = new QLabel(category_title(feature.category), &card());
            heading->setObjectName("LadybirdGXFeaturesCategory");
            auto heading_font = heading->font();
            heading_font.setBold(true);
            heading->setFont(heading_font);
            m_grid->addWidget(heading, row++, column * 2, 1, 2);
        }
        auto name = QString::fromUtf8(feature.name.bytes_as_string_view().characters_without_null_termination(), feature.name.bytes_as_string_view().length());
        auto* label = new QLabel(name, &card());
        auto* toggle = new PopoverSwitch(&card());
        toggle->setObjectName(QString("LadybirdGXFeatureSwitch_%1").arg(QString::fromUtf8(feature.key.bytes_as_string_view().characters_without_null_termination(), feature.key.bytes_as_string_view().length())));
        toggle->setAccessibleName(name);
        toggle->setChecked(feature.enabled);
        toggle->setEnabled(feature.available);
        if (!feature.available) {
            auto tooltip = QStringLiteral("No installed mod provides this");
            label->setToolTip(tooltip);
            toggle->setToolTip(tooltip);
            auto label_palette = label->palette();
            label_palette.setColor(QPalette::WindowText, muted);
            label->setPalette(label_palette);
        }
        QObject::connect(toggle, &QCheckBox::toggled, this, [key = feature.key](bool checked) {
            GXModState::the().set_feature_enabled(key, checked);
        });
        m_grid->addWidget(label, row, column * 2);
        m_grid->addWidget(toggle, row, column * 2 + 1, Qt::AlignRight);
        row += 1;
    }
    adjustSize();
}

void GXFeaturesPopover::show_beside(QWidget& anchor)
{
    adjustSize();
    auto margins = layout()->contentsMargins();
    auto card_size = size().shrunkBy(margins);
    auto anchor_top_right = anchor.mapToGlobal(anchor.rect().topRight());
    auto anchor_bottom = anchor.mapToGlobal(anchor.rect().bottomLeft()).y();
    QPoint card_position(anchor_top_right.x() + 10, anchor_bottom - card_size.height() + 1);
    if (auto* screen = anchor.screen()) {
        auto available = screen->availableGeometry();
        card_position.setX(min(card_position.x(), available.right() - card_size.width() + 1));
        card_position.setY(clamp(card_position.y(), available.top(), max(available.top(), available.bottom() - card_size.height() + 1)));
    }
    move(card_position - QPoint(margins.left(), margins.top()));
    set_anchor_point(QPoint(card_position.x(), card_position.y() + card_size.height()));
    show();
}

static QString qstring_of(String const& string)
{
    auto view = string.bytes_as_string_view();
    return QString::fromUtf8(view.characters_without_null_termination(), view.length());
}

GXShaderPopover::GXShaderPopover(QWidget* parent)
    : Popover(parent)
{
    setObjectName("LadybirdGXShaderPopover");
    card().setObjectName("LadybirdMessagePopover");
    setStyleSheet(ChromeStyle::message_popover_style_sheet(palette()));

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);

    auto* header = new QHBoxLayout;
    auto* title = new QLabel("Shaders", &card());
    title->setObjectName("LadybirdMessagePopoverTitle");
    header->addWidget(title, 1);
    auto* mods_button = new QPushButton("Open Mods", &card());
    mods_button->setObjectName("LadybirdGXShadersOpenModsButton");
    mods_button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    QObject::connect(mods_button, &QPushButton::clicked, this, [this] {
        close();
        if (on_open_mods)
            on_open_mods();
    });
    header->addWidget(mods_button);
    layout->addLayout(header);

    m_choices = new QVBoxLayout;
    m_choices->setSpacing(6);
    layout->addLayout(m_choices);

    QObject::connect(&GXModState::the(), &GXModState::features_changed, this, [this] { rebuild(); });
    rebuild();
}

// NB: The shaders come by mod, in the order of about:mods, under the name of their mod where several mods have some.
//     The popover stays open, so that one shader after another can be tried on the page.
void GXShaderPopover::rebuild()
{
    while (auto* item = m_choices->takeAt(0)) {
        if (auto* widget = item->widget())
            widget->deleteLater();
        delete item;
    }
    auto shaders = GXModState::the().feature(SHADERS_FEATURE);
    if (!shaders.has_value())
        return;

    auto* off = new QRadioButton("Off", &card());
    off->setObjectName("LadybirdGXShaderChoice_Off");
    off->setChecked(!shaders->choice.has_value());
    QObject::connect(off, &QRadioButton::clicked, this, [] { GXModState::the().set_feature_enabled(SHADERS_FEATURE, false); });
    m_choices->addWidget(off);

    auto several_mods = any_of(shaders->variants, [&](auto const& variant) { return variant.mod_id != shaders->variants.first().mod_id; });
    Optional<String> current_mod;
    for (auto const& variant : shaders->variants) {
        if (several_mods && current_mod != variant.mod_id) {
            current_mod = variant.mod_id;
            auto* heading = new QLabel(qstring_of(variant.mod_name), &card());
            heading->setObjectName("LadybirdGXShaderMod");
            auto heading_font = heading->font();
            heading_font.setBold(true);
            heading->setFont(heading_font);
            m_choices->addWidget(heading);
        }
        auto* choice = new QRadioButton(qstring_of(variant.name), &card());
        choice->setObjectName(QString("LadybirdGXShaderChoice_%1_%2").arg(qstring_of(variant.mod_id), qstring_of(variant.variant)));
        choice->setChecked(shaders->choice.has_value() && shaders->choice->mod_id == variant.mod_id && shaders->choice->variant == variant.variant);
        QObject::connect(choice, &QRadioButton::clicked, this, [variant] { GXModState::the().choose_variant(SHADERS_FEATURE, variant); });
        if (!variant.broken.has_value()) {
            m_choices->addWidget(choice);
            continue;
        }
        // NB: A shader that the browser cannot draw stays in the list, with a warning that says why, but cannot be
        //     picked.
        auto tooltip = QString("This shader can’t be used. %1").arg(qstring_of(*variant.broken));
        choice->setEnabled(false);
        choice->setToolTip(tooltip);
        auto* row = new QWidget(&card());
        row->setObjectName("LadybirdGXShaderBrokenRow");
        auto* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(6);
        choice->setParent(row);
        row_layout->addWidget(choice);
        auto* warning = new QLabel(row);
        warning->setObjectName("LadybirdGXShaderWarning");
        warning->setPixmap(create_chrome_icon(ChromeIcon::Warning, Theme::chrome(*this).warning).pixmap(QSize(16, 16), devicePixelRatioF()));
        warning->setToolTip(tooltip);
        warning->setAccessibleName(tooltip);
        row_layout->addWidget(warning);
        row_layout->addStretch(1);
        m_choices->addWidget(row);
    }
    adjustSize();
}

void GXShaderPopover::show_beside(QWidget& anchor)
{
    adjustSize();
    auto margins = layout()->contentsMargins();
    auto card_size = size().shrunkBy(margins);
    auto anchor_top_right = anchor.mapToGlobal(anchor.rect().topRight());
    QPoint card_position(anchor_top_right.x() + 10, anchor_top_right.y());
    if (auto* screen = anchor.screen()) {
        auto available = screen->availableGeometry();
        card_position.setX(min(card_position.x(), available.right() - card_size.width() + 1));
        card_position.setY(clamp(card_position.y(), available.top(), max(available.top(), available.bottom() - card_size.height() + 1)));
    }
    move(card_position - QPoint(margins.left(), margins.top()));
    set_anchor_point(card_position);
    show();
}

}
