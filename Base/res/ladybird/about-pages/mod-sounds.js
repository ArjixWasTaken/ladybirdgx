// about:mod-sounds: the hidden page that plays the sounds of GX mods, with Web Audio. Only the browser's own view of it
// can talk to the browser, which sends:
//   "config"   the active sounds and their volumes (ExtensionRegistry::active_gx_sounds())
//   "play"     {event}: a control or a key of a kind, such as "CLICK" or "TYPING_LETTER"
//   "activity" {amount}: how much the user did, which the music follows
//   "state"    {focused, private, mediaPlaying}
//   "tick"     time for the music to move on, as the page's own timers barely run while it is hidden
// and the page tells it "ready", and its "status" as it changes.
//
// The music is layers of one loop that play in sync. Each has a threshold, and is heard while the intensity is above it:
// more layers as the user is more active. The intensity follows the user's activity, which decays, smoothed so that it
// rises quickly and falls slowly. A layer comes in quickly and goes out slowly, at the next step of a grid, and turns on
// a little above its threshold and off a little below it, so that it does not flicker.

"use strict";

const MUSIC = "background_music";
// The meter of the music, which the UI shows: how finely it measures, how much it smooths, and into how many bands.
const METER_FFT_SIZE = 256;
const METER_SMOOTHING = 0.6;
const METER_BANDS = 16;
const BROWSER = "browser_sounds";
const KEYBOARD = "keyboard_sounds";

// The model of the music moves on in steps of this many seconds.
const STEP = 0.1;
const ACTIVITY_DECAY = 0.982;
const MAXIMUM_ACTIVITY = 1.2;
const RISE_RATE = 0.15;
const FALL_RATE = 0.05;
const RESTING_INTENSITY = 0.1;
const HYSTERESIS_UP = 0.02;
const HYSTERESIS_DOWN = 0.05;
// Time constants, in seconds.
const FADE_IN = 0.08;
const FADE_OUT = 0.9;
const DUCK_OUT = 0.9;
const DUCK_IN = 0.3;
const PRIVACY_FADE = 0.03;
// Layers change on a grid of this many seconds, as mods give no tempo.
const GRID = 0.5;
// How long media must have been quiet before the music comes back, how long the browser must be out of the user's way
// before the audio stops, and how long the music must be silent before it is let go of, in seconds.
const MEDIA_QUIET = 2;
const SUSPEND_AFTER = 6;
const UNLOAD_AFTER = 180;
// The shortest time between two plays of an event, in seconds, and how many sounds play at once at most.
const MINIMUM_GAP = { HOVER: 0.06, HOVER_UP: 0.06 };
const MINIMUM_TYPING_GAP = 0.025;
const MINIMUM_OTHER_GAP = 0.04;
const MAXIMUM_VOICES = 16;

let context = null;
let nodes = null;

let config = null;
let state = { focused: true, private: false, mediaPlaying: false };
let mediaQuietSince = -Infinity;

// The sounds of each feature, by event, as decoded, with the version they are of.
const effects = { [BROWSER]: null, [KEYBOARD]: null };
const lastPlayed = new Map();
let voices = 0;

const music = {
    version: null,
    urls: [],
    buffers: null,
    loading: null,
    sources: [],
    gains: [],
    on: [],
    t0: 0,
};
let activity = 0;
let intensity = RESTING_INTENSITY;
let lastStepAt = now();

let suspendTimer = null;
let unloadTimer = null;
let mediaTimer = null;
let reported = "";

function now() {
    return performance.now() / 1000;
}

function send(name, data) {
    ladybird.sendMessage(name, data);
}

function audio() {
    if (context) return context;
    context = new AudioContext();
    const gain = value => {
        const node = context.createGain();
        node.gain.value = value;
        return node;
    };
    nodes = {
        privacyGate: gain(1),
        [MUSIC]: gain(1),
        [BROWSER]: gain(1),
        [KEYBOARD]: gain(1),
        duck: gain(1),
    };
    // NB: The music passes through the meter, which measures it as heard, after its volume, for the UI.
    nodes.meter = context.createAnalyser();
    nodes.meter.fftSize = METER_FFT_SIZE;
    nodes.meter.smoothingTimeConstant = METER_SMOOTHING;
    nodes.privacyGate.connect(context.destination);
    for (const feature of [BROWSER, KEYBOARD]) nodes[feature].connect(nodes.privacyGate);
    nodes[MUSIC].connect(nodes.meter);
    nodes.meter.connect(nodes.privacyGate);
    nodes.duck.connect(nodes[MUSIC]);
    return context;
}

// How loud the music is, in bands from low to high, each from 0 to 255, spread over the frequencies as they are heard:
// each band is as wide as the last times the same factor.
function musicLevels() {
    const bars = new Array(METER_BANDS).fill(0);
    if (!context || context.state !== "running" || !music.gains.length) return bars;
    const bins = new Uint8Array(nodes.meter.frequencyBinCount);
    nodes.meter.getByteFrequencyData(bins);
    const ratio = Math.pow(bins.length, 1 / METER_BANDS);
    for (let band = 0; band < METER_BANDS; ++band) {
        const first = Math.floor(Math.pow(ratio, band));
        const last = Math.max(first + 1, Math.floor(Math.pow(ratio, band + 1)));
        let peak = 0;
        for (let bin = first; bin < last && bin < bins.length; ++bin) peak = Math.max(peak, bins[bin]);
        bars[band] = peak;
    }
    return bars;
}

