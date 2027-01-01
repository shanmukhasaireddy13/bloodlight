# Keep generated packages flat so instrumentation only touches disposable copies.
param([Parameter(Mandatory)][string]$Dir, [switch]$Native)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
New-Item -ItemType Directory -Path "$Dir/win" -Force | Out-Null
Copy-Item "$root/src/*/*.blood", "$root/tests/*.blood" $Dir
Copy-Item "$root/win/*" "$Dir/win"
if ($Native) {
    Copy-Item "$root/package.blood" $Dir
} else {
    # The GPU entry point replaces the native main in the staged package.
    Copy-Item "$root/gpu/*.blood" $Dir
}
