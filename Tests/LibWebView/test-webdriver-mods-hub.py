#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

import argparse
import json
import runpy
import subprocess
import tempfile
import zipfile

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

# The public key of the Anime mod of the GX store, whose CRX ID is iajhnnicpkigbcgacemjglkopjpiogak.
ANIME_KEY = (
    "MIICIjANBgkqhkiG9w0BAQEFAAOCAg8AMIICCgKCAgEAz8O/f/eTydJWH84NME77L7PJAYqIN739r6sbJZ0Y4pxlt3jYJqqDM/o+lFYf4Triwj+bUdxg"
    "O0az9ZzkezTN1nJ0xRarjL6bLyftdBxF5kx9/+4qwk5VYQ1V9iKGU3A1ZcixLjAQs9TKxtf9DHVF2JziNsHWV/6iZPDGQuVdPX26QUBIMyrDvqx4TRGy"
    "Wr3dgf7zdQAE5Kg4fzsVk/l6eICjiFS4t5EBF9VxtCurlRItEYEjhljirdmdv03wHlg8mjnBF7PKKgNSTaKV8LY6yduihTUnN8RiZzeIMmy5O53Baac"
    "ASzsqPZAFvUoybp6obJIxWAI8Jpc6NPhFasBn9fgkhlLQldjyiDTN9hni/uR7poNhE0TUZrAJ3/85O5ShzS3zNOm9suYM6xsPDhC9fgLUeZ7Mys9Nlq"
    "yNvNNBYWCu74AWh9jHYBgYdF0zqG3BZPw7TBaJI2pzPJLqsuiucJn312BhD1+ATMLwRP5seG8OVgTAhWz9lyz+mME+Dr8cRuXXyPWd4MpnCg3M0o2s9"
    "OIgYlk+9yMjaWgj0kGawiVn9QU/GVBQGznmTd0D1K5wfKDFCei10rtm1Un7C/gtqj5DdsSfR4xpaOhNliOGPJX+cjDzJ2ai7aoN4uLYWgQzllyaX6fbT"
    "7T4Z72p9Ew+INVjR62L0BjnZflIW0/JMisCAwEAAQ=="
)
MOD_ID = "iajhnnicpkigbcgacemjglkopjpiogak@crx"
UUID = "6f1c2d3e-4b5a-4c6d-8e7f-0123456789ab"


