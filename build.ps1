$ErrorActionPreference = 'Stop'
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
Push-Location $dir

$pkgRoot = Get-ChildItem "$env:LocalAppData\Microsoft\WinGet\Packages" -Directory | Where-Object { $_.Name -match 'LLVM-MinGW' } | Select-Object -First 1 -ExpandProperty FullName
$clang = Get-ChildItem $pkgRoot -Recurse -Filter 'clang++.exe' | Select-Object -First 1 -ExpandProperty FullName
$binDir = Split-Path -Parent $clang
$windres = Join-Path $binDir 'llvm-windres.exe'
$objdump = Join-Path $binDir 'llvm-objdump.exe'

& $windres -c 65001 app.rc -O coff -o app.res
if ($LASTEXITCODE -ne 0) { throw "llvm-windres failed" }

$srcs = @(
    'desktop.cpp',
    'hid_tablet.cpp',
    'caret_detector.cpp',
    'ink_recognizer.cpp',
    'phrase_engine.cpp',
    'input_injector.cpp',
    'presenter.cpp',
    'ui_overlay.cpp',
    'updater.cpp',
    'app.res'
)

$flags = @(
    '-std=c++17',
    '-O2',
    '-Wall',
    '-Wextra',
    '-DUNICODE',
    '-D_UNICODE',
    '-DWINVER=0x0A00',
    '-D_WIN32_WINNT=0x0A00',
    '-mwindows',
    '-municode',
    '-static-libstdc++',
    '-static-libgcc',
    '-Wl,-Bstatic',
    '-l:libunwind.a',
    '-l:libwinpthread.a',
    '-Wl,-Bdynamic',
    '-ldcomp',
    '-ld2d1',
    '-ldwrite',
    '-ld3d11',
    '-ldxgi',
    '-lhid',
    '-lsetupapi',
    '-loleacc',
    '-lole32',
    '-loleaut32',
    '-luuid',
    '-lshell32',
    '-lwinhttp',
    '-luser32',
    '-lgdi32',
    '-ladvapi32',
    '-o', 'SmartHandPadCpp.exe'
)

& $clang @flags @srcs
$rc = $LASTEXITCODE
Remove-Item -LiteralPath 'app.res' -ErrorAction SilentlyContinue
if ($rc -ne 0) {
    Pop-Location
    throw "clang++ failed with exit code $rc"
}

Write-Output "Build succeeded: $(Join-Path $dir 'SmartHandPadCpp.exe')"
$dlls = & $objdump -p 'SmartHandPadCpp.exe' | Select-String 'DLL Name:' | ForEach-Object { ($_.Line -replace '.*DLL Name:\s*', '').Trim() } | Sort-Object -Unique
Write-Output ("DLL dependencies ({0}): {1}" -f $dlls.Count, ($dlls -join ', '))
Pop-Location
