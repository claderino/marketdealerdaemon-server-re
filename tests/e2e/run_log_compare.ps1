$root = 'C:\serverside_re\marketdealer'
$orig = "$root\tests\orig_run"
$ours = "$root\tests\our_run"
function Start-Daemon($dir, $port) {
    if (Get-NetTCPConnection -State Listen -LocalPort $port -ErrorAction SilentlyContinue) { return $null }
    return (Start-Process -FilePath "$dir\MarketDealerDaemon.exe" -ArgumentList @("--conf=$dir") -WorkingDirectory $dir -WindowStyle Hidden -PassThru)
}
$po = Start-Daemon $orig 21300
$pc = Start-Daemon $ours 21340
Start-Sleep -Seconds 4
$latest = Get-ChildItem "$root\tests" -Filter '*.log' | Sort-Object LastWriteTime -Descending
$origPidText = ',' + ('{0:D5}' -f $po.Id) + ')'
$oursPidText = ',' + ('{0:D5}' -f $pc.Id) + ')'
$ao = $latest | Where-Object { $_.Name.Contains($origPidText) } | Select-Object -First 1
$ac = $latest | Where-Object { $_.Name.Contains($oursPidText) } | Select-Object -First 1
if (-not $ao -or -not $ac) { throw "could not find startup logs for pids $($po.Id)/$($pc.Id)" }
Write-Output "original log: $($ao.FullName)"
Write-Output "ours log:     $($ac.FullName)"
$env:PYTHONIOENCODING = 'utf-8'
python "$root\tests\e2e\compare_logs.py" $ao.FullName $ac.FullName
$code = $LASTEXITCODE
foreach ($p in @($po, $pc)) {
    if ($p) {
        $proc = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
        if ($proc -and $proc.Path -like "$root\tests\*") { Stop-Process -Id $p.Id }
    }
}
exit $code
