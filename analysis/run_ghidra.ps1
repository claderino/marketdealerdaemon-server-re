# Run Ghidra headless on a PE: import + analyze, apply the recovered function table/names,
# decompile everything into <OutDir>\<module>.c
#   run_ghidra.ps1                                  main exe (analysis\MarketDealerDaemon.unpacked.exe)
#   run_ghidra.ps1 -Reanalyze                       re-import the main exe from scratch
#   run_ghidra.ps1 -Export                          only re-run names+export on the existing project
#   run_ghidra.ps1 -File <pe> -Prefix <name>        any other PE (the DLLs): project ghidra_proj\<Prefix>,
#                                                   table dll\<Prefix>functions.tsv, output decomp\<Prefix>
param([switch]$Reanalyze, [switch]$Export, [string]$Prototypes = "", [string]$File = "", [string]$Prefix = "")
$an = "C:\serverside_re\marketdealer\analysis"
$env:JAVA_HOME = "C:\serverside_re\_tools\jdk25\jdk-25.0.5.1+2"     # Ghidra 12.2 requires JDK 25+
$gh = "C:\serverside_re\_tools\ghidra\ghidra_12.2_PUBLIC\support\analyzeHeadless.bat"
if ($File -eq "") { $File = "$an\MarketDealerDaemon.unpacked.exe" }
if ($Prefix -eq "") { $Prefix = "MarketDealerDaemon" }
if ($Prefix.EndsWith("_")) { $Prefix = $Prefix.TrimEnd("_") }
$proj = if ($Prefix -eq "MarketDealerDaemon") { "$an\ghidra_proj" } else { "$an\ghidra_proj\$Prefix" }
$tsv = if ($Prefix -eq "MarketDealerDaemon") { "$an\functions.tsv" } else { "$an\dll\${Prefix}_functions.tsv" }
$out = if ($Prefix -eq "MarketDealerDaemon") { "$an\decomp" } else { "$an\decomp\$Prefix" }
$progName = [IO.Path]::GetFileName($File)
New-Item -ItemType Directory -Force -Path $proj, $out | Out-Null
$common = @("$proj", "proj", "-scriptPath", "$an\ghidra", "-max-cpu", "8")
$proto = @()
if ($Prototypes -ne "" -and (Test-Path $Prototypes)) { $proto = @($Prototypes) }
if ($Export -and -not $Reanalyze -and (Test-Path "$proj\proj.gpr")) {
    & $gh @common -process $progName -noanalysis `
        -postScript ApplyNames.java $tsv `
        -postScript ExportDecomp.java $out $tsv @proto 2>&1 | ForEach-Object { "$_" }
} else {
    & $gh @common -import $File -overwrite `
        -postScript ApplyNames.java $tsv `
        -postScript ExportDecomp.java $out $tsv @proto 2>&1 | ForEach-Object { "$_" }
}
