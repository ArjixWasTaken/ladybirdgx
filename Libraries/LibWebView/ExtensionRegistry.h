/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/JsonValue.h>
#include <AK/NonnullRefPtr.h>
#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWebView/Export.h>
#include <LibWebView/Extension.h>
#include <LibWebView/Forward.h>

namespace WebView::FFI {

struct ExtensionRegistry;

}

namespace WebView {

// A group of what an extension may do, with its heading, in plain words that the UI shows as plain text.
struct ExtensionPermissionGroup {
    String heading;
    Vector<String> lines;
};

// What the user is asked before an extension is installed, all of it in words that the UI lays out as plain text.
struct ExtensionInstallPrompt {
    u64 request_id { 0 };
    // Whether the extension updates one that is installed.
    bool is_update { false };
    String title;
    String version_line;
    // What comes before the groups, which are what the extension may do, or what an update adds.
    String intro;
    Vector<ExtensionPermissionGroup> groups;
    // What comes before the groups of what an update keeps, if it keeps anything.
    Optional<String> kept_intro;
    Vector<ExtensionPermissionGroup> kept_groups;
    String notice;
    // Whether the extension replaces one with the same ID that is loaded from a folder, whose data is deleted.
    bool replaces_folder_copy { false };
};

// What the user is asked before an extension gets optional permissions that one of its pages requested, all of it in
// words that the UI lays out as plain text.
struct ExtensionPermissionPrompt {
    u64 request_id { 0 };
    String title;
    String intro;
    Vector<ExtensionPermissionGroup> groups;
};

// Why an extension could not be installed, or an installed one could not load: what the user is told, one short sentence
// for a dialog, and the details, for the terminal.
struct ExtensionError {
    String message;
    String detail;
};

// An extension that the user installed.
struct InstalledExtension {
    String id;
    String name;
    String version;
    bool enabled { false };
    bool is_loaded { false };
    bool is_update_pending { false };
    // Marked removed, as while it was loaded.
    bool removed { false };
    // Removed, and deleted at the next start, rather than removed by a removal that failed.
    bool is_removal_pending { false };
    // An Opera GX mod, rather than an extension. See gx_mod.rs.
    bool is_gx_mod { false };
    // The CRX ID of a GX mod, which its ID is made from, and which the GX store knows it by.
    Optional<String> crx_id;
};

// What became of an extension that the user installed, enabled or removed.
enum class InstalledExtensionChange : u8 {
    // Nothing, as for an install that the user declined.
    Nothing,
    // The change takes effect at the next start, as the extension is loaded.
    AtNextStart,
    // The extension may load now, which load_installed() does.
    LoadNow,
    // The extension is loaded, and stops now, which unloading it does.
    UnloadNow,
    // The extension is loaded, and a new version of it runs now, which unloading it and then load_installed() do.
    ReloadNow,
    Done,
};

// Whether a browser owns its profile, as the one browser of the profile that runs with a UI does, rather than running
// next to that one, as a headless browser may.
enum class ProfileOwnership : u8 {
    Owner,
    NotOwner,
};

// The WebExtensions that the browser has loaded. The Hub is the authority on them: which extensions there are, what
// their files are, and what each may do.
class WEBVIEW_API ExtensionRegistry {
    AK_MAKE_NONCOPYABLE(ExtensionRegistry);
    AK_MAKE_NONMOVABLE(ExtensionRegistry);

public:
    AK_ALLOC_WITH_KMALLOC;

    // The extensions keep their UUIDs in the file at the path, or only in memory if there is none. Their messages are
    // in the user's locale, such as "en-US", as far as they have it.
    ExtensionRegistry(Optional<ByteString> uuids_path, StringView ui_locale);
    ~ExtensionRegistry();
    // Stops each extension as the browser exits, while the registry can still be reached: the requests that wait for
    // their listeners go on, and may reach the next listeners.
    void unload_all_for_exit();

    // Forgets the UUID of the extension with the ID and the directory that the ID is bound to, as the user asked with
    // --forget-extension.
    ErrorOr<void, String> forget(StringView id);

    // Whether the toolbar button of the extension with the ID shows in the toolbar, rather than only in the extensions
    // menu. Each one does until the user takes it off.
    bool is_pinned_to_toolbar(StringView id) const;
    ErrorOr<void, String> set_pinned_to_toolbar(StringView id, bool pinned);

    // Gives the extension with the ID the UUID, which is never written to the file, so that tests know its URLs.
    ErrorOr<void, String> pin_uuid_for_testing(StringView id, StringView uuid);