// NB: Loudness is heard about as the square of the gain, so a volume of v is a gain of v².
function applyVolumes() {
    for (const feature of [MUSIC, BROWSER, KEYBOARD]) {
        const volume = Math.min(Math.max(Number(config?.volumes?.[feature] ?? 1), 0), 1);
        nodes[feature].gain.setTargetAtTime(volume * volume, context.currentTime, 0.05);
    }
}

async function decode(url) {
    const response = await fetch(url);
    if (!response.ok) throw new Error(`Could not load ${url}`);
    return await context.decodeAudioData(await response.arrayBuffer());
}

// Sound effects.

async function loadEffects(feature) {
    const description = config?.[feature];
    if (!description) {
        effects[feature] = null;
        return;
    }
    if (effects[feature]?.version === description.version) return;
    const loading = { version: description.version, events: new Map() };
    effects[feature] = loading;
    await Promise.all(
        Object.entries(description.events ?? {}).map(async ([event, urls]) => {
            const buffers = (await Promise.allSettled(urls.map(decode)))
                .filter(result => result.status === "fulfilled")
                .map(result => result.value);
            if (buffers.length) loading.events.set(event, buffers);
        })
    );
    report();
}

function minimumGap(event) {
    return MINIMUM_GAP[event] ?? (event.startsWith("TYPING_") ? MINIMUM_TYPING_GAP : MINIMUM_OTHER_GAP);
}

function play(event) {
    if (!context || state.private || voices >= MAXIMUM_VOICES) return;
    const feature = event.startsWith("TYPING_") ? KEYBOARD : BROWSER;
    const buffers = effects[feature]?.events.get(event);
    if (!buffers?.length) return;
    const time = now();
    if (time - (lastPlayed.get(event) ?? -Infinity) < minimumGap(event)) return;
    lastPlayed.set(event, time);
    resume();
    const source = context.createBufferSource();
    source.buffer = buffers[Math.floor(Math.random() * buffers.length)];
    source.connect(nodes[feature]);
    ++voices;
    source.onended = () => {
        --voices;
        source.disconnect();
    };
    source.start();
}

// Music.

function musicIsWanted() {
    return Boolean(config?.[MUSIC]?.layers?.length);
}

// Whether the music is heard: the browser is in front, in a window that is not private, and no other page plays.
function musicIsAudible() {
    return state.focused && !state.private && !state.mediaPlaying && now() - mediaQuietSince >= MEDIA_QUIET;
}

function threshold(index) {
    return index / music.urls.length;
}

function stopMusic() {
    const stopAt = context.currentTime + FADE_OUT * 3;
    for (const gain of music.gains) {
        gain.gain.cancelScheduledValues(context.currentTime);
        gain.gain.setTargetAtTime(0, context.currentTime, FADE_OUT / 3);
    }
    for (const source of music.sources) source.stop(stopAt);
    music.sources = [];
    music.gains = [];
    music.on = [];
    music.buffers = null;
    music.loading = null;
}

async function loadMusic() {
    if (music.buffers || music.loading || !musicIsWanted()) return;
    const version = music.version;
    const loading = Promise.all(music.urls.map(decode));
    music.loading = loading;
    report();
    let buffers;
    try {
        buffers = await loading;
    } catch (error) {
        console.log(`Could not load the music: ${error}`);
        if (music.loading === loading) music.loading = null;
        report();
        return;
    }
    if (music.loading !== loading || music.version !== version) return;
    music.loading = null;
    music.buffers = buffers;
    startMusic();
}

// NB: All layers start at the same moment and loop over the same length, so that they stay in sync.
function startMusic() {
    const t0 = context.currentTime + 0.1;
    const loopEnd = Math.min(...music.buffers.map(buffer => buffer.duration));
    music.t0 = t0;
    music.on = music.buffers.map((_, index) => index === 0 || intensity >= threshold(index));
    music.gains = music.buffers.map((buffer, index) => {
        const gain = context.createGain();
        gain.gain.value = 0;
        gain.gain.setTargetAtTime(music.on[index] ? 1 : 0, t0, FADE_IN * 4);
        gain.connect(nodes.duck);
        return gain;
    });
    music.sources = music.buffers.map((buffer, index) => {
        const source = context.createBufferSource();
        source.buffer = buffer;
        source.loop = true;
        source.loopStart = 0;
        source.loopEnd = loopEnd;
        source.connect(music.gains[index]);
        source.start(t0);
        return source;
    });
    report();
}

// The next point of the grid, from when the layers started.
function nextGridTime() {
    const time = context.currentTime;
    return music.t0 + Math.ceil(Math.max(time - music.t0, 0) / GRID) * GRID;
}

