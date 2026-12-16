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

class QAbstractButton;
class QLabel;
class QLineEdit;
class QPushButton;

namespace Ladybird {

// The menu of a tab island, which its handle opens, as in GX: its name, its colour, and buttons that open a tab in it
// and close it. Changes apply at once.
class TabIslandPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit TabIslandPopover(QWidget* parent);

    void set_island(TabIsland const&, int tab_count);
    void update_chrome_style(QPalette const&);
    u64 island_id() const { return m_island_id; }

    Function<void(String)> on_name_changed;
    Function<void(u8)> on_colour_chosen;
    Function<void()> on_new_tab;
    Function<void()> on_close_island;

private:
    virtual void showEvent(QShowEvent*) override;

    void update_swatches();

    u64 m_island_id { 0 };
    u8 m_colour { 0 };
    QLineEdit* m_name_field { nullptr };
    Vector<QAbstractButton*> m_swatches;
    QPushButton* m_close_button { nullptr };
    QLabel* m_tab_count_label { nullptr };
};

}
