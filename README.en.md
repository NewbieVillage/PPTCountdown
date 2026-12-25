# PPT Countdown

[简体中文](README.md) | English

A lightweight countdown overlay on top of PowerPoint / WPS slide shows to help speakers manage their presentation time. Runs entirely locally, as a single file with no third-party runtime dependencies.

## Features

- Starts and pauses automatically with the slide show: begins when a slide show is active and in the foreground, pauses when focus is lost or the show ends, and resumes from the frozen value.
- Three end-of-time actions: exit the slide show / stay at `00:00` with a red-and-white flashing reminder / continue counting into negative time (down to `-10:00`), optionally with three crisp system "ding" chimes.
- Duration: 1–240 integer minutes; durations over 60 minutes display as `H:MM:SS`. Opacity: 0–100 integer (0 makes the countdown digits completely transparent).
- Six built-in transparent-background font colors with outlines; custom mode allows either a transparent or a solid background with separately configurable colors.
- Three one-click presets: **Gentle** (default — flashing reminder, sound off), **Self** (primary screen only, sound off, keep counting), **Strict** (extended display on, exit slide show, sound on).
- One overlay per screen, positioned at the top-right, draggable and snapping back to the top on release. Non-activating windows never steal focus from the presentation software. The **Extended Display** toggle switches to primary screen only (on by default).
- **Settings Font Size** (Small / Medium / Large, default Medium): scales both the settings window and the countdown window's right-click menu.
- **Timer Font Size** (Small / Medium / Large, default Medium — 80% / 100% / 120% of Medium): scales the countdown digits and the overlay window together.
- Right-click menu: Settings, Restart, Exit. Global hotkeys for Settings, Restart, and Exit.
- Instant `中文 / EN` language switching in the settings window, plus a **Readme** button linking to this GitHub README; the GitHub path in the **About** window is also clickable.
- Settings are written only to a temporary file and cleaned up on exit by default. Click **Save** to enable persistence to `PPTCountdown.ini` in the program's directory (including the selected language); click **Save** again to turn it off and delete the file.
- The **Other** column lists external `.lang` files by their native language name (display name comes from `LANG_NAME=` inside each file), scanned from `<program directory>/lang/` and an optional user-selected folder. Use **Choose Language Folder** to point to any folder, or **Download Languages** to open GitHub. The repository's [`lang/`](lang) directory ships 14 external language files (Traditional Chinese, UN official languages, and other widely spoken languages). Without external files, the built-in Chinese / English work as usual.

## Basic Usage

1. Download and unzip the matching package from [Releases](../../releases); run `PPTCountdown.exe` (Windows) or open `PPTCountdown.app` (macOS).
2. The settings window opens on launch. The top row is `Readme / 中文 / EN / Other` for switching languages, opening this README, or expanding the external language column. Set duration, colors, opacity, extended display, settings font size, timer font size (Small / Medium / Large, default Medium), and end action (including sound on/off) row by row, or apply one of the **Gentle / Self / Strict** presets. The bottom row is **Save / Confirm / Exit / About**.
3. Click **Confirm** to close the settings window and show the countdown overlay. The overlay can be dragged and snaps back to the top on release.
4. Timing starts automatically when a slide show begins with the presentation software in the foreground; it pauses when you switch away or exit the show, and resumes when you return.
5. At zero, the selected action runs; to restart, use **Restart** in the right-click menu or the hotkey.

Global hotkeys:

| Action | Windows | macOS |
| --- | --- | --- |
| Open Settings | `Ctrl+Alt+S` | `⌘⌥S` |
| Restart | `Ctrl+Alt+R` | `⌘⌥R` |
| Exit | `Ctrl+Alt+Q` | `⌘⌥Q` |

Notes: Only one instance runs at a time. If the settings window is hidden behind other windows, bring it up with the hotkey; on macOS you can also find it via the Dock or `⌘Tab`. On macOS, grant Automation permission on first use so the app can read slide show state.

If you plan to use **Save** or external languages (`PPTCountdown.ini`, `lang/`) long-term, keep the extracted program in a dedicated folder (the directory containing `PPTCountdown.exe` on Windows, or the directory containing `PPTCountdown.app` on macOS). For one-off use, it can be placed anywhere — not saving does not affect functionality.

To use external languages, download `PPTCountdown_lang_<version>.zip` and put the extracted `lang` folder next to the main program, or download only the individual `.lang` files you need from [`lang/`](lang). You can also delete any unneeded files from `lang/`. The **Other** column displays files by their native language name, ordered as Traditional Chinese, UN official languages, then by speaker population. Up to 16 languages can be loaded at once; delete unneeded `.lang` files if you exceed this limit. Arabic and Urdu are RTL scripts: readability is guaranteed, but the interface is not right-to-left mirrored. To contribute a new language, follow [`lang/template.txt`](lang/template.txt); CI validates keys and placeholders automatically.

## Supported Software

| Platform | Presentation software |
| --- | --- |
| Windows 10/11 | Microsoft PowerPoint desktop, WPS Presentation (local files) |
| macOS 12+ | Microsoft PowerPoint desktop (macOS WPS not supported yet) |

WPS works with local files; cloud files cannot be edited and therefore cannot be timed.

## Downloads

- `PPTCountdown_win_<version>.zip`: Windows x86-64 executable
- `PPTCountdown_mac_<version>.zip`: macOS Universal (x86_64 + arm64) app bundle
- `PPTCountdown_lang_<version>.zip`: external language pack (14 languages)
- `checksums.txt`: SHA-256 checksums of the release packages

All released binaries are built automatically from source by GitHub Actions. The macOS app is ad-hoc signed and may need to be allowed in "System Settings → Privacy & Security" on first launch; the Windows executable is not code-signed, so SmartScreen may show a warning.

## License

MIT License, Copyright © 2026 NewbieVillage. See [LICENSE](LICENSE).
