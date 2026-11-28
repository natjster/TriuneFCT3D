$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src  = Join-Path $root 'src'

$clang = Get-Command 'i686-w64-mingw32-clang++.exe' -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
if (-not $clang) {
    $found = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW.UCRT*" -Recurse -Filter 'i686-w64-mingw32-clang++.exe' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($found) { $clang = $found.FullName }
}
if (-not $clang) {
    throw "i686-w64-mingw32-clang++.exe not found. Install MartinStorsjo.LLVM-MinGW.UCRT first."
}

$binDir = Split-Path -Parent $clang
Write-Host "Using compiler: $clang"

$windres = Join-Path $binDir 'i686-w64-mingw32-windres.exe'
if (-not (Test-Path $windres)) {
    throw "i686-w64-mingw32-windres.exe not found next to the compiler ($binDir)."
}

# Intermediate files (version resources). Never shipped.
$objDir = Join-Path $root 'obj'
New-Item -ItemType Directory -Force $objDir | Out-Null

Write-Host "Compiling version resources..."
& $windres -I "$src" -O coff "$src\version.rc" -o "$objDir\version_dll.res.o"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $windres -I "$src" -DFCT_RC_LOADER -O coff "$src\version.rc" -o "$objDir\version_loader.res.o"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

function Prepare-OutputFile([string]$path) {
    $prev = "$path.prev"
    if (Test-Path $prev) {
        try { Remove-Item -Force $prev -ErrorAction Stop } catch {}
    }
    if (Test-Path $path) {
        $locked = $false
        try {
            $fs = [System.IO.File]::Open($path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::None)
            $fs.Close()
        } catch {
            $locked = $true
        }
        if ($locked) {
            $target = $prev
            if (Test-Path $target) {
                $target = "$path.prev.$([DateTime]::Now.ToString('yyyyMMddHHmmss'))"
            }
            Write-Host "Output locked by running process; renaming existing file to $(Split-Path -Leaf $target)"
            Move-Item -Force $path $target
        }
    }
}

$commonFlags = @('-std=c++20', '-O2', '-Wall', '-Wextra', '-static', '-static-libgcc', '-static-libstdc++')

Prepare-OutputFile "$root\TriuneFCT3D.dll"
Write-Host "Building TriuneFCT3D.dll..."
& $clang @commonFlags -shared `
    "$src\dllmain.cpp" `
    "$src\client_build.cpp" `
    "$src\fct_config.cpp" `
    "$src\fct_physics.cpp" `
    "$src\fct_renderer.cpp" `
    "$src\fct_events.cpp" `
    "$src\fct_hooks.cpp" `
    "$objDir\version_dll.res.o" `
    -lgdi32 -luser32 -lkernel32 `
    -o "$root\TriuneFCT3D.dll"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Prepare-OutputFile "$root\TriuneFCT3DLoader.exe"
Write-Host "Building TriuneFCT3DLoader.exe..."
& $clang @commonFlags -mwindows -municode `
    "$src\loader.cpp" `
    "$src\client_build.cpp" `
    "$objDir\version_loader.res.o" `
    -lshell32 -luser32 -ladvapi32 -lkernel32 `
    -o "$root\TriuneFCT3DLoader.exe"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Building TriuneFCT3D_Tests.exe..."
& $clang @commonFlags `
    "$src\unit_tests.cpp" `
    "$src\client_build.cpp" `
    "$src\fct_config.cpp" `
    "$src\fct_physics.cpp" `
    "$src\fct_renderer.cpp" `
    "$src\fct_events.cpp" `
    -lgdi32 -luser32 -lkernel32 `
    -o "$root\TriuneFCT3D_Tests.exe"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Build succeeded: TriuneFCT3D.dll, TriuneFCT3DLoader.exe, TriuneFCT3D_Tests.exe"
