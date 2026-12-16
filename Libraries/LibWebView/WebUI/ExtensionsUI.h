/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/WebUI.h>

namespace WebView {

// about:extensions, which lists the extensions that the user installed, to enable, disable or remove them, and about:mods,
// which does the same for GX mods, and where the user picks which mod provides each of their features.
class ExtensionsUI final : public WebUI {
    WEB_UI(ExtensionsUI);

public:
    virtual ~ExtensionsUI() override;

    // Tells every open page to list the installed extensions anew.
    static void installed_extensions_changed();
    // The picks of GX mods changed, so every open about:mods shows them as they are now.
    static void gx_mod_selection_changed();

private:
    virtual void register_interfaces() override;

    void load_extensions();

    // about:mods, the hub of the features of GX mods.
    void register_mods_hub_interfaces();
    void load_mods_hub();
    void load_mod_previews(JsonValue const&);
    void load_mod_suggestions();
    void send_mod_suggestions();
};

}
