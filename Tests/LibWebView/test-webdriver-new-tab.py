#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

import argparse
import base64
import json
import os
import runpy
import subprocess
import tempfile
import zipfile

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
mods_hub = runpy.run_path(str(Path(__file__).with_name("test-webdriver-mods-hub.py")))

MOD_ID = mods_hub["MOD_ID"]
UUID = mods_hub["UUID"]
# A PNG of one pixel.
POSTER = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="
)


# Installs a mod with a theme and a wallpaper in the profile, as an install would leave it, with both picked.
def install_fixture_mod(profile):
    extensions = profile / "data" / "Extensions"
    (extensions / "Installed").mkdir(parents=True)
    manifest = {
        "manifest_version": 3,
        "name": "Anime",
        "version": "1.8",
        "key": mods_hub["ANIME_KEY"],
        "mod": {
            "schema_version": 2,
            "payload": {
                "theme": [
                    {
                        "id": "0",
                        "name": "Anime",
                        "dark": {
                            "gx_accent": {"h": 4, "s": 83, "l": 72},
                            "gx_secondary_base": {"h": 20, "s": 27, "l": 32},
                        },
                    }
                ],
                "wallpaper": [
                    {
                        "id": "0",
                        "name": "Anime",
                        "dark": {
                            "image": "wallpaper/dark.webm",
                            "first_frame": "wallpaper/first_frame.png",
                            "text_color": "#f0f0f0",
                            "speeddial_position": "top",
                            "ui_settings": {"vignette_strength": 35},
                        },
                    }
                ],
            },
        },
    }
    with zipfile.ZipFile(extensions / "Installed" / f"{UUID}.xpi", "w") as package:
        package.writestr("manifest.json", json.dumps(manifest))
        package.writestr("wallpaper/dark.webm", b"not a video")
        package.writestr("wallpaper/first_frame.png", POSTER)
    entry = {
        "id": MOD_ID,
        "name": "Anime",
        "version": "1.8",
        "uuid": UUID,
        "enabled": True,
        "installTime": 1,
        "updateTime": 1,
        "kind": "gxMod",
    }
    (extensions / "InstalledExtensions.json").write_text(json.dumps({"extensions": [entry]}))
    picked = {"enabled": True, "mod": MOD_ID, "variant": "0"}
    selection = {"version": 1, "features": {"theme": picked, "wallpaper": picked}, "presets": []}
    (extensions / "gx_mods.json").write_text(json.dumps(selection))


def run_test(webdriver_binary):
    # NB: The UI answers the new tab page, so the browser runs with its UI, on Qt's offscreen platform.
    environment = os.environ.copy()
    environment.setdefault("QT_QPA_PLATFORM", "offscreen")
    with tempfile.TemporaryDirectory() as directory:
        install_fixture_mod(Path(directory))
        process, port = helpers["launch_webdriver"](
            webdriver_binary, "--profile-path", directory, env=environment
        )
        session = None
        try:
            status, payload, response = helpers["request"](
                port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": False}}}
            )
            assert status == 200, response
            session = payload["value"]["sessionId"]

            def command(path, body):
                status, payload, raw = helpers["request"](port, "POST", f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return command("execute/sync", {"script": source, "args": list(args)})

            def run_async(source, *args):
                return command("execute/async", {"script": source, "args": list(args)})

            # Sends a message to the browser and waits for the answer of the name.
            def ask(name, data, answer):
                return run_async(
                    """
                    const [name, data, answer, done] = arguments;
                    document.addEventListener('WebUIMessage', function listener(event) {
                        if (event.detail.name !== answer) return;
                        document.removeEventListener('WebUIMessage', listener);
                        done(event.detail.data);
                    });
                    ladybird.sendMessage(name, data);
                """,
                    name,
                    data,
                    answer,
                )

            def wait_for(condition):
                run_async(
                    """
                    const [condition, done] = arguments;
                    const check = new Function(condition);
                    (function poll() { check() ? done() : setTimeout(poll, 50); })();
                """,
                    condition,
                )

            # Whether the page can load the image at the URL.
            def loads_image(url):
                return run_async(
                    """
                    const [url, done] = arguments;
                    const image = new Image();
                    image.onload = () => done(image.naturalWidth);
                    image.onerror = () => done(0);
                    image.src = url;
                """,
                    url,
                )

            command("url", {"url": "about:newtab"})
            wait_for("return document.body.classList.contains('has-wallpaper');")
            new_tab = ask("loadNewTab", None, "newTab")
            wallpaper = new_tab["wallpaper"]["dark"]
            assert wallpaper["kind"] == "video", wallpaper
            assert wallpaper["url"].startswith("resource://gx-mod/wallpaper/dark/image?v="), wallpaper
            assert wallpaper["textColor"] == "#f0f0f0", wallpaper
            assert isinstance(new_tab["topSites"], list), new_tab
            assert script("return document.querySelector('#wallpaper-media > video').src;") == wallpaper["url"]
            poster = wallpaper["posterUrl"]
            assert loads_image(poster) == 1, "The new tab page could not load the wallpaper's poster"

            # NB: The wallpaper's files are the new tab page's alone.
            command("url", {"url": "about:settings"})
            wait_for("return window.ladybirdModTheme !== undefined;")
            assert loads_image(poster) == 0, "Another page loaded the wallpaper's poster"
            theme = ask("loadModTheme", None, "modTheme")
            assert theme["modName"] == "Anime", theme
            assert theme["dark"]["--accent"].startswith("#"), theme
            assert script("return !document.querySelector('#color-theme-mod-note').hidden;")

            command("url", {"url": "about:mods"})
            wait_for("return document.querySelector('.preset-button') !== null;")
            for feature in ("theme", "wallpaper"):
                ask("changeSelection", {"action": "setFeature", "feature": feature, "enabled": False}, "hub")
            assert ask("loadModTheme", None, "modTheme") == {}

            command("url", {"url": "about:newtab"})
            wait_for("return window.ladybird !== undefined;")
            new_tab = ask("loadNewTab", None, "newTab")
            assert new_tab["wallpaper"] is None, new_tab
            assert loads_image(poster) == 0, "The poster of a wallpaper that is off still loaded"

            # NB: The page goes where the browser answers, so this comes last.
            navigate = ask("search", {"query": "example.com"}, "navigate")
            assert navigate["url"].startswith(("http://", "https://")), navigate
            print("PASS: about:newtab shows the active mod's wallpaper, and Ladybird's pages take its theme")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
