/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/Settings.h>
#include <LibWebView/SidebarItems.h>

static Vector<String> ids_of(WebView::SidebarSettings const& sidebar)
{
    Vector<String> ids;
    for (auto const& item : sidebar.items)
        ids.append(item.id);
    return ids;
}

TEST_CASE(the_sidebar_lists_every_built_in_item_with_the_browsers_own_on)
{
    auto sidebar = WebView::Settings::default_sidebar();
    EXPECT_EQ(sidebar.items.size(), WebView::sidebar_catalogue().size());
    for (auto const& item : WebView::sidebar_catalogue())
        EXPECT_EQ(sidebar.is_enabled(item.id), !item.is_web_panel());
    EXPECT(sidebar.panel_url("discord"sv).has_value());
    EXPECT(!sidebar.panel_url("mods"sv).has_value());
}

TEST_CASE(sidebar_settings_keep_order_switches_widths_and_added_sites)
{
    auto path = LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-sidebar-settings-{}.json", Core::System::getpid())).string();
    if (FileSystem::exists(path))
        MUST(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
    String added_id;
    {
        auto settings = WebView::Settings::create(path);
        struct Observer : WebView::SettingsObserver {
            explicit Observer(WebView::Settings& settings)
                : SettingsObserver(settings)
            {
            }
            virtual void sidebar_settings_changed() override { ++changes; }
            size_t changes { 0 };
        } observer(settings);

        auto sidebar = settings.sidebar();
        sidebar.item("discord"sv)->enabled = true;
        sidebar.item("discord"sv)->panel_width = 480;
        sidebar.item("discord"sv)->pinned = true;
        // The user moves Discord to the top of the sidebar.
        auto discord = sidebar.items.take(sidebar.items.find_first_index_if([](auto const& item) { return item.id == "discord"sv; }).value());
        sidebar.items.prepend(move(discord));
        added_id = sidebar.add_custom_site("Example"_string, URL::Parser::basic_parse("https://example.com/"sv).release_value());
        settings.set_sidebar(sidebar);
        EXPECT_EQ(observer.changes, 1u);

        // Setting the same again changes nothing.
        settings.set_sidebar(settings.sidebar());
        EXPECT_EQ(observer.changes, 1u);
    }

    auto settings = WebView::Settings::create(path);
    auto const& sidebar = settings.sidebar();
    EXPECT_EQ(sidebar.items.first().id, "discord"sv);
    EXPECT(sidebar.is_enabled("discord"sv));
    EXPECT_EQ(sidebar.item("discord"sv)->panel_width, Optional<u16> { 480 });
    EXPECT(sidebar.item("discord"sv)->pinned);
    EXPECT_EQ(added_id, "custom-1"sv);
    EXPECT(sidebar.is_enabled(added_id));
    EXPECT_EQ(sidebar.panel_url(added_id)->serialize(), "https://example.com/"sv);
    EXPECT_EQ(sidebar.items.last().id, added_id);
    MUST(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
}

TEST_CASE(sidebar_settings_drop_what_they_dont_know_and_add_what_they_miss)
{
    auto json = MUST(JsonValue::from_string(R"json({
        "items": [
            { "id": "nonsense", "enabled": true },
            { "id": "spotify", "enabled": true, "panelWidth": 10 },
            { "id": "spotify", "enabled": false },
            { "id": "custom-7", "enabled": false }
        ],
        "customSites": [
            { "id": "custom-7", "name": "Seven", "url": "https://seven.example/" },
            { "id": "custom-8", "name": "Script", "url": "javascript:alert(1)" },
            { "id": "custom-9", "name": "Nine", "url": "https://nine.example/" }
        ]
    })json"sv));
    auto sidebar = WebView::Settings::parse_sidebar(json);
    auto ids = ids_of(sidebar);
    EXPECT(!ids.contains_slow("nonsense"_string));
    EXPECT_EQ(ids.first(), "spotify"sv);
    EXPECT(sidebar.is_enabled("spotify"sv));
    EXPECT_EQ(sidebar.item("spotify"sv)->panel_width, Optional<u16> { WebView::SidebarSettings::MINIMUM_PANEL_WIDTH });
    EXPECT_EQ(sidebar.items.size(), WebView::sidebar_catalogue().size() + 2);
    EXPECT(!sidebar.is_enabled("custom-7"sv));
    EXPECT(!sidebar.custom_site("custom-8"sv));
    // An added site that the items don't list yet is on, at the end.
    EXPECT(sidebar.is_enabled("custom-9"sv));
    EXPECT_EQ(sidebar.items.last().id, "custom-9"sv);
    // Built-in items that weren't listed join with their defaults.
    EXPECT(sidebar.is_enabled("mods"sv));
    EXPECT(!sidebar.is_enabled("discord"sv));

    // The next added site never takes the id of one that was.
    EXPECT_EQ(sidebar.add_custom_site("Ten"_string, URL::Parser::basic_parse("https://ten.example/"sv).release_value()), "custom-10"sv);
    sidebar.remove_custom_site("custom-7"sv);
    EXPECT(!sidebar.item("custom-7"sv));
    EXPECT(!sidebar.custom_site("custom-7"sv));
}
