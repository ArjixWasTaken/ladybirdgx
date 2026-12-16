// The colors of the active theme of GX mods, on Ladybird's own pages. The browser sends the values of the color
// variables of ladybird.css for each appearance, as colors that it made, or nothing while the theme is off. The page
// learns of it with a "ladybird-mod-theme" event, whose detail is the name of the mod, or null, which stays in
// window.ladybirdModTheme for scripts that run later.

"use strict";

(() => {
    const STYLE_ID = "mod-theme";
    const VARIABLE = /^--[a-z-]+$/;
    const COLOR = /^(#[0-9a-f]{6}|rgba\(\d{1,3}, \d{1,3}, \d{1,3}, [0-9.]+\))$/;

    function rules(colors) {
        return Object.entries(colors ?? {})
            .filter(([name, value]) => VARIABLE.test(name) && COLOR.test(value))
            .map(([name, value]) => `${name}: ${value};`)
            .join(" ");
    }

    function apply(theme) {
        document.getElementById(STYLE_ID)?.remove();
        const isOn = Boolean(theme?.light && theme?.dark);
        if (isOn) {
            const style = document.createElement("style");
            style.id = STYLE_ID;
            style.textContent =
                `@media (prefers-color-scheme: light) { :root { ${rules(theme.light)} } }\n` +
                `@media (prefers-color-scheme: dark) { :root { ${rules(theme.dark)} } }`;
            // NB: Last in the head, so that it wins over the page's own stylesheets.
            document.head.append(style);
        }
        window.ladybirdModTheme = isOn ? String(theme.modName ?? "") : null;
        document.dispatchEvent(new CustomEvent("ladybird-mod-theme", { detail: window.ladybirdModTheme }));
    }

    document.addEventListener("WebUIMessage", event => {
        if (event.detail.name === "modTheme") apply(event.detail.data);
    });

    function ask() {
        ladybird.sendMessage("loadModTheme");
    }

    // NB: A page's scripts may run before or after the browser connects it.
    if (window.ladybird) ask();
    else document.addEventListener("WebUILoaded", ask, { once: true });
})();
