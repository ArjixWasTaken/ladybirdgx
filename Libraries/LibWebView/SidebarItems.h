/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/StringView.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The sections that the setup of the GX sidebar lists its items in, as GX does, in the order the sidebar shows them: the
// sites come between GX's own features and the browser's tools.
enum class SidebarSection : u8 {
    GXFeatures,
    AIServices,
    Messengers,
    SocialMedia,
    CustomWebsites,
    // NB: The player follows the sites, as in GX.
    Music,
    Browser,
};

WEBVIEW_API StringView sidebar_section_title(SidebarSection);

static constexpr auto SIDEBAR_PLAYER_ID = "player"sv;

// An item that the GX sidebar can show: one of the browser's own, which opens a page or a popover of the browser, or a
// site, which opens in a panel beside the sidebar.
struct SidebarCatalogueItem {
    StringView id;
    StringView name;
    SidebarSection section;
    // The site that a panel of the item shows, and none for the browser's own items.
    StringView url;
    bool enabled_by_default { false };

    // The player, as GX's, is a site too: the music service that the user chooses for it. See sidebar_music_services().
    bool is_player() const { return id == SIDEBAR_PLAYER_ID; }
    bool is_web_panel() const { return !url.is_empty() || is_player(); }
};

// A music service that the player of the sidebar can show.
struct SidebarMusicService {
    StringView id;
    StringView name;
    StringView url;
};

WEBVIEW_API ReadonlySpan<SidebarMusicService> sidebar_music_services();
WEBVIEW_API Optional<SidebarMusicService const&> sidebar_music_service(StringView id);

// Every built-in item, in the order the sidebar shows them unless the user orders them otherwise.
WEBVIEW_API ReadonlySpan<SidebarCatalogueItem> sidebar_catalogue();
WEBVIEW_API Optional<SidebarCatalogueItem const&> sidebar_catalogue_item(StringView id);

// The ids of sites that the user adds start with this.
static constexpr auto CUSTOM_SIDEBAR_SITE_ID_PREFIX = "custom-"sv;

}
