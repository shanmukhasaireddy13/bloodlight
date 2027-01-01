# Build from the pinned packages in the local Blood cache, leaving the originals untouched.
$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot/.."
try {
    $dir = Join-Path (Get-Location) 'build/compact'
    & "$PSScriptRoot/stage-sources.ps1" -Dir $dir
    & "$PSScriptRoot/compact-ui.ps1" -Dir $dir
    Set-Location $dir
    blood build --release --opt 3 --lto thin bloodlight.main -o ../bloodlight-compact.exe
    if ($LASTEXITCODE) { throw 'Compact build failed' }
} finally { Pop-Location }
