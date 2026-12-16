/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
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
    // NB: How loud the music is, in bands, as {"bars":[0..255, ...]}. Anything else is dropped.
    register_interface("levels"sv, [](auto const& data) {
        auto* sounds = GXModSounds::the();
        if (!sounds || !data.is_object())
            return;
        auto bars = data.as_object().get_array("bars"sv);
        if (!bars.has_value() || bars->size() > 64)
            return;
        Vector<u8> levels;
        for (auto const& bar : bars->values()) {
            auto value = bar.get_double_with_precision_loss();
            if (!value.has_value() || !(*value >= 0 && *value <= 255))
                return;
            levels.append(static_cast<u8>(*value));
        }
        sounds->page_reported_levels(move(levels));
    });
}

void ModSoundsUI::send(StringView name, JsonValue data)
{
    if (has_client())
        async_send_message(MUST(String::from_utf8(name)), move(data));
}

}
