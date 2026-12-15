// about:mods: the hub of the features of GX mods. The browser sends what to show ("hub"), and the page asks it to change
// the user's picks ("changeSelection"), for previews of variants ("loadPreviews"), and for mods of the GX store to
// suggest ("loadSuggestions"). Manage Mods lists the installed mods ("loadExtensions"), as about:extensions does.
//
// Everything that a mod or the store names is set as text, and images come only as data: URLs that the browser read
// from a mod's package, or from the store's own hosts.

"use strict";

// Stroke icons on a 24 by 24 grid, for the categories and features. These are the page's own, never a mod's.
const GLYPHS = {
    effects: '<path d="M4 20 20 4M14 4h6v6M7 4l1 3 3 1-3 1-1 3-1-3-3-1 3-1z"/>',
    interface: '<rect x="3" y="5" width="18" height="14" rx="1"/><path d="m3 16 5-5 4 4 3-3 6 6"/><circle cx="16" cy="9" r="1.5"/>',
    sounds: '<path d="M3 12h2M7 8v8M11 5v14M15 9v6M19 11v2M21 12h0"/>',
    shaders: '<circle cx="12" cy="12" r="8"/><path d="M12 4a8 8 0 0 1 0 16M8 8l8 8"/>',
    web_modding: '<path d="m8 8-4 4 4 4M16 8l4 4-4 4M13 6l-2 12"/>',
    wallpaper: '<rect x="3" y="5" width="18" height="14" rx="1"/><path d="m3 16 5-5 4 4 3-3 6 6"/>',
    theme: '<circle cx="12" cy="12" r="8"/><path d="M12 4v16M12 12h8"/>',
    fonts: '<path d="M5 19 10 5h1l5 14M7 14h8M17 19h3"/>',
    icons: '<rect x="4" y="4" width="6" height="6"/><rect x="14" y="4" width="6" height="6"/><rect x="4" y="14" width="6" height="6"/><rect x="14" y="14" width="6" height="6"/>',
    splash_screen: '<rect x="4" y="4" width="16" height="16" rx="2"/><path d="m10 9 5 3-5 3z"/>',
    cursors: '<path d="m6 3 12 9-5 1 3 6-2 1-3-6-4 4z"/>',
    stickers: '<path d="M5 4h14v9l-6 7H5z"/><path d="M13 20v-7h6"/>',
    app_icon: '<rect x="5" y="5" width="14" height="14" rx="4"/>',
    // NB: A page as its site styles it, for the site's own style in web modding.
    original: '<rect x="5" y="3" width="14" height="18" rx="2"/><path d="M9 8h6M9 12h6M9 16h4"/>',
    background_music: '<path d="M9 18V5l11-2v13"/><circle cx="6" cy="18" r="3"/><circle cx="17" cy="16" r="3"/>',
    browser_sounds: '<path d="M4 9v6h4l5 4V5L8 9zM16 9a4 4 0 0 1 0 6M18.5 6.5a8 8 0 0 1 0 11"/>',
    keyboard_sounds: '<rect x="2" y="6" width="20" height="12" rx="2"/><path d="M6 10h0M10 10h0M14 10h0M18 10h0M7 14h10"/>',
};

function glyph(key) {
    const span = document.createElement("span");
    span.className = "glyph";
    span.innerHTML = `<svg viewBox="0 0 24 24" aria-hidden="true">${GLYPHS[key] ?? ""}</svg>`;
    return span;
}

for (const element of document.querySelectorAll("[data-glyph]"))
    element.replaceWith(glyph(element.dataset.glyph));

let hub = null;
let openFeatureKey = null;

// The previews that the browser sent, by the key of the mod and the path of the image, and those that were asked for.
const previewUrls = new Map();
const requestedPreviews = new Set();
let wantedPreviews = [];

const previewKey = (mod, path) => `${mod}\n${path}`;

function send(name, data) {
    ladybird.sendMessage(name, data);
}

function featureByKey(key) {
    for (const category of hub?.categories ?? []) {
        for (const feature of category.features) if (feature.key === key) return feature;
    }
    return null;
}

function activeVariant(feature) {
    if (!feature.active) return null;
    return (
        feature.variants.find(
            variant => variant.mod === feature.active.mod && variant.variant === feature.active.variant
        ) ?? null
    );
}

