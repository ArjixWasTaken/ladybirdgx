/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <LibURL/Parser.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/NewTabPage.h>
#include <UI/Qt/SharedNewTab.h>

namespace Ladybird {

static HashTable<NewTabPage*>& open_pages()
{
    static NeverDestroyed<HashTable<NewTabPage*>> s_pages;
    return *s_pages;
}

static JsonValue wallpaper()
{
    auto const& appearance = Application::gx_appearance();
    if (!appearance.is_object())
        return JsonValue {};
    return appearance.as_object().get("wallpaper"sv).value_or({});
}

NewTabPage::NewTabPage(u64 web_ui_id, WebView::IsPrivate is_private)
    : WebUIPage(web_ui_id)
    , m_is_private(is_private)
{
    open_pages().set(this);
}

NewTabPage::~NewTabPage()
{
    open_pages().remove(this);
}

void NewTabPage::wallpaper_changed()
{
    auto data = wallpaper();
    for (auto* page : open_pages())
        page->send_message("wallpaper"_string, data);
}

void NewTabPage::received_message(String const& name, JsonValue const& data)
{
    if (name == "loadNewTab"sv)
        load_new_tab();
    else if (name == "search"sv)
        search(data);
    else if (name == "open"sv)
        open(data);
}

void NewTabPage::load_new_tab()
{
    JsonArray top_sites;
    if (m_is_private == WebView::IsPrivate::No) {
        for (auto const& entry : Application::history_store().top_sites(maximum_top_sites)) {
            JsonObject site;
            site.set("url"sv, entry.url);
            site.set("title"sv, entry.title.value_or({}));
            JsonValue icon;
            if (entry.favicon_png.has_value()) {
                if (auto encoded = encode_base64(entry.favicon_png->bytes()); !encoded.is_error())
                    icon = MUST(String::formatted("data:image/png;base64,{}", encoded.value()));
            }
            site.set("iconUrl"sv, move(icon));
            top_sites.must_append(move(site));
        }
    }

    JsonObject search;
    auto const& engine = Application::settings().search_engine_settings().engine;
    search.set("engineName"sv, engine.has_value() ? JsonValue { engine->name } : JsonValue {});

    JsonObject new_tab;
    new_tab.set("wallpaper"sv, wallpaper());
    new_tab.set("search"sv, move(search));
    new_tab.set("topSites"sv, move(top_sites));
    send_message("newTab"_string, move(new_tab));
}

// The shared new tab page of a window names itself in what it sends (see SharedNewTab).
// NB: Only a page of a window as private as this page's one.
static SharedNewTab* shared_page_of(JsonObject const& data, WebView::IsPrivate is_private)
{
    auto name = data.get_string("sharedPage"sv);
    auto* shared_page = name.has_value() ? SharedNewTab::find(*name) : nullptr;
    return shared_page && shared_page->is_private() == is_private ? shared_page : nullptr;
}

// What the user typed in the search field goes where the address bar would take it: to a URL that it names, or to a
// search with the search engine. Only a web page, as the new tab page cannot open others.
void NewTabPage::search(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto query = data.as_object().get_string("query"sv);
    if (!query.has_value() || query->bytes_as_string_view().trim_whitespace().is_empty())
        return;
    auto url = WebView::sanitize_url(*query, Application::settings().search_engine_settings().engine);
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
        return;

    // The shared new tab page of a window stays as it is, and the tab that shows it goes to the URL.
    if (auto* shared_page = shared_page_of(data.as_object(), m_is_private)) {
        shared_page->open(*url, false);
        return;
    }

    JsonObject navigate;
    navigate.set("url"sv, url->serialize());
    send_message("navigate"_string, move(navigate));
}

// A site that the user opens from the speed dial of a window's shared new tab page.
void NewTabPage::open(JsonValue const& data)
{
    if (!data.is_object())
        return;
    auto* shared_page = shared_page_of(data.as_object(), m_is_private);
    auto url_string = data.as_object().get_string("url"sv);
    if (!shared_page || !url_string.has_value())
        return;
    auto url = URL::Parser::basic_parse(*url_string);
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
        return;
    shared_page->open(*url, data.as_object().get_bool("inNewTab"sv).value_or(false));
}

}
