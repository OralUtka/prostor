# Prostor

**English** · [Русский](README.ru.md)

See what takes up your disks, and what can be cleaned. A treemap in the spirit of SpaceSniffer, with cleanup advice. Built for [Omarchy](https://omarchy.org) (Arch Linux, Hyprland) with Qt Quick.

![A short tour: the map, properties, cleanup, games and disk health](screenshots/tour.gif)

## What it does

- **Map of all disks** as nested rectangles. Click or scroll to open a folder, right click for properties and actions.
- **Cleanup advice**: trash, caches, old packages, logs, crash dumps, orphan packages, other program caches, idle build folders, large forgotten files. Tick several and clean them at once. Nothing is deleted without confirmation, and a cache is not cleaned while its program is running.
- **Steam games** with size and last played date. Removal goes through Steam.
- **Disk health** without a password: SMART, temperature, file system errors, link errors from the journal.

| Games | Disk health |
|---|---|
| ![Games](screenshots/games.png) | ![Disk health](screenshots/health.png) |

*The screenshots show made-up data.*

## Languages

English, Русский, Українська, Deutsch, Español, Français, Português (Brasil), 简体中文. The app follows the system language; the 🌐 button picks another. Corrections are welcome: each language is one file in `src/i18n/`.

## Install

Get the file for your system from the [latest release](https://github.com/OralUtka/prostor/releases/latest).

**Any distribution (x86_64), AppImage:**

```sh
chmod +x Prostor-x86_64.AppImage
./Prostor-x86_64.AppImage
```

It needs glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36 and later). Without FUSE, start it with `--appimage-extract-and-run`.

**Arch Linux:** `sudo pacman -U prostor-*.pkg.tar.zst`

**From source:** Qt 6.8 or newer (base, declarative) and a C++ compiler.

```sh
git clone https://github.com/OralUtka/prostor.git
cd prostor
bin/build       # then run build/prostor
bin/install     # Arch only: builds a package and installs it
```

Cleanup covers pacman, apt, dnf, zypper and unused Flatpak components. It is developed on Arch; builds are also tested on Fedora and Ubuntu, but cleaning there has had no real-world testing yet, so reports are welcome.

The app asks GitHub at start whether a newer version exists and only shows a button; nothing is downloaded. Switch it off in the 🌐 menu.

## Keys

| Key | Action |
|---|---|
| Space | rescan |
| Backspace | up one folder |
| + and - | more or fewer levels |
| Escape | stop scanning |
| ? | help |
| Q | quit |