# Installs a mod with a wallpaper and background music in the profile, as an install would leave it.
def install_fixture_mod(profile):
    extensions = profile / "data" / "Extensions"
    (extensions / "Installed").mkdir(parents=True)
    manifest = {
        "manifest_version": 3,
        "name": "Anime",
        "version": "1.8",
        "key": ANIME_KEY,
        "mod": {
            "schema_version": 2,
            "payload": {
                "wallpaper": [
                    {
                        "id": "0",
                        "name": "Anime",
                        "dark": {"image": "wallpaper/dark.webm", "first_frame": "wallpaper/first_frame_dark.jpg"},
                    }
                ],
                "background_music": [{"id": "0", "name": "Anime", "tracks": ["music/layer1.mp3"]}],
            },
        },
    }
    with zipfile.ZipFile(extensions / "Installed" / f"{UUID}.xpi", "w") as package:
        package.writestr("manifest.json", json.dumps(manifest))
        for path in ("wallpaper/dark.webm", "wallpaper/first_frame_dark.jpg", "music/layer1.mp3"):
            package.writestr(path, b"data")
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
    return extensions / "gx_mods.json"


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory() as directory:
        selection_file = install_fixture_mod(Path(directory))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            session = helpers["create_session"](port)

            def command(path, body):
                status, payload, raw = helpers["request"](port, "POST", f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return command("execute/sync", {"script": source, "args": list(args)})

            # Sends a message to the browser and waits for the answer of the name.
            def ask(name, data, answer):
                return command(
                    "execute/async",
                    {
                        "script": """
                        const [name, data, answer, done] = arguments;
                        document.addEventListener('WebUIMessage', function listener(event) {
                            if (event.detail.name !== answer) return;
                            document.removeEventListener('WebUIMessage', listener);
                            done(event.detail.data);
                        });
                        ladybird.sendMessage(name, data);
                    """,
                        "args": [name, data, answer],
                    },
                )

            def open_hub(fragment=""):
                command("url", {"url": f"about:mods{fragment}"})
                return command(
                    "execute/async",
                    {
                        "script": """
                        const done = arguments[0];
                        function ready() { return document.querySelector('.preset-button'); }
                        if (ready()) return done();
                        const observer = new MutationObserver(() => {
                            if (!ready()) return;
                            observer.disconnect();
                            done();
                        });
                        observer.observe(document.documentElement, {childList: true, subtree: true, attributes: true});
                    """,
                        "args": [],
                    },
                )

            def feature(hub, key):
                for category in hub["categories"]:
                    for entry in category["features"]:
                        if entry["key"] == key:
                            return entry
                raise AssertionError(f"No feature {key}")

            def category(hub, key):
                return next(entry for entry in hub["categories"] if entry["key"] == key)

            open_hub()
            hub = ask("loadHub", None, "hub")
            # NB: A mod that was not installed through a prompt has no picks yet.
            assert hub["overall"] == 0, hub["overall"]
            wallpaper = feature(hub, "wallpaper")
            assert wallpaper["available"] and not wallpaper["enabled"], wallpaper
            # NB: The browser's own wallpaper comes before those of mods, as GX's built-in ones do.
            assert wallpaper["variants"][0]["builtIn"], wallpaper["variants"][0]
            assert wallpaper["variants"][1]["preview"] == {"kind": "image", "path": "wallpaper/first_frame_dark.jpg"}
            assert not feature(hub, "cursors")["available"]
            assert script("return document.querySelector('#overall-percent').textContent;") == "0%"

            change = {"action": "setFeature", "feature": "wallpaper", "enabled": True, "mod": MOD_ID, "variant": "0"}
            hub = ask("changeSelection", change, "hub")
            assert feature(hub, "wallpaper")["active"] == {"mod": MOD_ID, "variant": "0"}
            assert category(hub, "interface")["percent"] == 13, category(hub, "interface")
            assert hub["overall"] == 8, hub["overall"]

            # NB: Only a variant that an enabled mod provides can be picked.
            bogus = dict(change, feature="background_music", variant="nope")
            hub = ask("changeSelection", bogus, "hub")
            assert feature(hub, "background_music")["active"] is None

            # NB: The built-in wallpaper keeps the feature on, with no mod's wallpaper.
            built_in = dict(change, mod="ladybird", variant="default")
            hub = ask("changeSelection", built_in, "hub")
            assert feature(hub, "wallpaper")["enabled"], feature(hub, "wallpaper")
            assert feature(hub, "wallpaper")["active"] == {"mod": "ladybird", "variant": "default"}
            assert hub["overall"] == 0, hub["overall"]
            hub = ask("changeSelection", change, "hub")

            hub = ask("changeSelection", {"action": "savePreset", "name": "Mine"}, "hub")
            assert [preset["name"] for preset in hub["presets"]] == ["Default", "Mine"], hub["presets"]

            previews = ask(
                "loadPreviews", {"items": [{"mod": MOD_ID, "path": "wallpaper/first_frame_dark.jpg"}]}, "previews"
            )
            assert previews["items"][0]["url"] == "data:image/jpeg;base64,ZGF0YQ==", previews

            saved = json.loads(selection_file.read_text())
            assert saved["features"]["wallpaper"] == {"enabled": True, "mod": MOD_ID, "variant": "0"}, saved

            # NB: The picks and the presets are what the next visit shows.
            open_hub("#interface")
            assert script("return document.querySelector('#category-view').hidden;") is False
            tiles = script("""
                return [...document.querySelectorAll('.tile')].map(tile => [tile.dataset.feature, tile.classList.contains('off')]);
            """)
            assert len(tiles) == 8, tiles
            assert tiles[0] == ["wallpaper", False], tiles
            assert all(off for key, off in tiles[1:]), tiles
            assert script("return [...document.querySelectorAll('.preset-button')].map(b => b.textContent);") == [
                "Default",
                "Mine",
            ]

            hub = ask("changeSelection", {"action": "applyPreset", "id": "default"}, "hub")
            assert hub["overall"] == 0, hub["overall"]
            print("PASS: about:mods shows the features of installed mods and keeps the user's picks")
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
