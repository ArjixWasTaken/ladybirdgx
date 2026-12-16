/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWebView/Settings.h>
#include <QScrollArea>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace Ladybird {

// The setup of the GX sidebar, as GX's: its items in sections, each with a switch that shows or hides it in the sidebar,
// and the sites that the user added, with a form to add another. The panel beside the sidebar shows it.
class SidebarSetupPanel final
    : public QScrollArea
    , public WebView::SettingsObserver {
public:
    explicit SidebarSetupPanel(QWidget* parent);

private:
    virtual void sidebar_settings_changed() override;
    virtual void changeEvent(QEvent*) override;

    void rebuild();
    void update_switches();
    void update_style();
    void add_website();
    // What the setup lists, which it is rebuilt for once it changes, rather than for a switch that the user flips.
    Vector<String> listed_items() const;

    QWidget* m_contents { nullptr };
    QVBoxLayout* m_layout { nullptr };
    Vector<String> m_listed_items;
    bool m_shows_more_messengers { false };
    bool m_shows_website_form { false };
    bool m_is_updating_style { false };
    QLineEdit* m_url_field { nullptr };
    QLineEdit* m_name_field { nullptr };
    QLabel* m_website_error { nullptr };
};

}
