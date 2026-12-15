/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <LibCore/EventLoop.h>
#include <LibThreading/ThreadPool.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/Extension.h>
#include <LibWebView/ExtensionRegistry.h>
#include <LibWebView/ExtensionTabs.h>
#include <LibWebView/GXModSounds.h>
#include <LibWebView/GXStoreFetch.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebUI/ExtensionsUI.h>

namespace WebView {

static NeverDestroyed<HashTable<ExtensionsUI*>> s_open_pages;

ExtensionsUI::~ExtensionsUI()
{
    s_open_pages->remove(this);
}

// NB: The page names an extension by its ID, which the registry checks against what is installed.
static Optional<String> id_of(JsonValue const& data)
{
    if (!data.is_object())
        return {};
    auto id = data.as_object().get_string("id"sv);
    if (!id.has_value())
        return {};
    return *id;
}

// The loaded extension with the ID, if it has an options page.
static RefPtr<Extension> extension_with_options_page(StringView id)
{
    for (auto const& extension : Application::extension_registry().extensions()) {
        if (extension->is_loaded() && extension->id() == id && extension->options_url().has_value())
            return extension;
    }
    return {};
}

void ExtensionsUI::register_interfaces()
{
    s_open_pages->set(this);
    register_interface("loadExtensions"sv, [this](auto const&) {
        load_extensions();
    });
    register_interface("setEnabled"sv, [](auto const& data) {
        auto id = id_of(data);
        auto enabled = data.is_object() ? data.as_object().get_bool("enabled"sv) : Optional<bool> {};
        if (!id.has_value() || !enabled.has_value())
            return;
        Application::the().set_installed_extension_enabled(*id, *enabled);
    });
    register_interface("remove"sv, [](auto const& data) {
        auto id = id_of(data);
        if (!id.has_value())
            return;
        Application::the().remove_installed_extension(*id);
    });
    register_interface("openOptions"sv, [this](auto const& data) {
        auto id = id_of(data);
        auto extension = id.has_value() ? extension_with_options_page(*id) : nullptr;
        if (!extension || !has_client())
            return;
        auto* page = client().page(page_id());
        auto opener = page && page->displays_tab() ? Optional<ViewImplementation&> { page->view() } : Optional<ViewImplementation&> {};
        if (auto result = ExtensionTabs::open_options_page(*extension, opener); result.is_error())
            warnln("Could not open the options page of the extension {}: {}", *id, result.error());
    });
    register_interface("installFromFile"sv, [](auto const&) {
        Application::the().choose_extension_to_install();
    });
    if (host() == "mods"sv)
        register_mods_hub_interfaces();
}

static void forget_mod_previews();

// NB: Every open about:mods shows the picks as they are now, as another page, or the UI, may have changed them.
void ExtensionsUI::gx_mod_selection_changed()
{
    for (auto* page : *s_open_pages) {
        if (page->has_client() && page->host() == "mods"sv)
            page->load_mods_hub();
    }
}

void ExtensionsUI::installed_extensions_changed()
{
    forget_mod_previews();
    for (auto* page : *s_open_pages) {
        if (!page->has_client())
            continue;
        page->load_extensions();
        if (page->host() == "mods"sv)
            page->load_mods_hub();
    }
}

// The previews of the variants of GX mods, as data: URLs, by the mod's ID and the image's path, which about:mods shows,
// until the installed mods change.
static constexpr size_t maximum_preview_size = 2 * MiB;
static constexpr size_t maximum_preview_cache_size = 32 * MiB;
static constexpr size_t maximum_previews_per_request = 64;

struct PreviewCache {
    HashMap<String, String> urls;
    size_t size { 0 };
};

static PreviewCache& preview_cache()
{
    static NeverDestroyed<PreviewCache> cache;
    return *cache;
}

static void forget_mod_previews()
{
    preview_cache() = {};
}

static String preview_key(StringView mod_id, StringView path)
{
    return MUST(String::formatted("{}\n{}", mod_id, path));
}

static Optional<StringView> image_mime_type(StringView path)
{
    struct ImageType {
        StringView extension;
        StringView mime_type;
    };
    static constexpr Array image_types {
        ImageType { ".png"sv, "image/png"sv },
        ImageType { ".jpg"sv, "image/jpeg"sv },
        ImageType { ".jpeg"sv, "image/jpeg"sv },
        ImageType { ".webp"sv, "image/webp"sv },
        ImageType { ".gif"sv, "image/gif"sv },
        ImageType { ".svg"sv, "image/svg+xml"sv },
    };
    for (auto const& type : image_types) {
        if (path.ends_with(type.extension, CaseSensitivity::CaseInsensitive))
            return type.mime_type;
    }
    return {};
}

void ExtensionsUI::register_mods_hub_interfaces()
{
    register_interface("loadHub"sv, [this](auto const&) {
        load_mods_hub();
    });
    register_interface("changeSelection"sv, [this](auto const& data) {
        if (!data.is_object())
            return;
        if (auto result = Application::extension_registry().change_gx_mod_selection(data.serialized()); result.is_error())
            warnln("Couldn’t change the mods: {}", result.error());
        gx_mod_selection_changed();
        Application::the().gx_mods_did_change();
    });
    // NB: What the page that plays the sounds of mods reports, for tests.
    register_interface("loadModSoundsStatus"sv, [this](auto const& data) {
        // NB: A test can have the music measured, as a window that shows the meter of the music does.
        if (data.is_object()) {
            if (auto meter = data.as_object().get_bool("meter"sv); meter.has_value())
                GXModSounds::set_music_meter_wanted(*meter);
        }
        JsonObject status;
        auto* sounds = GXModSounds::the();
        status.set("running"sv, sounds && sounds->is_running());
        status.set("status"sv, sounds ? sounds->status() : JsonValue {});
        JsonArray levels;
        if (sounds) {
            for (auto level : sounds->music_levels())
                levels.must_append(level);
        }
        status.set("levels"sv, move(levels));
        async_send_message("modSoundsStatus"_string, move(status));
    });
    register_interface("loadPreviews"sv, [this](auto const& data) {
        load_mod_previews(data);
    });
    register_interface("loadSuggestions"sv, [this](auto const&) {
        load_mod_suggestions();
    });
}

void ExtensionsUI::load_mods_hub()
{
    async_send_message("hub"sv, Application::extension_registry().gx_mod_hub());
}

void ExtensionsUI::load_mod_previews(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto items = data.as_object().get_array("items"sv);
    if (!items.has_value())
        return;

    // NB: What is cached goes at once. What is not is read from each package in the background, which the registry
    //     names only for the previews of enabled mods.
    JsonArray cached;
    Vector<Array<String, 2>> wanted;
    items->for_each([&](JsonValue const& item) {
        if (wanted.size() + cached.size() >= maximum_previews_per_request || !item.is_object())
            return;
        auto mod_id = item.as_object().get_string("mod"sv);
        auto path = item.as_object().get_string("path"sv);
        if (!mod_id.has_value() || !path.has_value() || !image_mime_type(*path).has_value())
            return;
        if (auto url = preview_cache().urls.get(preview_key(*mod_id, *path)); url.has_value()) {
            JsonObject preview;
            preview.set("mod"sv, *mod_id);
            preview.set("path"sv, *path);
            preview.set("url"sv, *url);
            cached.must_append(move(preview));
            return;
        }
        wanted.append({ *mod_id, *path });
    });
    if (!cached.is_empty()) {
        JsonObject message;
        message.set("items"sv, move(cached));
        async_send_message("previews"sv, move(message));
    }
    if (wanted.is_empty())
        return;

    auto packages = Application::extension_registry().gx_mod_preview_files(wanted);
    HashMap<ByteString, Vector<Array<String, 2>>> by_package;
    for (size_t index = 0; index < wanted.size() && index < packages.size(); ++index) {
        if (packages[index].has_value())
            by_package.ensure(*packages[index]).append(wanted[index]);
    }
    for (auto& [package, previews] : by_package) {
        Threading::ThreadPool::the().submit([page = this, package = package, previews = move(previews), event_loop = Core::EventLoop::current_weak()] mutable {
            Vector<String> paths;
            for (auto const& preview : previews)
                paths.append(preview[1]);
            auto files = ExtensionRegistry::read_package_files(package, paths, maximum_preview_size);
            event_loop->deferred_invoke([page, previews = move(previews), files = move(files)] mutable {
                JsonArray items;
                for (size_t index = 0; index < previews.size(); ++index) {
                    if (!files[index].has_value())
                        continue;
                    auto const& mod_id = previews[index][0];
                    auto const& path = previews[index][1];
                    auto base64 = encode_base64(*files[index]);
                    if (base64.is_error())
                        continue;
                    auto url = MUST(String::formatted("data:{};base64,{}", *image_mime_type(path), base64.value()));
                    auto& cache = preview_cache();
                    if (cache.size + url.bytes().size() <= maximum_preview_cache_size) {
                        cache.size += url.bytes().size();
                        cache.urls.set(preview_key(mod_id, path), url);
                    }
                    JsonObject preview;
                    preview.set("mod"sv, mod_id);
                    preview.set("path"sv, path);
                    preview.set("url"sv, move(url));
                    items.must_append(move(preview));
                }
                // NB: The page may have closed while the files were read.
                if (items.is_empty() || !s_open_pages->contains(page) || !page->has_client())
                    return;
                JsonObject message;
                message.set("items"sv, move(items));
                page->async_send_message("previews"sv, move(message));
            });
        });
    }
}

// The listing of the GX store that about:mods suggests mods from, which is fetched once a session, or again some
// minutes after a fetch failed, while the pages that asked for it wait.
static constexpr auto store_listing_url = "https://api.gx.me/store/v3/mods?limit=24"sv;
static constexpr size_t maximum_store_listing_size = 2 * MiB;
static constexpr auto store_listing_timeout = AK::Duration::from_seconds(15);
static constexpr auto store_listing_retry_delay = AK::Duration::from_seconds(5 * 60);
static constexpr size_t suggestion_count = 4;

struct StoreListing {
    Optional<ByteBuffer> listing;
    Optional<String> error;
    MonotonicTime failed_at { MonotonicTime::now_coarse() };
    RefPtr<GXStoreFetch> fetch;
    Vector<ExtensionsUI*> waiting_pages;
};

static StoreListing& store_listing()
{
    static NeverDestroyed<StoreListing> listing;
    return *listing;
}

void ExtensionsUI::send_mod_suggestions()
{
    auto& state = store_listing();
    JsonObject message;
    if (state.listing.has_value()) {
        Vector<String> installed;
        for (auto const& extension : Application::extension_registry().installed()) {
            if (extension.crx_id.has_value())
                installed.append(*extension.crx_id);
        }
        auto suggestions = ExtensionRegistry::parse_gx_store_listing(*state.listing, installed, suggestion_count);
        if (suggestions.is_error())
            message.set("error"sv, suggestions.release_error());
        else
            message.set("mods"sv, suggestions.release_value());
    } else {
        message.set("error"sv, state.error.value_or("The GX store couldn’t be reached."_string));
    }
    async_send_message("suggestions"sv, move(message));
}

void ExtensionsUI::load_mod_suggestions()
{
    auto& state = store_listing();
    if (state.listing.has_value() || (state.error.has_value() && MonotonicTime::now_coarse() - state.failed_at < store_listing_retry_delay)) {
        send_mod_suggestions();
        return;
    }
    if (!state.waiting_pages.contains_slow(this))
        state.waiting_pages.append(this);
    if (state.fetch)
        return;
    state.fetch = GXStoreFetch::start(URL::Parser::basic_parse(store_listing_url).release_value(), maximum_store_listing_size, store_listing_timeout, [](ErrorOr<ByteBuffer, String> listing) {
        auto& state = store_listing();
        state.fetch = nullptr;
        if (listing.is_error()) {
            warnln("Couldn’t load suggestions from the GX store: {}", listing.error());
            state.error = "The GX store couldn’t be reached."_string;
            state.failed_at = MonotonicTime::now_coarse();
        } else {
            state.listing = listing.release_value();
            state.error = {};
        }
        for (auto* page : exchange(state.waiting_pages, {})) {
            if (s_open_pages->contains(page) && page->has_client())
                page->send_mod_suggestions();
        }
    });
}

void ExtensionsUI::load_extensions()
{
    // NB: about:mods lists the installed GX mods, and about:extensions the other installed extensions.
    auto lists_gx_mods = host() == "mods"sv;
    JsonArray extensions;
    for (auto const& extension : Application::extension_registry().installed()) {
        if (extension.is_gx_mod != lists_gx_mods)
            continue;
        JsonObject object;
        object.set("id"sv, extension.id);
        object.set("name"sv, extension.name);
        object.set("version"sv, extension.version);
        object.set("enabled"sv, extension.enabled);
        object.set("loaded"sv, extension.is_loaded);
        object.set("updatePending"sv, extension.is_update_pending);
        object.set("removed"sv, extension.removed);
        object.set("removalPending"sv, extension.is_removal_pending);
        object.set("hasOptions"sv, extension_with_options_page(extension.id) != nullptr);
        // NB: What the extension may do is in the Hub's words, which the page shows as plain text.
        if (auto groups = Application::extension_registry().installed_permissions(extension.id); groups.is_error()) {
            // NB: The page tells only that the permissions are unavailable. The details go to the terminal.
            warnln("Could not read the permissions of the extension {}: {}", extension.id, groups.error());
        } else {
            JsonArray permissions;
            for (auto const& group : groups.value()) {
                JsonObject group_object;
                group_object.set("heading"sv, group.heading);
                JsonArray lines;
                for (auto const& line : group.lines)
                    lines.must_append(line);
                group_object.set("lines"sv, move(lines));
                permissions.must_append(move(group_object));
            }
            object.set("permissions"sv, move(permissions));
        }
        if (lists_gx_mods) {
            if (extension.crx_id.has_value())
                object.set("crxId"sv, *extension.crx_id);
            if (auto contents = Application::extension_registry().installed_gx_mod_contents(extension.id); contents.is_error()) {
                warnln("Could not read the contents of the mod {}: {}", extension.id, contents.error());
            } else {
                JsonArray lines;
                for (auto const& line : contents.value())
                    lines.must_append(line);
                object.set("contents"sv, move(lines));
            }
        }
        extensions.must_append(move(object));
    }
    async_send_message("loadExtensions"sv, move(extensions));
}

}
