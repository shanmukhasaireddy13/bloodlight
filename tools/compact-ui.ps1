# Called only on a staged copy by build-compact.ps1 or benchmark.ps1.
param([Parameter(Mandatory)][string]$Dir, [switch]$Trace)
$ErrorActionPreference = 'Stop'
$cache = Join-Path $env:LOCALAPPDATA 'blood/cache/v1/pkgs'
$buildRoot = (Resolve-Path "$PSScriptRoot/../build").Path
$Dir = (Resolve-Path $Dir).Path
if ((Split-Path $Dir) -ne $buildRoot -or (Get-Item $Dir).LinkType) { throw 'Expected a build subdirectory' }
$lock = Get-Content "$PSScriptRoot/../gpu/package.lock" -Raw
if (!$lock.Contains('blake3:7cda25d0f2e611193ac7998adc1b53ac2fc0fe71621ee56f2705c575b18e3605')) {
    throw 'Review renderer constants before using another Blood UI version.'
}
$deps = [regex]::Matches($lock,'(?s)LockedDep\s*\{\s*name: "([a-z._]+)"[^}]*?hash: "blake3:([a-f0-9]{64})"')
if (!$deps.Count) { throw "No cached packages found in package.lock" }
New-Item -ItemType Directory -Path "$Dir/pkg" -Force | Out-Null
foreach ($dep in $deps) {
    $name = $dep.Groups[1].Value
    $hash = $dep.Groups[2].Value
    if ($name.StartsWith(".") -or $name.Contains("..")) { throw "Invalid package name" }
    if (!(Test-Path "$cache/$hash/package.blood")) { throw "Run blood check first to cache $name" }
    $target = "$Dir/pkg/$name"
    New-Item -ItemType Directory -Path $target -Force | Out-Null
    Copy-Item "$cache/$hash/*" $target -Recurse -Force -Exclude "*_tests.blood"
}
'Workspace { members: [".", "pkg/*"] }' | Set-Content "$Dir/workspace.blood"
$manifest = Get-Content "$Dir/package.blood" -Raw
$manifest.Replace(', source: .Blood','').Replace(', allow_callbacks: ["blood_ui_live_relayout_cb"]','') | Set-Content "$Dir/package.blood"
$ui = "$Dir/pkg/ui"
$manifest = Get-Content "$ui/package.blood" -Raw
$manifest.Replace('test_deps: [Dep { name: "verify" }]','') | Set-Content "$ui/package.blood"
if (!$Trace) {
    # Keep 512-byte row alignment and both grayscale and ClearType textures.
    $header = Get-Content "$ui/win/ui_win.h" -Raw
    ($header -replace 'UI_ATLAS_DIM\s+2048u','UI_ATLAS_DIM 1024u') | Set-Content "$ui/win/ui_win.h"
    # Triangle and image buffers grow on demand. Glyph capacity is per frame.
    $src = Get-Content "$ui/win/d3d12_win.c" -Raw
    $src = $src.Replace('MAX_GLYPHS         32768u','MAX_GLYPHS         8192u')
    $src = $src.Replace('INITIAL_TRIS           4096u','INITIAL_TRIS           256u')
    $src = $src.Replace('INITIAL_IMAGE_INSTS    1024u','INITIAL_IMAGE_INSTS    64u')
    $src | Set-Content "$ui/win/d3d12_win.c"
}
else {
    $src = Get-Content "$ui/win/d3d12_win.c" -Raw
    $src = $src.Replace('static UiWinShared *shared_create_new', 'extern uint64_t blood_winui_sample(uint64_t, uint64_t);
static UiWinShared *shared_create_new')
    $i = 20
    foreach ($marker in 'UiWinShared *s = calloc','s->is_warp = false;', 'if (FAILED(hr) || !s->queue || !shared_create_pipelines', '    return s;', '    g->text     = ui_text_create','// 3. Persistent triple-buffered','// 4. R8 2048','// 5. Dummy','bool cfg_ok = configure_targets', '    return g;', 'if (ensure_ct_atlas_gpu(g)) {') {
        $pos = $src.IndexOf($marker)
        if ($pos -lt 0) { throw $marker }
        $src = $src.Insert($pos,"blood_winui_sample($i, 0); ")
        $i++
    }
    $src | Set-Content "$ui/win/d3d12_win.c"
}
