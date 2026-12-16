/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/Hex.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/NeverDestroyed.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/DefaultExtensions.h>
#include <LibWebView/ExtensionRegistry.h>
#include <LibWebView/GXStoreFetch.h>
#include <LibWebView/Settings.h>

namespace WebView {

static constexpr Array s_default_extensions {
    DefaultExtension { "uBlock0@raymondhill.net"sv, "ublock-origin"sv },
    DefaultExtension { "addon@darkreader.org"sv, "darkreader"sv },
};

// The host that both the listing of an extension and its package come from.
static constexpr auto amo_host = "addons.mozilla.org"sv;

static constexpr size_t maximum_listing_size = 1024 * 1024;
static constexpr size_t maximum_package_size = 64 * 1024 * 1024;
static constexpr auto listing_timeout = AK::Duration::from_seconds(30);
static constexpr auto package_timeout = AK::Duration::from_seconds(300);

ReadonlySpan<DefaultExtension> default_extensions()
{
    return s_default_extensions.span();
}

// The fetch that runs now, of which there is one at a time.
static RefPtr<GXStoreFetch>& current_fetch()
{
    static NeverDestroyed<RefPtr<GXStoreFetch>> fetch;
    return *fetch;
}

static void install_next(Vector<String> remaining);

static bool is_installed(StringView id)
{
    for (auto const& extension : Application::extension_registry().installed()) {
        if (extension.id == id)
            return true;
    }
    return false;
}

// https://mozilla.github.io/addons-server/topics/api/addons.html#detail
// The URL of the package of the current version, which must be on the site itself over HTTPS, and its SHA-256 digest.
struct Package {
    URL::URL url;
    ByteBuffer sha256;
};

static ErrorOr<Package, String> package_of_listing(ReadonlyBytes listing, StringView id)
{
    auto json = JsonValue::from_string(listing);
    if (json.is_error() || !json.value().is_object())
        return "The listing isn't JSON"_string;
    auto const& object = json.value().as_object();
    if (object.get_string("guid"sv) != id)
        return "The listing is of another extension"_string;
    auto version = object.get_object("current_version"sv);
    auto file = version.has_value() ? version->get_object("file"sv) : OptionalNone {};
    if (!file.has_value())
        return "The listing names no package"_string;
    auto url_string = file->get_string("url"sv);
    auto hash = file->get_string("hash"sv);
    if (!url_string.has_value() || !hash.has_value())
        return "The listing names no package"_string;

    auto url = URL::Parser::basic_parse(*url_string);
    if (!url.has_value() || url->scheme() != "https"sv || !url->host().has_value() || url->host()->serialize() != amo_host)
        return MUST(String::formatted("The listing names a package at an unexpected URL: {}", *url_string));
    auto hex = hash->bytes_as_string_view();
    if (!hex.starts_with("sha256:"sv))
        return "The listing gives no SHA-256 digest of the package"_string;
    auto sha256 = decode_hex(hex.substring_view(7));
    if (sha256.is_error() || sha256.value().size() != Crypto::Hash::digest_size(Crypto::Hash::HashKind::SHA256))
        return "The listing gives no SHA-256 digest of the package"_string;
    return Package { url.release_value(), sha256.release_value() };
}

static void fail(Vector<String> remaining, StringView id, String const& error)
{
    warnln("\033[31;1mCould not install the extension {}:\033[0m {} It is tried again at the next start.", id, error);
    install_next(move(remaining));
}

static void did_fetch_package(Vector<String> remaining, String id, ByteBuffer expected_sha256, ErrorOr<ByteBuffer, String> package)
{
    current_fetch() = nullptr;
    if (package.is_error()) {
        fail(move(remaining), id, package.release_error());
        return;
    }
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, package.value());
    if (digest.bytes() != expected_sha256.bytes()) {
        fail(move(remaining), id, "The package isn't the one that the listing names"_string);
        return;
    }
    if (auto result = Application::the().install_extension_silently(package.value(), id); result.is_error()) {
        fail(move(remaining), id, result.release_error());
        return;
    }
    Application::settings().did_install_default_extension(id);
    install_next(move(remaining));
}

static void did_fetch_listing(Vector<String> remaining, String id, ErrorOr<ByteBuffer, String> listing)
{
    current_fetch() = nullptr;
    if (listing.is_error()) {
        fail(move(remaining), id, listing.release_error());
        return;
    }
    auto package = package_of_listing(listing.value(), id);
    if (package.is_error()) {
        fail(move(remaining), id, package.release_error());
        return;
    }
    auto sha256 = move(package.value().sha256);
    current_fetch() = GXStoreFetch::start(package.value().url, maximum_package_size, package_timeout,
        [remaining = move(remaining), id = move(id), sha256 = move(sha256)](ErrorOr<ByteBuffer, String> package) mutable {
            did_fetch_package(move(remaining), move(id), move(sha256), move(package));
        });
}

static void install_next(Vector<String> remaining)
{
    while (!remaining.is_empty()) {
        auto id = remaining.take_first();
        auto extension = default_extensions().first_matching([&](auto const& extension) { return extension.id == id; });
        // NB: One that is installed already, as by the user, is left as it is. One that the browser no longer installs
        //     by itself is dropped.
        if (!extension.has_value() || is_installed(id)) {
            Application::settings().did_install_default_extension(id);
            continue;
        }
        auto url = URL::Parser::basic_parse(MUST(String::formatted("https://{}/api/v5/addons/addon/{}/", amo_host, extension->slug)));
        current_fetch() = GXStoreFetch::start(*url, maximum_listing_size, listing_timeout,
            [remaining = move(remaining), id = move(id)](ErrorOr<ByteBuffer, String> listing) mutable {
                did_fetch_listing(move(remaining), move(id), move(listing));
            });
        return;
    }
}

void install_default_extensions()
{
    if (current_fetch())
        return;
    install_next(Application::settings().default_extensions_to_install());
}

}
