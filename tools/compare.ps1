# Compare two already-built benchmark copies, alternating order each round.
param([int]$Rounds = 3, [switch]$IncludeWarp, [switch]$Native)
$ErrorActionPreference = 'Stop'
$rows = @()
$variants = @('stock','small')
if ($Native) { $variants = @('small','native') }
if ($IncludeWarp) { $variants += 'warp' }
for ($round = 1; $round -le $Rounds; $round++) {
    foreach ($variant in $variants) {
        $label = if ($variant -eq 'warp') { 'small' } else { $variant }
        $dir = (Resolve-Path "build/bench-$label").Path
        $info = [Diagnostics.ProcessStartInfo]::new("$dir/bench.exe")
        $info.UseShellExecute = $false
        $info.WorkingDirectory = $dir
        $info.WindowStyle = 'Hidden'
        $info.Environment['BLOOD_UI_FORCE_WARP'] = if ($variant -eq 'warp') {'1'} else {'0'}
        $proc = [Diagnostics.Process]::Start($info)
        if (!$proc.WaitForExit(90000)) { $proc.Kill(); throw 'Benchmark timed out' }
        $data = Import-Csv "$dir/samples.csv"
        $start = Import-Csv "$dir/startup.csv"
        if ($proc.ExitCode -or $data.Count -ne 603 -or $start[-1].phase -ne '2') { throw 'Incomplete benchmark' }
        $first = $start | Where-Object phase -eq 13 | Select-Object -First 1
        $query = 2..601 | Where-Object { $_ % 2 -eq 0 } | ForEach-Object { [double]$data[$_].ms } | Sort-Object
        $total = 2..601 | Where-Object { $_ % 2 -eq 0 } | ForEach-Object { [double]$data[$_].ms + [double]$data[$_+1].ms } | Sort-Object
        $rows += [pscustomobject]@{
            variant=$variant; round=$round; entries=$data[1].items; icons=$data[601].icons
            firstMs=$first.ms; firstMiB=[double]$first.private/1MB
            indexedMs=$start[-1].ms; privateMiB=[double]$data[1].private/1MB
            privateWorkingMiB=[double]$data[1].privateWorking/1MB
            workingMiB=[double]$data[1].working/1MB; postMiB=[double]$data[601].private/1MB
            queryMean=($query | Measure-Object -Average).Average; queryP95=$query[284]
            withIconsMean=($total | Measure-Object -Average).Average; withIconsP95=$total[284]
            elapsedMs=($proc.ExitTime-$proc.StartTime).TotalMilliseconds; cpuMs=$proc.TotalProcessorTime.TotalMilliseconds
        }
        $proc.Dispose()
        $rows | Export-Csv $(if ($Native) { "build/native-comparison.csv" } else { "build/comparison.csv" })
        $rows[-1] | Format-Table variant,round,firstMs,privateMiB,workingMiB,queryMean,elapsedMs,cpuMs
    }
    [array]::Reverse($variants)
}
