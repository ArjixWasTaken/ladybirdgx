// about:newtab. The browser sends the active wallpaper of GX mods ("newTab", then "wallpaper" as it changes), the name of
// the search engine, and the sites that the user visits most. What the user types goes to the browser ("search"), which
// answers with the URL to go to ("navigate").
//
// The new tab page of a window is shared by all of its new tabs, and names itself in its fragment. What the user opens
// from it goes to the browser ("search", "open"), which opens it in the tab that shows the page, so the page stays.
//
// The wallpaper's files have URLs that only this page can load. Everything that a mod or a site names is set as text,
// or as a CSS value that the browser checked.

"use strict";

const page = document.querySelector("#new-tab");
const media = document.querySelector("#wallpaper-media");
const searchForm = document.querySelector("#search");
const searchField = document.querySelector("#search-field");
const speedDial = document.querySelector("#speed-dial");

const darkAppearance = matchMedia("(prefers-color-scheme: dark)");
const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");

let wallpaper = null;

const sharedPage = location.hash.startsWith("#shared-") ? location.hash.slice(1) : null;

function isWebURL(url) {
    try {
        return ["http:", "https:"].includes(new URL(url).protocol);
    } catch {
        return false;
    }
}

function isWallpaperURL(url) {
    return typeof url === "string" && url.startsWith("resource://gx-mod/");
}

// A value of the mod in percent, as a fraction.
function fraction(value) {
    return typeof value === "number" ? Math.min(Math.max(value, 0), 100) / 100 : 0;
}

function renderWallpaper() {
    const mode = wallpaper ? (darkAppearance.matches ? wallpaper.dark : wallpaper.light) ?? wallpaper.dark ?? wallpaper.light : null;
    const style = document.documentElement.style;
    for (const name of ["--nt-text", "--nt-shadow", "--nt-blur", "--nt-dim", "--nt-vignette"]) style.removeProperty(name);
    document.body.classList.toggle("has-wallpaper", Boolean(mode));
    page.dataset.position = mode?.speeddialPosition ?? "top";
    if (!mode || !isWallpaperURL(mode.url)) {
        media.replaceChildren();
        return;
    }

    // NB: The browser checked that these are single CSS values. One that the browser's CSS does not take is left out.
    if (mode.textColor) style.setProperty("--nt-text", mode.textColor);
    if (mode.textShadow) style.setProperty("--nt-shadow", mode.textShadow);
    style.setProperty("--nt-blur", `${fraction(mode.ui?.backgroundBlur) * 24}px`);
    style.setProperty("--nt-dim", String(fraction(mode.ui?.backgroundOpacity)));
    style.setProperty("--nt-vignette", String(fraction(mode.ui?.vignetteStrength)));

    const poster = isWallpaperURL(mode.posterUrl) ? mode.posterUrl : null;
    const showsVideo = mode.kind === "video" && !(reducedMotion.matches && poster);
    const source = showsVideo || !poster ? mode.url : poster;

    // NB: A wallpaper that shows already keeps playing.
    const current = media.firstElementChild;
    if (current?.dataset.source === source) return;

    let element;
    if (showsVideo) {
        element = document.createElement("video");
        element.muted = true;
        element.loop = true;
        element.playsInline = true;
        element.setAttribute("playsinline", "");
        if (poster) element.poster = poster;
        // NB: A page out of sight, such as a tab's own new tab page behind the shared one, plays nothing.
        element.autoplay = document.visibilityState === "visible";
    } else {
        element = document.createElement("img");
        element.alt = "";
    }
    element.dataset.source = source;
    element.src = source;
    media.replaceChildren(element);
}

function renderSearch(search) {
    const placeholder = search?.engineName
        ? `Search with ${search.engineName} or enter an address`
        : "Enter an address";
    searchField.placeholder = placeholder;
    searchField.setAttribute("aria-label", placeholder);
}

function renderTopSites(sites) {
    speedDial.replaceChildren();
    for (const site of sites ?? []) {
        if (!isWebURL(site.url)) continue;
        const host = new URL(site.url).hostname.replace(/^www\./, "");
        const item = document.createElement("li");
        const link = document.createElement("a");
        link.className = "tile";
        link.href = site.url;
        link.title = site.title || host;
        const icon = document.createElement("span");
        icon.className = "tile-icon";
        if (typeof site.iconUrl === "string" && site.iconUrl.startsWith("data:image/png;base64,")) {
            const image = document.createElement("img");
            image.alt = "";
            image.src = site.iconUrl;
            icon.append(image);
        } else {
            icon.textContent = host.charAt(0).toUpperCase();
        }
        const title = document.createElement("span");
        title.className = "tile-title";
        title.textContent = site.title || host;
        link.append(icon, title);
        item.append(link);
        speedDial.append(item);
    }
}

searchForm.addEventListener("submit", event => {
    event.preventDefault();
    const query = searchField.value.trim();
    if (query) ladybird.sendMessage("search", { query, sharedPage });
});

function openTile(event, inNewTab) {
    const tile = event.target.closest("a.tile");
    if (!sharedPage || !tile || !isWebURL(tile.href)) return;
    event.preventDefault();
    ladybird.sendMessage("open", { url: tile.href, inNewTab, sharedPage });
}

speedDial.addEventListener("click", event => {
    if (event.button !== 0) return;
    openTile(event, event.ctrlKey || event.metaKey || event.shiftKey);
});
speedDial.addEventListener("auxclick", event => {
    if (event.button === 1) openTile(event, true);
});

document.addEventListener("visibilitychange", () => {
    const video = media.querySelector("video");
    if (!video) return;
    if (document.visibilityState === "visible") video.play().catch(() => {});
    else video.pause();
});

darkAppearance.addEventListener("change", renderWallpaper);
reducedMotion.addEventListener("change", renderWallpaper);

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "newTab") {
        wallpaper = data.wallpaper ?? null;
        renderWallpaper();
        renderSearch(data.search);
        renderTopSites(data.topSites);
    } else if (name === "wallpaper") {
        wallpaper = data ?? null;
        renderWallpaper();
    } else if (name === "navigate" && isWebURL(data.url)) {
        location.assign(data.url);
    }
});

function load() {
    ladybird.sendMessage("loadNewTab");
}

// NB: The browser may connect the page before or after this script runs.
if (window.ladybird) load();
else document.addEventListener("WebUILoaded", load, { once: true });