// The preview of a variant: its image, its colors, or the glyph of its feature.
function preview(feature, variant) {
    const kind = variant?.preview?.kind ?? "none";
    if (kind === "image") {
        const key = previewKey(variant.mod, variant.preview.path);
        const image = document.createElement("img");
        image.alt = "";
        image.dataset.preview = key;
        if (previewUrls.has(key)) image.src = previewUrls.get(key);
        else if (!requestedPreviews.has(key)) wantedPreviews.push({ mod: variant.mod, path: variant.preview.path });
        return image;
    }
    if (kind === "colors") {
        const dark = matchMedia("(prefers-color-scheme: dark)").matches;
        const colors = (dark ? variant.preview.dark : variant.preview.light).length
            ? dark
                ? variant.preview.dark
                : variant.preview.light
            : variant.preview.dark.concat(variant.preview.light);
        const swatches = document.createElement("div");
        swatches.className = "swatches";
        for (const color of colors) {
            const swatch = document.createElement("span");
            // NB: The browser made each color from numbers, as hsl(...).
            swatch.style.background = color;
            swatches.append(swatch);
        }
        return swatches;
    }
    return glyph(feature.key);
}

function requestPreviews() {
    if (wantedPreviews.length === 0) return;
    const items = [];
    for (const item of wantedPreviews) {
        const key = previewKey(item.mod, item.path);
        if (requestedPreviews.has(key)) continue;
        requestedPreviews.add(key);
        items.push(item);
    }
    wantedPreviews = [];
    if (items.length) send("loadPreviews", { items });
}

function changeSelection(change) {
    send("changeSelection", change);
}

// The hub.
const presetsElement = document.querySelector("#presets");
const presetForm = document.querySelector("#save-preset");
const presetName = document.querySelector("#preset-name");
const MAX_PRESETS = 6;

function setPercent(node, percent) {
    node.querySelector(".ring-fill").style.setProperty("--percent", percent);
    node.querySelector(".node-percent").textContent = `${percent}%`;
}

function renderPresets() {
    presetsElement.replaceChildren();
    const userPresets = hub.presets.filter(preset => !preset.builtIn).length;
    for (const preset of hub.presets) {
        const item = document.createElement("li");
        item.className = "preset";
        const button = document.createElement("button");
        button.className = "preset-button";
        button.textContent = preset.name;
        button.title = `Use “${preset.name}”`;
        button.addEventListener("click", () => changeSelection({ action: "applyPreset", id: preset.id }));
        item.append(button);
        if (!preset.builtIn) {
            const remove = document.createElement("button");
            remove.className = "preset-remove";
            remove.textContent = "×";
            remove.setAttribute("aria-label", `Remove “${preset.name}”`);
            remove.addEventListener("click", () => changeSelection({ action: "removePreset", id: preset.id }));
            item.append(remove);
        }
        presetsElement.append(item);
    }
    for (let i = userPresets; i < MAX_PRESETS; ++i) {
        const item = document.createElement("li");
        item.className = "preset-empty";
        item.textContent = "Empty";
        presetsElement.append(item);
    }
    const isFull = userPresets >= MAX_PRESETS;
    presetName.disabled = isFull;
    presetForm.querySelector("button").disabled = isFull;
}

presetForm.addEventListener("submit", event => {
    event.preventDefault();
    changeSelection({ action: "savePreset", name: presetName.value });
    presetName.value = "";
});

function renderHub() {
    setPercent(document.querySelector(".core-node"), hub.overall);
    for (const category of hub.categories) {
        const node = document.querySelector(`.category-node[data-category="${category.key}"]`);
        setPercent(node, category.percent);
        node.setAttribute("aria-label", `${category.name}, ${category.percent}% in use`);
        document
            .querySelector(`.trace[data-category="${category.key}"]`)
            .classList.toggle("active", category.percent > 0);
    }
    document.querySelector(".decoration").classList.toggle("active", hub.overall > 0);
    renderPresets();
}

for (const node of document.querySelectorAll(".category-node"))
    node.addEventListener("click", () => (location.hash = node.dataset.category));

// A category.
const tilesElement = document.querySelector("#tiles");

