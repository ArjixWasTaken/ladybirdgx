/*
 * Copyright (c) 2025, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/HashTable.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <LibIPC/Transport.h>
#include <LibIPC/TransportHandle.h>
#include <LibWebView/Application.h>
#include <LibWebView/GXModAppearance.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WebUI/AboutUI.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>
#include <LibWebView/WebUI/CertificateUI.h>
#include <LibWebView/WebUI/CrashReportsUI.h>
#include <LibWebView/WebUI/ExtensionsUI.h>
#include <LibWebView/WebUI/ModSoundsUI.h>
#include <LibWebView/WebUI/SettingsUI.h>
#include <LibWebView/WebUI/SupportUI.h>

namespace WebView {

static constexpr auto s_pages = to_array<WebUI::Page>({
    { "about"sv, "About URLs"sv, WebUI::PageType::Dynamic },
    { "certificate"sv, "Certificate Warning"sv, WebUI::PageType::Dynamic },
    { "crashes"sv, "Crash Reports"sv, WebUI::PageType::Dynamic },
    { "extensions"sv, "Extensions"sv, WebUI::PageType::Dynamic },
    { "licenses"sv, "Licenses"sv, WebUI::PageType::Static },
    { "mod-sounds"sv, "Mod Sounds"sv, WebUI::PageType::Dynamic, false },
    { "mods"sv, "Mods"sv, WebUI::PageType::Dynamic },
    { "newtab"sv, "New Tab"sv, WebUI::PageType::Static },
    { "settings"sv, "Settings"sv, WebUI::PageType::Dynamic },
    { "support"sv, "Support"sv, WebUI::PageType::Dynamic },
    { "welcome"sv, "Welcome"sv, WebUI::PageType::Dynamic },
});

struct ApplicationPage {
    String host;
    String title;
};

static Vector<ApplicationPage>& application_pages()
{
    static NeverDestroyed<Vector<ApplicationPage>> s_application_pages;
    return *s_application_pages;
}

Vector<WebUI::Page> WebUI::pages()
{
    Vector<Page> pages;
    pages.ensure_capacity(s_pages.size() + application_pages().size());
    for (auto const& page : s_pages) {
        if (!page.listed)
            continue;
        // NB: A static page that the application answers is listed as the application's.
        if (!any_of(application_pages(), [&](auto const& application_page) { return application_page.host == page.host; }))
            pages.unchecked_append(page);
    }
    for (auto const& page : application_pages())
        pages.unchecked_append({ page.host, page.title, PageType::Application });
    return pages;
}

Optional<WebUI::Page> WebUI::page_for_host(StringView host)
{
    // NB: The application may answer a page that is otherwise static, such as the new tab page, which then shows what
    //     only the application knows.
    for (auto const& page : application_pages()) {
        if (page.host == host)
            return Page { page.host, page.title, PageType::Application };
    }
    for (auto const& page : s_pages) {
        if (page.host == host)
            return page;
    }
    return {};
}

void WebUI::add_application_page(String host, String title)
{
    auto page = page_for_host(host);
    if (!page.has_value() || page->type == PageType::Static)
        application_pages().append({ move(host), move(title) });
}

template<typename WebUIType>
static ErrorOr<NonnullRefPtr<WebUIType>> create_web_ui(WebContentClient& client, Web::PageId page_id, String host)
{
    VERIFY(page_id > 0);

    auto paired = TRY(IPC::Transport::create_paired());
    auto handle = move(paired.remote_handle);

    auto web_ui = WebUIType::create(client, page_id, move(paired.local), move(host));
    client.async_connect_to_web_ui(page_id, move(handle));

    return web_ui;
}

ErrorOr<RefPtr<WebUI>> WebUI::create(WebContentClient& client, Web::PageId page_id, String host)
{
    auto page = page_for_host(host);
    if (!page.has_value() || page->type == PageType::Static)
        return nullptr;

    RefPtr<WebUI> web_ui;

    if (page->type == PageType::Application)
        web_ui = TRY(create_web_ui<ApplicationWebUI>(client, page_id, move(host)));
    else if (page->host == "about"sv)
        web_ui = TRY(create_web_ui<AboutUI>(client, page_id, move(host)));
    else if (page->host == "certificate"sv)
        web_ui = TRY(create_web_ui<CertificateUI>(client, page_id, move(host)));
    else if (page->host == "crashes"sv)
        web_ui = TRY(create_web_ui<CrashReportsUI>(client, page_id, move(host)));
    else if (page->host == "mod-sounds"sv) {
        // NB: The page plays the sounds of GX mods only in the browser's own hidden view of it. Anywhere else, such as
        //     in a tab that the user opened it in, it gets no WebUI, and does nothing.
        auto* hosting_page = client.page(page_id);
        if (!hosting_page || !hosting_page->view().is_gx_mod_sounds_page())
            return nullptr;
        web_ui = TRY(create_web_ui<ModSoundsUI>(client, page_id, move(host)));
    } else if (page->host.is_one_of("extensions"sv, "mods"sv))
        web_ui = TRY(create_web_ui<ExtensionsUI>(client, page_id, move(host)));
    else if (page->host.is_one_of("settings"sv, "welcome"sv))
        web_ui = TRY(create_web_ui<SettingsUI>(client, page_id, move(host)));
    else if (page->host == "support"sv)
        web_ui = TRY(create_web_ui<SupportUI>(client, page_id, move(host)));

    VERIFY(web_ui);
    web_ui->register_interfaces();

    return web_ui;
}

static HashTable<WebUI*>& web_uis()
{
    static NeverDestroyed<HashTable<WebUI*>> s_web_uis;
    return *s_web_uis;
}

WebUI::WebUI(WebContentClient& client, Web::PageId page_id, NonnullOwnPtr<IPC::Transport> transport, String host)
    : IPC::ConnectionToServer<WebUIClientEndpoint, WebUIServerEndpoint>(*this, move(transport))
    , m_client(client)
    , m_page_id(page_id)
    , m_host(move(host))
{
    web_uis().set(this);
}

WebUI::~WebUI()
{
    web_uis().remove(this);
}

static JsonValue mod_theme_message()
{
    auto const& appearance = Application::the().gx_appearance();
    if (!appearance.is_object())
        return JsonObject {};
    return GXModAppearance::page_theme(appearance.as_object().get("theme"sv).value_or({}));
}

void WebUI::broadcast_mod_theme()
{
    auto message = mod_theme_message();
    for (auto* web_ui : web_uis()) {
        if (web_ui->has_client())
            web_ui->async_send_message("modTheme"_string, message);
    }
}

bool WebUI::handle_shared_message(StringView name)
{
    if (name != "loadModTheme"sv)
        return false;
    async_send_message("modTheme"_string, mod_theme_message());
    return true;
}

void WebUI::die()
{
    if (auto client = m_client.strong_ref())
        if (auto* page = client->page(m_page_id))
            page->web_ui_disconnected({}, *this);
}

void WebUI::register_interface(StringView name, Interface interface)
{
    auto result = m_interfaces.set(name, move(interface));
    VERIFY(result == HashSetResult::InsertedNewEntry);
}

void WebUI::received_message(String name, JsonValue data)
{
    if (!has_client() || handle_shared_message(name))
        return;

    auto interface = m_interfaces.get(name);
    if (!interface.has_value()) {
        warnln("Received message from WebUI for unrecognized interface: {}", name);
        return;
    }

    interface.value()(move(data));
}

}
