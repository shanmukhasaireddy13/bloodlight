# BloodLight

Windows Spotlight-style launcher and Windows Clipboard History picker written in Blood. The root package compiles a standalone native Win32 binary with no Blood `pkg/ui` dependency.

## Verify Loop

Run before committing or releasing:

```powershell
blood check --all-errors
blood lint
blood test
New-Item -ItemType Directory -Force build | Out-Null
blood build --release --opt 3 --lto thin bloodlight.main -o build/bloodlight-win32.exe
./tools/test-native.ps1 -Exe ./build/bloodlight-win32.exe
```

- Keep `blood lint` at `0` findings. Handle caught errors explicitly (never swallow with `()`); `std.num.parse_u64` requires handling `std.Overflow`.
- `tools/test-native.ps1` posts messages only to the process it starts; close any running BloodLight instance first. Pass `-TestHistorySearch` when Windows Clipboard History has at least 3 existing entries.
- Optional Direct3D comparison build lives under `gpu/` and stages sources into `build/` via `tools/stage-sources.ps1`. Run `./tools/build-compact.ps1` to build it.

## Architecture Boundaries

- **Shared Blood core** (`src/app/`, `src/services/`, `src/ui/`): owns search ranking, calculator, launcher state, shortcuts, clipboard picker flow, layout, and the 128-slot shared pixel icon cache (`src/ui/icons.blood`). Both native Win32 and optional `gpu/` renderers share this core.
- **Native Win32 host** (`win/winui_win.c`): single translation unit that `#include`s `win/native_panel.inc`, `win/clipboard_history.inc`, `win/file_index.inc`, `win/start_menu.inc`, and `win/shell_icons.inc`. Keep every exported `blood_winui_*` declaration in `win/winui_abi.h` and a matching portable C11 stub in `win/winui_stub.c`.
- **Entry point** (`src/app/main.blood`): keep `provide { ... }` bindings here (Blood restricts external service `provide` blocks to `fn main()`).
- **Root `bloodlight.exe` is ignored** (`.gitignore`). Put release builds under `build/`.

## Invariants & Gotchas

- **Clipboard history ownership:** Windows owns clipboard history (`IClipboardStatics2` via the SDK C projection in `win/clipboard_history.inc`). Read on picker open or explicit selection only; never add a background clipboard listener or local history database. `Clear` asks for confirmation and calls Windows `ClearHistory` (pinned entries remain).
- **File index (`win/file_index.inc`):** Compact flat-arena + deduplicated directory layout with per-directory token bitmasks (`150,000` item cap, depth `0..7`). Preserve zero-copy final swap and avoid per-file heap allocations.
- **Path handling:** Handle both `\` and `/` separators in Blood code (`parent_folder`); do not assume POSIX `std.path.parent`.
- **Hover & caret:** The native Win32 `Edit` control owns caret blink, IME, selection, and undo. Hover tracking is event-driven on `WM_MOUSEMOVE` / `WM_MOUSELEAVE`; do not add polling timers for hover or caret.
- **Settings ranking:** `strip_seps` in `src/services/launcher.blood` normalizes `-`, `_`, and spaces so queries like `wifi` outrank exact-named folders like `WiFi`.

## Benchmarks

- Run `benchmarks/benchmark.ps1` and `benchmarks/compare.ps1` in PowerShell 7 with other launchers closed. See `benchmarks/README.md` for exact commands and methodology.
- Always report **Working Set**, **Private Working Set**, and **Private Commit** separately — never present trimmed Working Set alone as RAM usage.
