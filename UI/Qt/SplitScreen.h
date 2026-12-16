/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <QPointer>
#include <QWidget>

namespace Ladybird {

// The room between the two panes of a split screen, which the grip between their toolbars sits over.
static constexpr int SPLIT_SCREEN_GAP = 14;
// How much of the page area the left pane of a split screen takes at least, and at most.
static constexpr float SPLIT_SCREEN_MINIMUM_FRACTION = 0.2f;
static constexpr float SPLIT_SCREEN_MAXIMUM_FRACTION = 0.8f;

// The left pane's width of a split screen as wide, as the panes and their toolbars share it.
int split_screen_left_width(int width, float fraction);

// The side of the page area that a tab dropped on it takes, beside the page shown there.
enum class SplitSide : u8 {
    Left,
    Right,
};

// The half of the page area that a tab dragged over it would take, as in GX.
class SplitDropZone final : public QWidget {
public:
    explicit SplitDropZone(QWidget* parent);

private:
    virtual void paintEvent(QPaintEvent*) override;
};

// The row of the page area: the page of the current tab alone, or the pages of a split screen side by side.
class SplitPageRow final : public QWidget {
public:
    SplitPageRow(QWidget& left, QWidget& right, QWidget* parent);

    // Shows the right pane beside the left, which takes the fraction of the row, or the left alone.
    void set_split(Optional<float> fraction);
    Optional<float> split() const { return m_fraction; }
    // While a tab is dragged over the row, the half it would take shows the drop zone, and the page shown there makes
    // way for it.
    void set_drop_preview(Optional<SplitSide>);
    Optional<SplitSide> drop_preview() const { return m_drop_preview; }
    SplitDropZone& drop_zone() const { return *m_drop_zone; }
    // The widget in the room between the panes, which resizes them, as in GX.
    void set_gap_widget(QWidget&);

    virtual QSize sizeHint() const override;
    virtual QSize minimumSizeHint() const override;

private:
    virtual void resizeEvent(QResizeEvent*) override;
    void lay_out();

    QPointer<QWidget> m_left;
    QPointer<QWidget> m_right;
    Optional<float> m_fraction;
    Optional<SplitSide> m_drop_preview;
    QPointer<QWidget> m_gap_widget;
    SplitDropZone* m_drop_zone { nullptr };
};

// The grip between the toolbars of a split screen: dragging it resizes the panes, double-clicking it shares the page
// area out evenly, and clicking it offers to swap the panes or end the split. Between the pages, it is a bar that only
// resizes them, as in GX.
class SplitGrip final : public QWidget {
public:
    enum class Style : u8 {
        Dots,
        Bar,
    };
    explicit SplitGrip(QWidget* parent, Style = Style::Dots);

    // The widget whose width the fraction is of, as the grip is dragged across it.
    void set_row(QWidget& row) { m_row = &row; }

    Function<void(float)> on_fraction_changed;
    Function<void()> on_swap;
    Function<void()> on_end;

private:
    virtual void paintEvent(QPaintEvent*) override;
    virtual void mousePressEvent(QMouseEvent*) override;
    virtual void mouseMoveEvent(QMouseEvent*) override;
    virtual void mouseReleaseEvent(QMouseEvent*) override;
    virtual void mouseDoubleClickEvent(QMouseEvent*) override;
    virtual void contextMenuEvent(QContextMenuEvent*) override;
    virtual void enterEvent(QEnterEvent*) override;
    virtual void leaveEvent(QEvent*) override;

    void show_menu(QPoint global_position);

    Style m_style { Style::Dots };
    QPointer<QWidget> m_row;
    Optional<QPoint> m_press_position;
    bool m_is_dragging { false };
    bool m_is_hovered { false };
};

}
