<#
.SYNOPSIS
    Builds, checks and packages TriuneFCT3D for release.

.DESCRIPTION
    The repository must sit at <Triune folder>\extra\TriuneFCT3D: the unit tests and the
    tested-client check read the real eqgame.exe / EQGraphicsDX9.dll two folders up.

    Everything goes to dist\ in the repository (git-ignored), which is wiped on every run:
        TriuneFCT3D-<ver>.zip   "unzip into your Triune folder" package
        SHA256SUMS.txt          hash of the zip
        RELEASE_NOTES.md        draft release notes (version, tested client build, checks)
        stage\                  exactly what went into the zip
        logs\                   build / test output (local only: contains paths)

    Steps: build.ps1 -> TriuneFCT3D_Tests.exe (0 failed) -> imports are system DLLs only ->
    __thiscall hooks end in the right "ret N" -> version resource matches version.h -> stage ->
    content scan -> privacy scan -> zip with forward-slash entry names -> re-read every entry.

    Content scan: refuses to package if a staged file mentions EverQuest Legends or a UI skin
    (TriuneFCT3D ships no art and no UI files).
    Privacy scan: refuses to package if a staged file, or a file git would commit in this
    repository, contains a user-profile path, the Windows user name, the global git e-mail, or an
    account or character name found in this install. The patterns are gathered at run time, so
    this script holds none of them.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File release\make_release.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File release\make_release.ps1 -SourceUrl https://github.com/<owner>/TriuneFCT3D

    The README in the zip then links to the source. That exact URL is exempt from the privacy
    scan, with a warning if it contains one of the protected names (for example a GitHub owner
    that is also an EverQuest account name).
#>
[CmdletBinding()]
param(
    # Link to the published source, printed in the README. Not guessed from the git remote on
    # purpose: the owner's name may be one the privacy scan protects.
    [string]$SourceUrl = ''
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0

$releaseDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo       = (Resolve-Path (Join-Path $releaseDir '..')).Path
$eqRoot     = (Resolve-Path (Join-Path $repo '..\..')).Path
$dist       = Join-Path $repo 'dist'
$stage      = Join-Path $dist 'stage'
$stageX     = Join-Path $stage 'extra\TriuneFCT3D'
$logDir     = Join-Path $dist 'logs'

$checks   = New-Object System.Collections.Generic.List[string]
$warnings = New-Object System.Collections.Generic.List[string]

function Step([string]$msg) {
    Write-Host ''
    Write-Host "==> $msg" -ForegroundColor Cyan
}

function Fail([string]$msg) {
    throw "RELEASE STOPPED: $msg"
}

function Warn([string]$msg) {
    $warnings.Add($msg)
    Write-Host "WARNING: $msg" -ForegroundColor Yellow
}

# Runs a native command, mirrors its output to logs\<Name>.log (and the console unless -Quiet).
function Invoke-Logged {
    param([string]$Name, [string]$Exe, [string[]]$Arguments = @(), [switch]$Quiet)
    $log = Join-Path $logDir "$Name.log"
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'   # PS 5.1 turns redirected native stderr into errors
    try {
        if ($Quiet) {
            & $Exe @Arguments 2>&1 | ForEach-Object { "$_" } | Set-Content -Encoding UTF8 $log
        } else {
            & $Exe @Arguments 2>&1 | ForEach-Object { "$_" } | Tee-Object -FilePath $log | Out-Host
        }
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prevEap
    }
    $out = @()
    if (Test-Path $log) { $out = @(Get-Content $log) }
    [pscustomobject]@{ ExitCode = $code; Output = $out }
}

function Find-LlvmTool([string]$name) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd) { return $cmd.Source }
    $found = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW.UCRT*" -Recurse -Filter $name -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($found) { return $found.FullName }
    Fail "$name not found (winget install MartinStorsjo.LLVM-MinGW.UCRT)"
}

