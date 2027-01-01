<p align="center">
  <img src="assets/bloodlight-banner.svg" width="680" alt="BloodLight: 326 KB native Windows launcher and clipboard history picker built in Blood" />
</p>

<p align="center">
  <a href="https://github.com/shanmukhasaireddy13/bloodlight/releases/latest"><strong>Download bloodlight.exe (326.5 KiB)</strong></a>
  &nbsp;·&nbsp;
  <a href="#benchmarks">Benchmarks</a>
  &nbsp;·&nbsp;
  <a href="#comparison">Comparison</a>
  &nbsp;·&nbsp;
  <a href="#build--run">Build from source</a>
</p>

A fast, macOS Spotlight-style Windows launcher and clipboard history picker written in [**Blood**](https://github.com/anomalyco/blood). Blood handles search, ranking, navigation, layout, and application state; the Windows host uses an event-driven Win32 message loop, a native `Edit` control, and a double-buffered GDI surface.

The default release is a **single `326.5 KiB` executable** with **zero Blood `pkg/ui` dependency**, no Electron, no Chromium, no .NET runtime, and no background Node or Python workers. An optional Direct3D build is kept under `gpu/` for comparison.

---

## Features

- **Instant macOS-style bar (`Alt+Space`):** Neutral graphite UI (`#1E1E1E` dark / `#F6F6F6` light) with real full-color Windows app, file, and folder icons (`IShellItemImageFactory` → `SHGetFileInfoW`) and native `Segoe Fluent Icons`.
- **Deep file search:** Progressive BFS in-memory indexer across `%USERPROFILE%` (up to depth 7, `150,000` cap) using a compact flat-arena + deduplicated directory layout (`3.98 MiB` allocated for `129,120` entries) and multi-token AND matching with per-directory token bitmasks.
- **Windows-owned Clipboard History (`Alt+Shift+V` or type `cb` / `clip`):** Queries Windows `IClipboardStatics2` on demand when the picker opens (including items copied before launch). No background clipboard listener and no local history database.
  - Live-filter text previews by typing; use arrows or scroll wheel to browse older entries. Non-text items (such as images) are labeled cleanly.
  - `Enter` restores the original item by stable Windows ID (preserving all formats and newlines) and attempts to paste into the previous window.
  - **Clear** asks before clearing Windows history across all apps; pinned entries remain. See [Microsoft's `ClearHistory` docs](https://learn.microsoft.com/en-us/uwp/api/windows.applicationmodel.datatransfer.clipboard.clearhistory).
- **Windows 11 internal Settings:** 35+ deep `ms-settings:` pages (`wifi`, `display`, `bluetooth`, `sound`, `storage`, `update`, etc.) with separator-insensitive ranking so `wifi` outranks exact-named folders like `WiFi`.
- **Live calculator:** Safe recursive-descent evaluator (`24 * 16`, `(100 + 25) / 5`, `2^10`, `sqrt(144)`, `15% of 240`, `pi`) with `u64` overflow guards; `Enter` copies the result to the clipboard.
- **Web search prefixes:** `g <query>` (Google), `gh <query>` (GitHub), `yt <query>` (YouTube), plus Google fallback.
- **Native macOS hide & cursor behavior:**
  - Click outside or switch apps (`Alt+Tab`) dismisses immediately (`WM_ACTIVATE` / `WA_INACTIVE`).
  - `Esc` once clears query and collapses; `Esc` twice hides and restores focus to the previous app.
  - Event-driven `#0A84FF` hover tracking (zero polling timers) and instant Win32 cursor zones (`IDC_ARROW` / `IDC_IBEAM` / `IDC_HAND`).
  - Windows `Edit` control manages caret blinking, selection, undo, and IME input natively.

---

## Benchmarks

Measured medians across **5 alternating release runs** on Windows 11 with **129,120–129,121 indexed entries**, 300 queries per process, launcher **visible and untrimmed**. Raw CSVs and reproduction scripts live in [`benchmarks/`](benchmarks/README.md).

| Metric | Stock GPU | Compact GPU | **Native Win32 (`bloodlight.exe`)** |
| --- | ---: | ---: | ---: |
| Startup private commit (indexed) | `126.27 MiB` | `77.54 MiB` | **`8.27 MiB`** |
| Startup private working set (indexed) | — | `44.43 MiB` | **`6.12 MiB`** |
| Startup total working set (indexed) | `123.96 MiB` | `76.05 MiB` | **`20.07 MiB`** |
| Private commit after 300 queries | `132.47 MiB` | `84.21 MiB` | **`12.03 MiB`** |
| First UI turn | `203 ms` | `101 ms` | **`46 ms`** |
| Mean query update | `6.27 ms` | `3.68 ms` | **`2.79 ms`** |
| Executable size | ~`1.71 MiB` | ~`1.71 MiB` | **`326.5 KiB`** (`334,336` B) |

> **Why report all three memory columns?** Total working set includes shared Windows DLL pages; private working set counts resident pages unique to the process; private commit tracks total committed private memory (including paged-out bytes). Reporting only trimmed working set hides real usage.

---

## Comparison

Approximate published / community-reported figures for popular Windows Spotlight-style launchers alongside BloodLight's measured numbers:

| Launcher | Stack | Install / Binary | Idle RAM | Built-in Clipboard History | Notes |
| --- | --- | --- | --- | --- | --- |
| **BloodLight** | **Blood + Win32** | **`326.5 KiB` single `.exe`** | **`6.12 MiB` PWS / `8.27 MiB` commit** | Yes (`IClipboardStatics2`, on-demand) | Deep file index (`3.98 MiB`), calc, 35+ Settings, no plugin store |
| **Win-Lite QuickSearch** | Pure Rust (Win32) | Tiny native `.exe` | `~5 MB` | No | Part of a modular Rust Windows shell replacement |
| **Keypirinha** | C++ / Python | Small portable | `~25–40 MB` | Via plugin | Fast keyboard-first launcher, older UI |
| **Ueli** | Electron / TS | Installer | `~70–90 MB` | Via extension | Cross-platform, Chromium runtime overhead |
| **PowerToys Run** | C# / .NET (WPF) | `~500 MB–1 GB` suite | `~200–400 MB+` | Separate module (`Win+V`) | Microsoft suite with rich plugins |
| **Flow Launcher** | C# / .NET (WPF) | `~300–350 MB` installer | `~100–200 MB` (`400–600 MB+` w/ plugins) | Via plugin | Large Raycast-like plugin ecosystem |
| **Raycast (Windows)** | TS / React / Rust / C# / Node | `~150–300 MB` | `~300–500 MB+` | Yes | Polished UX, cloud sync, AI, heavy extension workers |

*Trade-offs, honestly:* Pure-Win32 Rust launchers and MFT/USN-journal tools (like Everything) still excel at ultra-minimal shell integration or 1M+ file NTFS indexing; Flow Launcher and Raycast lead on third-party plugin ecosystems and cloud sync. BloodLight focuses on shipping a tiny, fast, self-contained Windows launcher written in Blood with zero background daemons.

---

## Shortcuts

| Shortcut | Action |
| --- | --- |
| `Alt+Space` | Toggle BloodLight (falls back to `Alt+Shift+Space` if taken) |
| `Alt+Shift+V` | Open Windows Clipboard History picker directly |
| `↑` / `↓` | Move selection (wraps around) |
| `Enter` | Launch app/file/setting, copy calc result, or paste clipboard item |
| `Esc` | Clear query / exit Clipboard mode / hide & restore previous app |

---

## Build & Run

Requires [Blood](https://github.com/anomalyco/blood) (`0.0.28+`), LLVM `clang`, and Visual Studio Build Tools on Windows:

```powershell
blood check --all-errors
blood lint
blood test
New-Item -ItemType Directory -Force build | Out-Null
blood build --release --opt 3 --lto thin bloodlight.main -o build/bloodlight.exe
./tools/test-native.ps1 -Exe ./build/bloodlight.exe
./build/bloodlight.exe
```

## Project Layout

| Directory | Responsibility |
| --- | --- |
| [`assets/`](assets) | BloodLight logo mark (`bloodlight-logo.svg`) and README banner (`bloodlight-banner.svg`) |
| [`src/app/`](src/app) | Entry point, launcher state, commands, clipboard navigation, and calculator |
| [`src/services/`](src/services) | Search/ranking, Windows bindings, clipboard interface, and tray/app icon |
| [`src/ui/`](src/ui) | Native event loop, panel layout, and 128-slot shared pixel icon cache |
| [`win/`](win) | Single-TU Win32 host (`winui_win.c` + `*.inc`), C ABI (`winui_abi.h`), portable stubs |
| [`gpu/`](gpu) | Optional Direct3D entry point, renderer, theme, and renderer tests |
| [`tests/`](tests) | Shared Blood unit, boundary, regression, and state-flow tests |
| [`tools/`](tools) | Source staging, compact GPU build, and native UI smoke test |
| [`benchmarks/`](benchmarks/README.md) | Benchmark runners, methodology, and recorded CSV results |

`winui_win.c` owns the Windows host and includes `native_panel.inc`, `clipboard_history.inc`, `start_menu.inc`, `file_index.inc`, and `shell_icons.inc` in one translation unit. Keep exported declarations in `win/winui_abi.h` and matching portable stubs in `win/winui_stub.c`.

## License

Licensed under the [MIT License](LICENSE). Copyright (c) 2027 saireddy.
