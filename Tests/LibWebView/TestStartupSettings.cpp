/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/DefaultExtensions.h>
#include <LibWebView/Settings.h>

static ByteString settings_path()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-startup-settings-{}.json", Core::System::getpid())).string();
}

static void remove_settings_file()
{
    if (FileSystem::exists(settings_path()))
        MUST(FileSystem::remove(settings_path(), FileSystem::RecursionMode::Disallowed));
}

static void write_settings_file(StringView contents)
{
    auto file = MUST(Core::File::open(settings_path(), Core::File::OpenMode::Write));
    MUST(file->write_until_depleted(contents.bytes()));
}

TEST_CASE(restoring_the_previous_session_is_off_by_default)
{
    remove_settings_file();

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.restore_previous_session());
}

TEST_CASE(restoring_the_previous_session_is_persistent)
{
    remove_settings_file();

    {
        auto settings = WebView::Settings::create(settings_path());
        settings.set_restore_previous_session(true);
    }

    {
        auto settings = WebView::Settings::create(settings_path());
        EXPECT(settings.restore_previous_session());
        settings.set_restore_previous_session(false);
    }

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.restore_previous_session());
    remove_settings_file();
}

TEST_CASE(a_non_boolean_saved_value_leaves_restoring_off)
{
    remove_settings_file();
    write_settings_file(R"({"restorePreviousSession":"yes"})"sv);

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.restore_previous_session());
    remove_settings_file();
}

TEST_CASE(only_a_new_profile_installs_the_default_extensions)
{
    remove_settings_file();

    // A profile without settings is new, and the browser installs the default extensions there, and keeps the ones that
    // are left to install.
    {
        auto settings = WebView::Settings::create(settings_path());
        EXPECT_EQ(settings.default_extensions_to_install().size(), WebView::default_extensions().size());
        settings.did_install_default_extension(WebView::default_extensions()[0].id);
    }
    {
        auto settings = WebView::Settings::create(settings_path());
        EXPECT_EQ(settings.default_extensions_to_install().size(), WebView::default_extensions().size() - 1);
        EXPECT(!settings.default_extensions_to_install().contains_slow(WebView::default_extensions()[0].id));
    }

    // Settings that a browser wrote before it installed extensions by itself are of an existing profile.
    write_settings_file(R"({"firstRunComplete":true})"sv);
    auto settings = WebView::Settings::create(settings_path());
    EXPECT(settings.default_extensions_to_install().is_empty());
    remove_settings_file();
}
