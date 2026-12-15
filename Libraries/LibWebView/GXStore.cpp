/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteBuffer.h>
#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/NeverDestroyed.h>
#include <AK/RefCounted.h>
#include <AK/Weakable.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebCommon/WebExtensions/GXStore.h>
#include <LibWebView/Application.h>
#include <LibWebView/CanonicalDocument.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/ExtensionRegistry.h>
#include <LibWebView/GXStore.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <RustFFI.h>

namespace WebView {

// The end of the IDs of GX mods, after their CRX IDs. See gx_mod.rs.
static constexpr auto crx_id_suffix = "@crx"sv;

// The most bytes of the answer of an update check, and of the package of a mod, as the Rust crate reads them.
static constexpr size_t maximum_update_check_size = 64 * 1024;
static constexpr size_t maximum_package_size = 128 * 1024 * 1024;

static constexpr auto update_check_timeout = AK::Duration::from_seconds(30);
static constexpr auto package_timeout = AK::Duration::from_seconds(300);

static bool is_valid_crx_id(StringView id)
{
    if (id.length() != 32)
        return false;
    for (auto byte : id.bytes()) {
        if (byte < 'a' || byte > 'p')
            return false;
    }
    return true;
}

// A request of a store page that waits for its answer.
struct StoreRequest {
    NonnullRefPtr<WebContentPage> page;
    Web::HTML::CrossProcessId document_id;
    u64 request_id { 0 };

