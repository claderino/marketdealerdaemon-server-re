# Start both daemons on TEST ports against MarketDB_DEALER_RE, run the differential
# client, then stop only the test daemons started by this script.
param([switch]$StartOriginal, [switch]$StartOurs)

$root = 'C:\serverside_re\marketdealer'
$orig = "$root\tests\orig_run"
$ours = "$root\tests\our_run"
$started = @()

function Wait-Port([int]$port) {
    for ($i = 0; $i -lt 40; $i++) {
        $c = Get-NetTCPConnection -State Listen -LocalPort $port -ErrorAction SilentlyContinue
        if ($c) { return $true }
        Start-Sleep -Milliseconds 500
    }
    return $false
}

if ($StartOriginal) {
    if (-not (Get-NetTCPConnection -State Listen -LocalPort 21300 -ErrorAction SilentlyContinue)) {
        $started += (Start-Process -FilePath "$orig\MarketDealerDaemon.exe" -ArgumentList @("--conf=$orig") -WorkingDirectory $orig -WindowStyle Hidden -PassThru).Id
    }
    if (-not (Wait-Port 21300)) { throw 'original daemon did not open test port 21300' }
}
if ($StartOurs) {
    if (-not (Get-NetTCPConnection -State Listen -LocalPort 21340 -ErrorAction SilentlyContinue)) {
        $started += (Start-Process -FilePath "$ours\MarketDealerDaemon.exe" -ArgumentList @("--conf=$ours") -WorkingDirectory $ours -WindowStyle Hidden -PassThru).Id
    }
    if (-not (Wait-Port 21340)) { throw 'reconstruction did not open test port 21340' }
}

$env:PYTHONIOENCODING = 'utf-8'
python "$root\tests\e2e\compare_daemons.py"
$code = $LASTEXITCODE

foreach ($pid_ in $started) {
    $p = Get-Process -Id $pid_ -ErrorAction SilentlyContinue
    if ($p -and $p.Path -like "$root\tests\*") { Stop-Process -Id $pid_ }
}
exit $code
