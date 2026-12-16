/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibGfx/Point.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibIPC/Forward.h>
#include <LibWebView/Export.h>
#include <LibWebView/ExtensionRegistry.h>

namespace WebView {

// An image of a frame of a cursor of a GX mod, at one of the sizes that the cursor comes in.
struct GxCursorImage {
    Gfx::ShareableBitmap bitmap;
    Gfx::IntPoint hotspot;
};

// A step of the animation of a cursor: the frame that it shows, and for how long.
struct GxCursorStep {
    u32 frame { 0 };
    u32 duration_ms { 0 };
};

// A cursor of a GX mod, for one cursor type (such as "POINTER" or "I_BEAM"): its frames, each of its images largest
// first, and the steps of its animation, of which a still cursor has one.
struct GxCursor {
    String kind;
    Vector<Vector<GxCursorImage>> frames;
    Vector<GxCursorStep> steps;
};

// Reads the files of the active cursors of GX mods, and decodes their images, in the background, and calls back on
// this thread with each cursor that could be read. A file that is not a cursor is left out.
WEBVIEW_API void load_gx_cursors(ExtensionRegistry::GxCursorFiles, Function<void(Vector<GxCursor>)>);

}

namespace IPC {

template<>
WEBVIEW_API ErrorOr<void> encode(Encoder&, WebView::GxCursorImage const&);
template<>
WEBVIEW_API ErrorOr<WebView::GxCursorImage> decode(Decoder&);

template<>
WEBVIEW_API ErrorOr<void> encode(Encoder&, WebView::GxCursorStep const&);
template<>
WEBVIEW_API ErrorOr<WebView::GxCursorStep> decode(Decoder&);

template<>
WEBVIEW_API ErrorOr<void> encode(Encoder&, WebView::GxCursor const&);
template<>
WEBVIEW_API ErrorOr<WebView::GxCursor> decode(Decoder&);

}
