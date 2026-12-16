/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <LibWebCommon/HTML/CrossProcessId.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The browser's side of the API that the Opera GX store expects of Opera GX (see LibWeb/WebExtensions/GXStoreAPI.js),
// with which the store installs, enables and removes GX mods. It acts on GX mods only, which it knows by their CRX IDs,
// and installs one only once the user accepts it in the browser's own prompt.
class GXStore {
public:
    // Answers a request of the "gxStore" namespace of a top-level document of the store, which the caller checked.
    static void handle_request(WebContentPage&, Web::HTML::CrossProcessId document_id, u64 request_id, StringView function_name, StringView arguments_json);

    // The install of the request ended, with an error if nothing was installed.
    static void install_did_finish(u64 install_request_id, Optional<String> error);

    // Tells the store's pages of the mods that were installed, removed, enabled or disabled since they were last told.
    static void installed_extensions_did_change();
};

}
