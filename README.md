# BloodLight

A fast, native macOS Spotlight & Clipboard History launcher for Windows — built in [**Blood**](https://github.com/anomalyco/blood) with a minimal Win32 platform shim (`win/winui_win.c`, same pattern as Blood's own `pkg/ui`).

No Electron. No Chromium. No .NET runtime. No Python or Node background daemons. **One `1.71 MB` `.exe`.**

---

## Features

- **Instant macOS Spotlight bar (`Alt+Space`):** Pure neutral graphite UI (`#1E1E1E` dark / `#F6F6F6` light) with real full-color Windows app, file, and folder icons (`IShellItemImageFactory` → `SHGetFileInfoW`) and native `Segoe Fluent Icons`.
- **Deep file search in `4.00 ms` avg:** Progressive BFS in-memory indexer across `%USERPROFILE%` (up to depth 7, `150,000` cap) using a compact flat-arena + deduplicated directory layout (`3.96 MB` RAM for `129,069` real files) and multi-token AND matching with per-directory token bitmask caching.
- **Built-in Clipboard History picker (`Alt+Shift+V` or type `cb` / `clip`):** Zero-polling `WM_CLIPBOARDUPDATE` listener storing up to 50 recent entries (up to `16 KB` UTF-8 each), live filtering, deduplication/promotion, subtle **Clear** button, and real `Ctrl+V` auto-paste into the previously focused app.
- **Windows 11 internal Settings:** 35+ deep `ms-settings:` pages (`wifi` → Wi-Fi Settings, `display`, `bluetooth`, `sound`, `storage`, `update`, etc.) with separator-insensitive ranking so `wifi` beats nested `WiFi` folders.
- **Live calculator:** Safe recursive-descent math evaluator (`24 * 16`, `(100 + 25) / 5`, `2^10`, `sqrt(144)`, `15% of 240`, `pi`) with overflow guards; press `Enter` to copy the result to clipboard.
- **Web search prefixes:** `g <query>` (Google), `gh <query>` (GitHub), `yt <query>` (YouTube), plus Google fallback.
- **Authentic macOS hide & cursor behavior:**
  - Click outside or switch apps (`Alt+Tab`) → dismisses immediately (`WM_ACTIVATE` / `WA_INACTIVE`).
  - `Esc` once → clears query and collapses; `Esc` twice → hides and restores focus to the previous app.
  - `Alt+Space` → toggles with focus restoration.
  - Event-driven `#0A84FF` hover tracking (zero hover polling timer) and instant Win32 cursor zones (`IDC_ARROW` / `IDC_IBEAM` / `IDC_HAND`).
  - Visibility-gated `530 ms` caret blink (zero timer wakeups while hidden).

---

## Benchmarks (Measured on Windows 11, `blood 0.0.28`, `clang 23.1.7`)

Measured on a real Windows laptop (`129,069` indexed files across `7,653` unique dirs, `69,738` at depth 7):

| Metric | Value |
| --- | --- |
| Release binary size (`--release --opt 3 --lto thin`) | **`1.71 MB`** (`1,794,560` bytes) |
| File index RAM (`129,069` files, flat arena) | **`3.96 MB`** (`0.06` dirs + `1.48` items + `0.62` dir arena + `1.80` name arena) |
| Index build time | **`1,049 ms`** |
| Avg deep file search latency (15 queries, d0–d7) | **`4.00 ms`** (`1.75–6.86 ms`) |
| Hidden idle CPU (`5 s` / `50 s` steady) | **`0.00%`** (`0.0 ms`) |
| Hidden idle Working Set | **`~6–6.7 MB`** (trimmed via `EmptyWorkingSet`) |
| Launch / post-search Private Commit | **`127.6 MB` / `145.5 MB`** *(honest note: mostly Blood's `pkg/ui` runtime & Windows Shell DLLs, not the `3.96 MB` index)* |
| Visible w/ 8 results open idle CPU (`5 s`) | **`0.63%`** (event-driven hover, no `32 ms` timer) |
| Automated tests | **`11/11` passed**, `0` lint findings |

### Where Pure Rust Launchers Still Win
To stay honest about trade-offs: pure-Win32 Rust launchers (like Win-Lite QuickSearch) keep **both** working set and private commit near `~5 MB` because they don't carry Blood's `pkg/ui` runtime, and MFT/USN-journal indexers (like Everything) cover 1M+ files without directory walks. BloodLight optimizes everything inside app scope (3.96 MB index, 0% hidden CPU, built-in clipboard history + auto-paste, calc, Settings).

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
blood build --release --opt 3 --lto thin bloodlight.main -o bloodlight.exe
.\bloodlight.exe
```

## Project Layout

| File | Purpose |
| --- | --- |
| `main.blood` | Entry point wiring live services into `run_spotlight_app()` |
| `spotlight.blood` | UI, state machine, Clipboard History mode, event-driven hover, tray menu |
| `launcher.blood` | Fuzzy matcher, separator-insensitive Settings ranking, apps & deep file search |
| `calc.blood` | Safe recursive-descent math evaluator |
| `chrome.blood` | DWM chrome, cursor control, Clipboard History service (`Live` + `Memory`) |
| `tray.blood` | Native system tray icon, menu encoding, and hotkey fallback |
| `theme.blood` | Neutral graphite macOS Spotlight design tokens (Dark / Light) |
| `spotlight_tests.blood` | Unit, boundary, regression, and headless render tests |
| `win/winui_win.c` | Minimal Win32 platform shim (DWM, shell icons, flat-arena BFS index, `WM_CLIPBOARDUPDATE`, hotkeys) |
| `win/winui_stub.c` | Portable C11 stub for non-Windows `check`/`test` |
