/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonValue.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/OwnPtr.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibCore/Forward.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace WebView {

class GXModSoundsView;
class ModSoundsUI;

// The sounds of GX mods: background music that follows how active the user is, and the sounds of the browser's own
// controls and of typing. A hidden page of the browser's own, about:mod-sounds, plays them with Web Audio, and this
// tells it what to play and when. See mod-sounds.js.
class WEBVIEW_API GXModSounds {
public:
    AK_ALLOC_WITH_KMALLOC;

    // Starts, changes or stops the sounds, by ExtensionRegistry::active_gx_sounds(): the page runs while a sound
    // feature is on.
    static void update(JsonValue const& sounds);
    static GXModSounds* the();

    // Plays the sound of the event, such as "CLICK" or "TYPING_LETTER", if the active mods have one.
    void play(StringView event);
    // Adds to how active the user is, which the music follows.
    void add_activity(float amount);
    // Whether a window of Ladybird has the focus, and whether that is a private window, in which no sounds play.
    void set_context(bool focused, bool private_focused);
    // A view started or stopped playing sound, which the music makes room for.
    static void view_audibility_did_change();
    // Whether the UI shows how loud the music is, which the page then measures, about 25 times a second, while a
    // window that is not private has the focus. See Application::gx_mod_music_levels_did_change().
    static void set_music_meter_wanted(bool);

    bool is_running() const;
    // What the page last reported: what it decoded, its volumes, and whether its music needs ticks.
    JsonValue const& status() const { return m_status; }
    // The levels of the music that the page last measured.
    Vector<u8> const& music_levels() const { return m_music_levels; }

    // Called by the page's WebUI.
    void page_is_ready(ModSoundsUI&);
    void page_reported_status(JsonValue);
    void page_reported_levels(Vector<u8>);
    void page_went_away(ModSoundsUI&);

    ~GXModSounds();

private:
    GXModSounds();

    void start();
    void did_crash();
    void send(StringView name, JsonValue data);
    void send_state();
    void update_ticks();
    void update_meter();
    bool media_is_playing() const;
    bool has_sound(StringView event) const;

    OwnPtr<GXModSoundsView> m_view;
    ModSoundsUI* m_ui { nullptr };
    JsonValue m_config;
    JsonValue m_status;
    RefPtr<Core::Timer> m_tick_timer;
    RefPtr<Core::Timer> m_meter_timer;
    bool m_meter_reported_levels { false };
    Vector<u8> m_music_levels;
    bool m_focused { true };
    bool m_private_focused { false };
    bool m_media_playing { false };
    int m_restarts_after_crashes { 0 };
};

}
