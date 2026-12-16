/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <LibGfx/Color.h>
#include <LibWebView/Export.h>
#include <LibWebView/ExtensionRegistry.h>

// What the browser applies of GX mods: the colors of the active theme, and the files of the active wallpaper. See
// ExtensionRegistry::active_gx_appearance().
namespace WebView::GXModAppearance {

// A color of a theme, from its HSL as GX mods give it, with saturation and lightness in percent: {"h","s","l"}.
WEBVIEW_API Optional<Gfx::Color> color_of_hsl(JsonValue const&);

// The values of the color variables of ladybird.css that the active theme sets on Ladybird's own pages:
// {"modName": "…", "light": {"--accent": "#…", …}, "dark": {…}}, or {} while the theme is off. Each value is a color
// that the browser made, which keeps the contrast that the page's own colors have.
WEBVIEW_API JsonValue page_theme(JsonValue const& theme);

// Reads a file of the active wallpaper, from memory if it was read already, and calls back on this thread with its
// bytes, or nothing if it could not be read.
using OnWallpaperFile = Function<void(Optional<ByteBuffer>)>;
WEBVIEW_API void read_wallpaper_file(ExtensionRegistry::GxModFile const&, OnWallpaperFile);

// Reads a file of a mod in the background, without keeping it, and calls back on this thread with its bytes, or nothing
// if it could not be read or is longer than the size.
WEBVIEW_API void read_file(ExtensionRegistry::GxModFile const&, u64 maximum_size, OnWallpaperFile);

// The longest sound of a mod that the browser serves.
constexpr u64 maximum_sound_file_size = 16 * MiB;

// Forgets the files of wallpapers that were read, as the wallpaper changed.
WEBVIEW_API void forget_wallpaper_files();

// The longest file of a wallpaper that the browser serves.
constexpr u64 maximum_wallpaper_file_size = 64 * MiB;

}
