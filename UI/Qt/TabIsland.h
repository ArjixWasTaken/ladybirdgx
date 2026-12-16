/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/StringView.h>
#include <AK/Types.h>

#include <QColor>

namespace Ladybird {

// A run of tabs that belong together, as GX's tab islands: framed in its colour in the horizontal tab strip, with a
// handle that collapses it to the handle alone. A window keeps its islands, and each of its tabs names the island it is
// in, if any.
struct TabIsland {
    u64 id { 0 };
    String name;
    u8 colour { 0 };
    bool collapsed { false };
};

// The colours an island can take, in the order GX offers them.
static constexpr u8 TAB_ISLAND_COLOUR_COUNT = 10;

// The colour, which stands out on the toolbar of a dark or a light window.
QColor tab_island_colour(u8 colour, bool dark);
StringView tab_island_colour_name(u8 colour);

}
