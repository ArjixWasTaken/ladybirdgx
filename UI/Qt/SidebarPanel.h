/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/OwnPtr.h>
#include <AK/String.h>
#include <LibWebView/Settings.h>
#include <QIcon>
#include <QPointer>
#include <QWidget>
#include <UI/Qt/PermissionPromptPopover.h>

class QLabel;
class QStackedLayout;
class QTimer;
class QToolButton;

namespace Ladybird {

class BrowserWindow;
class WebContentView;

// The panel beside the GX sidebar, which shows one of its sites at a time, as in GX. A site loads the first time its
// panel opens, and goes on running while its panel is closed or shows another, until the window closes or the site
// leaves the sidebar.
//
// An unpinned panel lies over the page, and closes as the user goes back to the page. A pinned one sits beside the page,
// which makes room for it. Each site keeps how wide its panel is and whether it is pinned.
class SidebarPanel final
    : public QWidget
    , public WebView::SettingsObserver {
    Q_OBJECT

    // A site whose panel has opened, with what its sidebar button shows of it.
    struct Site {
        AK_MAKE_NONCOPYABLE(Site);
        AK_MAKE_NONMOVABLE(Site);

    public:
        AK_ALLOC_WITH_KMALLOC;

        Site();
        ~Site();

        String id;
        QPointer<WebContentView> view;
        Optional<u32> unread_count;
        QIcon favicon;
        PermissionPromptQueue permission_prompts;
    };

public:
    explicit SidebarPanel(BrowserWindow&);
    virtual ~SidebarPanel() override;

    // Opens the item's panel, or closes it if the panel shows it.
    void toggle(String const& id);
    void show_item(String const& id);
    void close_panel();

    Optional<String> const& shown_item() const { return m_shown_item; }
    bool is_pinned() const;
    // How wide the panel is while it shows its item.
    int panel_width() const;

    // A widget of the browser's own that the panel shows as the item, such as the setup of the sidebar.
    void set_native_item(String const& id, QString const& title, QWidget&);

    // The view of a site whose panel has opened, which none has until then.
    WebContentView* view_of(StringView id) const;
    Optional<u32> unread_count_of(StringView id) const;
    QIcon favicon_of(StringView id) const;

    template<typename Callback>
    void for_each_view(Callback&& callback)
    {
        for (auto& [id, site] : m_sites) {
            if (site->view)
                callback(*site->view);
        }
    }

signals:
    void shown_item_changed();
    // The panel was pinned or unpinned, or resized, which changes where the window puts it.
    void placement_changed();
    // The unread count or favicon of the site changed, which its sidebar button shows.
    void site_appearance_changed(QString const& id);

private:
    virtual void sidebar_settings_changed() override;
    virtual void changeEvent(QEvent*) override;
    virtual void paintEvent(QPaintEvent*) override;
    virtual void resizeEvent(QResizeEvent*) override;
    virtual bool eventFilter(QObject*, QEvent*) override;

    Site& ensure_site(String const& id);
    void forget_site(String const& id);
    QString title_of(StringView id) const;
    void update_header();
    void update_icons();
    void place_resize_edge();
    void set_shown_item_width(int);
    void toggle_pinned();
    void write_shown_item_settings();
    int default_width() const;
    void update_player_service_button();
    static void choose_player_service(StringView service);

    BrowserWindow& m_window;
    Optional<String> m_shown_item;
    HashMap<String, NonnullOwnPtr<Site>> m_sites;
    HashMap<String, QPointer<QWidget>> m_native_items;
    HashMap<String, QString> m_native_titles;
    // How the browser's own items are placed, which the settings don't keep.
    HashMap<String, bool> m_native_pinned;
    HashMap<String, int> m_native_widths;

    QWidget* m_header { nullptr };
    QLabel* m_title { nullptr };
    QToolButton* m_back_button { nullptr };
    QToolButton* m_reload_button { nullptr };
    QToolButton* m_open_in_tab_button { nullptr };
    QToolButton* m_pin_button { nullptr };
    // The player's music service, which the user changes in its header, as in GX, or chooses at first in its panel.
    QToolButton* m_player_service_button { nullptr };
    QWidget* m_player_chooser { nullptr };
    Optional<String> m_loaded_player_service;
    QWidget* m_content { nullptr };
    QStackedLayout* m_content_layout { nullptr };
    QWidget* m_resize_edge { nullptr };
    Optional<int> m_resize_start_x;
    int m_resize_start_width { 0 };
    // NB: The width goes to the settings once the edge rests, rather than at each step of a drag.
    QTimer* m_settings_write_timer { nullptr };
    Optional<int> m_pending_width;
};

}
