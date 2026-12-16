/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/SplitScreen.h>
#include <UI/Qt/Theme.h>

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

namespace Ladybird {

static constexpr int SPLIT_DROP_ZONE_MARGIN = 6;

int split_screen_left_width(int width, float fraction)
{
    auto shared = max(0, width - SPLIT_SCREEN_GAP);
    return qRound(shared * clamp(fraction, SPLIT_SCREEN_MINIMUM_FRACTION, SPLIT_SCREEN_MAXIMUM_FRACTION));
}

SplitDropZone::SplitDropZone(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("LadybirdSplitDropZone");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAccessibleName("Drop tab here to split screen");
}

void SplitDropZone::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    auto const& chrome = Theme::chrome(*this);
    auto accent = ChromeStyle::chrome_accent();

    // A panel tinted with the accent, with room around it, as in GX.
    auto panel = QRectF(rect()).adjusted(SPLIT_DROP_ZONE_MARGIN, SPLIT_DROP_ZONE_MARGIN, -SPLIT_DROP_ZONE_MARGIN, -SPLIT_DROP_ZONE_MARGIN);
    auto fill = accent;
    fill.setAlphaF(0.22);
    painter.setPen(Qt::NoPen);
    painter.setBrush(chrome.toolbar);
    painter.drawRoundedRect(panel, 10, 10);
    painter.setBrush(fill);
    painter.drawRoundedRect(panel, 10, 10);

    // NB: The icon and the words sit low at the panel's start, and shrink with a narrow panel.
    auto inset = min(88.0, panel.width() / 8);
    auto left = panel.left() + inset;
    auto heading_font = font();
    heading_font.setPixelSize(clamp(qRound(panel.width() / 16), 16, 32));
    heading_font.setWeight(QFont::DemiBold);
    auto text_font = font();
    text_font.setPixelSize(clamp(qRound(panel.width() / 40), 12, 16));
    auto text_width = panel.right() - inset - left;
    auto heading_rect = QFontMetricsF(heading_font).boundingRect(QRectF(0, 0, text_width, 1000), Qt::TextWordWrap, "Use two tabs simultaneously");
    auto text_height = QFontMetricsF(text_font).height();
    auto bottom = panel.bottom() - min(88.0, panel.height() / 8);
    auto text_top = bottom - text_height;
    auto heading_top = text_top - 12 - heading_rect.height();

    // Two panes, one drawn and one to come.
    auto icon_height = 60.0;
    auto icon_top = heading_top - 40 - icon_height;
    QPen icon_pen(chrome.text, 2);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(icon_pen);
    painter.drawRoundedRect(QRectF(left, icon_top, 28, icon_height), 4, 4);
    icon_pen.setStyle(Qt::DashLine);
    icon_pen.setDashPattern({ 2, 2 });
    painter.setPen(icon_pen);
    painter.drawRoundedRect(QRectF(left + 38, icon_top, 28, icon_height), 4, 4);

    painter.setPen(chrome.text);
    painter.setFont(heading_font);
    painter.drawText(QRectF(left, heading_top, text_width, heading_rect.height()), Qt::TextWordWrap, "Use two tabs simultaneously");
    painter.setFont(text_font);
    painter.setPen(chrome.muted);
    painter.drawText(QRectF(left, text_top, text_width, text_height), Qt::AlignLeft, "Drop tab here to split screen");
}

SplitPageRow::SplitPageRow(QWidget& left, QWidget& right, QWidget* parent)
    : QWidget(parent)
    , m_left(&left)
    , m_right(&right)
{
    left.setParent(this);
    right.setParent(this);
    right.hide();
    m_drop_zone = new SplitDropZone(this);
    m_drop_zone->hide();
}

void SplitPageRow::set_split(Optional<float> fraction)
{
    m_fraction = fraction;
    lay_out();
}

void SplitPageRow::set_gap_widget(QWidget& widget)
{
    m_gap_widget = &widget;
    widget.setParent(this);
    lay_out();
}

void SplitPageRow::set_drop_preview(Optional<SplitSide> side)
{
    if (m_drop_preview == side)
        return;
    m_drop_preview = side;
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
    // The room between the panes holds the widget that resizes them, while there are two panes to resize.
    if (m_gap_widget) {
        auto shows_gap = m_fraction.has_value() && !m_drop_preview.has_value();
        m_gap_widget->setVisible(shows_gap);
        if (shows_gap) {
            auto left_width = split_screen_left_width(width(), *m_fraction);
            m_gap_widget->setGeometry(left_width, 0, SPLIT_SCREEN_GAP, height());
            m_gap_widget->raise();
        }
    }
    if (!m_fraction.has_value() && !m_drop_preview.has_value()) {
        m_right->hide();
        m_drop_zone->hide();
        m_left->show();
        m_left->setGeometry(rect());
        return;
    }
    auto left_width = split_screen_left_width(width(), m_fraction.value_or(0.5f));
    QRect left_rect { 0, 0, left_width, height() };
    QRect right_rect { left_width + SPLIT_SCREEN_GAP, 0, max(0, width() - left_width - SPLIT_SCREEN_GAP), height() };
    if (!m_drop_preview.has_value()) {
        m_drop_zone->hide();
        m_left->show();
        m_right->show();
        m_left->setGeometry(left_rect);
        m_right->setGeometry(right_rect);
        return;
    }

    // NB: A page shown alone makes way for the drop zone. Of a split screen, the pane on the zone's side makes way.
    auto drops_left = m_drop_preview == SplitSide::Left;
    m_drop_zone->setGeometry(drops_left ? left_rect : right_rect);
    m_drop_zone->show();
    m_drop_zone->raise();
    if (m_fraction.has_value()) {
        m_left->setGeometry(left_rect);
        m_right->setGeometry(right_rect);
        m_left->setVisible(!drops_left);
        m_right->setVisible(drops_left);
    } else {
        m_left->setGeometry(drops_left ? right_rect : left_rect);
        m_left->show();
        m_right->hide();
    }
}

SplitGrip::SplitGrip(QWidget* parent, Style style)
    : QWidget(parent)
    , m_style(style)
{
    setObjectName(style == Style::Bar ? "LadybirdSplitGapHandle" : "LadybirdSplitGrip");
    setCursor(Qt::SplitHCursor);
    setToolTip("Drag to resize the split screen");
    setAttribute(Qt::WA_Hover);
}

void SplitGrip::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    auto const& chrome = Theme::chrome(*this);
    if (m_style == Style::Bar) {
        // A short bar in the middle of the room between the pages, which brightens while the pointer is on it.
        auto bar_color = m_is_hovered || m_is_dragging ? chrome.text : chrome.muted;
        if (!m_is_hovered && !m_is_dragging)
            bar_color.setAlphaF(0.6);
        auto bar_height = min(40.0, height() / 3.0);
        QRectF bar { (width() - 4) / 2.0, (height() - bar_height) / 2.0, 4, bar_height };
        painter.setPen(Qt::NoPen);
        painter.setBrush(bar_color);
        painter.drawRoundedRect(bar, 2, 2);
        return;
    }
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
    if (!was_dragging && position.has_value() && m_style == Style::Dots)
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
    if (m_style == Style::Bar)
        return;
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
