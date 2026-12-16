/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/WebUIPage.h>

namespace Ladybird {

// about:newtab: the active wallpaper of GX mods, a search field, and the sites that the user visits most. A private
// window shows no sites, as they come from the history of the other windows.
class NewTabPage final : public WebUIPage {
public:
    NewTabPage(u64 web_ui_id, WebView::IsPrivate);
    virtual ~NewTabPage() override;

    virtual void received_message(String const& name, JsonValue const& data) override;

    // Tells every open new tab page of the wallpaper, as it changed.
    static void wallpaper_changed();

    // How many sites the speed dial shows.
    static constexpr size_t maximum_top_sites = 8;

private:
    void load_new_tab();
    void search(JsonValue const&);
    void open(JsonValue const&);

    WebView::IsPrivate m_is_private { WebView::IsPrivate::No };
};

}