    // Loads the extension in the directory, which must be an absolute path.
    ErrorOr<NonnullRefPtr<Extension>, String> load(StringView directory);
    // Loads the extension in the directory as a new one, with an ID of its own if its manifest declares none, so that a
    // test can load it once for each copy of itself that runs.
    ErrorOr<NonnullRefPtr<Extension>, String> load_with_new_id_for_testing(StringView directory);
    // Forgets the extension, which stops it, so that another with its ID may load. See Application::unload_extension().
    void unload(Extension&);
    // Notes that the extension was told that it was installed or updated, so that it is not told again as it next loads.
    void did_deliver_install_event(Extension const&);
    // Holds the requests that the blocking webRequest listeners of the extension's background page in its last session
    // match, as other browsers do at start, until Extension::clear_primed_web_request_listeners().
    void prime_web_request_listeners(Extension&);
    // Keeps the blocking webRequest listeners of the document, the background page of the extension, for its next start.
    void record_blocking_web_request_listeners(Extension const&, Web::HTML::CrossProcessId background_document);
    // Loads the extension with the ID, which was unloaded, again from where it last loaded, so that what changed in its
    // files applies.
    ErrorOr<NonnullRefPtr<Extension>, String> load_again(StringView id);

    // The origins of the extension UUIDs that were forgotten since the last call, whose site data is to be deleted.
    Vector<String> take_forgotten_origins();
    // The storage keys of the origins of extensions are those from the first up to the end, but not the end.
    struct StorageKeyRange {
        String first;
        String end;
    };
    static StorageKeyRange storage_key_range();
    void find_orphaned_origins(ReadonlySpan<String> storage_keys);
    // The warnings about the list of installed extensions, given once. See installed.rs.
    Vector<String> take_installed_warnings();
    // Gives the IDs of the installed extensions that load at the start. The browser that owns the profile first deletes
    // those that the user removed, and the packages of installs that were never answered.
    Vector<String> prepare_installed_for_start(ProfileOwnership, Vector<String>& warnings);
    ErrorOr<NonnullRefPtr<Extension>, ExtensionError> load_installed(StringView id);
    // Copies the package at the path into the profile and checks it, for the user to accept or decline.
    ErrorOr<ExtensionInstallPrompt, ExtensionError> begin_install(StringView path);
    // As begin_install(), for a package that the browser downloaded, which must be the GX mod with the ID.
    ErrorOr<ExtensionInstallPrompt, ExtensionError> begin_gx_mod_install(ReadonlyBytes package, StringView expected_id);
    // As begin_install(), for a package that the browser downloaded, which must be the extension with the ID.
    ErrorOr<ExtensionInstallPrompt, ExtensionError> begin_package_install(ReadonlyBytes package, StringView expected_id);
    // Keeps the installed extension with the ID, which is yet to load, from being told of its install, as for one that
    // the browser installed by itself.
    bool skip_install_event(StringView id);
    struct InstallAnswer {
        String id;
        InstalledExtensionChange change { InstalledExtensionChange::Nothing };
    };
    ErrorOr<InstallAnswer, ExtensionError> answer_install(u64 request_id, bool accepted);
    Vector<InstalledExtension> installed() const;
    // What the user is asked before the extension gets the permissions, as JSON that permissions.request() made, or
    // nothing if it gets them without asking. Returns false if the JSON is not that. See permissions.rs.
    bool permission_prompt(Extension const&, StringView permissions_json, Optional<ExtensionPermissionPrompt>&) const;
    // Grants the extension the permissions, as JSON that permissions.request() made, or takes away those that
    // permissions.remove() made, and keeps that for the extension. Returns what changed, as the same JSON, or an empty
    // string if nothing did. Fails if the JSON is not that, or if the change could not be kept, which changes nothing.
    ErrorOr<String> change_granted_permissions(Extension&, StringView permissions_json, bool is_grant);
    // What the installed extension with the ID may do, in plain words, as its package tells.
    ErrorOr<Vector<ExtensionPermissionGroup>, String> installed_permissions(StringView id) const;
    // What the installed GX mod with the ID holds, one line for each part, as its package tells.
    ErrorOr<Vector<String>, String> installed_gx_mod_contents(StringView id) const;