function renderCategory(key) {
    const category = hub.categories.find(category => category.key === key);
    if (!category) {
        location.hash = "";
        return;
    }
    document.querySelector("#category-title").textContent = category.name;
    const focusedKey = document.activeElement?.dataset?.feature;
    tilesElement.replaceChildren();
    for (const feature of category.features) {
        const variant = activeVariant(feature);
        const tile = document.createElement("button");
        tile.className = "tile";
        tile.dataset.feature = feature.key;
        tile.classList.toggle("off", !variant);
        const box = document.createElement("div");
        box.className = "tile-preview";
        box.append(preview(feature, variant));
        if (!variant) {
            const badge = document.createElement("span");
            badge.className = "badge";
            badge.textContent = "OFF";
            box.append(badge);
        }
        const label = document.createElement("span");
        label.className = "tile-label";
        label.textContent = feature.name;
        tile.append(box, label);
        tile.addEventListener("click", () => openDrawer(feature.key));
        tilesElement.append(tile);
        if (feature.key === focusedKey) tile.focus();
    }
}

// The drawer of a feature.
const drawer = document.querySelector("#drawer");
const drawerSwitch = document.querySelector("#drawer-switch");
const drawerVariants = document.querySelector("#drawer-variants");

function renderDrawer() {
    const feature = featureByKey(openFeatureKey);
    if (!feature) {
        drawer.close();
        return;
    }
    document.querySelector("#drawer-title").textContent = feature.name;
    renderVolume(feature);
    drawerSwitch.checked = feature.enabled && feature.available;
    drawerSwitch.disabled = !feature.available;
    document.querySelector("#drawer-empty").hidden = feature.available;

    drawerVariants.replaceChildren();
    // NB: Web modding is picked for each site that the mods restyle, from the site's own style and each mod's.
    if (feature.sites) {
        renderSites(feature);
        return;
    }

    const active = activeVariant(feature);
    const groups = new Map();
    for (const variant of feature.variants) {
        if (!groups.has(variant.mod)) groups.set(variant.mod, []);
        groups.get(variant.mod).push(variant);
    }
    for (const variants of groups.values()) {
        const options = variants.map(variant => ({
            name: variant.name,
            variant,
            isActive: active === variant,
            change: { action: "setFeature", feature: feature.key, enabled: true, mod: variant.mod, variant: variant.variant },
        }));
        drawerVariants.append(variantGroup(feature, variants[0].modName, options));
    }
}

// The sites whose row shows all of its choices, until the drawer closes.
const expandedSites = new Set();
// How many tiles a row of a site shows while it is collapsed, the last of which may be the one that shows the rest.
const SITE_ROW_TILES = 4;

// A card for each site, with the site's own style and that of each mod that restyles it. A collapsed card shows the
// site's own style and the picked one first, so that what applies always shows.
function renderSites(feature) {
    const anyRestyled = feature.sites.some(site => site.active && site.active.mod !== "ladybird");
    if (feature.enabled && !anyRestyled) {
        const hint = document.createElement("p");
        hint.className = "drawer-hint";
        hint.textContent = "Pick a style for a site to restyle it.";
        drawerVariants.append(hint);
    }
    for (const site of feature.sites) {
        const isPicked = option => site.active?.mod === option.mod && site.active?.variant === option.variant;
        const original = site.options.find(option => option.builtIn);
        const picked = site.options.find(option => !option.builtIn && isPicked(option));
        const others = site.options.filter(option => option !== original && option !== picked);
        let shown = [original, ...(picked ? [picked] : []), ...others];
        const expanded = expandedSites.has(site.site);
        const hidden = expanded ? 0 : Math.max(0, shown.length - SITE_ROW_TILES);
        if (hidden) shown = shown.slice(0, SITE_ROW_TILES - 1);

        const card = document.createElement("section");
        card.className = "site-card";
        const header = document.createElement("header");
        const name = document.createElement("h3");
        name.textContent = site.site === "*" ? "All sites" : site.site;
        const current = document.createElement("span");
        current.className = "site-current";
        current.textContent = picked ? picked.modName : "Original";
        header.append(name, current);

        const grid = document.createElement("div");
        grid.className = "site-grid";
        for (const option of shown) {
            const button = document.createElement("button");
            button.className = option.builtIn ? "variant site-original" : "variant";
            button.setAttribute("aria-pressed", String(isPicked(option)));
            const box = document.createElement("div");
            box.className = "variant-preview";
            box.append(option.builtIn ? glyph("original") : preview(feature, option));
            const label = document.createElement("span");
            label.textContent = option.builtIn ? "Original" : option.modName;
            button.append(box, label);
            button.addEventListener("click", () =>
                changeSelection({ action: "setSiteStyle", site: site.site, mod: option.mod, variant: option.variant })
            );
            grid.append(button);
        }
        if (hidden || expanded) {
            const toggle = document.createElement("button");
            toggle.className = "variant site-more";
            toggle.setAttribute("aria-expanded", String(expanded));
            const box = document.createElement("div");
            box.className = "variant-preview";
            box.textContent = expanded ? "Less" : `+${hidden}`;
            const label = document.createElement("span");
            label.textContent = expanded ? "" : "more";
            toggle.append(box, label);
            toggle.addEventListener("click", () => {
                if (expanded) expandedSites.delete(site.site);
                else expandedSites.add(site.site);
                renderDrawer();
                requestPreviews();
            });
            // NB: Less only shows when there are more choices than a collapsed row holds.
            if (hidden || site.options.length > SITE_ROW_TILES) grid.append(toggle);
        }
        card.append(header, grid);
        drawerVariants.append(card);
    }
}

