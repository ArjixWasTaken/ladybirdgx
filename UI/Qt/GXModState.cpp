/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <UI/Qt/GXModState.h>
#include <UI/Qt/HubConnection.h>

namespace Ladybird {

GXModState& GXModState::the()
{
    static NeverDestroyed<GXModState*> state { new GXModState };
    return **state;
}

Optional<GXModState::Feature const&> GXModState::feature(StringView key) const
{
    for (auto const& feature : m_features) {
        if (feature.key == key)
            return feature;
    }
    return {};
}

void GXModState::set_features(JsonValue const& features)
{
    Vector<Feature> parsed;
    if (features.is_array()) {
        features.as_array().for_each([&](JsonValue const& value) {
            if (!value.is_object())
                return;
            auto const& object = value.as_object();
            auto key = object.get_string("key"sv);
            if (!key.has_value())
                return;
            auto string_of = [](JsonObject const& object, StringView name) { return object.get_string(name).value_or({}); };
            Vector<Variant> variants;
            if (auto list = object.get_array("variants"sv); list.has_value()) {
                list->for_each([&](JsonValue const& variant) {
                    if (!variant.is_object())
                        return;
                    auto const& entry = variant.as_object();
                    Optional<String> broken;
                    if (auto error = entry.get_string("broken"sv); error.has_value())
                        broken = *error;
                    variants.append({ string_of(entry, "mod"sv), string_of(entry, "modName"sv), string_of(entry, "variant"sv), string_of(entry, "name"sv), move(broken) });
                });
            }
            Optional<Variant> choice;
            if (auto chosen = object.get_object("choice"sv); chosen.has_value()) {
                auto mod_id = string_of(*chosen, "mod"sv);
                auto variant_id = string_of(*chosen, "variant"sv);
                for (auto const& variant : variants) {
                    if (variant.mod_id == mod_id && variant.variant == variant_id)
                        choice = variant;
                }
            }
            parsed.append({
                .key = *key,
                .name = object.get_string("name"sv).value_or(*key),
                .category = object.get_string("category"sv).value_or({}),
                .enabled = object.get_bool("enabled"sv).value_or(false),
                .available = object.get_bool("available"sv).value_or(false),
                .active = object.get_bool("active"sv).value_or(false),
                .variants = move(variants),
                .choice = move(choice),
            });
        });
    }
    m_features = move(parsed);
    emit features_changed();
}

void GXModState::set_music_levels(Vector<u8> const& levels)
{
    m_music_levels.clear_with_capacity();
    for (auto level : levels)
        m_music_levels.append(static_cast<float>(level) / 255.0f);
    emit music_levels_changed();
}

void GXModState::set_feature_enabled(StringView key, bool enabled)
{
    if (auto* hub = HubConnection::the_if_connected())
        hub->async_gx_mod_set_feature(MUST(String::from_utf8(key)), enabled);
}

void GXModState::choose_variant(StringView key, Variant const& variant)
{
    if (auto* hub = HubConnection::the_if_connected())
        hub->async_gx_mod_choose_variant(MUST(String::from_utf8(key)), variant.mod_id, variant.variant);
}

void GXModState::set_music_meter_wanted(QObject const& wanter, bool wanted)
{
    auto was_wanted = !m_meter_wanters.isEmpty();
    if (wanted)
        m_meter_wanters.insert(&wanter);
    else
        m_meter_wanters.remove(&wanter);
    auto is_wanted = !m_meter_wanters.isEmpty();
    if (was_wanted == is_wanted)
        return;
    if (auto* hub = HubConnection::the_if_connected())
        hub->async_gx_mod_music_meter(is_wanted);
    if (!is_wanted)
        set_music_levels({});
}

}
