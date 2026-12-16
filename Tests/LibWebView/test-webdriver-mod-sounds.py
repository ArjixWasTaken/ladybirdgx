#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

import argparse
import io
import json
import runpy
import subprocess
import tempfile
import time
import wave
import zipfile

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
mods_hub = runpy.run_path(str(Path(__file__).with_name("test-webdriver-mods-hub.py")))

MOD_ID = mods_hub["MOD_ID"]
UUID = mods_hub["UUID"]
SOUND_URL = "resource://gx-mod/sound/browser_sounds/CLICK/0"


# A WAV of a short tone, as a mod's sound.
def tone(frequency):
    output = io.BytesIO()
    with wave.open(output, "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(8000)
        samples = bytearray()
        for i in range(1600):
            value = 8000 if (i * frequency // 4000) % 2 else -8000
            samples += value.to_bytes(2, "little", signed=True)
        file.writeframes(bytes(samples))
    return output.getvalue()


# Installs a mod with music of two layers, three browser sounds and a keyboard sound, all picked.
def install_fixture_mod(profile):
    extensions = profile / "data" / "Extensions"
    (extensions / "Installed").mkdir(parents=True)
    files = {f"sound/{name}.wav": tone(220 + 110 * index) for index, name in enumerate("abcdef")}
    manifest = {
        "manifest_version": 3,
        "name": "Anime",
        "version": "1.8",
        "key": mods_hub["ANIME_KEY"],
        "mod": {
            "schema_version": 2,
            "payload": {
                "background_music": [{"id": "0", "name": "Anime", "tracks": ["sound/a.wav", "sound/b.wav"]}],
                "browser_sounds": [
                    {
                        "id": "0",
                        "name": "Anime",
                        "sounds": {
                            "CLICK": ["sound/c.wav"],
                            "HOVER": ["sound/d.wav"],
                            "TAB_INSERT": ["sound/e.wav"],
                            # NB: Neither an event that no URL can name, nor a file that is no sound, plays.
                            "bad event": ["sound/c.wav"],
                            "TAB_CLOSE": ["manifest.json"],
                        },
                    }
                ],
                "keyboard_sounds": [{"id": "0", "name": "Anime", "sounds": {"TYPING_LETTER": ["sound/f.wav"]}}],
            },
        },
    }
    with zipfile.ZipFile(extensions / "Installed" / f"{UUID}.xpi", "w") as package:
        package.writestr("manifest.json", json.dumps(manifest))
        for path, data in files.items():
            package.writestr(path, data)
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
    features = {feature: picked for feature in ("background_music", "browser_sounds", "keyboard_sounds")}
    (extensions / "gx_mods.json").write_text(json.dumps({"version": 1, "features": features, "presets": []}))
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

            def sounds_status(condition, what):
                deadline = time.monotonic() + 30
                while True:
                    status = ask("loadModSoundsStatus", None, "modSoundsStatus")
                    if condition(status):
                        return status
                    assert time.monotonic() < deadline, f"The sounds never {what}: {status}"
                    time.sleep(0.2)

            # Whether the page can load the URL.
            def loads(url):
                return run_async(
                    """
                    const [url, done] = arguments;
                    fetch(url).then(response => done(response.ok), () => done(false));
                """,
                    url,
                )

            def open_mods():
                command("url", {"url": "about:mods"})
                run_async("""
                    const done = arguments[0];
                    (function poll() { window.ladybird ? done() : setTimeout(poll, 50); })();
                """)

            open_mods()
            decoded = {"background_music": 2, "browser_sounds": 3, "keyboard_sounds": 1}
            sounds_status(
                lambda status: status["running"] and (status["status"] or {}).get("decoded") == decoded,
                "decoded",
            )

            # NB: The page measures the music as it plays, in 16 bands, while the UI shows its meter.
            status = ask("loadModSoundsStatus", {"meter": True}, "modSoundsStatus")
            deadline = time.monotonic() + 30
            while len(status["levels"]) != 16 or max(status["levels"]) == 0:
                assert time.monotonic() < deadline, f"The music was never measured: {status}"
                time.sleep(0.2)
                status = ask("loadModSoundsStatus", None, "modSoundsStatus")
            assert all(0 <= level <= 255 for level in status["levels"]), status["levels"]
            ask("loadModSoundsStatus", {"meter": False}, "modSoundsStatus")

            # NB: The sounds are the hidden page's alone, even in a tab that shows the same page.
            assert not loads(SOUND_URL), "about:mods loaded a sound of a mod"
            command("url", {"url": "about:mod-sounds"})
            assert script("return window.ladybird === undefined;"), "A tab at about:mod-sounds can talk to the browser"
            assert not loads(SOUND_URL), "A tab at about:mod-sounds loaded a sound of a mod"
            command("url", {"url": "about:about"})
            assert "mod-sounds" not in script("return document.body.innerText;"), "about:about lists about:mod-sounds"

            open_mods()
            ask("changeSelection", {"action": "setVolume", "feature": "background_music", "volume": 0.25}, "hub")
            sounds_status(
                lambda status: status["status"]["volumes"].get("background_music") == 0.25,
                "took the volume",
            )
            assert json.loads(selection_file.read_text())["volumes"] == {"background_music": 25}

            for feature in ("background_music", "browser_sounds", "keyboard_sounds"):
                ask("changeSelection", {"action": "setFeature", "feature": feature, "enabled": False}, "hub")
            sounds_status(lambda status: not status["running"], "stopped")
            print("PASS: the sounds of mods play in a hidden page of their own, which alone can load them")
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