    void answer(Optional<String> error, Optional<String> result_json = {}) const
    {
        if (page->is_open())
            page->async_deliver_extension_api_response(document_id, {}, request_id, move(error), move(result_json));
    }
};

// The installed GX mod with the CRX ID, unless it was removed.
static Optional<InstalledExtension> installed_gx_mod(StringView crx_id)
{
    for (auto& extension : Application::extension_registry().installed()) {
        if (extension.is_gx_mod && extension.crx_id.has_value() && *extension.crx_id == crx_id && !extension.removed && !extension.is_removal_pending)
            return move(extension);
    }
    return {};
}

// https://developer.chrome.com/docs/extensions/reference/api/management#type-ExtensionInfo
// NB: Only what the store reads, and the name.
static JsonObject extension_info(InstalledExtension const& extension)
{
    JsonObject info;
    info.set("id"sv, *extension.crx_id);
    info.set("name"sv, extension.name);
    info.set("version"sv, extension.version);
    info.set("enabled"sv, extension.enabled);
    info.set("type"sv, "extension"sv);
    info.set("mayDisable"sv, true);
    return info;
}

// Gets a URL whose response is at most the size, and gives its body, or an error.
class GXStoreFetch final
    : public RefCounted<GXStoreFetch>
    , public Weakable<GXStoreFetch> {
public:
    using OnDone = Function<void(ErrorOr<ByteBuffer, String>)>;

    static NonnullRefPtr<GXStoreFetch> start(URL::URL const& url, size_t maximum_size, AK::Duration timeout, OnDone on_done)
    {
        auto fetch = adopt_ref(*new GXStoreFetch(maximum_size, move(on_done)));
        fetch->begin(url, timeout);
        return fetch;
    }

    void cancel()
    {
        m_on_done = nullptr;
        if (auto request = move(m_request))
            request->stop();
        if (m_timeout)
            m_timeout->stop();
    }

private:
    GXStoreFetch(size_t maximum_size, OnDone on_done)
        : m_maximum_size(maximum_size)
        , m_on_done(move(on_done))
    {
    }

    void begin(URL::URL const& url, AK::Duration timeout)
    {
        auto client = Application::request_server_client(IsPrivate::No);
        if (client.is_error()) {
            finish("The network is not available"_string);
            return;
        }
        auto headers = HTTP::HeaderList::create();
        headers->set({ "User-Agent"sv, Web::default_user_agent });
        // NB: The store learns nothing of the user from the browser's requests for mods.
        m_request = client.value()->start_request("GET"sv, url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
        if (!m_request) {
            finish("The download could not start"_string);
            return;
        }

        m_timeout = Core::Timer::create_single_shot(timeout, [weak_this = make_weak_ptr()] {
            if (weak_this && weak_this->m_request)
                weak_this->stop("The download timed out"_string);
        });
        m_timeout->start();

        m_request->set_unbuffered_request_callbacks(
            [weak_this = make_weak_ptr()](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
                if (!weak_this || !weak_this->m_request)
                    return;
                if (!response_code.has_value() || *response_code < 200 || *response_code >= 300)
                    weak_this->stop(MUST(String::formatted("The store answered with HTTP status {}", response_code.value_or(0))));
            },
            [weak_this = make_weak_ptr()](Requests::ResponseData data) {
                if (weak_this)
                    weak_this->receive(data.bytes());
            },
            [weak_this = make_weak_ptr()](Core::ImmutableBytes data) {
                if (weak_this)
                    weak_this->receive(data.bytes());
            },
            [weak_this = make_weak_ptr()](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
                if (!weak_this || !weak_this->m_request)
                    return;
                // NB: A request cannot be destroyed from inside its own callback.
                Core::deferred_invoke([request = move(weak_this->m_request)] { });
                if (network_error.has_value()) {
                    weak_this->finish(MUST(String::formatted("The download failed: {}", Requests::network_error_to_string(*network_error))));
                    return;
                }
                weak_this->finish(move(weak_this->m_payload));
            });
    }

    void receive(ReadonlyBytes data)
    {
        if (!m_request)
            return;
        if (data.size() > m_maximum_size - m_payload.size()) {
            stop("The download is too large"_string);
            return;
        }
        if (m_payload.try_append(data).is_error())
            stop("The download is too large"_string);
    }

    void stop(String error)
    {
        if (auto request = move(m_request))
            request->stop();
        finish(move(error));
    }

    void finish(ErrorOr<ByteBuffer, String> result)
    {
        if (m_timeout)
            m_timeout->stop();
        // NB: The callback may start another fetch, or drop this one, so it runs once this one is done.
        if (auto on_done = move(m_on_done))
            Core::deferred_invoke([on_done = move(on_done), result = move(result), protect = NonnullRefPtr { *this }]() mutable { on_done(move(result)); });
    }

    size_t m_maximum_size { 0 };
    OnDone m_on_done;
    RefPtr<Requests::Request> m_request;
    RefPtr<Core::Timer> m_timeout;
    ByteBuffer m_payload;
};

// The install that a store page asked for, of which there is at most one at a time, so that a page cannot ask the user
// one question after another.
struct StoreInstall {
    StoreRequest request;
    String crx_id;
    RefPtr<GXStoreFetch> fetch;
    // The request of the install prompt, once the user is asked.
    Optional<u64> install_request_id;
};

static Optional<StoreInstall>& current_install()
{
    static NeverDestroyed<Optional<StoreInstall>> install;
    return *install;
}

static void finish_install(Optional<String> error)
{
    auto install = current_install().release_value();
    if (install.fetch)
        install.fetch->cancel();
    if (error.has_value())
        warnln("Couldn’t install the mod {} for the GX store: {}", install.crx_id, *error);
    install.request.answer(move(error), {});
}

static String text_of_ffi_bytes(FFI::FfiBytes bytes)
{
    return MUST(String::from_utf8(StringView { bytes.data, bytes.length }));
}

static void did_fetch_package(ErrorOr<ByteBuffer, String> package)
{
    auto& install = current_install();
    if (!install.has_value())
        return;
    install->fetch = nullptr;
    if (package.is_error()) {
        Application::the().show_extension_notice("Couldn’t install mod"_string, "The mod couldn’t be downloaded from the GX store."_string);
        finish_install(package.release_error());
        return;
    }
    auto expected_id = MUST(String::formatted("{}{}", install->crx_id, crx_id_suffix));
    auto result = Application::the().begin_gx_mod_install(package.value(), expected_id, [](u64 install_request_id) {
        if (auto& install = current_install(); install.has_value())
            install->install_request_id = install_request_id;
    });
    if (result.is_error() && current_install().has_value() && !current_install()->install_request_id.has_value())
        finish_install(result.release_error());
}

static void did_fetch_update_check(ErrorOr<ByteBuffer, String> response)
{
    auto& install = current_install();
    if (!install.has_value())
        return;
    install->fetch = nullptr;
    auto fail = [](String error) {
        Application::the().show_extension_notice("Couldn’t install mod"_string, "The GX store couldn’t be reached."_string);
        finish_install(move(error));
    };
    if (response.is_error()) {
        fail(response.release_error());
        return;
    }

    struct Answer {
        Optional<String> codebase;
        String error;
    } answer;
    auto crx_id = install->crx_id.bytes();
    FFI::web_extensions_gx_mod_parse_update_response(
        { response.value().data(), response.value().size() }, { crx_id.data(), crx_id.size() }, &answer,
        [](void* context, FFI::FfiBytes codebase) { static_cast<Answer*>(context)->codebase = text_of_ffi_bytes(codebase); },
        [](void* context, FFI::FfiBytes error) { static_cast<Answer*>(context)->error = text_of_ffi_bytes(error); });
    if (!answer.codebase.has_value()) {
        fail(move(answer.error));
        return;
    }

    // NB: The package comes from the store itself, over HTTPS, wherever its answer says it is.
    auto url = URL::Parser::basic_parse(*answer.codebase);
    auto is_store_host = [](URL::URL const& url) {
        if (!url.host().has_value() || !url.host()->is_domain())
            return false;
        auto host = url.host()->serialize();
        return host == "gx.me"sv || host.ends_with_bytes(".gx.me"sv);
    };
    if (!url.has_value() || url->scheme() != "https"sv || !is_store_host(*url)) {
        fail(MUST(String::formatted("The store named a package at an unexpected URL: {}", *answer.codebase)));
        return;
    }
    install->fetch = GXStoreFetch::start(*url, maximum_package_size, package_timeout, did_fetch_package);
}

static void begin_install(StoreRequest request, String crx_id)
{
    if (current_install().has_value()) {
        request.answer("Another mod is being installed"_string);
        return;
    }
    Optional<String> update_check_url;
    auto crx_id_bytes = crx_id.bytes();
    FFI::web_extensions_gx_mod_update_check_url({ crx_id_bytes.data(), crx_id_bytes.size() }, &update_check_url,
        [](void* context, FFI::FfiBytes url) { *static_cast<Optional<String>*>(context) = text_of_ffi_bytes(url); });
    auto url = update_check_url.has_value() ? URL::Parser::basic_parse(*update_check_url) : Optional<URL::URL> {};
    if (!url.has_value()) {
        request.answer("The ID is not that of a mod"_string);
        return;
    }
    current_install() = StoreInstall { move(request), move(crx_id), {}, {} };
    current_install()->fetch = GXStoreFetch::start(*url, maximum_update_check_size, update_check_timeout, did_fetch_update_check);
}

void GXStore::install_did_finish(u64 install_request_id, Optional<String> error)
{
    auto& install = current_install();
    if (!install.has_value() || install->install_request_id != install_request_id)
        return;
    finish_install(move(error));
}

// The mods that the store's pages were last told of, by their CRX IDs, and whether each is enabled, once a page asked.
static Optional<HashMap<String, bool>>& known_mods()
{
    static NeverDestroyed<Optional<HashMap<String, bool>>> mods;
    return *mods;
}

static HashMap<String, InstalledExtension> installed_gx_mods()
{
    HashMap<String, InstalledExtension> mods;
    for (auto& extension : Application::extension_registry().installed()) {
        if (extension.is_gx_mod && extension.crx_id.has_value() && !extension.removed && !extension.is_removal_pending)
            mods.set(*extension.crx_id, move(extension));
    }
    return mods;
}

static void remember_installed_mods()
{
    HashMap<String, bool> known;
    for (auto const& [crx_id, extension] : installed_gx_mods())
        known.set(crx_id, extension.enabled);
    known_mods() = move(known);
}

static void dispatch_to_store_pages(String const& event_name, String const& arguments_json)
{
    WebContentClient::for_each_client([&](WebContentClient& client) {
        // NB: Store pages in private windows get no API, and so no events either.
        if (client.is_private() == IsPrivate::Yes)
            return IterationDecision::Continue;
        client.for_each_page([&](WebContentPage& page) {
            if (!page.displays_tab() || !page.has_traversable())
                return IterationDecision::Continue;
            auto& traversable = page.traversable();
            if (!page.hosts_active_document_of(traversable))
                return IterationDecision::Continue;
            auto const& document = traversable.active_document();
            if (Web::WebExtensions::is_gx_store_origin(document.origin()))
                page.async_deliver_extension_event(document.id(), {}, 0, event_name, arguments_json);
            return IterationDecision::Continue;
        });
        return IterationDecision::Continue;
    });
}

void GXStore::installed_extensions_did_change()
{
    // NB: No store page asked of mods yet, so none waits to be told of them.
    if (!known_mods().has_value())
        return;
    auto previous = known_mods().release_value();
    auto mods = installed_gx_mods();
    remember_installed_mods();

    auto dispatch = [](StringView name, JsonValue argument) {
        JsonArray arguments;
        arguments.must_append(move(argument));
        dispatch_to_store_pages(MUST(String::formatted("management.{}", name)), arguments.serialized());
    };
    for (auto const& [crx_id, extension] : mods) {
        auto was_enabled = previous.get(crx_id);
        if (!was_enabled.has_value())
            dispatch("onInstalled"sv, extension_info(extension));
        else if (*was_enabled != extension.enabled)
            dispatch(extension.enabled ? "onEnabled"sv : "onDisabled"sv, extension_info(extension));
    }
    for (auto const& [crx_id, was_enabled] : previous) {
        if (!mods.contains(crx_id))
            dispatch("onUninstalled"sv, JsonValue { crx_id });
    }
}

void GXStore::handle_request(WebContentPage& page, Web::HTML::CrossProcessId document_id, u64 request_id, StringView function_name, StringView arguments_json)
{
    StoreRequest request { page, document_id, request_id };
    if (!known_mods().has_value())
        remember_installed_mods();

    // NB: The arguments are an array whose first item is the CRX ID of a mod. The page checked their types, but a page
    //     may be compromised, so they are checked again.
    auto arguments = JsonValue::from_string(arguments_json);
    if (arguments.is_error() || !arguments.value().is_array() || arguments.value().as_array().is_empty()) {
        request.answer("The arguments are not valid"_string);
        return;
    }
    auto const& list = arguments.value().as_array();
    if (!list.at(0).is_string() || !is_valid_crx_id(list.at(0).as_string())) {
        request.answer("The ID is not that of a mod"_string);
        return;
    }
    auto crx_id = list.at(0).as_string();
    auto mod = installed_gx_mod(crx_id);

    if (function_name == "install"sv) {
        begin_install(move(request), move(crx_id));
        return;
    }

    // NB: The store asks of a mod that is not installed to learn that it is not.
    if (!mod.has_value()) {
        request.answer(MUST(String::formatted("Failed to find extension with id {}.", crx_id)));
        return;
    }

    if (function_name == "get"sv) {
        request.answer({}, extension_info(*mod).serialized());
        return;
    }

    if (function_name == "setEnabled"sv) {
        if (list.size() < 2 || !list.at(1).is_bool()) {
            request.answer("enabled must be a boolean"_string);
            return;
        }
        auto enabled = list.at(1).as_bool();
        Application::the().set_installed_extension_enabled(mod->id, enabled);
        auto changed = installed_gx_mod(crx_id);
        if (!changed.has_value() || changed->enabled != enabled)
            request.answer("The mod could not be changed"_string);
        else
            request.answer({});
        return;
    }

    if (function_name == "uninstall"sv) {
        Application::the().remove_installed_extension(mod->id);
        if (installed_gx_mod(crx_id).has_value())
            request.answer("The mod could not be removed"_string);
        else
            request.answer({});
        return;
    }

    request.answer(MUST(String::formatted("gxStore.{}() is not supported", function_name)));
}

}
