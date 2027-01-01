# BloodLight

A Windows launcher and clipboard history picker written in [Blood](https://github.com/anomalyco/blood). Blood handles search, navigation, layout, and application state. The Windows host uses an event-driven Win32 message loop, a native edit control and a double-buffered GDI surface.

The default release is a standalone executable. It has no Blood UI package dependency. An optional Direct3D build is available for comparison.

---

## Features

- **Instant macOS Spotlight bar (`Alt+Space`):** Pure neutral graphite UI (`#1E1E1E` dark / `#F6F6F6` light) with real full-color Windows app, file, and folder icons (`IShellItemImageFactory` → `SHGetFileInfoW`) and native `Segoe Fluent Icons`.
- **Deep file search:** Progressive BFS in-memory indexer across `%USERPROFILE%` (up to depth 7, `150,000` cap) using a compact flat-arena + deduplicated directory layout (`3.98 MiB` allocated for `129,108` entries) and multi-token AND matching with per-directory token bitmask caching.
- **Windows clipboard history** opens with `Alt+Shift+V` or by selecting `cb` / `clip`. BloodLight asks Windows for a fresh snapshot each time the picker opens, including items copied before launch. Enable history with `Win+V` if necessary. There is no background clipboard listener or separate history database.
  - Filter text previews by typing. Use the arrow keys or scroll wheel to reach older entries. Images and other non-text formats have labels.
  - Enter asks Windows to restore the original item by ID and attempts to paste into the previous window. Reopen the picker to refresh it if Windows removed an entry.
  - **Clear** asks before clearing Windows history across all apps. Pinned entries remain. See [Microsoft’s ClearHistory documentation](https://learn.microsoft.com/en-us/uwp/api/windows.applicationmodel.datatransfer.clipboard.clearhistory).
- **Windows 11 internal Settings:** 35+ deep `ms-settings:` pages (`wifi` → Wi-Fi Settings, `display`, `bluetooth`, `sound`, `storage`, `update`, etc.) with separator-insensitive ranking so `wifi` beats nested `WiFi` folders.
- **Live calculator:** Safe recursive-descent math evaluator (`24 * 16`, `(100 + 25) / 5`, `2^10`, `sqrt(144)`, `15% of 240`, `pi`) with overflow guards; press `Enter` to copy the result to clipboard.
- **Web search prefixes:** `g <query>` (Google), `gh <query>` (GitHub), `yt <query>` (YouTube), plus Google fallback.
- **Authentic macOS hide & cursor behavior:**
  - Click outside or switch apps (`Alt+Tab`) → dismisses immediately (`WM_ACTIVATE` / `WA_INACTIVE`).
  - `Esc` once → clears query and collapses; `Esc` twice → hides and restores focus to the previous app.
  - `Alt+Space` → toggles with focus restoration.
  - Event-driven `#0A84FF` hover tracking (zero hover polling timer) and instant Win32 cursor zones (`IDC_ARROW` / `IDC_IBEAM` / `IDC_HAND`).
  - Windows manages caret blinking, text selection, undo and IME input.

---

## Shortcuts

| Shortcut | Action |
| --- | --- |
| `Alt+Space` | Toggle BloodLight (falls back to `Alt+Shift+Space` if taken) |
| `Alt+Shift+V` | Open Clipboard History picker directly |
| `↑` / `↓` | Navigate results (wraps around) |
| `Enter` | Launch app/file/setting, copy calc result, or paste clipboard item |
| `Esc` | Clear query / exit Clipboard mode / hide & restore previous app |

---

## Build & Run

Requires [Blood](https://github.com/anomalyco/blood) (`0.0.28+`) and LLVM `clang` + Visual Studio Build Tools on Windows:

```powershell
blood check --all-errors
blood lint
blood test
New-Item -ItemType Directory -Force build | Out-Null
blood build --release --opt 3 --lto thin bloodlight.main -o build/bloodlight-win32.exe
./tools/test-native.ps1
./build/bloodlight-win32.exe
```

## Project layout

| Directory | Responsibility |
| --- | --- |
| [src/app](src/app) | Entry point, launcher state, commands, clipboard navigation and calculator |
| [src/services](src/services) | Search and ranking, Windows service bindings, clipboard and tray interfaces |
| [src/ui](src/ui) | Native event loop, panel layout and shared icon cache |
| [win](win) | Win32 implementation, C ABI and portable stubs |
| [gpu](gpu) | Optional Direct3D entry point, renderer, theme and renderer tests |
| [tests](tests) | Shared Blood tests for launcher behavior |
| [tools](tools) | Build staging, compact GPU build and native UI smoke tests |
| [benchmarks](benchmarks/README.md) | Benchmark runners, methodology and recorded results |

The root package builds the native launcher. Both renderers share the Blood application state and services. The optional GPU build uses [stage-sources.ps1](tools/stage-sources.ps1) to overlay its entry point and package manifest in an ignored directory under `build/`.

[winui_win.c](win/winui_win.c) owns the Windows host and includes the panel, clipboard history, Start Menu, file index and shell icon implementations in one translation unit. Keep exported declarations in [winui_abi.h](win/winui_abi.h) and their portable counterparts in [winui_stub.c](win/winui_stub.c).
