/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Parser.h>
#include <LibWebView/SidebarItems.h>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <UI/Qt/Application.h>
#include <UI/Qt/GXSidebar.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/SidebarSetupPanel.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

namespace Ladybird {

static constexpr int ROW_ICON_SIZE = 16;
// As GX's, the setup shows the first messengers, and the rest once the user asks for more.
static constexpr size_t MESSENGERS_SHOWN_AT_FIRST = 3;

static constexpr Array SECTIONS {
    WebView::SidebarSection::GXFeatures,
    WebView::SidebarSection::AIServices,
    WebView::SidebarSection::Messengers,
    WebView::SidebarSection::SocialMedia,
    WebView::SidebarSection::Music,
    WebView::SidebarSection::CustomWebsites,
    WebView::SidebarSection::Browser,
};

SidebarSetupPanel::SidebarSetupPanel(QWidget* parent)
    : QScrollArea(parent)
    , WebView::SettingsObserver(Application::settings())
{
    setObjectName("LadybirdSidebarSetup");
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    update_style();
    rebuild();
}

Vector<String> SidebarSetupPanel::listed_items() const
{
    Vector<String> items;
    auto const& sidebar = Application::settings().sidebar();
    for (auto const& item : sidebar.items)
        items.append(item.id);
    for (auto const& site : sidebar.custom_sites)
        items.append(site.name);
    return items;
}

void SidebarSetupPanel::sidebar_settings_changed()
{
    // NB: Flipping a switch changes the settings too, which must not take the switch away while it is being flipped.
    if (listed_items() != m_listed_items)
        rebuild();
    else
        update_switches();
}

void SidebarSetupPanel::update_switches()
{
    auto const& sidebar = Application::settings().sidebar();
    for (auto* toggle : m_contents->findChildren<QCheckBox*>()) {
        auto id = ak_string_from_qstring(toggle->property("ladybirdSidebarItem").toString());
        QSignalBlocker blocker(toggle);
        toggle->setChecked(sidebar.is_enabled(id));
    }
}

static void set_item_enabled(StringView id, bool enabled)
{
    auto sidebar = Application::settings().sidebar();
    if (auto* item = sidebar.item(id); item && item->enabled != enabled) {
        item->enabled = enabled;
        Application::settings().set_sidebar(AK::move(sidebar));
    }
}

void SidebarSetupPanel::rebuild()
{
    m_listed_items = listed_items();
    // NB: The setup is built anew in contents of its own, which the scroll area shows, at the same place. The old ones go
    //     later, as a button of theirs may be what asked for this.
    auto scroll = verticalScrollBar()->value();
    if (auto* old_contents = takeWidget())
        old_contents->deleteLater();
    m_contents = new QWidget;
    m_contents->setObjectName("LadybirdSidebarSetupContents");
    m_layout = new QVBoxLayout(m_contents);
    m_layout->setContentsMargins(14, 6, 14, 14);
    m_layout->setSpacing(8);
    m_url_field = nullptr;
    m_name_field = nullptr;
    m_website_error = nullptr;

    auto const& sidebar = Application::settings().sidebar();
    auto accent = Theme::accent();
    auto muted = Theme::chrome(*this).muted;

    for (auto section : SECTIONS) {
        Vector<String> ids;
        for (auto const& item : sidebar.items) {
            auto catalogue_item = WebView::sidebar_catalogue_item(item.id);
            auto item_section = catalogue_item.has_value() ? catalogue_item->section : WebView::SidebarSection::CustomWebsites;
            if (item_section == section)
                ids.append(item.id);
        }

        auto* heading = new QLabel(qstring_from_ak_string(MUST(String::from_utf8(WebView::sidebar_section_title(section)))).toUpper(), m_contents);
        heading->setObjectName("LadybirdSidebarSetupHeading");
        auto heading_font = heading->font();
        heading_font.setBold(true);
        heading_font.setPixelSize(11);
        heading_font.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        heading->setFont(heading_font);
        auto heading_palette = heading->palette();
        heading_palette.setColor(QPalette::WindowText, muted);
        heading->setPalette(heading_palette);
        m_layout->addSpacing(6);
        m_layout->addWidget(heading);

        auto* card = new QFrame(m_contents);
        card->setObjectName("LadybirdSidebarSetupCard");
        auto* card_layout = new QVBoxLayout(card);
        card_layout->setContentsMargins(14, 10, 14, 10);
        card_layout->setSpacing(8);
        m_layout->addWidget(card);

        auto shown = ids.size();
        if (section == WebView::SidebarSection::Messengers && !m_shows_more_messengers)
            shown = min(shown, MESSENGERS_SHOWN_AT_FIRST);

        for (size_t i = 0; i < shown; ++i) {
            auto const& id = ids[i];
            auto qid = qstring_from_ak_string(id);
            auto* row = new QHBoxLayout;
            row->setSpacing(10);
            auto* icon = new QLabel(card);
            icon->setPixmap(gx_sidebar_item_icon(id, accent, ROW_ICON_SIZE).pixmap(ROW_ICON_SIZE, ROW_ICON_SIZE));
            row->addWidget(icon);
            QString name;
            if (auto const* site = sidebar.custom_site(id))
                name = qstring_from_ak_string(site->name);
            else
                name = qstring_from_ak_string(MUST(String::from_utf8(WebView::sidebar_catalogue_item(id)->name)));
            auto* label = new QLabel(name, card);
            label->setObjectName("LadybirdSidebarSetupItemName");
            row->addWidget(label, 1);
            if (section == WebView::SidebarSection::CustomWebsites) {
                auto* remove = new QToolButton(card);
                remove->setObjectName(QStringLiteral("LadybirdSidebarSetupRemove_%1").arg(qid));
                remove->setToolTip(QStringLiteral("Remove %1").arg(name));
                remove->setAccessibleName(remove->toolTip());
                remove->setAutoRaise(true);
                remove->setIcon(create_chrome_icon(ChromeIcon::Close, Theme::chrome_palette(*this)));
                QObject::connect(remove, &QToolButton::clicked, this, [id] {
                    auto sidebar = Application::settings().sidebar();
                    sidebar.remove_custom_site(id);
                    Application::settings().set_sidebar(AK::move(sidebar));
                });
                row->addWidget(remove);
            }
            auto* toggle = new PopoverSwitch(card);
            toggle->setObjectName(QStringLiteral("LadybirdSidebarSetupSwitch_%1").arg(qid));
            toggle->setProperty("ladybirdSidebarItem", qid);
            toggle->setAccessibleName(name);
            toggle->setChecked(sidebar.is_enabled(id));
            QObject::connect(toggle, &QCheckBox::toggled, this, [id](bool checked) { set_item_enabled(id, checked); });
            row->addWidget(toggle);
            card_layout->addLayout(row);
        }

        if (section == WebView::SidebarSection::Messengers && ids.size() > MESSENGERS_SHOWN_AT_FIRST) {
            auto* more = new QPushButton(m_shows_more_messengers ? QStringLiteral("Show less ▴") : QStringLiteral("Show more ▾"), card);
            more->setObjectName("LadybirdSidebarSetupShowMore");
            more->setFlat(true);
            more->setCursor(Qt::PointingHandCursor);
            QObject::connect(more, &QPushButton::clicked, this, [this] {
                m_shows_more_messengers = !m_shows_more_messengers;
                QTimer::singleShot(0, this, [this] { rebuild(); });
            });
            card_layout->addWidget(more, 0, Qt::AlignHCenter);
        }

        if (section == WebView::SidebarSection::CustomWebsites) {
            if (m_shows_website_form) {
                m_url_field = new QLineEdit(card);
                m_url_field->setObjectName("LadybirdSidebarSetupURL");
                m_url_field->setPlaceholderText("Website address");
                m_name_field = new QLineEdit(card);
                m_name_field->setObjectName("LadybirdSidebarSetupName");
                m_name_field->setPlaceholderText("Name (optional)");
                m_website_error = new QLabel(card);
                m_website_error->setObjectName("LadybirdSidebarSetupError");
                m_website_error->hide();
                auto* buttons = new QHBoxLayout;
                auto* cancel = new QPushButton("Cancel", card);
                auto* add = new QPushButton("Add", card);
                add->setObjectName("LadybirdSidebarSetupAdd");
                add->setDefault(true);
                buttons->addStretch(1);
                buttons->addWidget(cancel);
                buttons->addWidget(add);
                QObject::connect(cancel, &QPushButton::clicked, this, [this] {
                    m_shows_website_form = false;
                    QTimer::singleShot(0, this, [this] { rebuild(); });
                });
                QObject::connect(add, &QPushButton::clicked, this, [this] { add_website(); });
                QObject::connect(m_url_field, &QLineEdit::returnPressed, this, [this] { add_website(); });
                QObject::connect(m_name_field, &QLineEdit::returnPressed, this, [this] { add_website(); });
                card_layout->addWidget(m_url_field);
                card_layout->addWidget(m_name_field);
                card_layout->addWidget(m_website_error);
                card_layout->addLayout(buttons);
            } else {
                auto* add = new QPushButton("Add website +", card);
                add->setObjectName("LadybirdSidebarSetupAddWebsite");
                add->setCursor(Qt::PointingHandCursor);
                QObject::connect(add, &QPushButton::clicked, this, [this] {
                    m_shows_website_form = true;
                    QTimer::singleShot(0, this, [this] { rebuild(); });
                });
                card_layout->addWidget(add, 0, Qt::AlignHCenter);
            }
        }
    }
    m_layout->addStretch(1);
    setWidget(m_contents);
    verticalScrollBar()->setValue(scroll);
    if (m_url_field)
        m_url_field->setFocus();
}

// An address without a scheme is taken for an https one, as the address field takes it.
void SidebarSetupPanel::add_website()
{
    if (!m_url_field)
        return;
    auto text = m_url_field->text().trimmed();
    auto url = URL::Parser::basic_parse(ak_string_from_qstring(text));
    if (!url.has_value() || !first_is_one_of(url->scheme(), "http"sv, "https"sv))
        url = URL::Parser::basic_parse(ak_string_from_qstring(QStringLiteral("https://") + text));
    if (text.isEmpty() || !url.has_value() || !url->host().has_value()) {
        m_website_error->setText("Enter the address of a website, such as example.com.");
        m_website_error->show();
        return;
    }
    auto name = m_name_field->text().trimmed();
    auto site_name = name.isEmpty() ? url->serialized_host().to_byte_string() : ak_string_from_qstring(name).to_byte_string();
    m_shows_website_form = false;
    auto sidebar = Application::settings().sidebar();
    sidebar.add_custom_site(MUST(String::from_byte_string(site_name)), url.release_value());
    Application::settings().set_sidebar(AK::move(sidebar));
}

// The sections are cards on the panel, as GX's are.
void SidebarSetupPanel::update_style()
{
    auto const& chrome = Theme::chrome(*this);
    auto card = chrome.toolbar;
    setStyleSheet(QStringLiteral(
        "#LadybirdSidebarSetup, #LadybirdSidebarSetupContents { background: transparent; }"
        "#LadybirdSidebarSetupCard { background: %1; border: 1px solid %2; border-radius: 8px; }"
        "#LadybirdSidebarSetupShowMore { color: %3; text-decoration: underline; border: none; background: transparent; }"
        "#LadybirdSidebarSetupError { color: %4; }")
            .arg(card.name(QColor::HexArgb), chrome.divider.name(QColor::HexArgb), chrome.muted.name(QColor::HexArgb), QColor(0xe5, 0x2b, 0x50).name()));
    viewport()->setAutoFillBackground(false);
}

void SidebarSetupPanel::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange) {
        // NB: Setting the style sheet is a style change too.
        if (!m_is_updating_style) {
            m_is_updating_style = true;
            update_style();
            m_is_updating_style = false;
        }
    }
    QScrollArea::changeEvent(event);
}

}