    // What about:mods shows of the features of GX mods, and the picks of the user. See gx_mod.rs and
    // gx_mod_selection.rs.
    JsonValue gx_mod_hub() const;
    // Whether each feature of GX mods is on, available and active, for the UI's controls of them:
    // [{"key","name","category","enabled","available","active"}].
    JsonValue gx_mod_feature_states() const;
    // Changes the picks of the user, by a JSON command that about:mods sends. See registry.rs.
    ErrorOr<void, String> change_gx_mod_selection(StringView command_json);
    // The packages to read the preview images of mods from, for pairs of a mod's ID and an image's path, or none for
    // each that about:mods may not read.
    Vector<Optional<ByteString>> gx_mod_preview_files(Vector<Array<String, 2>> const& items) const;

    // What the browser applies of GX mods: {"theme": …, "wallpaper": …}, each null while it is off.
    JsonValue active_gx_appearance() const;
    // The active shader of GX mods, with its SkSL source, or null: see the crate's active_gx_shader().
    JsonValue active_gx_shader() const;
    // Every shader of the enabled GX mods, with its SkSL or why it cannot be read: see the crate's gx_shader_sources().
    JsonValue gx_shader_sources() const;

    // The files of the active cursors of GX mods: the package, and the cursor type (such as "POINTER") and path of each.
    struct GxCursorFiles {
        String mod_id;
        String variant;
        // Changes as the cursors do.
        String version;
        ByteString package;
        Vector<Array<String, 2>> items;
    };
    Optional<GxCursorFiles> active_gx_cursors() const;

    struct GxModFile {
        ByteString package;
        String path;
        String mime;
        // Changes as the file does.
        String key;
    };
    // The file of the active wallpaper of GX mods at the mode ("dark" or "light") and the slot ("image" or
    // "first-frame"), if there is one.
    Optional<GxModFile> gx_wallpaper_file(StringView mode, StringView slot) const;
    // The sounds of GX mods that the browser plays, with their URLs and volumes. See registry.rs.
    JsonValue active_gx_sounds() const;
    // The file of an active sound of GX mods, by its feature's key, its event and its place, if there is one.
    Optional<GxModFile> gx_sound_file(StringView feature, StringView event, size_t index) const;

    // The active page style of GX mods: the mod, a key that changes with it, and the path and text of each style sheet.
    struct GxPageStyle {
        String mod_id;
        String key;
        // The match patterns of the documents it goes into, as JSON.
        String matches_json;
        Vector<Array<String, 2>> sheets;
    };
    // The active page styles, one for each site whose pick is a mod's, that go into the document with the URL, or with
    // no URL, all of them.
    Vector<GxPageStyle> gx_page_styles(Optional<URL::URL> const& url = {}, Optional<URL::URL> const& principal_url = {}, bool is_top_level = true) const;
    // Whether the page style goes into the document with the URL, whether it is still active or not.
    static bool gx_page_style_applies(GxPageStyle const&, URL::URL const& url, Optional<URL::URL> const& principal_url, bool is_top_level);
    // Whether the page with the URL may load the file of the GX mod at the path, for the page style that restyles it.
    bool may_load_gx_web_mod_asset(StringView mod_id, StringView path, URL::URL const& requester_url) const;

    // Reads the files of the package at the path, each if it is no longer than the length. Safe on any thread.
    static Vector<Optional<ByteBuffer>> read_package_files(StringView package_path, Vector<String> const& paths, u64 max_length);
    // The mods that a listing of the GX store suggests, at most so many, without those whose CRX IDs are given.
    static ErrorOr<JsonValue, String> parse_gx_store_listing(ReadonlyBytes listing, Vector<String> const& installed_crx_ids, size_t max);
    ErrorOr<InstalledExtensionChange, String> set_installed_enabled(StringView id, bool enabled);
    ErrorOr<InstalledExtensionChange, String> remove_installed(StringView id);

    // Runs management.getAll() or management.get() for the extension. See management.rs.
    struct ManagementAnswer {
        Optional<String> error;
        String result_json;
    };
    ManagementAnswer management_request(Extension const&, StringView function_name, StringView arguments_json) const;

    Vector<NonnullRefPtr<Extension>> const& extensions() const { return m_extensions; }
    RefPtr<Extension> find_by_id(StringView id) const;

    // The settings, as "namespace.name", whose controlling extension or value changed since the last call.
    Vector<String> take_changed_settings();
    static bool network_prediction_enabled();
    RefPtr<Extension> find_by_uuid(StringView uuid) const;
    // The extension whose files the URL names, if it is an extension URL of a loaded extension.
    RefPtr<Extension> extension_for_url(URL::URL const&) const;

private:
    FFI::ExtensionRegistry* m_registry { nullptr };
    Vector<NonnullRefPtr<Extension>> m_extensions;
};

}