// A group of the drawer: a heading, and a tile for each option, which makes its change when it is clicked.
function variantGroup(feature, title, options) {
    const group = document.createElement("section");
    group.className = "variant-group";
    const heading = document.createElement("h3");
    heading.textContent = title;
    const grid = document.createElement("div");
    grid.className = "variant-grid";
    for (const option of options) {
        const button = document.createElement("button");
        button.className = "variant";
        button.setAttribute("aria-pressed", String(option.isActive));
        const box = document.createElement("div");
        box.className = "variant-preview";
        box.append(preview(feature, option.variant));
        const name = document.createElement("span");
        name.textContent = option.name;
        button.append(box, name);
        button.addEventListener("click", () => changeSelection(option.change));
        grid.append(button);
    }
    group.append(heading, grid);
    return group;
}

// The volume of a sound feature. A drag is not interrupted by the hub that each change sends back.
const volumeRow = document.querySelector("#drawer-volume-row");
const volumeInput = document.querySelector("#drawer-volume");
const volumeValue = document.querySelector("#drawer-volume-value");
let volumeIsDragged = false;
let volumeSentAt = 0;
let volumeTimer = null;

function renderVolume(feature) {
    volumeRow.hidden = feature.volume === undefined;
    if (feature.volume === undefined || volumeIsDragged) return;
    volumeInput.value = String(Math.round(feature.volume * 100));
    volumeValue.textContent = `${volumeInput.value}%`;
}

function sendVolume() {
    clearTimeout(volumeTimer);
    volumeSentAt = performance.now();
    changeSelection({ action: "setVolume", feature: openFeatureKey, volume: Number(volumeInput.value) / 100 });
}

volumeInput.addEventListener("input", () => {
    volumeIsDragged = true;
    volumeValue.textContent = `${volumeInput.value}%`;
    const wait = 120 - (performance.now() - volumeSentAt);
    clearTimeout(volumeTimer);
    if (wait <= 0) sendVolume();
    else volumeTimer = setTimeout(sendVolume, wait);
});
volumeInput.addEventListener("change", () => {
    volumeIsDragged = false;
    sendVolume();
});

function openDrawer(key) {
    openFeatureKey = key;
    renderDrawer();
    requestPreviews();
    if (!drawer.open) drawer.showModal();
}

drawerSwitch.addEventListener("change", () =>
    changeSelection({ action: "setFeature", feature: openFeatureKey, enabled: drawerSwitch.checked })
);
document.querySelector("#drawer-close").addEventListener("click", () => drawer.close());
drawer.addEventListener("close", () => {
    const key = openFeatureKey;
    openFeatureKey = null;
    expandedSites.clear();
    for (const tile of document.querySelectorAll(".tile")) if (tile.dataset.feature === key) tile.focus();
});

