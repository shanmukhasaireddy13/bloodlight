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

## Native Win32 vs compact Direct3D (before Windows history integration)

[Measured results](tools/native-results.csv) from five alternating pairs of release builds, with 129,120–129,121 indexed entries, 300 queries per process and 847 icon paths. The baseline uses the previously optimized GPU renderer. Memory was sampled with the launcher visible, before any working-set trimming.

| Metric | Compact GPU | Native Win32 |
| --- | ---: | ---: |
| Startup private working set after indexing | 44.43 MiB | 6.12 MiB |
| Startup private commit after indexing | 77.54 MiB | 8.27 MiB |
| Startup total working set after indexing | 76.05 MiB | 20.07 MiB |
| Private commit after 300 queries | 84.21 MiB | 12.03 MiB |
| First UI turn | 101 ms | 46 ms |
| Index ready | 425 ms | 445 ms |
| Mean query update | 3.68 ms | 2.79 ms |
| Mean update including icon preparation | 10.14 ms | 8.69 ms |
| Process CPU time per run | 3.94 s | 3.86 s |

Private working set counts resident pages unique to the process. Total working set includes shared pages, and exceeds 15 MiB on this system. Private commit can include pages outside RAM. These indexed startup values exclude temporary peaks during indexing. The launcher still asks Windows to trim resident pages on hide.

Values are medians across five processes except query means, which cover 1,500 queries per renderer. Each process repeats a sequence of decimal strings from 100 through 249 twice, replacing every fifth query with `doc`. Both paths use the same Blood state update, ranking, native file index and icon cache. Startup timing begins at application entry. The first UI turn measures completion of the initial draw request. The query benchmark excludes physical keyboard delivery and frame presentation. The GPU runner and native message loop schedule frames differently. Median index readiness increased 20 ms, while the mean decreased from 474 to 463 ms.

The Win32 edit control uses Windows caret, selection and text rendering conventions. GDI rounded rectangles, typography and antialiasing can differ slightly from the GPU version. The old GPU layout and theme are retained under `gpu/`. The native renderer uses a 128-slot icon cache and redraws on input, visibility, theme and DPI changes.

### Reproduce the comparison

Run in PowerShell 7 from the repository root with other launcher instances closed. The optional GPU scripts use the Blood 0.0.28 packages pinned in `gpu/package.lock` and the default Windows package cache. On a fresh machine, build the stock GPU benchmark first to populate the cache. The benchmark launches self-closing windows and reads the current profile index. The CSV files contain measurements and counts only.

```powershell
./tools/benchmark.ps1 stock
./tools/benchmark.ps1 small -Compact
./tools/benchmark.ps1 native -Native
./tools/compare.ps1 -Native -Rounds 5
```

The paired results are in `build/native-comparison.csv`. Individual runs overwrite `build/bench-<label>/samples.csv` and `startup.csv`. To build the optional GPU executable, run `./tools/build-compact.ps1`. The default Win32 build uses the commands below.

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

## Project Layout

| File | Purpose |
| --- | --- |
| `main.blood` | Entry point wiring live services into `run_native_app()` |
| `spotlight.blood` | UI, state machine, Clipboard History mode, event-driven hover, tray menu |
| `icons.blood` | Shared icon images, visible-row pinning and least-recently-used eviction |
| `launcher.blood` | Fuzzy matcher, separator-insensitive Settings ranking, apps & deep file search |
| `calc.blood` | Safe recursive-descent math evaluator |
| `chrome.blood` | DWM chrome, cursor control, Clipboard History service (`Live` + `Memory`) |
| `tray.blood` | Native system tray icon, menu encoding, and hotkey fallback |
| `native.blood` | Blood event loop, panel layout and row content |
| `win/clipboard_history.inc` | Windows Runtime history snapshots, previews and item restoration |
| `win/native_panel.inc` | Windows edit control, drawing, hit testing and resource lifetime |
| `gpu/` | Optional GPU renderer, theme, tests and build manifest |
| `spotlight_tests.blood` | State, ranking, calculator, clipboard and icon cache tests |
| `win/winui_win.c` | Win32 platform services (DWM, shell icons, flat-arena BFS index, hotkeys) |
| `win/winui_stub.c` | Portable C11 stub for non-Windows `check`/`test` |
