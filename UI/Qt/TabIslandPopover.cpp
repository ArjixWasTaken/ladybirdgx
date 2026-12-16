/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/TabIslandPopover.h>
#include <UI/Qt/Theme.h>

#include <QAbstractButton>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace Ladybird {

static constexpr int SWATCH_SIZE = 20;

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
    card().setObjectName("LadybirdBookmarkPopover");

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(12);

    m_name_field = new QLineEdit(&card());
    m_name_field->setObjectName("LadybirdTabIslandName");
    m_name_field->setPlaceholderText("Name this island");
    m_name_field->setAccessibleName("Name");
    // NB: The style sheet draws the field's focus, so the native focus ring isn't drawn over it.
    m_name_field->setAttribute(Qt::WA_MacShowFocusRect, false);
    QObject::connect(m_name_field, &QLineEdit::textEdited, this, [this](QString const& text) {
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
        button->setStyleSheet("text-align: left;");
        return button;
    };

    auto* new_tab_button = add_action_row("LadybirdTabIslandNewTab", "New tab in island");
    QObject::connect(new_tab_button, &QPushButton::clicked, this, [this] {
        close();
        if (on_new_tab)
            on_new_tab();
    });
    layout->addWidget(new_tab_button);

    auto* close_row = new QHBoxLayout;
    close_row->setContentsMargins(0, 0, 0, 0);
    m_close_button = add_action_row("LadybirdTabIslandClose", "Close island");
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
}

void TabIslandPopover::set_island(TabIsland const& island, int tab_count)
{
    m_island_id = island.id;
    m_colour = island.colour;
    m_name_field->setText(QString::fromUtf8(island.name.bytes_as_string_view().characters_without_null_termination(), island.name.bytes_as_string_view().length()));
    m_tab_count_label->setText(QString("%1 TABS").arg(tab_count));
    update_swatches();
}

void TabIslandPopover::update_swatches()
{
    for (size_t i = 0; i < m_swatches.size(); ++i)
        m_swatches[i]->setChecked(i == m_colour);
}

void TabIslandPopover::update_chrome_style(QPalette const& palette)
{
    setStyleSheet(ChromeStyle::bookmark_popover_style_sheet(palette));
    auto label_palette = m_tab_count_label->palette();
    label_palette.setColor(QPalette::WindowText, Theme::chrome(palette).muted);
    m_tab_count_label->setPalette(label_palette);
}

void TabIslandPopover::showEvent(QShowEvent* event)
{
    Popover::showEvent(event);
    m_name_field->setFocus(Qt::PopupFocusReason);
    m_name_field->selectAll();
}

}
