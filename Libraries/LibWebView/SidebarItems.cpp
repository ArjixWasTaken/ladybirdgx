/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <LibWebView/SidebarItems.h>

namespace WebView {

// NB: As in GX, the browser's own items are on until the user turns them off, and the sites are off until the user turns
//     them on.
static constexpr Array SIDEBAR_CATALOGUE {
    SidebarCatalogueItem { "mods"sv, "Mods"sv, SidebarSection::GXFeatures, {}, true },
    SidebarCatalogueItem { "shaders"sv, "Shaders"sv, SidebarSection::GXFeatures, {}, true },
    SidebarCatalogueItem { "downloads"sv, "Downloads"sv, SidebarSection::GXFeatures, {}, true },
    SidebarCatalogueItem { "extensions"sv, "Extensions"sv, SidebarSection::GXFeatures, {}, true },
    SidebarCatalogueItem { "history"sv, "History"sv, SidebarSection::GXFeatures, {}, true },
    SidebarCatalogueItem { "bookmarks"sv, "Bookmarks"sv, SidebarSection::GXFeatures, {}, true },
    SidebarCatalogueItem { "settings"sv, "Settings"sv, SidebarSection::GXFeatures, {}, true },
    SidebarCatalogueItem { "twitch"sv, "Twitch"sv, SidebarSection::GXFeatures, "https://www.twitch.tv/"sv },
    SidebarCatalogueItem { "chatgpt"sv, "ChatGPT"sv, SidebarSection::AIServices, "https://chatgpt.com/"sv },
    SidebarCatalogueItem { "gemini"sv, "Gemini"sv, SidebarSection::AIServices, "https://gemini.google.com/"sv },
    SidebarCatalogueItem { "messenger"sv, "Facebook Messenger"sv, SidebarSection::Messengers, "https://www.messenger.com/"sv },
    SidebarCatalogueItem { "whatsapp"sv, "WhatsApp"sv, SidebarSection::Messengers, "https://web.whatsapp.com/"sv },
    SidebarCatalogueItem { "discord"sv, "Discord"sv, SidebarSection::Messengers, "https://discord.com/app"sv },
    SidebarCatalogueItem { "telegram"sv, "Telegram"sv, SidebarSection::Messengers, "https://web.telegram.org/"sv },
    SidebarCatalogueItem { "slack"sv, "Slack"sv, SidebarSection::Messengers, "https://app.slack.com/client"sv },
    SidebarCatalogueItem { "instagram"sv, "Instagram"sv, SidebarSection::SocialMedia, "https://www.instagram.com/"sv },
    SidebarCatalogueItem { "x"sv, "X"sv, SidebarSection::SocialMedia, "https://x.com/"sv },
    SidebarCatalogueItem { "bluesky"sv, "Bluesky"sv, SidebarSection::SocialMedia, "https://bsky.app/"sv },
    SidebarCatalogueItem { "spotify"sv, "Spotify"sv, SidebarSection::Music, "https://open.spotify.com/"sv },
    SidebarCatalogueItem { "apple_music"sv, "Apple Music"sv, SidebarSection::Music, "https://music.apple.com/"sv },
    SidebarCatalogueItem { "youtube_music"sv, "YouTube Music"sv, SidebarSection::Music, "https://music.youtube.com/"sv },
    SidebarCatalogueItem { "tidal"sv, "Tidal"sv, SidebarSection::Music, "https://listen.tidal.com/"sv },
    SidebarCatalogueItem { "deezer"sv, "Deezer"sv, SidebarSection::Music, "https://www.deezer.com/"sv },
};

StringView sidebar_section_title(SidebarSection section)
{
    switch (section) {
    case SidebarSection::GXFeatures:
        return "GX features"sv;
    case SidebarSection::AIServices:
        return "AI services"sv;
    case SidebarSection::Messengers:
        return "Messengers"sv;
    case SidebarSection::SocialMedia:
        return "Social media"sv;
    case SidebarSection::Music:
        return "Music"sv;
    case SidebarSection::CustomWebsites:
        return "Custom websites"sv;
    }
    VERIFY_NOT_REACHED();
}

ReadonlySpan<SidebarCatalogueItem> sidebar_catalogue()
{
    return SIDEBAR_CATALOGUE.span();
}

Optional<SidebarCatalogueItem const&> sidebar_catalogue_item(StringView id)
{
    for (auto const& item : SIDEBAR_CATALOGUE) {
        if (item.id == id)
            return item;
    }
    return {};
}

}
