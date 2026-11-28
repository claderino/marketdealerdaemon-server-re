$d = 'C:\serverside_re\marketdealer\MarketDealerDaemon'
$msvc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207'
$sdk = 'C:\Program Files (x86)\Windows Kits\10\Include'
$ver = (Get-ChildItem $sdk -Directory | Where-Object Name -like '10.0.*' | Sort-Object Name -Descending | Select-Object -First 1).Name
$objs = 'C:\Users\Administrator\AppData\Local\Temp\2\opencode\dealer_objs'
New-Item -ItemType Directory -Force -Path $objs | Out-Null
$inc = @('/I' + "`"$msvc\include`"", '/I' + "`"$sdk\$ver\ucrt`"", '/I' + "`"$sdk\$ver\um`"", '/I' + "`"$sdk\$ver\shared`"", '/I' + "`"$d\src\BloodLib`"", '/I' + "`"$d\src\MarketDealer`"")
foreach ($f in (Get-ChildItem "$d\src" -Recurse -Filter *.cpp)) {
  Write-Output "--- $($f.Name)"
  & "$msvc\bin\Hostx64\x64\cl.exe" /nologo /EHsc /std:c++17 /O2 /W3 /utf-8 /MT /Zc:wchar_t /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /DNOMINMAX /D_WIN32_WINNT=0x0601 @inc /Fo"$objs\" /c $f.FullName 2>&1 | Select-Object -First 15
}