function updateLayers() {
    if (!music.gains.length) return;
    let when = null;
    for (let index = 1; index < music.gains.length; ++index) {
        const on = music.on[index];
        const turnsOn = !on && intensity >= threshold(index) + HYSTERESIS_UP;
        const turnsOff = on && intensity < threshold(index) - HYSTERESIS_DOWN;
        if (!turnsOn && !turnsOff) continue;
        when ??= nextGridTime();
        music.on[index] = turnsOn;
        const gain = music.gains[index].gain;
        gain.cancelAndHoldAtTime(when);
        gain.setTargetAtTime(turnsOn ? 1 : 0, when, turnsOn ? FADE_IN : FADE_OUT);
    }
}

// NB: The page wakes up late at times, so it takes every step that it missed.
function step() {
    const time = now();
    const steps = Math.min(Math.floor((time - lastStepAt) / STEP), 600);
    lastStepAt += steps * STEP;
    if (time - lastStepAt > 1) lastStepAt = time;
    for (let i = 0; i < steps; ++i) {
        activity *= ACTIVITY_DECAY;
        const goal = Math.min(1, activity);
        intensity += (goal - intensity) * (goal > intensity ? RISE_RATE : FALL_RATE);
    }
    updateLayers();
}

function needsTicks() {
    return Boolean(music.gains.length) && (activity > 0.001 || Math.abs(intensity - Math.min(1, activity)) > 0.002);
}

// What the browser hears of the page and the user: whether the music is heard, whether the audio runs at all, and
// whether the music is kept.

function resume() {
    if (context.state === "suspended") context.resume();
}

function updateAudibility() {
    if (!context) return;
    const time = context.currentTime;
    nodes.privacyGate.gain.setTargetAtTime(state.private ? 0 : 1, time, PRIVACY_FADE);
    const audible = musicIsAudible();
    nodes.duck.gain.setTargetAtTime(audible ? 1 : 0, time, audible ? DUCK_IN : DUCK_OUT);

    // NB: Out of the user's way, the audio stops altogether after a while, which keeps the layers in sync for when it
    //     comes back. Media that plays does not stop it, as the browser's own sounds still play then.
    const away = !state.focused || state.private;
    clearTimeout(suspendTimer);
    if (away) suspendTimer = setTimeout(() => context.suspend(), SUSPEND_AFTER * 1000);
    else resume();

    // NB: Music that is not heard for long is let go of, as its decoded layers take a lot of memory, and loaded again
    //     when it is to be heard.
    clearTimeout(unloadTimer);
    if (audible) {
        loadMusic();
    } else if (music.buffers || music.loading) {
        unloadTimer = setTimeout(() => {
            if (musicIsAudible()) return;
            stopMusic();
            report();
        }, UNLOAD_AFTER * 1000);
    }

    // NB: The music waits for media to be quiet a while before it comes back.
    clearTimeout(mediaTimer);
    if (!state.mediaPlaying && now() - mediaQuietSince < MEDIA_QUIET)
        mediaTimer = setTimeout(updateAudibility, (MEDIA_QUIET - (now() - mediaQuietSince)) * 1000 + 50);
}

function report() {
    const decoded = {
        [MUSIC]: music.buffers?.length ?? 0,
        [BROWSER]: [...(effects[BROWSER]?.events.values() ?? [])].reduce((count, buffers) => count + buffers.length, 0),
        [KEYBOARD]: [...(effects[KEYBOARD]?.events.values() ?? [])].reduce((count, buffers) => count + buffers.length, 0),
    };
    const status = {
        contextState: context?.state ?? "none",
        decoded,
        volumes: config?.volumes ?? {},
        needsTicks: needsTicks(),
        musicLoaded: Boolean(music.buffers),
        layersOn: music.on.filter(Boolean).length,
    };
    const serialized = JSON.stringify(status);
    if (serialized === reported) return;
    reported = serialized;
    send("status", status);
}

function applyConfig(newConfig) {
    config = newConfig;
    audio();
    applyVolumes();
    loadEffects(BROWSER);
    loadEffects(KEYBOARD);

    const description = config?.[MUSIC];
    const version = description?.version ?? null;
    if (version !== music.version) {
        if (music.gains.length || music.loading) stopMusic();
        music.version = version;
        music.urls = description?.layers ?? [];
    }
    updateAudibility();
    report();
}

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "config") {
        applyConfig(data);
    } else if (name === "play") {
        play(String(data.event));
    } else if (name === "activity") {
        step();
        activity = Math.min(MAXIMUM_ACTIVITY, activity + Math.max(0, Number(data.amount) || 0));
        report();
    } else if (name === "meter") {
        send("levels", { bars: musicLevels() });
    } else if (name === "tick") {
        step();
        report();
    } else if (name === "state") {
        if (state.mediaPlaying && !data.mediaPlaying) mediaQuietSince = now();
        state = { focused: Boolean(data.focused), private: Boolean(data.private), mediaPlaying: Boolean(data.mediaPlaying) };
        updateAudibility();
        report();
    }
});

function ready() {
    send("ready");
}

if (window.ladybird) ready();
else document.addEventListener("WebUILoaded", ready, { once: true });