function Get-RelPath([string]$base, [string]$full) {
    $full.Substring($base.TrimEnd('\').Length).TrimStart('\')
}

# Runs git and returns its trimmed stdout, or $null if git is missing or fails. PS 5.1 would turn
# git's stderr into a terminating error under $ErrorActionPreference = 'Stop', so relax it here.
function Invoke-GitQuiet([string[]]$Arguments) {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { return $null }
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $out = & git @Arguments 2>$null
        if ($LASTEXITCODE -ne 0) { return $null }
    } finally {
        $ErrorActionPreference = $prevEap
    }
    if ($null -eq $out) { return '' }
    (@($out) -join "`n").Trim()
}

function Get-Sha256([string]$path) {
    (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash
}

function Write-CrlfText([string]$dest, [string]$text) {
    $text = ($text -replace "`r`n", "`n") -replace "`n", "`r`n"
    [System.IO.File]::WriteAllText($dest, $text, (New-Object System.Text.UTF8Encoding $false))
}

# Fills {{KEY}} placeholders and writes CRLF text, UTF-8 without BOM.
function Write-Template([string]$template, [hashtable]$values, [string]$dest) {
    $t = [System.IO.File]::ReadAllText($template)
    foreach ($k in $values.Keys) { $t = $t.Replace("{{$k}}", [string]$values[$k]) }
    $left = [regex]::Match($t, '\{\{[A-Z_]+\}\}')
    if ($left.Success) { Fail "unfilled placeholder $($left.Value) in $template" }
    Write-CrlfText $dest $t
}

# Personal strings that must never appear in anything we publish. Gathered from this install at run
# time so the script itself holds none. They are never printed or logged, only counted.
function Get-PrivatePatterns {
    $set = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    if ($env:USERPROFILE) {
        [void]$set.Add($env:USERPROFILE)
        [void]$set.Add((Split-Path -Parent $env:USERPROFILE).TrimEnd('\') + '\')   # the profiles folder itself
    }
    if ($env:USERNAME) { [void]$set.Add($env:USERNAME) }
    $mail = Invoke-GitQuiet @('config', '--global', 'user.email')
    if ($mail) { [void]$set.Add($mail) }
    foreach ($f in Get-ChildItem -LiteralPath $eqRoot -Filter '*.ini' -File) {
        if ($f.Name -match '^UI_([^_]+)_[^_]+\.ini$') {
            [void]$set.Add($Matches[1])
        } elseif ($f.Name -match '^([^_]+)_characters\.ini$') {
            [void]$set.Add($Matches[1])                         # account name
            foreach ($line in [System.IO.File]::ReadAllLines($f.FullName)) {
                if ($line -match '^\s*Character\d+\s*=\s*(\S.*?)\s*$') { [void]$set.Add($Matches[1]) }
            }
        } elseif ($f.Name -match '^([^_]+)_[^_]+\.ini$') {
            [void]$set.Add($Matches[1])                         # <Char>_<server>.ini
        }
    }
    $logs = Join-Path $eqRoot 'Logs'
    if (Test-Path $logs) {
        foreach ($f in Get-ChildItem -LiteralPath $logs -Filter 'eqlog_*_*.txt' -File) {
            if ($f.Name -match '^eqlog_([^_]+)_') { [void]$set.Add($Matches[1]) }
        }
    }
    @($set | Where-Object { $_.Length -ge 3 })
}

# Scans every file (text and binary; ASCII/Latin-1 and UTF-16LE) for the patterns. Exact strings in
# $allow (the -SourceUrl) are blanked out first. Returns the list of hits; empty means clean.
function Find-Patterns([string[]]$files, [string[]]$patterns, [string[]]$allow = @()) {
    $latin1 = [System.Text.Encoding]::GetEncoding(28591)
    $hits = New-Object System.Collections.Generic.List[string]
    foreach ($p in $files) {
        $bytes = [System.IO.File]::ReadAllBytes($p)
        $a = $latin1.GetString($bytes)
        $u = [System.Text.Encoding]::Unicode.GetString($bytes)
        foreach ($ok in @($allow | Where-Object { $_ })) {
            $rx = [regex]::Escape($ok)
            $a = [regex]::Replace($a, $rx, '', 'IgnoreCase')
            $u = [regex]::Replace($u, $rx, '', 'IgnoreCase')
        }
        $n = 0
        foreach ($pat in $patterns) {
            if ($a.IndexOf($pat, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or
                $u.IndexOf($pat, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $n++ }
        }
        if ($n -gt 0) { $hits.Add("$p ($n pattern(s))") }
    }
    , $hits
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

# Zips $srcDir (entry names relative to it, forward slashes, sorted), then re-reads every entry.
function New-VerifiedZip([string]$srcDir, [string]$zipPath) {
    $srcDir = (Resolve-Path -LiteralPath $srcDir).Path.TrimEnd('\')
    $files = @(Get-ChildItem -LiteralPath $srcDir -Recurse -File | ForEach-Object {
        [pscustomobject]@{ Full = $_.FullName; Rel = ((Get-RelPath $srcDir $_.FullName) -replace '\\', '/') }
    } | Sort-Object Rel)
    $zip = [System.IO.Compression.ZipFile]::Open($zipPath, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in $files) {
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $zip, $f.Full, $f.Rel, [System.IO.Compression.CompressionLevel]::Optimal)
        }
    } finally {
        $zip.Dispose()
    }

    $byRel = @{}
    foreach ($f in $files) { $byRel[$f.Rel] = $f.Full }
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        if ($zip.Entries.Count -ne $files.Count) { Fail "$zipPath has $($zip.Entries.Count) entries, expected $($files.Count)" }
        foreach ($e in $zip.Entries) {
            if (-not $byRel.ContainsKey($e.FullName)) { Fail "$zipPath has unexpected entry $($e.FullName)" }
            $s = $e.Open()
            try { $h = ([BitConverter]::ToString($sha.ComputeHash($s))) -replace '-', '' } finally { $s.Dispose() }
            if ($h -ne (Get-Sha256 $byRel[$e.FullName])) { Fail "$zipPath entry $($e.FullName) does not match the staged file" }
        }
    } finally {
        $zip.Dispose()
        $sha.Dispose()
    }
    $files.Count
}

# ---------------------------------------------------------------------------------------------
Step "Preparing $dist"
if (-not (Test-Path -LiteralPath (Join-Path $eqRoot 'eqgame.exe'))) {
    Fail "no eqgame.exe at $eqRoot. Put this repository at <Triune folder>\extra\TriuneFCT3D."
}
if (Test-Path $dist) {
    if (-not $dist.StartsWith($repo, [StringComparison]::OrdinalIgnoreCase) -or (Split-Path -Leaf $dist) -ne 'dist') {
        Fail "unexpected dist path $dist"
    }
    Remove-Item -LiteralPath $dist -Recurse -Force
}
New-Item -ItemType Directory -Force $stageX, $logDir | Out-Null

$isGitRepo = Test-Path -LiteralPath (Join-Path $repo '.git')
if ($SourceUrl -and $SourceUrl -notmatch '^https://\S+$') { Fail "-SourceUrl must be an https:// URL" }

# ---------------------------------------------------------------------------------------------
Step 'Version'
$verH = [System.IO.File]::ReadAllText((Join-Path $repo 'src\version.h'))
$m = [regex]::Match($verH, '#define\s+TRIUNEFCT3D_VERSION\s+"(\d+)\.(\d+)\.(\d+)"')
if (-not $m.Success) { Fail 'TRIUNEFCT3D_VERSION "x.y.z" not found in src\version.h' }
$version = '{0}.{1}.{2}' -f $m.Groups[1].Value, $m.Groups[2].Value, $m.Groups[3].Value
$parts = [ordered]@{ MAJOR = $m.Groups[1].Value; MINOR = $m.Groups[2].Value; PATCH = $m.Groups[3].Value }
foreach ($k in $parts.Keys) {
    if ($verH -notmatch "#define\s+TRIUNEFCT3D_VERSION_$k\s+$($parts[$k])\b") { Fail "TRIUNEFCT3D_VERSION_$k in version.h does not match $version" }
}
if ($verH -notmatch ('#define\s+TRIUNEFCT3D_VERSION_W\s+L"' + [regex]::Escape($version) + '"')) { Fail "TRIUNEFCT3D_VERSION_W in version.h does not match $version" }
Write-Host "TriuneFCT3D $version"

Step 'Build'
$r = Invoke-Logged 'build' "$PSHOME\powershell.exe" @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $repo 'build.ps1'))
if ($r.ExitCode -ne 0) { Fail "build.ps1 failed (exit $($r.ExitCode)); see dist\logs\build.log" }
$checks.Add('build.ps1 succeeded (LLVM-MinGW i686, static)')

Step 'Unit tests'
$r = Invoke-Logged 'tests' (Join-Path $repo 'TriuneFCT3D_Tests.exe')
$tm = [regex]::Match(($r.Output -join "`n"), 'TriuneFCT3D_Tests: (\d+) passed, (\d+) failed')
if ($r.ExitCode -ne 0 -or -not $tm.Success -or $tm.Groups[2].Value -ne '0') { Fail 'unit tests failed; see dist\logs\tests.log' }
$checks.Add("TriuneFCT3D_Tests: $($tm.Groups[1].Value) passed, 0 failed")

Step 'Imports and __thiscall stack cleanup'
$objdump = Find-LlvmTool 'llvm-objdump.exe'
$systemDll = '^(?i:(KERNEL32|USER32|GDI32|SHELL32|ADVAPI32)\.dll|api-ms-win-crt-[a-z0-9-]+\.dll)$'
foreach ($bin in 'TriuneFCT3D.dll', 'TriuneFCT3DLoader.exe') {
    $r = Invoke-Logged "imports_$bin" $objdump @('-p', (Join-Path $repo $bin)) -Quiet
    if ($r.ExitCode -ne 0) { Fail "llvm-objdump -p $bin failed" }
    if (-not ($r.Output -match 'file format coff-i386')) { Fail "$bin is not coff-i386" }
    $dlls = @($r.Output | ForEach-Object { if ($_ -cmatch '^\s*DLL Name:\s*(\S+)') { $Matches[1] } })
    $bad = @($dlls | Where-Object { $_ -notmatch $systemDll })
    if ($dlls.Count -eq 0) { Fail "no imports parsed from $bin" }
    if ($bad.Count -gt 0) { Fail "$bin imports non-system DLLs: $($bad -join ', ')" }
    $named = @($dlls | Where-Object { $_ -notmatch '^api-ms-win-crt-' })
    $checks.Add("$bin`: coff-i386, imports $($named -join ', ') + $($dlls.Count - $named.Count) UCRT api-ms-win-crt-* DLLs")
}

$disasm = & $objdump -d --demangle (Join-Path $repo 'TriuneFCT3D.dll')
if ($LASTEXITCODE -ne 0) { Fail 'llvm-objdump -d failed' }
$expectRet = [ordered]@{ 'Hook_Render3DTextObjects(' = '0x8'; 'Hook_ReportSuccessfulHit(' = '0xc'; 'Hook_DspChat(' = '0x10' }
$rets = @{}
foreach ($k in $expectRet.Keys) { $rets[$k] = New-Object System.Collections.Generic.List[string] }
$current = $null
foreach ($line in $disasm) {
    $fm = [regex]::Match($line, '^[0-9a-f]+ <(.+)>:\s*$')
    if ($fm.Success) {
        $current = $null
        foreach ($k in $expectRet.Keys) { if ($fm.Groups[1].Value.Contains("::$k")) { $current = $k } }
        continue
    }
    if ($current) {
        $rm = [regex]::Match($line, '\tret[lw]?(?:\s+\$(0x[0-9a-f]+))?\s*$')
        if ($rm.Success) { $rets[$current].Add($rm.Groups[1].Value) }
    }
}
foreach ($k in $expectRet.Keys) {
    $found = @($rets[$k])
    if ($found.Count -eq 0) { Fail "no ret found in $k...) - did the symbol name change?" }
    $wrong = @($found | Where-Object { $_ -ne $expectRet[$k] })
    if ($wrong.Count -gt 0) { Fail "$k...) returns with 'ret $($wrong -join ', ')', expected ret `$$($expectRet[$k]) (__thiscall stack cleanup)" }
}
$checks.Add('__thiscall hooks clean up the stack: Render3DTextObjects ret $0x8, ReportSuccessfulHit ret $0xc, dsp_chat ret $0x10')

foreach ($bin in 'TriuneFCT3D.dll', 'TriuneFCT3DLoader.exe') {
    $vi = (Get-Item -LiteralPath (Join-Path $repo $bin)).VersionInfo
    if ($vi.ProductVersion -ne $version -or $vi.FileVersion -ne $version) { Fail "$bin version resource is '$($vi.FileVersion)', expected $version" }
}
$checks.Add("Version resources: $version")

Step 'Tested client build'
$cb = [System.IO.File]::ReadAllText((Join-Path $repo 'src\client_build.cpp'))
$tested = @{}
foreach ($arr in 'kTestedEqGame', 'kTestedEqGfx') {
    $am = [regex]::Match($cb, [regex]::Escape($arr) + '\[\]\s*=\s*\{(.*?)\};', 'Singleline')
    $tested[$arr] = @([regex]::Matches($am.Groups[1].Value, '"([0-9A-Fa-f]{64})"') | ForEach-Object { $_.Groups[1].Value.ToUpperInvariant() })
    if ($tested[$arr].Count -eq 0) { Fail "no hashes parsed from $arr in client_build.cpp" }
}
$liveEq  = Get-Sha256 (Join-Path $eqRoot 'eqgame.exe')
$liveGfx = Get-Sha256 (Join-Path $eqRoot 'EQGraphicsDX9.dll')
$liveDin = Get-Sha256 (Join-Path $eqRoot 'dinput8.dll')
if ($tested['kTestedEqGame'] -notcontains $liveEq -or $tested['kTestedEqGfx'] -notcontains $liveGfx) {
    Warn "this install's eqgame.exe / EQGraphicsDX9.dll is not in client_build.cpp's tested list, so the FCT you package will be OFF here"
}
$lines = New-Object System.Collections.Generic.List[string]
foreach ($h in $tested['kTestedEqGame']) { $lines.Add("  eqgame.exe          SHA-256 $h") }
foreach ($h in $tested['kTestedEqGfx'])  { $lines.Add("  EQGraphicsDX9.dll   SHA-256 $h") }
$lines.Add("  dinput8.dll         SHA-256 $liveDin")
$lines.Add('')
$lines.Add('TriuneFCT3D only runs when eqgame.exe and EQGraphicsDX9.dll match these. The')
$lines.Add("dinput8.dll value is Triune's client add-on at release time; it is logged but")
$lines.Add('not checked, because TriuneFCT3D does not depend on its internals.')
$testedClientText = $lines -join "`r`n"
Write-Host $testedClientText

# ---------------------------------------------------------------------------------------------
Step 'Staging'
$bat = Join-Path $repo 'launcher\Play_Triune_FCT.bat'
$batText = [System.IO.File]::ReadAllText($bat)
if (-not $batText.Contains('"%~dp0extra\TriuneFCT3D\TriuneFCT3DLoader.exe"') -or
    -not $batText.Contains('"%~dp0nmspatcher.exe"') -or
    $batText -match '[A-Za-z]:\\') {
    Fail 'launcher\Play_Triune_FCT.bat is not the portable launcher (expected %~dp0 paths only)'
}
$liveBat = Join-Path $eqRoot 'Play_Triune_FCT.bat'
if ((Test-Path -LiteralPath $liveBat) -and
    (([System.IO.File]::ReadAllText($liveBat) -replace "`r`n", "`n") -ne ($batText -replace "`r`n", "`n"))) {
    Warn 'the Play_Triune_FCT.bat in your Triune folder differs from launcher\Play_Triune_FCT.bat (the release ships the launcher\ copy)'
}
Write-CrlfText (Join-Path $stage 'Play_Triune_FCT.bat') $batText
Copy-Item -LiteralPath (Join-Path $repo 'TriuneFCT3D.dll'), (Join-Path $repo 'TriuneFCT3DLoader.exe') -Destination $stageX

$sourceLine = ''
if ($SourceUrl) { $sourceLine = "Source code and build instructions: $SourceUrl`n" }
Write-Template (Join-Path $releaseDir 'README.template.txt') @{ VERSION = $version; TESTED_CLIENT = $testedClientText; SOURCE_LINE = $sourceLine } (Join-Path $stageX 'README.txt')

$license = Join-Path $repo 'LICENSE.txt'
if (-not (Test-Path -LiteralPath $license)) { Fail 'LICENSE.txt is missing (TriuneFCT3D is MIT-licensed; restore it)' }
$licText = [System.IO.File]::ReadAllText($license)
if ($licText -notmatch '^MIT License') { Fail 'LICENSE.txt is not the MIT license text' }
Write-CrlfText (Join-Path $stageX 'LICENSE.txt') $licText
$checks.Add('LICENSE.txt: MIT')

$sums = foreach ($f in Get-ChildItem -LiteralPath $stage -Recurse -File | Sort-Object FullName) {
    '{0}  {1}' -f (Get-Sha256 $f.FullName).ToLowerInvariant(), ((Get-RelPath $stage $f.FullName) -replace '\\', '/')
}
[System.IO.File]::WriteAllText((Join-Path $stageX 'SHA256SUMS.txt'), (($sums -join "`r`n") + "`r`n"), (New-Object System.Text.UTF8Encoding $false))
Get-ChildItem -LiteralPath $stage -Recurse -File | ForEach-Object { '  ' + (Get-RelPath $stage $_.FullName) } | Out-Host

# ---------------------------------------------------------------------------------------------
$stagedFiles = @(Get-ChildItem -LiteralPath $stage -Recurse -File | ForEach-Object { $_.FullName })

Step 'Content scan (no EverQuest Legends or UI skin material)'
$foreign = @('Legends', 'legends_rof2', 'default_modern', 'uifiles', 'EQUI_')
$hits = Find-Patterns $stagedFiles $foreign
if ($hits.Count -gt 0) {
    $hits | ForEach-Object { Write-Host "  UI/Legends reference in: $_" -ForegroundColor Red }
    Fail "$($hits.Count) staged file(s) mention EverQuest Legends or a UI skin. Nothing was packaged."
}
$checks.Add("Content scan: no EverQuest Legends or UI skin reference in any staged file ($($stagedFiles.Count) files)")
Write-Host '  clean'

Step 'Privacy scan (staged files and every file tracked by git)'
$patterns = Get-PrivatePatterns
$allow = @()
if ($SourceUrl) {
    $allow = @($SourceUrl)
    if (@($patterns | Where-Object { $SourceUrl.IndexOf($_, [StringComparison]::OrdinalIgnoreCase) -ge 0 }).Count -gt 0) {
        Warn '-SourceUrl contains a name the privacy scan protects (an account or character name, or your user name). The README in the zip will show it.'
    }
}
$scanFiles = New-Object System.Collections.Generic.List[string]
foreach ($f in $stagedFiles) { $scanFiles.Add($f) }
$trackedCount = 0
if ($isGitRepo) {
    # Tracked files plus untracked ones that are not ignored: everything a commit could pick up.
    $list = Invoke-GitQuiet @('-C', $repo, 'ls-files', '--cached', '--others', '--exclude-standard')
    if ($null -eq $list) { Fail 'git ls-files failed' }
    foreach ($t in @($list -split "`n" | Where-Object { $_ })) {
        $p = Join-Path $repo ($t -replace '/', '\')
        if (Test-Path -LiteralPath $p -PathType Leaf) { $scanFiles.Add($p); $trackedCount++ }
    }
} else {
    Warn 'not a git checkout; only the staged files were privacy-scanned'
}
$hits = Find-Patterns $scanFiles.ToArray() $patterns $allow
if ($hits.Count -gt 0) {
    $hits | ForEach-Object { Write-Host "  private data in: $_" -ForegroundColor Red }
    Fail "$($hits.Count) file(s) contain a personal path or name. Nothing was packaged."
}
$scanned = "$($stagedFiles.Count) staged + $trackedCount repository files, $($patterns.Count) patterns"
$checks.Add("Privacy scan: no personal path or name ($scanned)")
Write-Host "  clean ($scanned)"

# ---------------------------------------------------------------------------------------------
Step 'Packaging'
$zipName = "TriuneFCT3D-$version.zip"
$zip = Join-Path $dist $zipName
$n = New-VerifiedZip $stage $zip
$zipSha = (Get-Sha256 $zip).ToLowerInvariant()
[System.IO.File]::WriteAllText((Join-Path $dist 'SHA256SUMS.txt'), "$zipSha  $zipName`r`n", (New-Object System.Text.UTF8Encoding $false))
$checks.Add('Every zip entry re-read and matched against the staged file')

# Draft release notes (meant to be postable; the privacy scan covers them too).
$notes = New-Object System.Collections.Generic.List[string]
$notes.Add("# TriuneFCT3D $version (preview)")
$notes.Add('')
$notes.Add('3D floating combat text for the Project Triune RoF2 client. Unzip into your Triune folder and start the game with `Play_Triune_FCT.bat`; see `extra\TriuneFCT3D\README.txt`.')
$notes.Add('')
$notes.Add("- ``$zipName``: $n files, SHA-256 ``$zipSha``")
$notes.Add('')
$notes.Add('## Tested client build')
$notes.Add('')
$notes.Add('```')
foreach ($l in $testedClientText -split "`r`n") { $notes.Add($l) }
$notes.Add('```')
$notes.Add('')
$notes.Add('## Checks run for this build')
$notes.Add('')
foreach ($c in $checks) { $notes.Add("- $c") }
$notesPath = Join-Path $dist 'RELEASE_NOTES.md'
[System.IO.File]::WriteAllText($notesPath, (($notes -join "`r`n") + "`r`n"), (New-Object System.Text.UTF8Encoding $false))
$hits = Find-Patterns @($notesPath, (Join-Path $dist 'SHA256SUMS.txt')) $patterns $allow
if ($hits.Count -gt 0) { Fail 'RELEASE_NOTES.md / SHA256SUMS.txt contain a personal path or name' }

# ---------------------------------------------------------------------------------------------
Step 'Done'
Write-Host ("  {0,-28} {1,4} files  {2:N1} MB" -f $zipName, $n, ((Get-Item -LiteralPath $zip).Length / 1MB))
Write-Host "  Output: $dist"
Write-Host ''
Write-Host 'Checks passed:' -ForegroundColor Green
$checks | ForEach-Object { Write-Host "  - $_" }
if ($warnings.Count -gt 0) {
    Write-Host ''
    Write-Host 'Warnings:' -ForegroundColor Yellow
    $warnings | ForEach-Object { Write-Host "  - $_" }
}
Write-Host ''
Write-Host 'Before posting a release:' -ForegroundColor Yellow
Write-Host '  - check this build in game (loader.log, triune_fct3d.log, /fct status, /fct test)'
Write-Host '  - clean-install test of the zip on a fresh Triune folder'
Write-Host '  - Project Triune staff OK for the injector'
