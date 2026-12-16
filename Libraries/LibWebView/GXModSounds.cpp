/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/NeverDestroyed.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibGfx/SystemTheme.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Application.h>
#include <LibWebView/GXModSounds.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/WebUI/ModSoundsUI.h>

namespace WebView {

// The view of the page that plays the sounds. It is no window that WebDriver or the user can see.
class GXModSoundsView final : public HeadlessWebView {
public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<NonnullOwnPtr<GXModSoundsView>> create()
    {
        auto theme_path = LexicalPath::join(s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
        auto theme = TRY(Gfx::load_system_theme(theme_path.string()));
        auto view = adopt_own(*new GXModSoundsView(move(theme)));
        TRY(view->initialize_tab(Web::HTML::VisibilityState::Hidden));
        return view;
    }

private:
    explicit GXModSoundsView(Core::AnonymousBuffer theme)
        : HeadlessWebView(move(theme), { 800, 600 })
    {
        m_is_gx_mod_sounds_page = true;

        // NB: Nobody sees the page, or answers its dialogs, so they close at once.
        on_request_alert = [this](auto const&) { alert_closed(); };
        on_request_confirm = [this](auto const&) { confirm_closed(false); };
        on_request_prompt = [this](auto const&, auto const&) { prompt_closed({}); };
        on_request_before_unload = [](auto const&, auto on_complete) { on_complete(true); };
    }
};

static OwnPtr<GXModSounds>& the_sounds()
{
    static NeverDestroyed<OwnPtr<GXModSounds>> sounds;
    return *sounds;
}

// NB: A page that crashes again and again is not started again, as it would only crash again.
static constexpr int maximum_restarts_after_crashes = 3;

// How often the page's music moves on, while it needs to: the page is hidden, so its own timers barely run.
static constexpr auto tick_interval = AK::Duration::from_milliseconds(250);
// NB: Often enough for bars that move with the music, and the page answers each with a few bytes.
static constexpr auto meter_interval = AK::Duration::from_milliseconds(40);
static constexpr size_t meter_bands = 16;
static bool s_music_meter_wanted = false;

// NB: About as much as the most active user makes the music do.
static constexpr float maximum_activity = 1.2f;

GXModSounds* GXModSounds::the()
{
    return the_sounds().ptr();
}

static bool plays_anything(JsonValue const& sounds)
{
    if (!sounds.is_object())
        return false;
    for (auto key : { "background_music"sv, "browser_sounds"sv, "keyboard_sounds"sv }) {
        if (auto feature = sounds.as_object().get(key); feature.has_value() && feature->is_object())
            return true;
    }
    return false;
}

void GXModSounds::update(JsonValue const& sounds)
{
    if (!plays_anything(sounds)) {
        the_sounds() = nullptr;
        return;
    }
    if (!the_sounds()) {
        the_sounds() = adopt_own(*new GXModSounds());
        // NB: The page starts once the browser has started, as the first tabs do.
        Core::deferred_invoke([] {
            if (the_sounds())
                the_sounds()->start();
        });
    }
    the_sounds()->m_config = sounds;
    the_sounds()->send("config"sv, sounds);
    the_sounds()->update_meter();
}

GXModSounds::GXModSounds()
{
    m_tick_timer = Core::Timer::create_repeating(tick_interval, [this] { send("tick"sv, JsonObject {}); });
    m_meter_timer = Core::Timer::create_repeating(meter_interval, [this] { send("meter"sv, JsonObject {}); });
}

GXModSounds::~GXModSounds()
{
    m_tick_timer->stop();
    m_meter_timer->stop();
    m_ui = nullptr;
    // NB: The UI's meter falls silent with the music.
    if (m_meter_reported_levels)
        Application::the().gx_mod_music_levels_did_change(Vector<u8> {});
}

bool GXModSounds::is_running() const
{
    return m_ui != nullptr;
}

void GXModSounds::start()
{
    if (m_view)
        return;
    auto view = GXModSoundsView::create();
    if (view.is_error()) {
        warnln("Unable to start the sounds of mods: {}", view.error());
        return;
    }
    m_view = view.release_value();
    m_view->on_web_content_crashed = [view_id = m_view->view_id()](auto) {
        // NB: The view is not destroyed while it reports the crash, and only the view that still runs the page may
        //     restart it.
        Core::deferred_invoke([view_id] {
            if (the_sounds() && the_sounds()->m_view && the_sounds()->m_view->view_id() == view_id)
                the_sounds()->did_crash();
        });
    };
    m_view->load_from_browser_ui(URL::Parser::basic_parse("about:mod-sounds"sv).release_value());
}

void GXModSounds::did_crash()
{
    m_ui = nullptr;
    m_tick_timer->stop();
    update_meter();
    m_view = nullptr;
    if (++m_restarts_after_crashes > maximum_restarts_after_crashes) {
        warnln("The sounds of mods crashed too often, and are off until the mods change");
        return;
    }
    start();
}

void GXModSounds::page_is_ready(ModSoundsUI& ui)
{
    m_ui = &ui;
    m_restarts_after_crashes = 0;
    m_media_playing = media_is_playing();
    send("config"sv, m_config);
    send_state();
    update_meter();
}

void GXModSounds::page_went_away(ModSoundsUI& ui)
{
    if (m_ui != &ui)
        return;
    m_ui = nullptr;
    update_ticks();
    update_meter();
}

void GXModSounds::page_reported_status(JsonValue status)
{
    m_status = move(status);
    update_ticks();
}

void GXModSounds::set_music_meter_wanted(bool wanted)
{
    s_music_meter_wanted = wanted;
    if (the_sounds())
        the_sounds()->update_meter();
}

// NB: The page measures the music only while someone sees it: a window of the UI shows the meter, the music plays, and
//     a window that is not private has the focus. Otherwise the UI's meter falls silent.
void GXModSounds::update_meter()
{
    auto has_music = m_config.is_object() && m_config.as_object().get("background_music"sv).has_value()
        && !m_config.as_object().get("background_music"sv)->is_null();
    if (s_music_meter_wanted && m_ui && has_music && m_focused && !m_private_focused) {
        if (!m_meter_timer->is_active())
            m_meter_timer->start();
        return;
    }
    m_meter_timer->stop();
    if (m_meter_reported_levels) {
        m_meter_reported_levels = false;
        Application::the().gx_mod_music_levels_did_change(Vector<u8> {});
    }
}

void GXModSounds::page_reported_levels(Vector<u8> levels)
{
    if (!m_meter_timer->is_active() || levels.size() != meter_bands)
        return;
    m_meter_reported_levels = true;
    m_music_levels = levels;
    Application::the().gx_mod_music_levels_did_change(move(levels));
}

void GXModSounds::send(StringView name, JsonValue data)
{
    if (m_ui)
        m_ui->send(name, move(data));
}

// NB: Only an event that the active sounds have plays, from the feature that it belongs to: typing from the keyboard
//     sounds, and any other from the browser sounds.
bool GXModSounds::has_sound(StringView event) const
{
    if (!m_config.is_object())
        return false;
    auto feature = m_config.as_object().get(event.starts_with("TYPING_"sv) ? "keyboard_sounds"sv : "browser_sounds"sv);
    if (!feature.has_value() || !feature->is_object())
        return false;
    auto events = feature->as_object().get("events"sv);
    return events.has_value() && events->is_object() && events->as_object().has(event);
}

void GXModSounds::play(StringView event)
{
    // NB: Nothing of a private window reaches the page, not even that something happened in it.
    if (m_private_focused || !has_sound(event))
        return;
    JsonObject data;
    data.set("event"sv, MUST(String::from_utf8(event)));
    send("play"sv, move(data));
}

void GXModSounds::add_activity(float amount)
{
    if (m_private_focused || !(amount > 0))
        return;
    JsonObject data;
    data.set("amount"sv, min(amount, maximum_activity));
    send("activity"sv, move(data));
    // NB: The music moves on with what the user does, before the page reports that it needs to.
    if (!m_tick_timer->is_active() && m_ui && m_focused)
        m_tick_timer->start();
}

void GXModSounds::set_context(bool focused, bool private_focused)
{
    if (focused == m_focused && private_focused == m_private_focused)
        return;
    m_focused = focused;
    m_private_focused = private_focused;
    send_state();
    update_ticks();
    update_meter();
}

void GXModSounds::view_audibility_did_change()
{
    if (!the_sounds())
        return;
    auto playing = the_sounds()->media_is_playing();
    if (playing == the_sounds()->m_media_playing)
        return;
    the_sounds()->m_media_playing = playing;
    the_sounds()->send_state();
}

// NB: The page's own sound is not what the music makes room for.
bool GXModSounds::media_is_playing() const
{
    bool playing = false;
    ViewImplementation::for_each_view([&](ViewImplementation& view) {
        if (!view.is_gx_mod_sounds_page() && view.is_playing_audio()) {
            playing = true;
            return IterationDecision::Break;
        }
        return IterationDecision::Continue;
    });
    return playing;
}

void GXModSounds::send_state()
{
    JsonObject state;
    state.set("focused"sv, m_focused);
    state.set("private"sv, m_private_focused);
    state.set("mediaPlaying"sv, m_media_playing);
    send("state"sv, move(state));
}

void GXModSounds::update_ticks()
{
    auto needs_ticks = m_status.is_object() && m_status.as_object().get_bool("needsTicks"sv).value_or(false);
    if (m_ui && needs_ticks && m_focused && !m_private_focused) {
        if (!m_tick_timer->is_active())
            m_tick_timer->start();
    } else {
        m_tick_timer->stop();
    }
}

}
