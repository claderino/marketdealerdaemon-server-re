# Compile + link helper for analysis probes and tests (not the project build script).
#   cl.ps1 -Out <name.exe|name.dll> [-ObjDir <dir>] [-I <dir>]... [-D <define>]... [-L <lib>]...
#           [-c] [-O0|-O2] [-Std:c++17] [-Link <extra linker opts>] <source files...>
# Output goes to C:\serverside_re\marketdealer\analysis\objs\ (or -ObjDir).
$ErrorActionPreference = "Continue"   # compiler diagnostics arrive on stderr; they must not throw
$out = $null; $objDir = "C:\serverside_re\marketdealer\analysis\objs"; $inc = @(); $defs = @(); $libs = @()
$compileOnly = $false; $opt = "/O2"; $std = "/std:c++17"; $linkOpts = ""; $srcs = @()
for ($i = 0; $i -lt $args.Count; $i++) {
    $a = [string]$args[$i]
    if ($a -eq "-Out") { $i++; $out = [string]$args[$i] }
    elseif ($a -eq "-ObjDir") { $i++; $objDir = [string]$args[$i] }
    elseif ($a -eq "-I") { $i++; $inc += [string]$args[$i] }
    elseif ($a -eq "-D") { $i++; $defs += "/D" + [string]$args[$i] }
    elseif ($a -eq "-L") { $i++; $libs += [string]$args[$i] }
    elseif ($a -eq "-c") { $compileOnly = $true }
    elseif ($a -eq "-O0") { $opt = "/Od" }
    elseif ($a -eq "-O2") { $opt = "/O2" }
    elseif ($a.StartsWith("-Std:")) { $std = "/std:" + $a.Substring(5) }
    elseif ($a -eq "-Link") { $i++; $linkOpts = [string]$args[$i] }
    elseif ($a.StartsWith("-")) { $defs += $a }
    else { $srcs += $a }
}
$msvc = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207"
$wininc = "C:\Program Files (x86)\Windows Kits\10\Include"
$sdkv = (Get-ChildItem "$wininc" -Directory -Filter "10.0.*" | Sort-Object Name -Descending | Select-Object -First 1).Name
$winlib = "C:\Program Files (x86)\Windows Kits\10\Lib\$sdkv"
New-Item -ItemType Directory -Force -Path $objDir | Out-Null
$outPath = if ([IO.Path]::IsPathRooted($out)) { $out } else { Join-Path $objDir $out }
$cl = "$msvc\bin\Hostx64\x64\cl.exe"
$common = @("/nologo", "/EHsc", "/W3", "/Zc:wchar_t", "/utf-8", "/FC", "/Z7", $std, $opt, "/c") + $defs +
    (@("/I$msvc\include", "/I$wininc\$sdkv\ucrt", "/I$wininc\$sdkv\um", "/I$wininc\$sdkv\shared") + ($inc | ForEach-Object { "/I$_" }))
$objs = @()
foreach ($s in $srcs) {
    $name = [IO.Path]::GetFileNameWithoutExtension($s) + ".obj"
    $o = Join-Path $objDir $name
    & $cl @common "/Fo$o" $s 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $objs += $o
}
if ($compileOnly) { exit 0 }
$link = "$msvc\bin\Hostx64\x64\link.exe"
& $link /NOLOGO "/OUT:$outPath" @objs "/LIBPATH:$msvc\lib\x64" "/LIBPATH:$winlib\ucrt\x64" "/LIBPATH:$winlib\um\x64" @libs $linkOpts 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
