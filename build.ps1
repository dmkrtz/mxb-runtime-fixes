# Builds mxb_fixes.dlo (x64) with MinGW-w64 g++ (winlibs, UCRT, posix-seh), the same compiler as MXB-UI.
# Releases: winlibs GCC 16.2.0 UCRT posix-seh r3 - with it the result is the release file byte for byte.
#   .\build.ps1                          build only: build\mxb_fixes.dlo
#   .\build.ps1 -Out <folder>            put the .dlo there (MXB-UI's build: its dist\plugins)
#   .\build.ps1 -Install <game folder>   also copy it into <game folder>\plugins (the game must be closed: it locks the file)
# g++: the parameter -Gxx, else the environment variable MXBUI_GXX, else g++ from PATH.
[CmdletBinding()]
param([string]$Gxx = '', [string]$Out = '', [string]$Install = '')
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if (-not $Gxx) { $Gxx = $env:MXBUI_GXX }
if (-not $Gxx -or -not (Test-Path -LiteralPath $Gxx)) {
    $c = Get-Command g++ -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($c) { $Gxx = $c.Source } else { throw 'g++ not found: pass -Gxx, set MXBUI_GXX or put MinGW-w64 (winlibs) on PATH' }
}
$gcc = Join-Path (Split-Path $Gxx) 'gcc.exe'
$tp = Join-Path $root 'third_party'
$obj = Join-Path $root 'build\obj'; New-Item -ItemType Directory -Force $obj | Out-Null
if (-not $Out) { $Out = Join-Path $root 'build' }
New-Item -ItemType Directory -Force $Out | Out-Null
# reproducible: no link time stamp, no machine paths in the binary (the same source gives the same file everywhere)
$repro = @('-Wl,--no-insert-timestamp', '-Wl,--disable-auto-image-base', "-ffile-prefix-map=$root=.")
$cflags = @('-O2', '-w', '-D_WIN32_WINNT=0x0A00', '-DWIN32_LEAN_AND_MEAN', "-ffile-prefix-map=$root=.")

# C parts: MinHook (BSD-2), zlib 1.2.11 inflate (zlib licence), libdeflate decompressor (MIT), the optimised zlib functions
$cSrc = @(
    @('minhook\src\hook.c', 'minhook\src\buffer.c', 'minhook\src\trampoline.c', 'minhook\src\hde\hde64.c') | ForEach-Object { Join-Path $tp $_ }
    @('zlib\inffast.c', 'zlib\inflate.c', 'zlib\inftrees.c', 'zlib\adler32.c', 'zlib\crc32.c') | ForEach-Object { Join-Path $tp $_ }
    @('libdeflate\lib\deflate_decompress.c', 'libdeflate\lib\utils.c', 'libdeflate\lib\x86\cpu_features.c') | ForEach-Object { Join-Path $tp $_ }
    (Join-Path $root 'src\zfast.c')
)
$objs = @()
foreach ($c in $cSrc) {
    $name = (($c.Substring($root.Length + 1)) -replace '[\\/]', '_') -replace '\.c$', '.o'
    $o = Join-Path $obj $name
    & $gcc @cflags -I (Join-Path $tp 'minhook\include') -I (Join-Path $tp 'zlib') -I (Join-Path $tp 'libdeflate') -c $c -o $o
    if ($LASTEXITCODE -ne 0) { throw "compiler error in $c ($LASTEXITCODE)" }
    $objs += $o
}
$cpp = @(Get-ChildItem (Join-Path $root 'src') -Filter '*.cpp' | ForEach-Object { $_.FullName })
$dlo = Join-Path $Out 'mxb_fixes.dlo'
$args2 = @('-std=c++20', '-O2', '-Wall', '-shared', '-D_WIN32_WINNT=0x0A00', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
    '-static', '-static-libgcc', '-static-libstdc++', '-I', (Join-Path $tp 'minhook\include'), '-I', (Join-Path $tp 'zlib'), '-I', (Join-Path $tp 'libdeflate')) +
    $repro + $cpp + $objs + @('-o', $dlo, '-lopengl32', '-lgdi32', '-luser32', '-lpsapi')
& $Gxx @args2
if ($LASTEXITCODE -ne 0) { throw "compiler error mxb_fixes ($LASTEXITCODE)" }
$ver = [regex]::Match((Get-Content -Raw (Join-Path $root 'src\common.h')), '#define MXB_FIXES_VERSION "([0-9.]+)"').Groups[1].Value
"MXB Runtime Fixes $ver -> $dlo"
if ($Install) {
    $plugins = Join-Path $Install 'plugins'
    if (-not (Test-Path -LiteralPath $plugins)) { throw "no plugins folder in $Install" }
    Copy-Item -LiteralPath $dlo -Destination (Join-Path $plugins 'mxb_fixes.dlo') -Force
    "installed into $plugins"
}
