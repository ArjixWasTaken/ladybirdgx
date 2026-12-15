/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/GXModSounds.h>
#include <LibWebView/WebUI/ModSoundsUI.h>

namespace WebView {

ModSoundsUI::~ModSoundsUI()
{
    if (auto* sounds = GXModSounds::the())
        sounds->page_went_away(*this);
}

void ModSoundsUI::register_interfaces()
{
    register_interface("ready"sv, [this](auto const&) {
        if (auto* sounds = GXModSounds::the())
            sounds->page_is_ready(*this);
    });
    register_interface("status"sv, [](auto const& data) {
        if (auto* sounds = GXModSounds::the())
            sounds->page_reported_status(data);
    });
}

void ModSoundsUI::send(StringView name, JsonValue data)
{
    if (has_client())
        async_send_message(MUST(String::from_utf8(name)), move(data));
}

}
