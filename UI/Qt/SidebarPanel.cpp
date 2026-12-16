/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/URL.h>
#include <LibWebView/SidebarItems.h>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QStackedLayout>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/GXSidebar.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/PermissionPromptPopover.h>
#include <UI/Qt/SidebarPanel.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

static constexpr int HEADER_HEIGHT = 40;
static constexpr int HEADER_BUTTON_SIZE = 28;
static constexpr int HEADER_ICON_SIZE = 16;
// NB: A panel opens over most of the page, as GX's do, as the sites are made for a wide window.
static constexpr qreal DEFAULT_PANEL_SHARE = 0.57;
static constexpr int MINIMUM_PANEL_WIDTH = 300;
// NB: The page keeps at least this share of the window beside a panel.
static constexpr qreal MAXIMUM_PANEL_SHARE = 0.8;
static constexpr int RESIZE_EDGE_WIDTH = 6;
static constexpr int SETTINGS_WRITE_DELAY_MS = 300;

SidebarPanel::Site::Site() = default;

SidebarPanel::Site::~Site()
{
    permission_prompts.ignore_all();
    delete view.data();
}

SidebarPanel::SidebarPanel(BrowserWindow& window)
    : QWidget(&window)
    , WebView::SettingsObserver(Application::settings())
    , m_window(window)
{
    setObjectName("LadybirdSidebarPanel");
    hide();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_header = new QWidget(this);
    m_header->setObjectName("LadybirdSidebarPanelHeader");
    m_header->setFixedHeight(HEADER_HEIGHT);
    auto* header_layout = new QHBoxLayout(m_header);
    header_layout->setContentsMargins(14, 0, 8, 0);
    header_layout->setSpacing(2);
    m_title = new QLabel(m_header);
    m_title->setObjectName("LadybirdSidebarPanelTitle");
    m_title->setTextFormat(Qt::PlainText);
    header_layout->addWidget(m_title);
    header_layout->addStretch(1);

    m_player_service_button = new QToolButton(m_header);
    m_player_service_button->setObjectName("LadybirdSidebarPanelPlayerService");
    m_player_service_button->setToolTip("Music service");
    m_player_service_button->setAccessibleName("Music service");
    m_player_service_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_player_service_button->setPopupMode(QToolButton::InstantPopup);
    m_player_service_button->setFocusPolicy(Qt::NoFocus);
    m_player_service_button->setIconSize(QSize(HEADER_ICON_SIZE, HEADER_ICON_SIZE));
    m_player_service_button->setMenu(new QMenu(m_player_service_button));
    header_layout->addWidget(m_player_service_button);
    header_layout->addStretch(1);

    auto add_button = [&](char const* object_name, QString const& tooltip) {
        auto* button = new QToolButton(m_header);
        button->setObjectName(object_name);
        button->setToolTip(tooltip);
        button->setAccessibleName(tooltip);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setFixedSize(HEADER_BUTTON_SIZE, HEADER_BUTTON_SIZE);
        button->setIconSize(QSize(HEADER_ICON_SIZE, HEADER_ICON_SIZE));
        header_layout->addWidget(button);
        return button;
    };
    m_back_button = add_button("LadybirdSidebarPanelBackButton", "Back");
    m_reload_button = add_button("LadybirdSidebarPanelReloadButton", "Reload");
    m_open_in_tab_button = add_button("LadybirdSidebarPanelOpenInTabButton", "Open in tab");
    m_pin_button = add_button("LadybirdSidebarPanelPinButton", "Pin panel");
    m_pin_button->setCheckable(true);

    QObject::connect(m_back_button, &QToolButton::clicked, this, [this] {
        if (auto* view = m_shown_item.has_value() ? view_of(*m_shown_item) : nullptr; view && view->can_navigate_back())
            view->navigate_back_action().trigger();
    });
    QObject::connect(m_reload_button, &QToolButton::clicked, this, [this] {
        if (auto* view = m_shown_item.has_value() ? view_of(*m_shown_item) : nullptr)
            view->reload();
    });
    // The site's page opens in a tab of the window, as a page of its own.
    QObject::connect(m_open_in_tab_button, &QToolButton::clicked, this, [this] {
        auto* view = m_shown_item.has_value() ? view_of(*m_shown_item) : nullptr;
        if (!view)
            return;
        auto url = view->url();
        // NB: A panel over the page gets out of the way of the tab, while a pinned one stays beside it.
        if (!is_pinned())
            close_panel();
        m_window.new_tab_from_url(url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    });
    QObject::connect(m_pin_button, &QToolButton::clicked, this, [this] { toggle_pinned(); });

    m_content = new QWidget(this);
    m_content->setObjectName("LadybirdSidebarPanelContent");
    m_content_layout = new QStackedLayout(m_content);
    m_content_layout->setContentsMargins(0, 0, 0, 0);

    // Before the player has a music service, its panel asks for one.
    m_player_chooser = new QWidget(m_content);
    m_player_chooser->setObjectName("LadybirdSidebarPlayerChooser");
    auto* chooser_layout = new QVBoxLayout(m_player_chooser);
    chooser_layout->setContentsMargins(24, 24, 24, 24);
    chooser_layout->setSpacing(10);
    chooser_layout->addStretch(1);
    auto* prompt = new QLabel("Choose a music service for the player", m_player_chooser);
    prompt->setAlignment(Qt::AlignCenter);
    prompt->setWordWrap(true);
    chooser_layout->addWidget(prompt);
    for (auto const& service : WebView::sidebar_music_services()) {
        auto* choice = new QPushButton(qstring_from_ak_string(MUST(String::from_utf8(service.name))), m_player_chooser);
        choice->setObjectName(QStringLiteral("LadybirdSidebarPlayerChoice_%1").arg(qstring_from_ak_string(MUST(String::from_utf8(service.id)))));
        choice->setProperty("ladybirdMusicService", qstring_from_ak_string(MUST(String::from_utf8(service.id))));
        choice->setIconSize(QSize(HEADER_ICON_SIZE, HEADER_ICON_SIZE));
        choice->setMinimumHeight(36);
        QObject::connect(choice, &QPushButton::clicked, this, [id = service.id] { choose_player_service(id); });
        chooser_layout->addWidget(choice);
    }
    chooser_layout->addStretch(2);
    m_content_layout->addWidget(m_player_chooser);

    layout->addWidget(m_header);
    layout->addWidget(m_content, 1);

    m_resize_edge = new QWidget(this);
    m_resize_edge->setObjectName("LadybirdSidebarPanelResizeEdge");
    m_resize_edge->setCursor(Qt::SplitHCursor);
    m_resize_edge->installEventFilter(this);

    m_settings_write_timer = new QTimer(this);
    m_settings_write_timer->setSingleShot(true);
    m_settings_write_timer->setInterval(SETTINGS_WRITE_DELAY_MS);
    QObject::connect(m_settings_write_timer, &QTimer::timeout, this, [this] { write_shown_item_settings(); });

    // NB: The floating address field raises itself as it is placed, and would then lie over the panel, which lies over
    //     the toolbar, as GX's does. See eventFilter().
    window.installEventFilter(this);
    for (auto* sibling : window.findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        if (sibling != this)
            sibling->installEventFilter(this);
    }

    update_icons();
    update_header();
}

SidebarPanel::~SidebarPanel() = default;

QString SidebarPanel::title_of(StringView id) const
{
    if (auto title = m_native_titles.get(id); title.has_value())
        return *title;
    if (auto const* site = Application::settings().sidebar().custom_site(id))
        return qstring_from_ak_string(site->name);
    if (auto item = WebView::sidebar_catalogue_item(id); item.has_value())
        return qstring_from_ak_string(item->name);
    return {};
}

void SidebarPanel::set_native_item(String const& id, QString const& title, QWidget& widget)
{
    m_native_items.set(id, &widget);
    m_native_titles.set(id, title);
    widget.setParent(m_content);
    m_content_layout->addWidget(&widget);
}

WebContentView* SidebarPanel::view_of(StringView id) const
{
    auto site = m_sites.get(id);
    return site.has_value() ? site.value()->view.data() : nullptr;
}

Optional<u32> SidebarPanel::unread_count_of(StringView id) const
{
    auto site = m_sites.get(id);
    return site.has_value() ? site.value()->unread_count : Optional<u32> {};
}

QIcon SidebarPanel::favicon_of(StringView id) const
{
    auto site = m_sites.get(id);
    return site.has_value() ? site.value()->favicon : QIcon {};
}

// A site's title that starts with a count in parentheses, as "(3) Discord" does, tells how many messages are unread.
static Optional<u32> unread_count_in_title(QString const& title)
{
    static QRegularExpression const pattern { QStringLiteral("^\\((\\d+)\\+?\\)\\s") };
    auto match = pattern.match(title);
    if (!match.hasMatch())
        return {};
    auto ok = false;
    auto count = match.captured(1).toUInt(&ok);
    if (!ok || count == 0)
        return {};
    return count;
}

SidebarPanel::Site& SidebarPanel::ensure_site(String const& id)
{
    if (auto site = m_sites.get(id); site.has_value())
        return *site.value();

    auto site = make<Site>();
    site->id = id;
    auto* view = new WebContentView(m_content, {},
        WebContentViewInitialState {
            .is_private = m_window.is_private(),
            .maximum_frames_per_second = m_window.refresh_rate(),
            .display_id = m_window.display_id(),
            .high_dynamic_range_headroom = m_window.high_dynamic_range_headroom(),
            .owner_view_id = {},
            .id_of_page_host_in_hub = {},
            .is_tab = false,
            .is_sidebar_panel = true,
        });
    view->setObjectName(QStringLiteral("LadybirdSidebarPanelView_%1").arg(qstring_from_ak_string(id)));
    view->show_in_page_host_of_its_own();
    view->set_window_position({ m_window.x(), m_window.y() });
    view->set_window_size({ m_window.width(), m_window.height() });
    site->view = view;
    m_content_layout->addWidget(view);

    auto qid = qstring_from_ak_string(id);
    view->on_title_change = [this, qid](Utf16String const& title) {
        auto site = m_sites.get(ak_string_from_qstring(qid));
        if (!site.has_value())
            return;
        auto count = unread_count_in_title(qstring_from_utf16_string(title));
        if (site.value()->unread_count == count)
            return;
        site.value()->unread_count = count;
        emit site_appearance_changed(qid);
    };
    view->on_favicon_change = [this, qid](Optional<Gfx::Bitmap const&> bitmap) {
        auto site = m_sites.get(ak_string_from_qstring(qid));
        if (!site.has_value())
            return;
        QIcon favicon;
        if (bitmap.has_value()) {
            auto image = image_borrowing_bitmap(*bitmap);
            if (!image.isNull())
                favicon = QIcon(favicon_with_rounded_corners(QPixmap::fromImage(image)));
        }
        site.value()->favicon = favicon;
        emit site_appearance_changed(qid);
    };
    // A page that the site opens goes to a tab of the window, or to a popup window of its own.
    view->on_open_new_view = [this](Web::HTML::ActivateTab activate_tab, Web::HTML::WebViewHints hints, u64 hub_view_id) {
        m_window.open_new_view(activate_tab, hints, hub_view_id);
    };
    view->on_state_change = [this, qid](Hub::ViewState const&) {
        if (m_shown_item.has_value() && qstring_from_ak_string(*m_shown_item) == qid)
            update_header();
    };
    view->on_request_external_url_confirmation = [this](URL::URL const& url, URL::Origin const& initiator_origin, String const& handler_name, Function<void(bool)> on_complete) {
        auto initiator = initiator_origin.is_opaque() ? "This page"_string : initiator_origin.serialize();
        auto application_name = handler_name.is_empty() ? "another application"sv : handler_name.bytes_as_string_view();
        auto title = handler_name.is_empty() ? "Open external application?"_string : MUST(String::formatted("Open {}?", application_name));
        auto message = MUST(String::formatted("{} wants to open a {} link with {}.", initiator, url.scheme(), application_name));
        auto* dialog = new QMessageBox(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setIcon(QMessageBox::Icon::Question);
        dialog->setWindowTitle(qstring_from_ak_string(title));
        dialog->setTextFormat(Qt::PlainText);
        dialog->setText(qstring_from_ak_string(message));
        auto* open_button = dialog->addButton(QStringLiteral("Open"), QMessageBox::ButtonRole::AcceptRole);
        dialog->addButton(QMessageBox::StandardButton::Cancel);
        dialog->setDefaultButton(QMessageBox::StandardButton::Cancel);
        QObject::connect(dialog, &QDialog::finished, this, [dialog = QPointer<QMessageBox> { dialog }, open_button, on_complete = AK::move(on_complete)](auto) mutable {
            on_complete(dialog && dialog->clickedButton() == open_button);
        });
        dialog->open();
    };

    // The site asks for permissions as a tab does, below the panel's header.
    site->permission_prompts.create_popover = [this, view = QPointer { view }](WebView::PermissionPromptRequest const& request) {
        auto* popover = new PermissionPromptPopover(this, request);
        popover->update_chrome_style(palette());
        auto position = [this, popover] {
            move_popover_below(*popover, *m_title, PopoverAlignment::Leading);
        };
        popover->adjustSize();
        position();
        popover->on_shown = [view, position = AK::move(position), request] {
            position();
            if (view)
                view->did_show_permission_prompt(request);
        };
        popover->on_device_chosen = [view, request](ByteString const& device_id) {
            if (view)
                view->did_choose_permission_prompt_device(request, device_id);
        };
        return popover;
    };
    view->on_request_permission = [this, qid](WebView::PermissionPromptRequest const& request, WebView::PermissionPromptCallback on_outcome) {
        auto site = m_sites.get(ak_string_from_qstring(qid));
        if (!site.has_value()) {
            on_outcome(Web::Permissions::PromptOutcome::Dismissed);
            return;
        }
        site.value()->permission_prompts.enqueue(request, AK::move(on_outcome));
        // NB: A site whose panel isn't shown asks once its panel is.
        if (!m_shown_item.has_value() || qstring_from_ak_string(*m_shown_item) != qid)
            site.value()->permission_prompts.suspend();
    };
    view->on_cancel_permission_prompt = [this, qid](WebView::PermissionPromptRequest const& request) {
        if (auto site = m_sites.get(ak_string_from_qstring(qid)); site.has_value())
            site.value()->permission_prompts.cancel(request);
    };

    // The site loads only now, the first time its panel opens.
    if (auto url = Application::settings().sidebar().panel_url(id); url.has_value())
        view->load(*url);
    if (id == WebView::SIDEBAR_PLAYER_ID)
        m_loaded_player_service = Application::settings().sidebar().player_service;

    auto& result = *site;
    m_sites.set(id, AK::move(site));
    return result;
}

void SidebarPanel::forget_site(String const& id)
{
    if (m_shown_item == id)
        close_panel();
    m_sites.remove(id);
}

void SidebarPanel::toggle(String const& id)
{
    if (m_shown_item == id) {
        close_panel();
        return;
    }
    show_item(id);
}

void SidebarPanel::show_item(String const& id)
{
    QWidget* content = nullptr;
    if (auto native = m_native_items.get(id); native.has_value() && *native) {
        content = native->data();
    } else {
        // NB: A site that the sidebar doesn't show has no panel either.
        auto const& sidebar = Application::settings().sidebar();
        if (m_window.is_private() == WebView::IsPrivate::Yes || !sidebar.is_enabled(id))
            return;
        if (id == WebView::SIDEBAR_PLAYER_ID && !sidebar.panel_url(id).has_value())
            content = m_player_chooser;
        else if (sidebar.panel_url(id).has_value())
            content = ensure_site(id).view;
    }
    if (!content)
        return;

    if (m_shown_item.has_value()) {
        if (auto site = m_sites.get(*m_shown_item); site.has_value())
            site.value()->permission_prompts.suspend();
    }
    m_shown_item = id;
    m_pending_width.clear();
    m_content_layout->setCurrentWidget(content);
    if (auto site = m_sites.get(id); site.has_value())
        site.value()->permission_prompts.resume();
    show();
    raise();
    update_header();
    emit shown_item_changed();
    emit placement_changed();
}

void SidebarPanel::close_panel()
{
    if (!m_shown_item.has_value())
        return;
    if (auto site = m_sites.get(*m_shown_item); site.has_value())
        site.value()->permission_prompts.suspend();
    write_shown_item_settings();
    m_shown_item.clear();
    hide();
    emit shown_item_changed();
    emit placement_changed();
}

bool SidebarPanel::is_pinned() const
{
    if (!m_shown_item.has_value())
        return false;
    if (auto pinned = m_native_pinned.get(*m_shown_item); pinned.has_value())
        return *pinned;
    auto const* item = Application::settings().sidebar().item(*m_shown_item);
    return item && item->pinned;
}

int SidebarPanel::default_width() const
{
    return qRound(m_window.width() * DEFAULT_PANEL_SHARE);
}

int SidebarPanel::panel_width() const
{
    Optional<int> width = m_pending_width;
    if (!width.has_value() && m_shown_item.has_value()) {
        if (auto native = m_native_widths.get(*m_shown_item); native.has_value())
            width = *native;
        else if (auto const* item = Application::settings().sidebar().item(*m_shown_item); item && item->panel_width.has_value())
            width = *item->panel_width;
    }
    auto maximum = max(MINIMUM_PANEL_WIDTH, qRound(m_window.width() * MAXIMUM_PANEL_SHARE));
    return clamp(width.value_or(default_width()), MINIMUM_PANEL_WIDTH, maximum);
}

void SidebarPanel::set_shown_item_width(int width)
{
    if (!m_shown_item.has_value())
        return;
    m_pending_width = width;
    m_pending_width = panel_width();
    emit placement_changed();
    m_settings_write_timer->start();
}

void SidebarPanel::write_shown_item_settings()
{
    m_settings_write_timer->stop();
    if (!m_shown_item.has_value() || !m_pending_width.has_value())
        return;
    auto width = *m_pending_width;
    if (m_native_items.contains(*m_shown_item)) {
        m_native_widths.set(*m_shown_item, width);
        return;
    }
    auto sidebar = Application::settings().sidebar();
    if (auto* item = sidebar.item(*m_shown_item)) {
        item->panel_width = static_cast<u16>(width);
        Application::settings().set_sidebar(AK::move(sidebar));
    }
}

void SidebarPanel::toggle_pinned()
{
    if (!m_shown_item.has_value())
        return;
    write_shown_item_settings();
    if (m_native_items.contains(*m_shown_item)) {
        m_native_pinned.set(*m_shown_item, !is_pinned());
        update_header();
        emit placement_changed();
        return;
    }
    auto sidebar = Application::settings().sidebar();
    if (auto* item = sidebar.item(*m_shown_item)) {
        item->pinned = !item->pinned;
        // NB: The settings tell the panel of the change, which places it again.
        Application::settings().set_sidebar(AK::move(sidebar));
    }
}

void SidebarPanel::sidebar_settings_changed()
{
    // A site that leaves the sidebar, or that the user turns off, goes away with its panel.
    auto const& sidebar = Application::settings().sidebar();
    Vector<String> gone;
    for (auto const& [id, site] : m_sites) {
        if (!sidebar.is_enabled(id) || !sidebar.panel_url(id).has_value())
            gone.append(id);
    }
    for (auto const& id : gone)
        forget_site(id);

    // The player goes to the music service that the user chose, in the page that it has, or shows it in place of the
    // question.
    if (sidebar.player_service != m_loaded_player_service) {
        if (auto* view = view_of(WebView::SIDEBAR_PLAYER_ID); view && sidebar.panel_url(WebView::SIDEBAR_PLAYER_ID).has_value()) {
            view->load(*sidebar.panel_url(WebView::SIDEBAR_PLAYER_ID));
            m_loaded_player_service = sidebar.player_service;
            if (auto site = m_sites.get(WebView::SIDEBAR_PLAYER_ID); site.has_value()) {
                site.value()->favicon = {};
                site.value()->unread_count.clear();
            }
        }
    }
    if (m_shown_item == WebView::SIDEBAR_PLAYER_ID && m_content_layout->currentWidget() == m_player_chooser && sidebar.panel_url(WebView::SIDEBAR_PLAYER_ID).has_value())
        show_item(*m_shown_item);
    update_header();
    emit placement_changed();
}

void SidebarPanel::choose_player_service(StringView service)
{
    auto sidebar = Application::settings().sidebar();
    sidebar.player_service = MUST(String::from_utf8(service));
    Application::settings().set_sidebar(AK::move(sidebar));
}

void SidebarPanel::update_player_service_button()
{
    auto shows_player = m_shown_item == WebView::SIDEBAR_PLAYER_ID;
    m_player_service_button->setVisible(shows_player);
    if (!shows_player)
        return;
    auto accent = Theme::accent();
    auto const& sidebar = Application::settings().sidebar();
    auto service = sidebar.player_service.has_value() ? WebView::sidebar_music_service(*sidebar.player_service) : OptionalNone {};
    m_player_service_button->setText(service.has_value() ? qstring_from_ak_string(MUST(String::from_utf8(service->name))) + QStringLiteral("  \u25BE") : QStringLiteral("Choose a service  \u25BE"));
    m_player_service_button->setIcon(service.has_value() ? gx_sidebar_item_icon(service->id, accent, HEADER_ICON_SIZE) : QIcon {});

    auto* menu = m_player_service_button->menu();
    menu->clear();
    for (auto const& choice : WebView::sidebar_music_services()) {
        auto* action = menu->addAction(gx_sidebar_item_icon(choice.id, accent, HEADER_ICON_SIZE), qstring_from_ak_string(MUST(String::from_utf8(choice.name))));
        action->setCheckable(true);
        action->setChecked(service.has_value() && service->id == choice.id);
        QObject::connect(action, &QAction::triggered, this, [id = choice.id] { choose_player_service(id); });
    }
    for (auto* choice : m_player_chooser->findChildren<QPushButton*>())
        choice->setIcon(gx_sidebar_item_icon(ak_string_from_qstring(choice->property("ladybirdMusicService").toString()), accent, HEADER_ICON_SIZE));
}

void SidebarPanel::update_header()
{
    auto is_site = m_shown_item.has_value() && m_sites.contains(*m_shown_item);
    m_title->setText(m_shown_item.has_value() ? title_of(*m_shown_item).toUpper() : QString {});
    m_back_button->setVisible(is_site);
    m_reload_button->setVisible(is_site);
    m_open_in_tab_button->setVisible(is_site);
    if (auto* view = is_site ? view_of(*m_shown_item) : nullptr)
        m_back_button->setEnabled(view->can_navigate_back());
    update_player_service_button();
    m_pin_button->setChecked(is_pinned());
    m_pin_button->setToolTip(is_pinned() ? QStringLiteral("Unpin panel") : QStringLiteral("Pin panel"));
}

void SidebarPanel::update_icons()
{
    auto const& palette = Theme::chrome_palette(*this);
    m_back_button->setIcon(create_chrome_icon(ChromeIcon::Back, palette));
    m_reload_button->setIcon(create_chrome_icon(ChromeIcon::Reload, palette));
    m_open_in_tab_button->setIcon(create_chrome_icon(ChromeIcon::ExternalLink, palette));
    m_pin_button->setIcon(create_chrome_icon(ChromeIcon::Pin, palette));

    // NB: The title takes the accent, as GX's does.
    auto title_palette = m_title->palette();
    title_palette.setColor(QPalette::WindowText, Theme::accent());
    m_title->setPalette(title_palette);
    auto font = m_title->font();
    font.setBold(true);
    font.setPixelSize(14);
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    m_title->setFont(font);
}

void SidebarPanel::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange)
        update_icons();
    QWidget::changeEvent(event);
}

