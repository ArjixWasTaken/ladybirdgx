# AGENTS.md

Ladybird GX is a fork of [Ladybird](https://github.com/LadybirdBrowser/ladybird) that adds the look and features of
Opera GX: GX mods from the GX Store, the GX sidebar, tab islands and split screen. `README.md` describes the features.

- `origin` is the fork (`ArjixWasTaken/ladybirdgx`), and `upstream` is Ladybird. Upstream is merged into `master`
  from time to time.
- The fork isn't affiliated with Ladybird or Opera. Never open issues or pull requests against upstream.

## Where the fork's code lives

Everything else is upstream code. Keep changes to it small so upstream merges stay easy.

| Area | Paths |
| --- | --- |
| GX mods: store, install, manifest, theme, sounds, cursors | `Libraries/LibWebView/GX*`, `Libraries/LibWebView/Rust/src/web_extensions/` (`gx_mod.rs`, `gx_mod_selection.rs`, `gx_cursor.rs`, `crx.rs`) |
| Shaders | `Services/Compositor/` (C++ and `Rust/src/`) |
| Extensions that a new profile installs by itself | `Libraries/LibWebView/DefaultExtensions.*` |
| Sidebar items and settings | `Libraries/LibWebView/SidebarItems.*`, `Settings.*`, `Services/Hub/` |
| Qt UI: sidebar, panels, tab islands, split screen, new tab, cursors, sounds | `UI/Qt/` (`GXSidebar`, `SidebarPanel`, `SidebarSetupPanel`, `TabBar`, `TabIsland*`, `SplitScreen`, `NewTabPage`, `SharedNewTab`, `GXCursors`, `ModSounds`, `GXModState`, `Theme`) |
| `about:` pages (`about:mods`, the new tab page, settings) | `Base/res/ladybird/about-pages/` |
| Release CI: AppImages, macOS `.dmg`, versions ending in `-gx` | `.github/workflows/build-release.yml`, `Meta/`, `Libraries/LibWebView/UpdateCheck.*` |

The GX features exist only in the Qt UI. The AppKit UI isn't kept in step.

## Building and testing

The fork builds like Ladybird (`Documentation/BuildInstructionsLadybird.md`). This checkout has two configured build
directories:

- `Build/release` builds with GCC. It's the default for `Meta/ladybird.py`.
- `Build/clang` builds with Clang, like the release CI. Clang rejects some things GCC accepts, such as statics with
  exit-time destructors and lambda captures that aren't used. Build there before you call a change to the fork's C++
  done.

```sh
cmake --build Build/release --target ladybird
cmake --build Build/clang --target ladybird
```

Run only the tests that cover the change, never the whole suite. See `Documentation/Testing.md`.

```sh
# Qt UI, end to end: the GX sidebar, tab islands and split screen (its own executable, with a name pattern to narrow it)
cmake --build Build/release --target TestBrowserUI
Build/release/bin/TestBrowserUI --list

# Qt UI, by suite: sessions, the theme, the tab bar
cmake --build Build/release --target TestUIQt
Build/release/bin/TestUIQt --suite TestSessionStore

# LibWebView, for example the sidebar settings
cmake --build Build/release --target TestLibWebView
LADYBIRD_SOURCE_DIR="$PWD" Build/release/bin/TestLibWebView --suite TestSidebarSettings

# WebDriver tests of the mods: about:mods, sounds, web modding, the new tab page
ctest --test-dir Build/release --output-on-failure -R 'mods-hub|mod-sounds|web-modding|new-tab'
```

Check the Rust under `Libraries/LibWebView/Rust` with `cargo` from the repository root. The workspace is in
`Cargo.toml`, and `clippy.toml` and `rustfmt.toml` hold the lint and format rules.

## GX mods

Mods are Chrome extensions (`.crx`) with a `mod` section in the manifest. Quirks to know:

- To inspect a store mod without downloading it, fetch `https://api.gx.me/store/v3/mods/<shortId>`. The short id comes
  from the store URL `store.gx.me/mods/<shortId>/<title>/`. The response holds `data.manifestSource`, `contentFiles`
  and `crxId`. Don't download a mod's `.crx` unless you're asked to. Many lookups in a row get empty, rate-limited
  replies.
- A payload comes in one of two shapes. Schema 2 lists variants (`theme: [{id, name, dark, light}]`), and schema 1 gives
  a single value (`theme: {dark, light}`). `normalize_payload` in `gx_mod.rs` handles both.
- Web modding uses the `page_styles` key: `[{css: [...], matches: [...]}]`.
- Shaders are Skia SkSL runtime effects with `half4 main(float2 xy)` that read the page as `uniform shader iChunk`. A
  shader fails to compile if it declares a uniform the engine doesn't provide, so check the uniforms of new mods first.
  The official reference is `documentation/shaders.md` in `github.com/opera-gaming/gxmods`. Some mods also read
  `iVisibleRect` and `iRootViewColor`, which that reference leaves out.
- Cursors aren't documented by GX. Each variant lists `items: [{path, type}]`, where `type` is a Chromium cursor-type
  name (`POINTER`, `HAND`, `I_BEAM` and so on). The files are `.cur`, or RIFF `.ani`.

## Code and commits

Follow upstream's rules in `Documentation/CodingStyle.md` and `Documentation/CodePolicy.md`: C++23 with the `AK`
containers, and `Documentation/Patterns.md` and `Documentation/SmartPointers.md` for the idioms.

Commit messages follow upstream's format, `Category: Imperative subject`, with no full stop at the end and a body
wrapped at 72 columns. The category is a library, service or UI (`LibWebView`, `UI/Qt`, `Services/Compositor`, `CI`,
`Meta`, `Documentation`), joined with `+` when a commit touches several, as in `LibWebView+UI/Qt: ...`. Subjects in this
fork say what the user sees in plain words, often "as GX does", rather than how the code changed:

```text
UI/Qt: Resize a split screen with the bar between its pages, as in GX
LibWebView: Keep the items of the GX sidebar in the settings
```

Each commit should leave the build and its tests working. Changes that touch the Qt UI's behaviour come with a test in
`Tests/UI/Qt/`.
