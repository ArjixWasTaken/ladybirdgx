#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

import argparse
import http.server
import json
import re
import runpy
import struct
import subprocess
import tempfile
import threading
import time
import zipfile
import zlib

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
mods_hub = runpy.run_path(str(Path(__file__).with_name("test-webdriver-mods-hub.py")))

MOD_ID = mods_hub["MOD_ID"]
UUID = mods_hub["UUID"]
SITE_CSS = ":root { --gx-mod: 1; } body { background-image: url(img/dot.png); }"


# A PNG of one pixel.
def dot():
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(b"\x00\xff\x00\xff\xff"))
        + chunk(b"IEND", b"")
    )


# Installs a mod with two page styles, one for the test's server and one for another site, with the first picked for
# the server's site.
def install_fixture_mod(profile):
    extensions = profile / "data" / "Extensions"
    (extensions / "Installed").mkdir(parents=True)
    manifest = {
        "manifest_version": 3,
        "name": "Anime",
        "version": "1.8",
        "key": mods_hub["ANIME_KEY"],
        "mod": {
            "schema_version": 1,
            "payload": {
                "page_styles": [
                    {"css": ["webmodding/site.css"], "matches": ["http://127.0.0.1/*"]},
                    {"css": ["webmodding/other.css"], "matches": ["https://*.example.com/*"]},
                ],
            },
        },
    }
    with zipfile.ZipFile(extensions / "Installed" / f"{UUID}.xpi", "w") as package:
        package.writestr("manifest.json", json.dumps(manifest))
        package.writestr("webmodding/site.css", SITE_CSS)
        package.writestr("webmodding/other.css", ":root { --gx-mod: 2; }")
        package.writestr("webmodding/img/dot.png", dot())
        package.writestr("other/dot.png", dot())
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
    (extensions / "gx_mods.json").write_text(
        json.dumps(
            {
                "version": 1,
                "features": {"web_modding": {"enabled": True}},
                "presets": [],
                "site_styles": {"127.0.0.1": {"mod": MOD_ID, "variant": "0|127.0.0.1"}},
            }
        )
    )


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>Site</title><p>Hello</p>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        pass


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    page_url = f"http://127.0.0.1:{server.server_address[1]}/page"

    with tempfile.TemporaryDirectory() as directory:
        install_fixture_mod(Path(directory))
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

            def custom_property():
                return script("return getComputedStyle(document.documentElement).getPropertyValue('--gx-mod').trim();")

            def wait_for_property(value, what):
                deadline = time.monotonic() + 15
                while custom_property() != value:
                    assert time.monotonic() < deadline, f"The page was never {what}: {custom_property()!r}"
                    time.sleep(0.1)

            # Whether the page can load the image at the URL.
            def loads_image(url):
                return run_async(
                    """
                    const [url, done] = arguments;
                    const image = new Image();
                    image.onload = () => done(true);
                    image.onerror = () => done(false);
                    image.src = url;
                """,
                    url,
                )

            status, payload, raw = helpers["request"](port, "GET", f"/session/{session}/window")
            assert status == 200, raw
            page_window = payload["value"]
            command("url", {"url": page_url})
            assert custom_property() == "1", "The page style did not restyle the page"

            # NB: The relative URLs of the sheet resolve against the sheet, in the mod.
            background = script("return getComputedStyle(document.body).backgroundImage;")
            match = re.fullmatch(r'url\("(moz-extension://[0-9a-f-]+/)webmodding/img/dot\.png"\)', background)
            assert match, background
            base = match.group(1)
            asset = f"{base}webmodding/img/dot.png"
            assert loads_image(asset), "The page could not load an image of its page style"
            assert not loads_image(f"{base}other/dot.png"), "The page loaded a file of the mod's own"
            assert not loads_image(f"{base}webmodding/../other/dot.png"), "The page loaded a file of the mod's own"

            mods_window = command("window/new", {"type": "tab"})["handle"]
            command("window", {"handle": mods_window})
            command("url", {"url": "about:mods"})
            run_async("""
                const done = arguments[0];
                (function poll() { window.ladybird ? done() : setTimeout(poll, 50); })();
            """)

            # NB: The drawer of web modding has a card for each site, with the site's own style first.
            cards = run_async("""
                const done = arguments[0];
                openDrawer("web_modding");
                (function poll() {
                    const cards = [...document.querySelectorAll("#drawer-variants .site-card")];
                    if (!cards.length) return setTimeout(poll, 50);
                    done(cards.map(card => [
                        card.querySelector("h3").textContent,
                        card.querySelector(".site-current").textContent,
                        [...card.querySelectorAll(".variant")].map(tile => [tile.textContent, tile.getAttribute("aria-pressed")]),
                    ]));
                })();
            """)
            assert cards == [
                ["127.0.0.1", "Anime", [["Original", "false"], ["Anime", "true"]]],
                ["example.com", "Original", [["Original", "true"], ["Anime", "false"]]],
            ], cards

            def change(selection):
                command("window", {"handle": mods_window})
                run_async(
                    """
                    const [selection, done] = arguments;
                    document.addEventListener('WebUIMessage', function listener(event) {
                        if (event.detail.name !== 'hub') return;
                        document.removeEventListener('WebUIMessage', listener);
                        done();
                    });
                    ladybird.sendMessage('changeSelection', selection);
                """,
                    selection,
                )
                command("window", {"handle": page_window})

            change({"action": "setFeature", "feature": "web_modding", "enabled": False})
            wait_for_property("", "unstyled as web modding turned off")
            assert not loads_image(f"{asset}?off"), "The page loaded an image of a page style that is off"

            change({"action": "setFeature", "feature": "web_modding", "enabled": True})
            wait_for_property("1", "restyled as web modding turned on")

            # NB: Each site has its own pick: the site's own style, or a mod's.
            site = {"action": "setSiteStyle", "site": "127.0.0.1"}
            change(dict(site, mod="ladybird", variant="default"))
            wait_for_property("", "unstyled as its own style was picked for the site")

            change(dict(site, mod=MOD_ID, variant="0|127.0.0.1"))
            wait_for_property("1", "restyled as the mod's style was picked for the site again")

            change({"action": "setSiteStyle", "site": "example.com", "mod": "ladybird", "variant": "default"})
            command("url", {"url": page_url})
            assert custom_property() == "1", "The pick for another site changed the page"
            print("PASS: the page styles of mods restyle the sites they name, each by the user's pick for it, at once")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            server.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
