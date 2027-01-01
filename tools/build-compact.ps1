# Build from the pinned packages in the local Blood cache, leaving the originals untouched.
$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot/.."
try {
    $dir = Join-Path (Get-Location) 'build/compact'
    New-Item -ItemType Directory -Path "$dir/win" -Force | Out-Null
    Copy-Item *.blood $dir
    Copy-Item gpu/*.blood $dir
    Copy-Item win/* "$dir/win"
    & "$PSScriptRoot/compact-ui.ps1" -Dir $dir
    Set-Location $dir
    blood build --release --opt 3 --lto thin bloodlight.main -o ../bloodlight-compact.exe
    if ($LASTEXITCODE) { throw 'Compact build failed' }
} finally { Pop-Location }
