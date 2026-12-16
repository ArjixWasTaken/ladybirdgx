/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/Time.h>
#include <LibURL/ExtensionScheme.h>
#include <LibURL/URL.h>
#include <LibWebView/ExtensionRegistry.h>
#include <RustFFI.h>

namespace WebView {

static FFI::FfiBytes bytes_of(StringView string)
{
    return { reinterpret_cast<u8 const*>(string.characters_without_null_termination()), string.length() };
}

static void set_error(void* context, FFI::FfiBytes message)
{
    *static_cast<String*>(context) = String::from_utf8_with_replacement_character({ reinterpret_cast<char const*>(message.data), message.length });
}

ExtensionRegistry::ExtensionRegistry(Optional<ByteString> uuids_path, StringView ui_locale)
    : m_registry(FFI::web_extensions_registry_create(bytes_of(uuids_path.value_or({})), bytes_of(ui_locale)))
{
}

ExtensionRegistry::~ExtensionRegistry()
{
    unload_all_for_exit();
    FFI::web_extensions_registry_destroy(m_registry);
}

void ExtensionRegistry::unload_all_for_exit()
{
    for (auto& extension : exchange(m_extensions, {}))
        extension->did_unload({});
}

ErrorOr<void, String> ExtensionRegistry::forget(StringView id)
{
    String error;
    if (!FFI::web_extensions_registry_forget(m_registry, bytes_of(id), &error, set_error))
        return error;
    return {};
}

bool ExtensionRegistry::is_pinned_to_toolbar(StringView id) const
{
    return FFI::web_extensions_registry_is_pinned_to_toolbar(m_registry, bytes_of(id));
}

ErrorOr<void, String> ExtensionRegistry::set_pinned_to_toolbar(StringView id, bool pinned)
{
    String error;
    if (!FFI::web_extensions_registry_set_pinned_to_toolbar(m_registry, bytes_of(id), pinned, &error, set_error))
        return error;
    return {};
}

ErrorOr<void, String> ExtensionRegistry::pin_uuid_for_testing(StringView id, StringView uuid)
{
    String error;
    if (!FFI::web_extensions_registry_pin_uuid_for_testing(m_registry, bytes_of(id), bytes_of(uuid), &error, set_error))
        return error;
    return {};
}

ErrorOr<NonnullRefPtr<Extension>, String> ExtensionRegistry::load(StringView directory)
{
    String error;
    auto* ffi_extension = FFI::web_extensions_registry_load(m_registry, bytes_of(directory), &error, set_error);
    if (!ffi_extension)
        return error;

    auto extension = Extension::create({}, ffi_extension);
    m_extensions.append(extension);
    return extension;
}

static void append_string(void* context, FFI::FfiBytes string)
{
    static_cast<Vector<String>*>(context)->append(String::from_utf8_with_replacement_character({ reinterpret_cast<char const*>(string.data), string.length }));
}

Vector<String> ExtensionRegistry::take_installed_warnings()
{
    Vector<String> warnings;
    FFI::web_extensions_registry_take_installed_warnings(m_registry, &warnings, append_string);
    return warnings;
}

Vector<String> ExtensionRegistry::take_forgotten_origins()
{
    Vector<String> origins;
    FFI::web_extensions_registry_take_forgotten_origins(m_registry, &origins, append_string);
    return origins;
}

ExtensionRegistry::StorageKeyRange ExtensionRegistry::storage_key_range()
{
    Vector<String> keys;
    FFI::web_extensions_storage_key_range(&keys, append_string);
    return { keys[0], keys[1] };
}

void ExtensionRegistry::find_orphaned_origins(ReadonlySpan<String> storage_keys)
{
    Vector<FFI::FfiBytes> keys;
    keys.ensure_capacity(storage_keys.size());
    for (auto const& storage_key : storage_keys)
        keys.unchecked_append(bytes_of(storage_key));
    FFI::web_extensions_registry_find_orphaned_origins(m_registry, keys.data(), keys.size());
}

Vector<String> ExtensionRegistry::prepare_installed_for_start(ProfileOwnership ownership, Vector<String>& warnings)
{
    struct Lists {
        Vector<String> ids;
        Vector<String>& warnings;
    } lists { {}, warnings };
    FFI::web_extensions_registry_prepare_installed_for_start(
        m_registry, ownership == ProfileOwnership::Owner, &lists,
        [](void* context, FFI::FfiBytes id) { append_string(&static_cast<Lists*>(context)->ids, id); },
        [](void* context, FFI::FfiBytes warning) { append_string(&static_cast<Lists*>(context)->warnings, warning); });
    return move(lists.ids);
}

static void set_error_message(void* context, FFI::FfiBytes message)
{
    set_error(&static_cast<ExtensionError*>(context)->message, message);
}

static void set_error_detail(void* context, FFI::FfiBytes detail)
{
    set_error(&static_cast<ExtensionError*>(context)->detail, detail);
}

ErrorOr<NonnullRefPtr<Extension>, ExtensionError> ExtensionRegistry::load_installed(StringView id)
{
    ExtensionError error;
    auto* ffi_extension = FFI::web_extensions_registry_load_installed(m_registry, bytes_of(id), &error, set_error_message, set_error_detail);
    if (!ffi_extension)
        return error;

    auto extension = Extension::create({}, ffi_extension);
    m_extensions.append(extension);
    return extension;
}

static Vector<String> strings_of(JsonObject const& object, StringView key)
{
    Vector<String> strings;
    if (auto array = object.get_array(key); array.has_value()) {
        array->for_each([&](JsonValue const& value) {
            if (value.is_string())
                strings.append(value.as_string());
        });
    }
    return strings;
}

static Vector<ExtensionPermissionGroup> permission_groups_of(JsonObject const& object, StringView key)
{
    Vector<ExtensionPermissionGroup> groups;
    if (auto array = object.get_array(key); array.has_value()) {
        array->for_each([&](JsonValue const& value) {
            if (!value.is_object())
                return;
            groups.append({
                .heading = value.as_object().get_string("heading"sv).value_or({}),
                .lines = strings_of(value.as_object(), "lines"sv),
            });
        });
    }
    return groups;
}

// What a call that begins an install answers: the JSON of the prompt, or an error.
struct BeginInstallAnswer {
    ExtensionError error;
    Optional<String> prompt;
};

static void did_get_install_prompt(void* context, FFI::FfiBytes prompt)
{
    String text;
    set_error(&text, prompt);
    static_cast<BeginInstallAnswer*>(context)->prompt = move(text);
}

static void did_get_install_error(void* context, FFI::FfiBytes message)
{
    set_error_message(&static_cast<BeginInstallAnswer*>(context)->error, message);
}

static void did_get_install_error_detail(void* context, FFI::FfiBytes detail)
{
    set_error_detail(&static_cast<BeginInstallAnswer*>(context)->error, detail);
}

static ErrorOr<ExtensionInstallPrompt, ExtensionError> install_prompt_of(BeginInstallAnswer answer);

ErrorOr<ExtensionInstallPrompt, ExtensionError> ExtensionRegistry::begin_install(StringView path)
{
    BeginInstallAnswer answer;
    FFI::web_extensions_registry_begin_install(m_registry, bytes_of(path), &answer, did_get_install_prompt, did_get_install_error, did_get_install_error_detail);
    return install_prompt_of(move(answer));
}

ErrorOr<ExtensionInstallPrompt, ExtensionError> ExtensionRegistry::begin_gx_mod_install(ReadonlyBytes package, StringView expected_id)
{
    BeginInstallAnswer answer;
    FFI::web_extensions_registry_begin_gx_mod_install(m_registry, { package.data(), package.size() }, bytes_of(expected_id), &answer, did_get_install_prompt, did_get_install_error, did_get_install_error_detail);
    return install_prompt_of(move(answer));
}

ErrorOr<ExtensionInstallPrompt, ExtensionError> ExtensionRegistry::begin_package_install(ReadonlyBytes package, StringView expected_id)
{
    BeginInstallAnswer answer;
    FFI::web_extensions_registry_begin_package_install(m_registry, { package.data(), package.size() }, bytes_of(expected_id), &answer, did_get_install_prompt, did_get_install_error, did_get_install_error_detail);
    return install_prompt_of(move(answer));
}

bool ExtensionRegistry::skip_install_event(StringView id)
{
    return FFI::web_extensions_registry_skip_install_event(m_registry, bytes_of(id));
}

static ErrorOr<ExtensionInstallPrompt, ExtensionError> install_prompt_of(BeginInstallAnswer answer)
{
    if (!answer.prompt.has_value())
        return answer.error;

    // NB: The crate made the JSON, so it has every key.
    auto json = MUST(JsonValue::from_string(*answer.prompt));
    auto const& object = json.as_object();
    ExtensionInstallPrompt prompt;
    prompt.request_id = object.get_u64("requestId"sv).value_or(0);
    prompt.is_update = object.get_bool("isUpdate"sv).value_or(false);
    prompt.title = object.get_string("title"sv).value_or({});
    prompt.version_line = object.get_string("versionLine"sv).value_or({});
    prompt.intro = object.get_string("intro"sv).value_or({});
    prompt.groups = permission_groups_of(object, "groups"sv);
    if (auto kept_intro = object.get_string("keptIntro"sv); kept_intro.has_value())
        prompt.kept_intro = *kept_intro;
    prompt.kept_groups = permission_groups_of(object, "keptGroups"sv);
    prompt.notice = object.get_string("notice"sv).value_or({});
    prompt.replaces_folder_copy = object.get_bool("replacesFolderCopy"sv).value_or(false);
    return prompt;
}

bool ExtensionRegistry::permission_prompt(Extension const& extension, StringView permissions_json, Optional<ExtensionPermissionPrompt>& prompt) const
{
    Optional<String> prompt_json;
    auto is_valid = FFI::web_extensions_registry_permission_prompt(m_registry, extension.ffi_extension({}), bytes_of(permissions_json), &prompt_json, [](void* context, FFI::FfiBytes json) {
        String text;
        set_error(&text, json);
        *static_cast<Optional<String>*>(context) = move(text);
    });
    if (!is_valid || !prompt_json.has_value())
        return is_valid;
    // NB: The crate made the JSON, so it has every key.
    auto json = MUST(JsonValue::from_string(*prompt_json));
    auto const& object = json.as_object();
    prompt = ExtensionPermissionPrompt {
        .title = object.get_string("title"sv).value_or({}),
        .intro = object.get_string("intro"sv).value_or({}),
        .groups = permission_groups_of(object, "groups"sv),
    };
    return true;
}

ErrorOr<String> ExtensionRegistry::change_granted_permissions(Extension& extension, StringView permissions_json, bool is_grant)
{
    if (!extension.is_loaded())
        return Error::from_string_literal("The extension is not loaded");
    String changed;
    if (!FFI::web_extensions_registry_change_granted_permissions(m_registry, extension.ffi_extension({}), bytes_of(permissions_json), is_grant, &changed, set_error))
        return Error::from_string_literal("The permissions could not be changed");
    extension.permissions_did_change({});
    return changed;
}

ErrorOr<Vector<ExtensionPermissionGroup>, String> ExtensionRegistry::installed_permissions(StringView id) const
{
    struct Answer {
        Optional<String> groups;
        String error;
    } answer;
    FFI::web_extensions_registry_installed_permissions(
        m_registry, bytes_of(id), &answer,
        [](void* context, FFI::FfiBytes groups) {
            String text;
            set_error(&text, groups);
            static_cast<Answer*>(context)->groups = move(text);
        },
        [](void* context, FFI::FfiBytes error) { set_error(&static_cast<Answer*>(context)->error, error); });
    if (!answer.groups.has_value())
        return answer.error;
    // NB: The crate made the JSON, so it is an array of groups.
    JsonObject object;
    object.set("groups"sv, MUST(JsonValue::from_string(*answer.groups)));
    return permission_groups_of(object, "groups"sv);
}

ErrorOr<Vector<String>, String> ExtensionRegistry::installed_gx_mod_contents(StringView id) const
{
    struct Answer {
        Optional<String> contents;
        String error;
    } answer;
    FFI::web_extensions_registry_installed_gx_mod_contents(
        m_registry, bytes_of(id), &answer,
        [](void* context, FFI::FfiBytes contents) {
            String text;
            set_error(&text, contents);
            static_cast<Answer*>(context)->contents = move(text);
        },
        [](void* context, FFI::FfiBytes error) { set_error(&static_cast<Answer*>(context)->error, error); });
    if (!answer.contents.has_value())
        return answer.error;
    // NB: The crate made the JSON, so it is an array of strings.
    Vector<String> contents;
    MUST(JsonValue::from_string(*answer.contents)).as_array().for_each([&](JsonValue const& line) {
        contents.append(line.as_string());
    });
    return contents;
}

static String string_of(FFI::FfiBytes bytes)
{
    String text;
    set_error(&text, bytes);
    return text;
}

JsonValue ExtensionRegistry::gx_mod_hub() const
{
    String json;
    FFI::web_extensions_registry_gx_mod_hub(m_registry, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    // NB: The crate made the JSON.
    return MUST(JsonValue::from_string(json));
}

JsonValue ExtensionRegistry::gx_mod_feature_states() const
{
    String json;
    FFI::web_extensions_registry_gx_mod_feature_states(m_registry, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    // NB: The crate made the JSON.
    return MUST(JsonValue::from_string(json));
}

JsonValue ExtensionRegistry::active_gx_appearance() const
{
    String json;
    FFI::web_extensions_registry_active_gx_appearance(m_registry, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    // NB: The crate made the JSON.
    return MUST(JsonValue::from_string(json));
}

JsonValue ExtensionRegistry::active_gx_shader() const
{
    String json;
    FFI::web_extensions_registry_active_gx_shader(m_registry, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    // NB: The crate made the JSON.
    return MUST(JsonValue::from_string(json));
}

JsonValue ExtensionRegistry::gx_shader_sources() const
{
    String json;
    FFI::web_extensions_registry_gx_shader_sources(m_registry, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    // NB: The crate made the JSON.
    return MUST(JsonValue::from_string(json));
}

Optional<ExtensionRegistry::GxCursorFiles> ExtensionRegistry::active_gx_cursors() const
{
    String json;
    FFI::web_extensions_registry_active_gx_cursors(m_registry, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    if (json.is_empty())
        return {};
    // NB: The crate made the JSON.
    auto object = MUST(JsonValue::from_string(json)).as_object();
    GxCursorFiles files {
        .mod_id = *object.get_string("mod"sv),
        .variant = *object.get_string("variant"sv),
        .version = *object.get_string("version"sv),
        .package = object.get_string("package"sv)->to_byte_string(),
        .items = {},
    };
    object.get_array("items"sv)->for_each([&](JsonValue const& item) {
        files.items.append({ item.as_array().at(0).as_string(), item.as_array().at(1).as_string() });
    });
    return files;
}

static Optional<ExtensionRegistry::GxModFile> gx_mod_file_of_json(String const& json)
{
    if (json.is_empty())
        return {};
    // NB: The crate made the JSON.
    auto object = MUST(JsonValue::from_string(json)).as_object();
    return ExtensionRegistry::GxModFile {
        .package = object.get_string("package"sv)->to_byte_string(),
        .path = *object.get_string("path"sv),
        .mime = *object.get_string("mime"sv),
        .key = *object.get_string("key"sv),
    };
}

Optional<ExtensionRegistry::GxModFile> ExtensionRegistry::gx_wallpaper_file(StringView mode, StringView slot) const
{
    String json;
    FFI::web_extensions_registry_gx_wallpaper_file(m_registry, bytes_of(mode), bytes_of(slot), &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    return gx_mod_file_of_json(json);
}

Vector<ExtensionRegistry::GxPageStyle> ExtensionRegistry::gx_page_styles(Optional<URL::URL> const& url, Optional<URL::URL> const& principal_url, bool is_top_level) const
{
    auto url_text = url.has_value() ? url->serialize().to_byte_string() : ByteString {};
    auto principal_text = principal_url.has_value() ? principal_url->serialize().to_byte_string() : ByteString {};
    String json;
    FFI::web_extensions_registry_gx_page_styles(m_registry, bytes_of(url_text), bytes_of(principal_text), is_top_level, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    Vector<GxPageStyle> styles;
    if (json.is_empty())
        return styles;
    // NB: The crate made the JSON.
    MUST(JsonValue::from_string(json)).as_array().for_each([&](JsonValue const& value) {
        auto const& object = value.as_object();
        GxPageStyle style {
            .mod_id = *object.get_string("mod"sv),
            .key = *object.get_string("key"sv),
            .matches_json = object.get_array("matches"sv)->serialized(),
            .sheets = {},
        };
        object.get_array("sheets"sv)->for_each([&](JsonValue const& sheet) {
            style.sheets.append({ *sheet.as_object().get_string("path"sv), *sheet.as_object().get_string("text"sv) });
        });
        styles.append(move(style));
    });
    return styles;
}

bool ExtensionRegistry::gx_page_style_applies(GxPageStyle const& style, URL::URL const& url, Optional<URL::URL> const& principal_url, bool is_top_level)
{
    auto url_text = url.serialize().to_byte_string();
    auto principal_text = principal_url.has_value() ? principal_url->serialize().to_byte_string() : ByteString {};
    return FFI::web_extensions_gx_page_style_applies(bytes_of(style.matches_json), bytes_of(url_text), bytes_of(principal_text), is_top_level);
}

bool ExtensionRegistry::may_load_gx_web_mod_asset(StringView mod_id, StringView path, URL::URL const& requester_url) const
{
    auto requester = requester_url.serialize().to_byte_string();
    return FFI::web_extensions_registry_may_load_gx_web_mod_asset(m_registry, bytes_of(mod_id), bytes_of(path), bytes_of(requester));
}

JsonValue ExtensionRegistry::active_gx_sounds() const
{
    String json;
    FFI::web_extensions_registry_active_gx_sounds(m_registry, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    // NB: The crate made the JSON.
    return MUST(JsonValue::from_string(json));
}

Optional<ExtensionRegistry::GxModFile> ExtensionRegistry::gx_sound_file(StringView feature, StringView event, size_t index) const
{
    String json;
    FFI::web_extensions_registry_gx_sound_file(m_registry, bytes_of(feature), bytes_of(event), index, &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    return gx_mod_file_of_json(json);
}

ErrorOr<void, String> ExtensionRegistry::change_gx_mod_selection(StringView command_json)
{
    String error;
    if (!FFI::web_extensions_registry_change_gx_mod_selection(m_registry, bytes_of(command_json), &error, set_error))
        return error;
    return {};
}

Vector<Optional<ByteString>> ExtensionRegistry::gx_mod_preview_files(Vector<Array<String, 2>> const& items) const
{
    JsonArray items_json;
    for (auto const& item : items) {
        JsonArray pair;
        pair.must_append(item[0]);
        pair.must_append(item[1]);
        items_json.must_append(move(pair));
    }
    auto serialized = items_json.serialized();
    String json;
    FFI::web_extensions_registry_gx_mod_preview_files(m_registry, bytes_of(serialized), &json, [](void* context, FFI::FfiBytes bytes) { *static_cast<String*>(context) = string_of(bytes); });
    Vector<Optional<ByteString>> paths;
    // NB: The crate made the JSON, an array with a path or null for each item.
    MUST(JsonValue::from_string(json)).as_array().for_each([&](JsonValue const& path) {
        if (path.is_string())
            paths.append(path.as_string().to_byte_string());
        else
            paths.append({});
    });
    return paths;
}

Vector<Optional<ByteBuffer>> ExtensionRegistry::read_package_files(StringView package_path, Vector<String> const& paths, u64 max_length)
{
    JsonArray paths_json;
    for (auto const& path : paths)
        paths_json.must_append(path);
    auto serialized = paths_json.serialized();
    Vector<Optional<ByteBuffer>> files;
    files.resize(paths.size());
    FFI::web_extensions_read_package_files(bytes_of(package_path), bytes_of(serialized), max_length, &files, [](void* context, size_t index, FFI::FfiBytes bytes) {
        auto& files = *static_cast<Vector<Optional<ByteBuffer>>*>(context);
        if (index < files.size())
            files[index] = MUST(ByteBuffer::copy(bytes.data, bytes.length));
    });
    return files;
}

ErrorOr<JsonValue, String> ExtensionRegistry::parse_gx_store_listing(ReadonlyBytes listing, Vector<String> const& installed_crx_ids, size_t max)
{
    JsonArray installed_json;
    for (auto const& id : installed_crx_ids)
        installed_json.must_append(id);
    auto installed = installed_json.serialized();
    struct Answer {
        Optional<String> json;
        String error;
    } answer;
    FFI::web_extensions_parse_gx_store_listing({ listing.data(), listing.size() }, bytes_of(installed), max, &answer, [](void* context, FFI::FfiBytes bytes) { static_cast<Answer*>(context)->json = string_of(bytes); }, [](void* context, FFI::FfiBytes bytes) { static_cast<Answer*>(context)->error = string_of(bytes); });
    if (!answer.json.has_value())
        return answer.error;
    return MUST(JsonValue::from_string(*answer.json));
}

static ErrorOr<InstalledExtensionChange, String> change_of(FFI::FfiInstalledChange change, String error)
{
    switch (change) {
    case FFI::FfiInstalledChange::Failed:
        return error;
    case FFI::FfiInstalledChange::Nothing:
        return InstalledExtensionChange::Nothing;
    case FFI::FfiInstalledChange::AtNextStart:
        return InstalledExtensionChange::AtNextStart;
    case FFI::FfiInstalledChange::LoadNow:
        return InstalledExtensionChange::LoadNow;
    case FFI::FfiInstalledChange::UnloadNow:
        return InstalledExtensionChange::UnloadNow;
    case FFI::FfiInstalledChange::ReloadNow:
        return InstalledExtensionChange::ReloadNow;
    case FFI::FfiInstalledChange::Done:
        return InstalledExtensionChange::Done;
    }
    VERIFY_NOT_REACHED();
}

ErrorOr<ExtensionRegistry::InstallAnswer, ExtensionError> ExtensionRegistry::answer_install(u64 request_id, bool accepted)
{
    struct Answer {
        String id;
        ExtensionError error;
    } answer;
    auto now = static_cast<u64>(UnixDateTime::now().milliseconds_since_epoch());
    auto change = FFI::web_extensions_registry_answer_install(
        m_registry, request_id, accepted, now, &answer,
        [](void* context, FFI::FfiBytes id) { set_error(&static_cast<Answer*>(context)->id, id); },
        [](void* context, FFI::FfiBytes message) { set_error_message(&static_cast<Answer*>(context)->error, message); },
        [](void* context, FFI::FfiBytes detail) { set_error_detail(&static_cast<Answer*>(context)->error, detail); });
    if (change == FFI::FfiInstalledChange::Failed)
        return move(answer.error);
    return InstallAnswer { move(answer.id), MUST(change_of(change, {})) };
}

ExtensionRegistry::ManagementAnswer ExtensionRegistry::management_request(Extension const& caller, StringView function_name, StringView arguments_json) const
{
    Vector<FFI::FfiExtension const*> extensions;
    extensions.ensure_capacity(m_extensions.size());
    for (auto const& extension : m_extensions)
        extensions.unchecked_append(extension->ffi_extension({}));
    ManagementAnswer answer;
    FFI::web_extensions_registry_management_request(
        m_registry, caller.ffi_extension({}), extensions.data(), extensions.size(), bytes_of(function_name), bytes_of(arguments_json), &answer,
        [](void* context, FFI::FfiBytes result) { set_error(&static_cast<ManagementAnswer*>(context)->result_json, result); },
        [](void* context, FFI::FfiBytes error) {
            String message;
            set_error(&message, error);
            static_cast<ManagementAnswer*>(context)->error = move(message);
        });
    return answer;
}

Vector<InstalledExtension> ExtensionRegistry::installed() const
{
    String list;
    FFI::web_extensions_registry_installed(m_registry, &list, set_error);

    // NB: The crate made the JSON, so it is an array of objects.
    Vector<InstalledExtension> extensions;
    MUST(JsonValue::from_string(list)).as_array().for_each([&](JsonValue const& value) {
        auto const& object = value.as_object();
        Optional<String> crx_id;
        if (auto id = object.get_string("crxId"sv); id.has_value())
            crx_id = *id;
        extensions.append({
            .id = object.get_string("id"sv).value_or({}),
            .name = object.get_string("name"sv).value_or({}),
            .version = object.get_string("version"sv).value_or({}),
            .enabled = object.get_bool("enabled"sv).value_or(false),
            .is_loaded = object.get_bool("loaded"sv).value_or(false),
            .is_update_pending = object.get_bool("updatePending"sv).value_or(false),
            .removed = object.get_bool("removed"sv).value_or(false),
            .is_removal_pending = object.get_bool("removalPending"sv).value_or(false),
            .is_gx_mod = object.get_bool("isGxMod"sv).value_or(false),
            .crx_id = move(crx_id),
        });
    });
    return extensions;
}

ErrorOr<InstalledExtensionChange, String> ExtensionRegistry::set_installed_enabled(StringView id, bool enabled)
{
    String error;
    auto change = FFI::web_extensions_registry_set_installed_enabled(m_registry, bytes_of(id), enabled, &error, set_error);
    return change_of(change, move(error));
}

ErrorOr<InstalledExtensionChange, String> ExtensionRegistry::remove_installed(StringView id)
{
    String error;
    auto change = FFI::web_extensions_registry_remove_installed(m_registry, bytes_of(id), &error, set_error);
    return change_of(change, move(error));
}

ErrorOr<NonnullRefPtr<Extension>, String> ExtensionRegistry::load_with_new_id_for_testing(StringView directory)
{
    String error;
    auto* ffi_extension = FFI::web_extensions_registry_load_with_new_id_for_testing(m_registry, bytes_of(directory), &error, set_error);
    if (!ffi_extension)
        return error;

    auto extension = Extension::create({}, ffi_extension);
    m_extensions.append(extension);
    return extension;
}

ErrorOr<NonnullRefPtr<Extension>, String> ExtensionRegistry::load_again(StringView id)
{
    String error;
    auto* ffi_extension = FFI::web_extensions_registry_load_again(m_registry, bytes_of(id), &error, set_error);
    if (!ffi_extension)
        return error;

    auto extension = Extension::create({}, ffi_extension);
    m_extensions.append(extension);
    return extension;
}

void ExtensionRegistry::unload(Extension& extension)
{
    auto index = m_extensions.find_first_index_if([&](auto const& candidate) { return candidate.ptr() == &extension; });
    if (!index.has_value())
        return;
    NonnullRefPtr protector = m_extensions.take(*index);
    FFI::web_extensions_registry_did_unload(m_registry, bytes_of(extension.id().bytes_as_string_view()));
    extension.did_unload({});
}

void ExtensionRegistry::did_deliver_install_event(Extension const& extension)
{
    if (!FFI::web_extensions_registry_did_deliver_install_event(m_registry, bytes_of(extension.id().bytes_as_string_view())))
        warnln("Could not note that the extension {} was told that it was installed", extension.id());
}

void ExtensionRegistry::prime_web_request_listeners(Extension& extension)
{
    FFI::web_extensions_registry_prime_web_request_listeners(m_registry, extension.ffi_extension({}));
}

void ExtensionRegistry::record_blocking_web_request_listeners(Extension const& extension, Web::HTML::CrossProcessId background_document)
{
    if (!FFI::web_extensions_registry_record_blocking_listeners(m_registry, extension.ffi_extension({}), background_document.namespace_id, background_document.local_id))
        warnln("Could not keep the webRequest listeners of the extension {} for its next start", extension.id());
}

RefPtr<Extension> ExtensionRegistry::find_by_id(StringView id) const
{
    for (auto const& extension : m_extensions) {
        if (extension->id() == id)
            return extension;
    }
    return nullptr;
}

RefPtr<Extension> ExtensionRegistry::find_by_uuid(StringView uuid) const
{
    for (auto const& extension : m_extensions) {
        if (extension->uuid() == uuid)
            return extension;
    }
    return nullptr;
}

RefPtr<Extension> ExtensionRegistry::extension_for_url(URL::URL const& url) const
{
    // NB: A page can name an extension URL without a host, which names no extension.
    if (!URL::is_extension_scheme(url.scheme()) || !url.host().has_value())
        return nullptr;
    // NB: A URL of another flavor's scheme names no extension, even with the UUID of one.
    auto extension = find_by_uuid(url.serialized_host());
    if (!extension || extension->base_url().scheme() != url.scheme())
        return nullptr;
    return extension;
}

Vector<String> ExtensionRegistry::take_changed_settings()
{
    Vector<String> settings;
    FFI::web_extensions_take_changed_settings(&settings, [](void* context, FFI::FfiBytes setting) {
        static_cast<Vector<String>*>(context)->append(String::from_utf8_with_replacement_character({ reinterpret_cast<char const*>(setting.data), setting.length }));
    });
    return settings;
}

bool ExtensionRegistry::network_prediction_enabled()
{
    return FFI::web_extensions_network_prediction_enabled();
}

}
