/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <UI/Qt/TabIsland.h>

namespace Ladybird {

struct TabIslandColour {
    StringView name;
    QRgb dark;
    QRgb light;
};

// NB: The light variants are deep enough to stand out on a light toolbar, as the dark ones are on a dark one.
static constexpr Array<TabIslandColour, TAB_ISLAND_COLOUR_COUNT> tab_island_colours { {
    { "Red"sv, 0xff2f55, 0xd9123a },
    { "Orange"sv, 0xff7a1a, 0xc95500 },
    { "Yellow"sv, 0xffd21f, 0x9a7b00 },
    { "White"sv, 0xe8e8ef, 0x6b6b78 },
    { "Purple"sv, 0xa64dff, 0x8a2be2 },
    { "Indigo"sv, 0x6a5cff, 0x4b3fe0 },
    { "Blue"sv, 0x3d8bff, 0x1f6ae0 },
    { "Cyan"sv, 0x2fd5ff, 0x0a87a8 },
    { "Teal"sv, 0x2ff0b0, 0x0c8f67 },
    { "Green"sv, 0x5ce62e, 0x2b8f12 },
} };

QColor tab_island_colour(u8 colour, bool dark)
{
    auto const& entry = tab_island_colours[colour % TAB_ISLAND_COLOUR_COUNT];
    return QColor::fromRgb(dark ? entry.dark : entry.light);
}

StringView tab_island_colour_name(u8 colour)
{
    return tab_island_colours[colour % TAB_ISLAND_COLOUR_COUNT].name;
}

}