// The views, which the URL's fragment picks, so that going back returns to the hub.
function render() {
    if (!hub) return;
    const category = location.hash.slice(1);
    document.querySelector("#hub-view").hidden = category !== "";
    document.querySelector("#category-view").hidden = category === "";
    renderHub();
    if (category) renderCategory(category);
    if (drawer.open) renderDrawer();
    requestPreviews();
}

window.addEventListener("hashchange", () => {
    if (drawer.open) drawer.close();
    render();
});

// Suggestions from the GX store.
function renderSuggestions(data) {
    const list = document.querySelector("#suggestions");
    const status = document.querySelector("#suggestions-status");
    list.replaceChildren();
    if (data.error) {
        status.textContent = "Suggestions are unavailable.";
        status.hidden = false;
        return;
    }
    status.hidden = data.mods.length !== 0;
    status.textContent = "No suggestions right now.";
    for (const mod of data.mods) {
        const item = document.createElement("li");
        const link = document.createElement("a");
        link.className = "suggestion";
        // NB: The browser checked that the URL is that of the mod's page of the store.
        link.href = mod.storeUrl;
        link.target = "_blank";
        link.rel = "noopener noreferrer";
        if (mod.coverUrl) {
            const image = document.createElement("img");
            image.alt = "";
            image.loading = "lazy";
            image.referrerPolicy = "no-referrer";
            image.src = mod.coverUrl;
            link.append(image);
        }
        const title = document.createElement("span");
        title.textContent = mod.title;
        link.append(title);
        item.append(link);
        list.append(item);
    }
}

// Manage Mods: the installed mods, to enable, disable, remove or install one.
const manageDialog = document.querySelector("#manage-dialog");
const modsElement = document.querySelector("#mods");
const template = document.querySelector("#mod-template");

function describeState(mod) {
    if (mod.removalPending) return "Removed when Ladybird restarts.";
    if (mod.removed) return "Couldn’t be removed. Try again.";
    if (!mod.enabled && mod.loaded) return "Disabled when Ladybird restarts.";
    if (mod.loaded && mod.updatePending) return "Updates when Ladybird restarts.";
    return "";
}

function renderMods(mods) {
    const focused = document.activeElement?.closest?.(".mod")?.dataset.id;
    modsElement.replaceChildren();
    document.querySelector("#empty").hidden = mods.length !== 0;
    for (const mod of mods) {
        const row = template.content.cloneNode(true).querySelector(".mod");
        row.dataset.id = mod.id;
        row.querySelector(".mod-name").textContent = mod.name;
        row.querySelector(".mod-detail").textContent = `Version ${mod.version}`;
        row.querySelector(".mod-state").textContent = describeState(mod);
        const contents = row.querySelector(".mod-contents");
        for (const line of mod.contents ?? []) {
            const item = document.createElement("li");
            item.textContent = line;
            contents.append(item);
        }
        const enabled = row.querySelector(".mod-enabled");
        enabled.checked = mod.enabled;
        enabled.disabled = mod.removed;
        enabled.addEventListener("change", () => send("setEnabled", { id: mod.id, enabled: enabled.checked }));
        const remove = row.querySelector(".mod-remove");
        remove.disabled = mod.removalPending;
        remove.addEventListener("click", () => {
            if (confirm(`Remove the mod “${mod.name}”?`)) send("remove", { id: mod.id });
        });
        modsElement.append(row);
        if (mod.id === focused) enabled.focus();
    }
}

document.querySelector("#manage-mods").addEventListener("click", () => manageDialog.showModal());
document.querySelector("#manage-close").addEventListener("click", () => manageDialog.close());
document.querySelector("#install").addEventListener("click", () => send("installFromFile"));

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "hub") {
        hub = data;
        render();
    } else if (name === "previews") {
        for (const item of data.items) {
            const key = previewKey(item.mod, item.path);
            previewUrls.set(key, item.url);
            for (const image of document.querySelectorAll("img[data-preview]"))
                if (image.dataset.preview === key) image.src = item.url;
        }
    } else if (name === "suggestions") {
        renderSuggestions(data);
    } else if (name === "loadExtensions") {
        renderMods(data);
    }
});

document.addEventListener("WebUILoaded", () => {
    send("loadHub");
    send("loadExtensions");
    send("loadSuggestions");
});
