/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Span.h>
#include <AK/StringView.h>
#include <LibWebView/Forward.h>

namespace WebView {

// An extension that the browser installs by itself in a profile that it makes, from addons.mozilla.org.
struct DefaultExtension {
    // The ID of the extension, from its manifest.
    StringView id;
    // The name of its page on addons.mozilla.org.
    StringView slug;
};

WEBVIEW_API ReadonlySpan<DefaultExtension> default_extensions();

// Downloads and installs, one after another, the extensions that the settings name as yet to install. One that fails is
// tried again at the next start.
void install_default_extensions();

}
