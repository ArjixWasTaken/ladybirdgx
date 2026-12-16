/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/SplitScreen.h>
#include <UI/Qt/Theme.h>

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

namespace Ladybird {

int split_screen_left_width(int width, float fraction)
{
    auto shared = max(0, width - SPLIT_SCREEN_GAP);
    return qRound(shared * clamp(fraction, SPLIT_SCREEN_MINIMUM_FRACTION, SPLIT_SCREEN_MAXIMUM_FRACTION));
}

SplitPageRow::SplitPageRow(QWidget& left, QWidget& right, QWidget* parent)
    : QWidget(parent)
    , m_left(&left)
    , m_right(&right)
{
    left.setParent(this);
    right.setParent(this);
    right.hide();
}

void SplitPageRow::set_split(Optional<float> fraction)
{
    m_fraction = fraction;
    if (m_right)
        m_right->setVisible(fraction.has_value());
    lay_out();
}

QSize SplitPageRow::sizeHint() const
{
    return m_left ? m_left->sizeHint() : QSize {};
}

QSize SplitPageRow::minimumSizeHint() const
{
    return m_left ? m_left->minimumSizeHint() : QSize {};
}

void SplitPageRow::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    lay_out();
}

void SplitPageRow::lay_out()
{
    if (!m_left || !m_right)
        return;
    if (!m_fraction.has_value()) {
        m_left->setGeometry(rect());
        return;
    }
    auto left_width = split_screen_left_width(width(), *m_fraction);
    m_left->setGeometry(0, 0, left_width, height());
    m_right->setGeometry(left_width + SPLIT_SCREEN_GAP, 0, max(0, width() - left_width - SPLIT_SCREEN_GAP), height());
}

SplitGrip::SplitGrip(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("LadybirdSplitGrip");
    setCursor(Qt::SplitHCursor);
    setToolTip("Drag to resize the split screen");
    setAttribute(Qt::WA_Hover);
}

void SplitGrip::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    auto const& chrome = Theme::chrome(*this);
    // NB: The grip lights up while the pointer is on it, as it can be dragged.
    if (m_is_hovered || m_is_dragging) {
        auto fill = chrome.hover;
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 6, -1, -6), 4, 4);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(chrome.icon);
    auto center = QRectF(rect()).center();
    for (int dot = -1; dot <= 1; ++dot)
        painter.drawEllipse(QPointF(center.x(), center.y() + dot * 5), 1.6, 1.6);
}

void SplitGrip::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    m_press_position = event->globalPosition().toPoint();
    m_is_dragging = false;
    event->accept();
}

void SplitGrip::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_press_position.has_value() || !m_row)
        return;
    if (!m_is_dragging && (event->globalPosition().toPoint() - *m_press_position).manhattanLength() < 3)
        return;
    m_is_dragging = true;
    update();
    auto x = m_row->mapFromGlobal(event->globalPosition().toPoint()).x();
    auto shared = max(1, m_row->width() - SPLIT_SCREEN_GAP);
    auto fraction = clamp(static_cast<float>(x - SPLIT_SCREEN_GAP / 2) / shared, SPLIT_SCREEN_MINIMUM_FRACTION, SPLIT_SCREEN_MAXIMUM_FRACTION);
    if (on_fraction_changed)
        on_fraction_changed(fraction);
}

void SplitGrip::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    auto was_dragging = exchange(m_is_dragging, false);
    auto position = exchange(m_press_position, {});
    update();
    // A click that doesn't drag offers what else the grip does.
    if (!was_dragging && position.has_value())
        show_menu(mapToGlobal(QPoint(width() / 2, height())));
}

void SplitGrip::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && on_fraction_changed)
        on_fraction_changed(0.5f);
    m_press_position = {};
}

void SplitGrip::contextMenuEvent(QContextMenuEvent* event)
{
    show_menu(event->globalPos());
}

void SplitGrip::enterEvent(QEnterEvent* event)
{
    m_is_hovered = true;
    update();
    QWidget::enterEvent(event);
}

void SplitGrip::leaveEvent(QEvent* event)
{
    m_is_hovered = false;
    update();
    QWidget::leaveEvent(event);
}

void SplitGrip::show_menu(QPoint global_position)
{
    auto* menu = new QMenu(this);
    menu->setObjectName("LadybirdSplitGripMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto* swap = menu->addAction("&Swap Sides");
    swap->setObjectName("LadybirdSplitSwapAction");
    QObject::connect(swap, &QAction::triggered, this, [this] {
        if (on_swap)
            on_swap();
    });
    auto* end = menu->addAction("&Close Split Screen");
    end->setObjectName("LadybirdSplitEndAction");
    QObject::connect(end, &QAction::triggered, this, [this] {
        if (on_end)
            on_end();
    });
    menu->popup(global_position);
}

}
