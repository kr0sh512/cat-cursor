# Cat Cursor

A little cat that runs after your mouse. Or a fox. Or a bunny.

This fork adds **Linux support on Wayland** for **Hyprland** and **niri**. On Linux, your pet follows the system pointer without replacing it or getting in the way of clicks.

**[Download for Arch Linux](https://github.com/kr0sh512/cat-cursor/releases/latest/download/cat-cursor-x86_64.pkg.tar.zst)** · x86_64 · [SHA256](https://github.com/kr0sh512/cat-cursor/releases/latest/download/cat-cursor-x86_64.pkg.tar.zst.sha256) · [Install on Arch](#install-on-arch-linux) · [Build on other Linux distributions](#build-on-linux)

![Characters running and talking](docs/demo.gif)

**[Download for Mac](https://github.com/brocketdesign/cat-cursor/releases/latest/download/Cat-Cursor.zip)** · macOS 14 or later, Apple Silicon and Intel

**[Download for Windows](https://github.com/brocketdesign/cat-cursor/releases/latest/download/Cat-Cursor-Windows.zip)** · Windows 10 or 11, new and a little less tested

[Watch the video](https://github.com/brocketdesign/cat-cursor/releases/latest/download/cat-cursor-square.mp4)

## Linux (Wayland)

### Install on Arch Linux

Install or update the x86_64 package from GitHub Releases:

```bash
base=https://github.com/kr0sh512/cat-cursor/releases/latest/download
pkg=cat-cursor-x86_64.pkg.tar.zst
curl -fLO "$base/$pkg" &&
curl -fLO "$base/$pkg.sha256" &&
sha256sum -c "$pkg.sha256" &&
sudo pacman -U "./$pkg"
```

The checksum detects a corrupted download, not a forged release. The package is not signed. To build it locally instead, install `base-devel` and run `cd linux && makepkg -si` from this checkout.

### Run on Hyprland or niri

Launch **Cat Cursor** from the app menu or run `cat-cursor`. Both compositors require OpenGL 4.3 for the overlay.

* **Hyprland:** starts following the pointer using the compositor's `cursorpos` IPC.
* **niri 26.04:** choose **Turn on** to allow local PipeWire ScreenCast streams on all active monitors. This requires a niri session with the Mutter ScreenCast D-Bus service and PipeWire 1.4.8 or newer. The compositor renders screen frames and shows a casting indicator. Cat Cursor only reads pointer metadata; it never maps, stores or sends screen pixels. **Turn off** or quit to stop the streams.

Choose a character, size, toy, naps and sounds in the window. **Hide Cat Cursor** hides the controls; launch it again to bring them back. Closing the window quits. Settings are saved in `$XDG_CONFIG_HOME/cat-cursor/settings.ini` (normally `~/.config/cat-cursor/settings.ini`).

For a compositor startup command use `cat-cursor --background` on Hyprland, or `cat-cursor --background --allow-screencast` on niri if you consent to casting each time. `cat-cursor --quit` stops it.

Mouse taps, dragging and scrolling are optional: they work only with existing read access to mouse event devices. No root access, keyboard monitoring or input grabs are needed. Linux supports all 12 built-in characters, but not the Mac/Windows style editor or throwable yarn.

### Build on Linux

You can build from source without `pacman` or `makepkg`. Install GNU Make 4.3+, a C compiler, pkg-config, the .NET 10 SDK, `glslc` and `spirv-cross`, plus development files for GTK 3, gtk-layer-shell, libepoxy, PipeWire, json-c, libevdev, libudev and libcanberra.

From the repository root:

```bash
./build.sh
linux/bin/release/cat-cursor
```

To install the app and its desktop entry system-wide, run `sudo make -C linux install` (default prefix `/usr/local`).

### Publishing an Arch release

GitHub Actions builds and checks the package on every push. To publish from `main`, push a new tag such as `git tag v1.4.1 && git push origin v1.4.1`. The `vMAJOR.MINOR.PATCH` tag sets the package version. Only a successful tagged build publishes the package and its SHA256 file to GitHub Releases. The download URLs above stay the same.

## Install on a Mac

1. Download and open the zip, then drag **Cat Cursor** to your Applications folder.
2. Open it. macOS blocks it the first time, because the app isn't registered with Apple (that needs a paid developer account).
3. Go to **System Settings > Privacy & Security**, scroll down and click **Open Anyway**. You only do this once.

## Install on Windows

1. Download the zip, right-click it and choose **Extract All**.
2. Open **Cat Cursor.exe**. Windows shows a blue warning, because the app isn't signed (that needs a paid certificate). Click **More info > Run anyway**.

There is nothing else to install. The cat's icon sits next to the clock, and Control-Alt-Shift-C turns it on or off. To remove the app, quit it from that icon and delete the file.

## Turning it off

On Linux, use **Turn off** in the settings window or run `cat-cursor --quit`. On a Mac, press Control-Option-Command-C or use the menu bar icon. On Windows, press Control-Alt-Shift-C or use the tray icon.

## What it does

![Every reaction](docs/reactions.png)

Clicks, scrolling, purring and dizzy falls have soft sound effects, and each animal has its own voice. Turn them on or off in the app's icon menu, or set the volume in the **Cursor** tab.

It also has a ball of yarn you can throw around the screen (in the same menu).

## Toys

![Batting yarn, stalking a wind-up mouse, swatting a feather, hugging a plush fish](docs/toys.png)

Leave the mouse alone for a few seconds and your cat starts to play. Pick its toy in the **Cursor** tab: a ball of yarn, a wind-up mouse, a feather, a plush fish, a surprise, or nothing.

## 12 characters

![The built-in characters](docs/characters.png)

## 6 superheroes (Mac only for now)

![Voltpaw, Emberfox, Frostbun, Bouldor, Duskclaw and Novahound](docs/heroes.png)

Move fast or click to see their powers: lightning, fire, ice, earthquakes, shadow smoke and stars. They're at the end of the **Styles** row. You can also give a cape, a hero suit or a power to your own characters.

[Watch them in action](https://www.youtube.com/shorts/15-0VEQwVsY)

## Your language

![The language picker, where every language has its own meow](docs/languages.png)

English, 简体中文, Français, 日本語 and Español. The app follows your computer, and the speech bubble at the top of its window changes it.

Yours isn't there? Click the speech bubble, then **Create a language…**. You get a small text file to translate, and **Add a language…** puts it in the app right away. To share it with everyone, see [how to translate](Languages/README.md).

## Make your own

Change the colours, pattern, eyes, ears, tail and accessories, use any emoji or your own picture, or press **Surprise me**. The app's icons change to match.

The settings come in two designs, red yarn and golden cat parts. Switch between them at the top of the window.

![The settings in both designs](docs/make-your-own.png)

## Build it yourself

On Linux, see [Build on Linux](#build-on-linux) or use the [Arch Linux PKGBUILD](linux/PKGBUILD).

On a Mac, `./build.sh` builds the app, zips it and installs it in `~/Applications`. It needs Xcode's command line tools and nothing else.

| File | What's in it |
|---|---|
| `Pose.swift` | The moves |
| `Rig.swift` | The bones |
| `Renderer.swift` | The GPU drawing |
| `Follower.swift` | Reactions to the mouse |
| `Style.swift` | The built-in characters |
| `Powers.swift` | The superheroes' powers |
| `Toys.swift` | The toys, and how they are played with |
| `Play.swift` | The two designs of the settings, and the Mac menu |
| `Lang.swift` | Languages, with one file each in `Languages/` |

The Windows version is in `windows/` (C#, no extra packages). `dotnet build windows` makes it on a Windows PC, and GitHub builds and tests every change.

On a Mac, your own styles are saved in `~/Library/Application Support/Cat Cursor/styles.json`. `CATCURSOR_DIR=$(mktemp -d) "build/Cat Cursor.app/Contents/MacOS/CatCursor" --logictest` runs the checks without moving your pointer. `promo/` draws the video and pictures, and `promo/sound.py` makes every sound and the music.

Inspired by the "Cat cursor" concept by [bitan paul (@bitan_builds)](https://x.com/bitan_builds/status/2136065279038029899). All code and drawings here were made from scratch.