void SidebarPanel::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    auto const& chrome = Theme::chrome(*this);
    painter.fillRect(rect(), chrome.sidebar);
    // NB: A line parts the panel from the page, as one does the sidebar.
    painter.fillRect(QRect(width() - 1, 0, 1, height()), chrome.divider);
}

void SidebarPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    place_resize_edge();
}

void SidebarPanel::place_resize_edge()
{
    m_resize_edge->setGeometry(width() - RESIZE_EDGE_WIDTH, 0, RESIZE_EDGE_WIDTH, height());
    m_resize_edge->raise();
}

// Dragging the panel's edge toward the page widens it, and away narrows it.
bool SidebarPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == &m_window) {
        if (event->type() == QEvent::ChildAdded) {
            if (auto* child = qobject_cast<QWidget*>(static_cast<QChildEvent*>(event)->child()); child && child != this)
                child->installEventFilter(this);
        }
        return QWidget::eventFilter(watched, event);
    }
    if (watched != m_resize_edge) {
        if (event->type() == QEvent::ZOrderChange && isVisible() && watched->objectName() == QLatin1StringView("LadybirdFieldPanel"))
            QTimer::singleShot(0, this, [this] {
                if (isVisible())
                    raise();
            });
        return QWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto* mouse_event = static_cast<QMouseEvent*>(event);
        if (mouse_event->button() != Qt::LeftButton)
            break;
        m_resize_start_x = qRound(mouse_event->globalPosition().x());
        m_resize_start_width = panel_width();
        return true;
    }
    case QEvent::MouseMove: {
        if (!m_resize_start_x.has_value())
            break;
        auto* mouse_event = static_cast<QMouseEvent*>(event);
        set_shown_item_width(m_resize_start_width + qRound(mouse_event->globalPosition().x()) - *m_resize_start_x);
        return true;
    }
    case QEvent::MouseButtonRelease:
        if (!m_resize_start_x.has_value())
            break;
        m_resize_start_x.clear();
        write_shown_item_settings();
        return true;
    case QEvent::MouseButtonDblClick:
        // NB: A double click goes back to the width that a panel starts with.
        set_shown_item_width(default_width());
        return true;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

}
