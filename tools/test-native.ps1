# Run with no other launcher open. Only post input to the process we start.
param([string]$Exe = './build/bloodlight-win32.exe', [switch]$TestHistorySearch)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class LightTest {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left, top, right, bottom; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out Rect r);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, int m, int w, int l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr h, IntPtr after, string cls, string title);
    [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr h);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr h, IntPtr dc);
    [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc, int x, int y);
}
"@
function Send-PanelMessage($Handle, $Message, $Key, $Param=1) {
    if (![LightTest]::PostMessageW($Handle,$Message,$Key,$Param)) { throw 'Window message failed' }
}
function Send-PanelText([string]$Text) {
    foreach ($c in $Text.ToCharArray()) { Send-PanelMessage $edit 258 ([int]$c) }
}
function Get-PanelHeight {
    $rect = [LightTest+Rect]::new()
    if (![LightTest]::GetClientRect($panel,[ref]$rect)) { throw 'Lost window' }
    $rect.bottom
}
function Get-PanelColor([int]$X,[int]$Y) {
    $dc = [LightTest]::GetDC($panel)
    try { [LightTest]::GetPixel($dc,[int]($X*$scale),[int]($Y*$scale)) }
    finally { $null = [LightTest]::ReleaseDC($panel,$dc) }
}
function Wait-PanelCondition([scriptblock]$Check,[string]$Description) {
    for ($i=0; $i -lt 100; $i++) {
        Start-Sleep -Milliseconds 50
        if (& $Check) { "Passed $Description"; return }
    }
    throw "Timed out waiting for $Description"
}
$p=Start-Process $Exe -WindowStyle Hidden -PassThru
try {
    Wait-PanelCondition { $p.Refresh(); $p.MainWindowHandle -ne 0 } 'visible panel'
    $panel=$p.MainWindowHandle
    $edit=[LightTest]::FindWindowExW($panel,0,'Edit',$null)
    if (!$edit) { throw 'Missing edit control' }
    $height=Get-PanelHeight
    $scale=$height/60.0
    if ($TestHistorySearch) {
        # Requires at least three existing Windows entries. Never copy, paste or clear.
        Send-PanelText 'cb'
        Wait-PanelCondition { (Get-PanelHeight) -gt $height } 'cb action'
        Start-Sleep -Milliseconds 400
        Send-PanelMessage $edit 256 13
        Start-Sleep -Milliseconds 500
        Wait-PanelCondition { (Get-PanelHeight) -gt $height*3 } 'multiple history items'
        Send-PanelText ([guid]::NewGuid().ToString('N'))
        Wait-PanelCondition { (Get-PanelHeight) -lt $height*2.5 } 'history filter'
        Send-PanelMessage $edit 256 27
        Wait-PanelCondition { (Get-PanelHeight) -gt $height*3 } 'restore history'
        Send-PanelMessage $edit 256 27
        Wait-PanelCondition { (Get-PanelHeight) -eq $height } 'exit history'
        return
    }
    $bg=Get-PanelColor 8 12
    Send-PanelText '24*16'
    Wait-PanelCondition { (Get-PanelHeight) -gt $height*3 } 'calculator expansion'
    Wait-PanelCondition { (Get-PanelColor 14 90) -ne $bg } 'selected calculator'
    Send-PanelMessage $edit 256 40
    Wait-PanelCondition { (Get-PanelColor 14 90) -eq $bg } 'arrow navigation'
    Send-PanelMessage $edit 256 27
    Wait-PanelCondition { (Get-PanelHeight) -eq $height } 'clear'
    Send-PanelText 'toggle dark'
    Wait-PanelCondition { (Get-PanelHeight) -gt $height } 'theme action'
    Start-Sleep -Milliseconds 400
    Send-PanelMessage $edit 256 13
    Wait-PanelCondition { (Get-PanelColor 8 12) -ne $bg } 'theme switch'
    Send-PanelMessage $edit 256 27
    Send-PanelMessage $edit 256 27
    Wait-PanelCondition { ![LightTest]::IsWindowVisible($panel) } 'hide'
    Send-PanelMessage $panel 786 1
    Wait-PanelCondition { [LightTest]::IsWindowVisible($panel) } 'toggle message'
    Send-PanelMessage $panel 786 2
    Wait-PanelCondition { (Get-PanelHeight) -gt $height } 'clipboard picker'
    Send-PanelMessage $edit 256 27
    Wait-PanelCondition { ![LightTest]::IsWindowVisible($panel) } 'direct picker dismissal'
} finally {
    if (!$p.HasExited -and $panel) { [void][LightTest]::PostMessageW($panel,18,0,0) }
    if (!$p.WaitForExit(2000)) { $p.Kill() }
    $p.Dispose()
}
