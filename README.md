# Prostor

**English** · [Русский](README.ru.md)

See what takes up your disks, and what can be cleaned. A treemap in the spirit of SpaceSniffer, with cleanup advice. Built for [Omarchy](https://omarchy.org) (Arch Linux, Hyprland) with Qt Quick.

![The map and the cleanup list](screenshots/map.png)

## What it does

- **Map of all disks** as nested rectangles. Click or scroll to open a folder, right click for properties and actions.
- **Cleanup advice**: trash, caches, old packages, logs, crash dumps, idle build folders, large forgotten files. Nothing is deleted without confirmation, and a cache is not cleaned while its program is running.
- **Steam games** with size and last played date. Removal goes through Steam.
- **Disk health** without a password: SMART, temperature, file system errors, link errors from the journal.

| Games | Disk health |
|---|---|
| ![Games](screenshots/games.png) | ![Disk health](screenshots/health.png) |

*The screenshots show made-up data.*

## Languages

English, Русский, Українська, Deutsch, Español, Français, Português (Brasil), 简体中文. The app follows the system language; the 🌐 button picks another. Corrections are welcome: each language is one file in `src/i18n/`.

## Install

Download the package from the [latest release](https://github.com/OralUtka/prostor/releases/latest) and run `sudo pacman -U prostor-*.pkg.tar.zst`. Or build it yourself. Needs Qt 6 (base, declarative), `pacman-contrib` and a C++ compiler.

```sh
git clone https://github.com/OralUtka/prostor.git
cd prostor
bin/install     # builds an Arch package and installs it
```

`bin/build` only builds, `bin/test` runs the tests, `prostor suggest` prints the cleanup list in a terminal.

## Keys

| Key | Action |
|---|---|
| Space | rescan |
| Backspace | up one folder |
| + and - | more or fewer levels |
| Escape | stop scanning |
| ? | help |
| Q | quit |
