# Ladybird GX

A fork of the [Ladybird](https://github.com/LadybirdBrowser/ladybird) browser that brings it the look and the features
of Opera GX: GX mods from the GX Store, the GX sidebar, tab islands, split screen, and more.

![A new tab, with the wallpaper of one GX mod and the theme of another](Documentation/Screenshots/newtab.png)

> [!IMPORTANT]
> Ladybird is alpha software, and so is this fork. Some websites won’t work, and it will crash sometimes.
> This fork isn't affiliated with the Ladybird Browser Initiative or with Opera.

## What this fork adds

### GX mods

Install Opera GX mods straight from the [GX Store](https://store.gx.me), or from a `.crx` file. `about:mods` is their
hub, as in GX: pick which installed mod provides each feature, mix them, and keep the mix as a preset.

- **Theme:** the colors of a mod color the whole browser.
- **Wallpaper:** the new tab page shows the mod's wallpaper.
- **Web modding:** a mod's page styles restyle the sites it was made for.
- **Sounds:** browser sounds, keyboard sounds, and background music that follows how much you browse.
- **Shaders:** pages are drawn through the shader of a mod.
- **Cursors:** the pointer takes the mod's cursors.

![The Interface section of about:mods](Documentation/Screenshots/mods.png)

![A page drawn through the LoFi shader, picked from the sidebar](Documentation/Screenshots/shaders.png)

### The GX sidebar

The sidebar holds the features of GX mods, the music meter, your downloads, extensions, history, bookmarks and
settings, and websites that open in a panel of their own: messengers, AI services, social media, a music player for
the service of your choice, and any site you add. A site loads the first time you open it, then stays loaded while
hidden, so its music keeps playing and its messages keep arriving. A panel slides over the page, or, pinned, makes room
beside it, and it can be resized.

Choose what the sidebar holds in **Sidebar Setup**, from its `…` button.

![Sidebar Setup](Documentation/Screenshots/sidebar-setup.png)

![Bluesky in a panel of the sidebar](Documentation/Screenshots/sidebar-panel.png)

### Tab islands

Tabs that you open from a page join an island with it, as in GX. An island has a name and a color, can be collapsed,
and is kept across restarts. Rest the pointer on an island's handle for its menu.

![Two tab islands, with the menu of one](Documentation/Screenshots/tab-islands.png)

### Split screen

Drop a tab on the page to show it beside the current one. Drag the bar between the pages to resize them. A split
screen is kept across restarts.

![Two pages side by side in a split screen](Documentation/Screenshots/split-screen.png)

### And more, as in GX

- Closing the last tab leaves a new tab rather than closing the window.
- Search your tabs from the end of the tab strip.
- A new profile comes with uBlock Origin and Dark Reader, which it downloads from addons.mozilla.org.
- Updates come from this fork's [releases](https://github.com/ArjixWasTaken/ladybirdgx/releases), and crash reports
  and broken sites are reported to it.

## Download

Get Ladybird GX from the [releases](https://github.com/ArjixWasTaken/ladybirdgx/releases).

**Linux:** download the AppImage for your architecture, and make it executable before running it:

```bash
chmod +x ladybird-*-Linux-x86_64.AppImage
```

**macOS:** download the `.dmg` and move Ladybird to Applications. The disk image isn't signed, so macOS blocks it at
first: open Ladybird with right-click → Open the first time, or run:

```bash
xattr -dr com.apple.quarantine /Applications/Ladybird.app
```

## Building

This fork builds like Ladybird does: see Ladybird's
[build instructions](https://github.com/LadybirdBrowser/ladybird/blob/master/Documentation/BuildInstructionsLadybird.md).
For everything else about the browser itself, see the [Ladybird project](https://github.com/LadybirdBrowser/ladybird)
and [ladybird.org](https://ladybird.org).

## License

Ladybird is licensed under a 2-clause BSD license, and so is this fork. Opera GX mods belong to their authors.
