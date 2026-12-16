/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <QObject>
#include <QSet>

namespace Ladybird {

// What the UI knows of GX mods for its controls of them, as the Hub tells: whether each feature is on, available and
// active, and how loud the music is while a window shows it. See WebView::Application::gx_mod_features().
class GXModState final : public QObject {
    Q_OBJECT

public:
    static GXModState& the();

    // A variant of a feature that a mod offers, which the UI can pick, as a shader.
    struct Variant {
        String mod_id;
        String mod_name;
        String variant;
        String name;
        // Why the browser cannot use it, where it found that it cannot, which leaves it shown but not to be picked.
        Optional<String> broken;
    };

    struct Feature {
        String key;
        String name;
        String category;
        bool enabled { false };
        bool available { false };
        bool active { false };
        // For the features that the UI picks a variant of: what the mods offer, and what is picked while it is on.
        Vector<Variant> variants;
        Optional<Variant> choice;
    };

    Vector<Feature> const& features() const { return m_features; }
    Optional<Feature const&> feature(StringView key) const;
    void set_features(JsonValue const&);

    // How loud the music is, in bands from low to high, each from 0 to 1; none while it isn't measured.
    Vector<float> const& music_levels() const { return m_music_levels; }
    void set_music_levels(Vector<u8> const&);

    // Turns the feature on or off, as its switch in about:mods does.
    void set_feature_enabled(StringView key, bool enabled);
    // Turns the feature on with the variant, as picking it in about:mods does.
    void choose_variant(StringView key, Variant const&);
    // Whether the object, such as a window's meter, shows how loud the music is. The Hub measures it while any does.
    void set_music_meter_wanted(QObject const& wanter, bool wanted);

signals:
    void features_changed();
    void music_levels_changed();

private:
    GXModState() = default;

    Vector<Feature> m_features;
    Vector<float> m_music_levels;
    QSet<QObject const*> m_meter_wanters;
};

}
