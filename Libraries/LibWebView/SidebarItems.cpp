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
    SidebarCatalogueItem { SIDEBAR_PLAYER_ID, "Player"sv, SidebarSection::Music, {}, true },
    SidebarCatalogueItem { "downloads"sv, "Downloads"sv, SidebarSection::Browser, {}, true },
    SidebarCatalogueItem { "extensions"sv, "Extensions"sv, SidebarSection::Browser, {}, true },
    SidebarCatalogueItem { "history"sv, "History"sv, SidebarSection::Browser, {}, true },
    SidebarCatalogueItem { "bookmarks"sv, "Bookmarks"sv, SidebarSection::Browser, {}, true },
    SidebarCatalogueItem { "settings"sv, "Settings"sv, SidebarSection::Browser, {}, true },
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
    case SidebarSection::Browser:
        return "Browser"sv;
    }
    VERIFY_NOT_REACHED();
}

static constexpr Array MUSIC_SERVICES {
    SidebarMusicService { "spotify"sv, "Spotify"sv, "https://open.spotify.com/"sv },
    SidebarMusicService { "apple_music"sv, "Apple Music"sv, "https://music.apple.com/"sv },
    SidebarMusicService { "youtube_music"sv, "YouTube Music"sv, "https://music.youtube.com/"sv },
    SidebarMusicService { "tidal"sv, "Tidal"sv, "https://listen.tidal.com/"sv },
    SidebarMusicService { "deezer"sv, "Deezer"sv, "https://www.deezer.com/"sv },
};

ReadonlySpan<SidebarMusicService> sidebar_music_services()
{
    return MUSIC_SERVICES;
}

Optional<SidebarMusicService const&> sidebar_music_service(StringView id)
{
    for (auto const& service : MUSIC_SERVICES) {
        if (service.id == id)
            return service;
    }
    return {};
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
