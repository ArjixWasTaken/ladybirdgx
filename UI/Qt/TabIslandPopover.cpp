/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/TabIslandPopover.h>
#include <UI/Qt/Theme.h>

#include <QAbstractButton>
#include <QCursor>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int SWATCH_SIZE = 20;
static constexpr int TAB_TITLE_MAX_WIDTH = 240;
// A menu that the pointer opened closes after the pointer has been away from it and the handle for this many checks.
static constexpr int LEAVE_CHECK_INTERVAL_MS = 100;
static constexpr int LEAVE_CHECKS_BEFORE_CLOSING = 3;

// A round swatch of an island's colour, ringed while it is the island's.
class TabIslandSwatch final : public QAbstractButton {
public:
    TabIslandSwatch(u8 colour, QWidget* parent)
        : QAbstractButton(parent)
        , m_colour(colour)
    {
        setCheckable(true);
        setFixedSize(SWATCH_SIZE, SWATCH_SIZE);
        setCursor(Qt::PointingHandCursor);
        auto name = tab_island_colour_name(colour);
        setAccessibleName(QString::fromUtf8(name.characters_without_null_termination(), name.length()));
        setToolTip(accessibleName());
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        auto colour = tab_island_colour(m_colour, Theme::is_dark(palette()));
        auto bounds = QRectF(rect()).adjusted(1, 1, -1, -1);
        if (isChecked() || underMouse()) {
            painter.setPen(QPen(isChecked() ? Theme::chrome(*this).text : Theme::chrome(*this).muted, 1.5));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(bounds);
            bounds.adjust(3, 3, -3, -3);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(colour);
        painter.drawEllipse(bounds);
    }

    u8 m_colour { 0 };
};

TabIslandPopover::TabIslandPopover(QWidget* parent)
    : Popover(parent)
{
    setObjectName("LadybirdTabIslandPopover");
    setAccessibleName("Island");
    card().setObjectName("LadybirdTabIslandCard");

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(10, 12, 10, 10);
    layout->setSpacing(6);

    m_name_field = new QLineEdit(&card());
    m_name_field->setObjectName("LadybirdTabIslandName");
    m_name_field->setPlaceholderText("Tab island name");
    m_name_field->setAccessibleName("Name");
    // NB: The style sheet draws the field's focus, so the native focus ring isn't drawn over it.
    m_name_field->setAttribute(Qt::WA_MacShowFocusRect, false);
    QObject::connect(m_name_field, &QLineEdit::textEdited, this, [this](QString const& text) {
        m_was_edited = true;
        if (on_name_changed)
            on_name_changed(ak_string_from_qstring(text.trimmed()));
    });
    QObject::connect(m_name_field, &QLineEdit::returnPressed, this, [this] { close(); });
    layout->addWidget(m_name_field);

    auto* swatches = new QHBoxLayout;
    swatches->setContentsMargins(0, 0, 0, 0);
    swatches->setSpacing(6);
    for (u8 colour = 0; colour < TAB_ISLAND_COLOUR_COUNT; ++colour) {
        auto* swatch = new TabIslandSwatch(colour, &card());
        swatch->setObjectName(QString("LadybirdTabIslandColour_%1").arg(colour));
        QObject::connect(swatch, &QAbstractButton::clicked, this, [this, colour] {
            m_colour = colour;
            update_swatches();
            if (on_colour_chosen)
                on_colour_chosen(colour);
        });
        swatches->addWidget(swatch);
        m_swatches.append(swatch);
    }
    layout->addLayout(swatches);

    auto add_action_row = [&](char const* object_name, QString const& text) {
        auto* button = new QPushButton(text, &card());
        button->setObjectName(object_name);
        button->setFlat(true);
        button->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        button->setIconSize({ 16, 16 });
        return button;
    };

    m_new_tab_button = add_action_row("LadybirdTabIslandNewTab", "New tab in tab island");
    QObject::connect(m_new_tab_button, &QPushButton::clicked, this, [this] {
        close();
        if (on_new_tab)
            on_new_tab();
    });
    layout->addWidget(m_new_tab_button);

    auto* close_row = new QHBoxLayout;
    close_row->setContentsMargins(0, 0, 0, 0);
    m_close_button = add_action_row("LadybirdTabIslandClose", "Close tab island");
    QObject::connect(m_close_button, &QPushButton::clicked, this, [this] {
        close();
        if (on_close_island)
            on_close_island();
    });
    close_row->addWidget(m_close_button, 1);
    m_tab_count_label = new QLabel(&card());
    m_tab_count_label->setObjectName("LadybirdTabIslandTabCount");
    close_row->addWidget(m_tab_count_label);
    layout->addLayout(close_row);

    m_tabs_separator = new QWidget(&card());
    m_tabs_separator->setFixedHeight(1);
    m_tabs_separator->setAutoFillBackground(true);
    layout->addWidget(m_tabs_separator);
    m_tab_rows = new QVBoxLayout;
    m_tab_rows->setContentsMargins(0, 0, 0, 0);
    m_tab_rows->setSpacing(0);
    layout->addLayout(m_tab_rows);

    m_leave_timer = new QTimer(this);
    m_leave_timer->setInterval(LEAVE_CHECK_INTERVAL_MS);
    QObject::connect(m_leave_timer, &QTimer::timeout, this, [this] { close_if_left(); });
}

void TabIslandPopover::set_handle(QRect global_rect, bool closes_when_left)
{
    m_handle_rect = global_rect;
    m_closes_when_left = closes_when_left;
}

// NB: Once the name was typed in, the menu stays until it's closed, so the pointer moving away doesn't take the field.
void TabIslandPopover::close_if_left()
{
    if (!m_closes_when_left || m_was_edited || !isVisible()) {
        m_leave_timer->stop();
        return;
    }
    auto position = QCursor::pos();
    auto card_rect = QRect(card().mapToGlobal(QPoint(0, 0)), card().size());
    // The gap between the handle and the card counts as either, so the pointer can cross it.
    auto bridge = m_handle_rect.united(QRect(m_handle_rect.left(), m_handle_rect.bottom(), m_handle_rect.width(), card_rect.top() - m_handle_rect.bottom() + 1));
    if (card_rect.contains(position) || bridge.contains(position)) {
        m_ticks_outside = 0;
        return;
    }
    if (++m_ticks_outside >= LEAVE_CHECKS_BEFORE_CLOSING) {
        m_leave_timer->stop();
        close();
    }
}

void TabIslandPopover::mousePressEvent(QMouseEvent* event)
{
    // A press on the handle, which the open menu takes from the tab bar, collapses or expands the island.
    if (event->button() == Qt::LeftButton && m_handle_rect.contains(event->globalPosition().toPoint())) {
        event->accept();
        close();
        if (on_handle_clicked)
            on_handle_clicked();
        return;
    }
    Popover::mousePressEvent(event);
}

void TabIslandPopover::hideEvent(QHideEvent* event)
{
    m_leave_timer->stop();
    Popover::hideEvent(event);
}

void TabIslandPopover::set_island(TabIsland const& island, Vector<IslandTab> const& tabs)
{
    m_island_id = island.id;
    m_colour = island.colour;
    m_name_field->setText(QString::fromUtf8(island.name.bytes_as_string_view().characters_without_null_termination(), island.name.bytes_as_string_view().length()));
    m_tab_count_label->setText(QString("%1 TABS").arg(tabs.size()));
    update_swatches();

    // The island's tabs, each of which a click selects.
    while (auto* item = m_tab_rows->takeAt(0)) {
        if (auto* widget = item->widget())
            widget->deleteLater();
        delete item;
    }
    for (size_t i = 0; i < tabs.size(); ++i) {
        auto* row = new QPushButton(&card());
        row->setObjectName("LadybirdTabIslandTab");
        row->setFlat(true);
        row->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        row->setIcon(tabs[i].favicon);
        row->setIconSize({ 16, 16 });
        row->setText(row->fontMetrics().elidedText(tabs[i].title, Qt::ElideRight, TAB_TITLE_MAX_WIDTH));
        row->setToolTip(tabs[i].title);
        QObject::connect(row, &QPushButton::clicked, this, [this, i] {
            close();
            if (on_tab_chosen)
                on_tab_chosen(i);
        });
        m_tab_rows->addWidget(row);
    }
    m_tabs_separator->setVisible(!tabs.is_empty());
}

void TabIslandPopover::update_swatches()
{
    for (size_t i = 0; i < m_swatches.size(); ++i)
        m_swatches[i]->setChecked(i == m_colour);
}

void TabIslandPopover::update_chrome_style(QPalette const& palette)
{
    setStyleSheet(ChromeStyle::tab_island_popover_style_sheet(palette));
    auto icon_colour = Theme::panel().body;
    m_new_tab_button->setIcon(create_chrome_icon(ChromeIcon::NewTab, icon_colour));
    m_close_button->setIcon(create_chrome_icon(ChromeIcon::Close, icon_colour));
    auto label_palette = m_tab_count_label->palette();
    label_palette.setColor(QPalette::WindowText, Theme::chrome(palette).muted);
    m_tab_count_label->setPalette(label_palette);
    auto separator_palette = m_tabs_separator->palette();
    separator_palette.setColor(QPalette::Window, Theme::panel().separator);
    m_tabs_separator->setPalette(separator_palette);
}

void TabIslandPopover::showEvent(QShowEvent* event)
{
    Popover::showEvent(event);
    m_name_field->setFocus(Qt::PopupFocusReason);
    m_name_field->selectAll();
    m_was_edited = false;
    m_ticks_outside = 0;
    if (m_closes_when_left)
        m_leave_timer->start();
}

}
