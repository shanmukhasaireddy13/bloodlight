param([ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$Label = 'current', [switch]$Reuse, [switch]$Compact, [switch]$Trace, [switch]$Native)
# Run from the repo root with PowerShell 7. The temporary copy has a self-driving UI.
$ErrorActionPreference = 'Stop'
$dir = Join-Path (Get-Location) "build/bench-$Label"
if ($Native -and ($Trace -or $Compact)) { throw "Native and GPU modes are mutually exclusive" }
if (!$Reuse) {
    New-Item -ItemType Directory -Path "$dir/win" -Force | Out-Null
    if (!$Compact -and !$Trace -and (Test-Path "$dir/workspace.blood")) { throw "Choose a different label for the stock build" }
    Copy-Item *.blood $dir
    if (!$Native) { Copy-Item gpu/*.blood $dir }
    if (!$Compact -and !$Trace) {
        if ($Native) { Copy-Item package.lock $dir } else { Copy-Item gpu/package.lock $dir }
    }
    Copy-Item win/* "$dir/win"
    Add-Content "$dir/win/winui_abi.h" "`nuint64_t blood_winui_sample(uint64_t phase, uint64_t icons);"
    Add-Content "$dir/win/winui_win.c" @'

uint64_t blood_winui_sample(uint64_t phase, uint64_t icons) {
    static LARGE_INTEGER start;
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    if (phase == 1) { start = now; return 0; }
    QueryPerformanceFrequency(&freq);
    if (phase == 2) {
        EnterCriticalSection(&g_fidx_cs);
        bool busy = g_fidx_building;
        LeaveCriticalSection(&g_fidx_cs);
        if (busy) { Sleep(1); return 1; }
    }
    struct { PROCESS_MEMORY_COUNTERS_EX counters; SIZE_T private_ws; ULONG64 shared_commit; } info = {0};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&info, sizeof(info)))
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&info, sizeof(info.counters));
    PROCESS_MEMORY_COUNTERS_EX m = info.counters;
    static LARGE_INTEGER entry;
    if (!phase) entry = now;
    if (phase >= 10 || phase == 2 || !phase) {
        FILE *trace = fopen("startup.csv", phase ? "a" : "w");
        if (!trace) abort();
        if (!phase) fprintf(trace,"phase,ms,private,working,peak\n");
        fprintf(trace,"%llu,%.3f,%zu,%zu,%zu\n",phase,
            (now.QuadPart-entry.QuadPart)*1000.0/freq.QuadPart,
            m.PrivateUsage,m.WorkingSetSize,m.PeakWorkingSetSize);
        fclose(trace);
        if (phase >= 10) return 0;
    }
    FILE *out = fopen("samples.csv", phase == 0 ? "w" : "a");
    if (!out) abort();
    if (!phase) fprintf(out,"phase,ms,private,working,peak,icons,items,indexCapacity,privateWorking\n");
    size_t bytes = 0, items = 0;
    if (phase >= 2) {
        items = g_fidx.items_len;
        bytes = g_fidx.items_cap*sizeof(IndexedFile)+g_fidx.dirs_cap*sizeof(IndexedDir)
              + g_fidx.dir_arena.cap + g_fidx.name_arena.cap;
    }
    fprintf(out,"%llu,%.5f,%zu,%zu,%zu,%llu,%zu,%zu,%zu\n",phase,
        start.QuadPart ? (now.QuadPart-start.QuadPart)*1000.0/freq.QuadPart : 0,
        m.PrivateUsage,m.WorkingSetSize,m.PeakWorkingSetSize,icons,items,bytes,info.private_ws);
    fclose(out);
    start.QuadPart = 0;
    return 0;
}
'@
    $code = Get-Content "$dir/launcher.blood" -Raw
    $code.Replace('pub extern service LauncherSys {', @'
pub extern service LauncherSys {
    @target(os = "windows")
    fn sample(phase: u64, icons: u64) -> u64 = "blood_winui_sample"
'@) | Set-Content "$dir/launcher.blood"
    if ($Native) {
        $code = Get-Content "$dir/native.blood" -Raw
        $code = $code.Replace('run_native_app() -> u8 needs {','run_native_app() -> u8 needs { LauncherSys,')
        $code = $code.Replace('    let state = SpotlightState.initial()', "    let _ = LauncherSys.sample(0u64, 0u64)`n    let state = SpotlightState.initial()")
        $code = $code.Replace('    prepare_spotlight(mut state)', "    let _ = LauncherSys.sample(10u64, 0u64)`n    prepare_spotlight(mut state)")
        $code = $code.Replace('    configure_panel(mut state, hwnd)', "    let _ = LauncherSys.sample(11u64, 0u64)`n    configure_panel(mut state, hwnd)`n    let _ = LauncherSys.sample(12u64, 0u64)")
        $first = $code.IndexOf('    let input = Vec.filled')
        $last = $code.IndexOf('    if state.tray_enabled', $first)
        $work = @"
    let _ = LauncherSys.sample(13u64, 0u64)
    while LauncherSys.sample(2u64, 0u64) != 0u64 { }
    for step in 0u64..300u64 {
        let n = step % 150u64 + 100u64
        let q = if step % 5u64 == 0u64 { "doc" } else { "`$n" }
        let _ = LauncherSys.sample(1u64, 0u64)
        let _ = native_update(mut state, .SetQuery { query: move q }, hwnd)
        let _ = LauncherSys.sample(3u64, state.icon_ids.len())
        let _ = LauncherSys.sample(1u64, 0u64)
        native_icons(mut state)
        let _ = LauncherSys.sample(4u64, state.icon_ids.len())
        native_draw(state)
    }
    hide_and_trim(mut state, hwnd)
    let _ = LauncherSys.sample(5u64, state.icon_ids.len())

"@
        ($code.Substring(0,$first) + $work + $code.Substring($last)) | Set-Content "$dir/native.blood"
    } else {
    $code = Get-Content "$dir/renderer.blood" -Raw
    $code = $code.Replace('run_spotlight_app() -> u8 needs {','run_spotlight_app() -> u8 needs { LauncherSys,')
    $code = $code.Replace('let state = SpotlightState.initial()', @'
let step = 0u64
    let _ = LauncherSys.sample(0u64, 0u64)
    let state = SpotlightState.initial()
'@).Replace('r.set_idle_wait_ms(60_000u64)','r.set_idle_wait_ms(5u64)')
    # Before runner, after open, after font registration, first completed UI turn.
    $code = $code.Replace('    let r = ui.app.Runner.open', "    let _ = LauncherSys.sample(10u64, 0u64)`n    let r = ui.app.Runner.open")
    $code = $code.Replace('    defer r.close()', "    defer r.close()`n    let _ = LauncherSys.sample(11u64, 0u64)")
    $code = $code.Replace('    let init_done = false', "    let _ = LauncherSys.sample(12u64, 0u64)`n    let init_done = false")
    $code = $code.Replace('                init_done = true', "                init_done = true`n                let _ = LauncherSys.sample(13u64, 0u64)")
    $code.Replace('ensure_visible_icons(mut state, hwnd)', @'
if step == 0u64 {
                if LauncherSys.sample(2u64, 0u64) != 0u64 { continue }
            }
            if step == 300u64 {
                hide_and_trim(mut state, hwnd)
                let _ = LauncherSys.sample(5u64, state.icon_ids.len())
                break
            }
            let n = step % 150u64 + 100u64
            let q = if step % 5u64 == 0u64 { "doc" } else { "$n" }
            let _ = LauncherSys.sample(1u64, 0u64)
            let _ = r.send(mut state, ui.app.MAIN, .SetQuery { query: move q }) { mut s, move msg, mut cmds =>
                gpu_update(mut s, move msg, mut cmds, hwnd)
            }
            let _ = LauncherSys.sample(3u64, state.icon_ids.len())
            let _ = LauncherSys.sample(1u64, 0u64)
            ensure_visible_icons(mut state, hwnd)
            let _ = LauncherSys.sample(4u64, state.icon_ids.len())
            step += 1u64
'@) | Set-Content "$dir/renderer.blood"
    }
}
if (($Compact -or $Trace) -and !$Reuse) { & "$PSScriptRoot/compact-ui.ps1" -Dir $dir -Trace:$Trace }
Push-Location $dir
try {
    if (!$Reuse) {
        blood build --release --opt 3 --lto thin bloodlight.main -o bench.exe
        if ($LASTEXITCODE) { throw "Benchmark build failed" }
    }
    $process = Start-Process ./bench.exe -WindowStyle Hidden -PassThru
    if (!$process.WaitForExit(90000)) { $process.Kill(); throw "Benchmark timeout" }
    $data = Import-Csv samples.csv
    if ($process.ExitCode -or $data.Count -ne 603) { throw "Incomplete samples" }
    $data[0,1,301,601,602] | Format-Table
    foreach ($phase in 3,4) {
        $times = $data | Where-Object phase -eq $phase | ForEach-Object { [double]$_.ms } | Sort-Object
        "Phase $phase mean $(( $times | Measure-Object -Average ).Average) median $($times[149]) p95 $($times[284])"
    }
} finally { Pop-Location }
