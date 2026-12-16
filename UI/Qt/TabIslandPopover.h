/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/TabIsland.h>

#include <QIcon>
#include <QString>

class QAbstractButton;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace Ladybird {

// The menu of a tab island, which its handle opens, as in GX: its name, its colour, buttons that open a tab in it and
// close it, and its tabs. Changes apply at once.
class TabIslandPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit TabIslandPopover(QWidget* parent);

    struct IslandTab {
        QIcon favicon;
        QString title;
    };
    void set_island(TabIsland const&, Vector<IslandTab> const&);
    // Where the island's handle is on the screen. A click there goes to the handle, and a menu that the pointer opened by
    // resting on the handle closes once the pointer leaves both.
    void set_handle(QRect global_rect, bool closes_when_left);
    void update_chrome_style(QPalette const&);
    u64 island_id() const { return m_island_id; }

    Function<void(String)> on_name_changed;
    Function<void(u8)> on_colour_chosen;
    Function<void()> on_new_tab;
    Function<void()> on_close_island;
    Function<void(size_t)> on_tab_chosen;
    Function<void()> on_handle_clicked;

private:
    virtual void showEvent(QShowEvent*) override;
    virtual void hideEvent(QHideEvent*) override;
    virtual void mousePressEvent(QMouseEvent*) override;

    void close_if_left();

    void update_swatches();

    u64 m_island_id { 0 };
    u8 m_colour { 0 };
    QLineEdit* m_name_field { nullptr };
    Vector<QAbstractButton*> m_swatches;
    QPushButton* m_new_tab_button { nullptr };
    QPushButton* m_close_button { nullptr };
    QLabel* m_tab_count_label { nullptr };
    QWidget* m_tabs_separator { nullptr };
    QVBoxLayout* m_tab_rows { nullptr };
    QRect m_handle_rect;
    bool m_closes_when_left { false };
    bool m_was_edited { false };
    QTimer* m_leave_timer { nullptr };
    int m_ticks_outside { 0 };
};

}
