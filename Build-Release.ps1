<#
.SYNOPSIS
    Builds the Arp Attack firmware for the M-VAVE FM-1 and puts it in Releases\.
.DESCRIPTION
    Uses the project's own tools, in this order:
      1. arp-attack\tests\host\build.cmd - the host tests (MSVC); any failure stops the release.
      2. arp-attack\port\fm1\emu-run.ps1 - builds the firmware with the bundled pi32v2 LLVM
         toolchain (build-kit-llvm.ps1, into build\fm1-arp-attack-p1), then boots it in the
         fm1-emu emulator and checks the boot record. A failed boot check stops the release.
    Releases\App then holds ARP_ATTACK_<version>.fwsc and the user guide (PDF).
    Nothing is flashed to a device.
.PARAMETER Package
    Also make a ZIP of the firmware and guide in Releases\Portable.
.PARAMETER KeepArchives
    Keep only this many old releases in Releases\Archive (0 = keep all, the default).
.EXAMPLE
    .\Build-Release.ps1 -Package
#>
[CmdletBinding()]
param([switch]$Package, [ValidateRange(0, 100)][int]$KeepArchives = 0)

$ErrorActionPreference = 'Stop'
$Root          = $PSScriptRoot
$ProjectName   = 'ArpAttack'
$TargetArch    = 'FM-1-firmware'
$BuildSystem   = 'build-kit-llvm.ps1 via emu-run.ps1 (pi32v2 LLVM 23.1.6 in toolchain\), boot check in fm1-emu; host tests via tests\host\build.cmd (MSVC)'
$Version       = ([regex]::Match((Get-Content (Join-Path $Root 'arp-attack\port\fm1\aa_version.h') -Raw), '(?m)^#define AA_VERSION "(\d+\.\d+\.\d+)"')).Groups[1].Value
$Firmware      = "ARP_ATTACK_$Version.fwsc"
$ExpectedFiles = @($Firmware, 'Arp-Attack-User-Guide.pdf')
$MainOutputs   = @($Firmware)
$MakePortable  = $true

function Invoke-ProjectBuild {
    Write-Step 'Running the host tests (arp-attack\tests\host\build.cmd)'
    Invoke-Tool -FilePath "$env:ComSpec" -What 'Host tests' -Arguments @('/c', "`"$(Join-Path $Root 'arp-attack\tests\host\build.cmd')`"")
    Write-Step "Building firmware $Version and running the emulator boot check (emu-run.ps1)"
    Invoke-Tool -FilePath (Join-Path $PSHOME 'powershell.exe') -What 'Firmware build + boot check' -Arguments @('-NoProfile', '-ExecutionPolicy', 'Bypass',
        '-File', (Join-Path $Root 'arp-attack\port\fm1\emu-run.ps1'))
    $fw = Join-Path $Root "build\fm1-arp-attack-p1\generated\$Firmware"
    if (-not (Test-Path $fw)) { throw "The firmware file was not produced: $fw" }
    Copy-Item $fw $StageApp
    Copy-Item (Join-Path $Root 'docs\guide\Arp-Attack-User-Guide.pdf') $StageApp
}

# ============================================================================
#  Shared release plumbing (the same in every project's Build-Release.ps1).
#  Everything below works only inside this project's own folder.
# ============================================================================
$Releases     = Join-Path $Root 'Releases'
$AppDir       = Join-Path $Releases 'App'
$InstallerDir = Join-Path $Releases 'Installer'
$PortableDir  = Join-Path $Releases 'Portable'
$ArchiveDir   = Join-Path $Releases 'Archive'
$ReportFile   = Join-Path $Releases 'Build-Report.txt'
$Staging      = Join-Path $Releases '.staging'
$StageApp     = Join-Path $Staging 'App'
$StageInst    = Join-Path $Staging 'Installer'
$Started      = Get-Date
$script:Notes = New-Object System.Collections.Generic.List[string]

function Write-Step([string]$Text) { Write-Host "[$ProjectName] $Text" -ForegroundColor Cyan }
function Add-Note([string]$Text)   { $script:Notes.Add($Text); Write-Host "  - $Text" }

# Runs a native program; stops the build if it fails.
function Invoke-Tool {
    param([Parameter(Mandatory)][string]$FilePath, [string[]]$Arguments = @(), [string]$What = $FilePath)
    $eap = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { & $FilePath @Arguments 2>&1 | ForEach-Object { "$_" } | Write-Host; $code = $LASTEXITCODE }
    finally { $ErrorActionPreference = $eap }
    if ($code -ne 0) { throw "$What failed (exit code $code)." }
}

# Newest Visual Studio with the C++ x64 tools.
function Get-VsPath {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { throw 'Visual Studio is not installed (vswhere.exe not found).' }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Visual Studio with "Desktop development with C++" was not found.' }
    return $vs
}

# Runs a cmd.exe command line inside the Visual Studio x64 developer environment
# (MSVC, CMake and Ninja from Visual Studio on PATH).
function Invoke-InVsShell {
    param([Parameter(Mandatory)][string]$CommandLine, [string]$What = 'Build')
    $vs = Get-VsPath
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $paths = @("${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer",
               "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin",
               "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja") -join ';'
    if (-not $env:VCPKG_ROOT -and (Test-Path "$vs\VC\vcpkg")) { $env:VCPKG_ROOT = "$vs\VC\vcpkg" }
    # The commands go through a temporary .cmd file so that quoting works the same in
    # Windows PowerShell 5.1 and PowerShell 7.
    $cmdFile = Join-Path $env:TEMP ("build-release-" + [guid]::NewGuid().ToString('N') + '.cmd')
    $body = "@echo off`r`nset `"PATH=$paths;%PATH%`"`r`ncall `"$vcvars`" >nul || exit /b 1`r`n$CommandLine`r`nexit /b %ERRORLEVEL%`r`n"
    [IO.File]::WriteAllText($cmdFile, $body, (New-Object Text.UTF8Encoding $false))
    try { Invoke-Tool -FilePath $env:ComSpec -Arguments @('/d', '/c', $cmdFile) -What $What }
    finally { Remove-Item $cmdFile -ErrorAction SilentlyContinue }
}

# Copies the Visual C++ runtime DLLs that the staged programs import (vcruntime140.dll,
# msvcp140.dll, ...) next to them, from Visual Studio's redistributable folder. This
# "app-local" copy lets the program run on a PC without the VC++ Redistributable.
function Add-VcRuntime([string]$Dir = $StageApp) {
    $vs = Get-VsPath
    $dumpbin = Get-ChildItem (Join-Path $vs 'VC\Tools\MSVC') -Recurse -Filter dumpbin.exe |
        Where-Object FullName -like '*\bin\Hostx64\x64\*' | Sort-Object FullName -Descending | Select-Object -First 1
    $crt = Get-ChildItem (Join-Path $vs 'VC\Redist\MSVC') -Directory | Where-Object Name -match '^\d' |
        Sort-Object { [version]$_.Name } -Descending | ForEach-Object {
            Get-ChildItem (Join-Path $_.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue
        } | Select-Object -First 1
    if (-not $dumpbin -or -not $crt) { throw 'Visual C++ redistributable files were not found in Visual Studio.' }
    $wanted = @{}
    Get-ChildItem $Dir -Recurse -File -Include *.exe, *.dll | ForEach-Object {
        foreach ($l in (& $dumpbin.FullName /nologo /dependents $_.FullName)) {
            if ($l -match '^\s+((vcruntime|msvcp|concrt|vccorlib|vcomp)\S*\.dll)\s*$') { $wanted[$Matches[1].ToLower()] = $true }
        }
    }
    foreach ($dll in $wanted.Keys) {
        $src = Join-Path $crt.FullName $dll
        if (-not (Test-Path $src)) { $src = Get-ChildItem (Split-Path $crt.FullName) -Recurse -Filter $dll | Select-Object -First 1 -Expand FullName }
        if (-not $src) { throw "Visual C++ runtime file $dll was not found." }
        Copy-Item $src $Dir -Force
    }
    if ($wanted.Count) { Add-Note "Visual C++ runtime copied next to the program ($((($wanted.Keys | Sort-Object) -join ', ')), from $($crt.FullName))." }
}

# A CMake build folder made before the project was moved (for example from E:) still
# points at the old location and refuses to configure. Only CMake's own settings files
# (CMakeCache.txt and CMakeFiles\) are removed so it can be configured again here;
# compiled programs in the folder are left alone.
function Reset-StaleCMakeCache([string]$BuildDir) {
    if (-not (Test-Path $BuildDir)) { return }
    # Every CMakeCache.txt in the folder, including the nested ones JUCE makes for juceaide.
    $caches = @(Get-ChildItem $BuildDir -Recurse -Filter CMakeCache.txt -File -ErrorAction SilentlyContinue)
    foreach ($cache in $caches) {
        $line = Select-String -Path $cache.FullName -Pattern '^CMAKE_CACHEFILE_DIR:INTERNAL=(.*)$' | Select-Object -First 1
        if (-not $line) { continue }
        $was = $line.Matches[0].Groups[1].Value.Replace('/', '\').TrimEnd('\')
        if ($was -ieq $cache.DirectoryName.TrimEnd('\')) { continue }
        Add-Note "CMake cache $($cache.FullName) was created in $was (before the project moved); it was reset."
        Remove-Item $cache.FullName -Force
        $files = Join-Path $cache.DirectoryName 'CMakeFiles'
        if (Test-Path $files) { Remove-Item $files -Recurse -Force }
    }
}
# Machine type from the PE header: x64, x86, ARM64 or $null when not a Windows executable.
function Get-PeArch([string]$Path) {
    try {
        $fs = [IO.File]::OpenRead($Path)
        try {
            $br = New-Object IO.BinaryReader $fs
            if ($br.ReadUInt16() -ne 0x5A4D) { return $null }
            $fs.Position = 0x3C; $fs.Position = $br.ReadInt32()
            if ($br.ReadUInt32() -ne 0x00004550) { return $null }
            switch ($br.ReadUInt16()) { 0x8664 { 'x64' } 0x014C { 'x86' } 0xAA64 { 'ARM64' } default { 'other' } }
        } finally { $fs.Dispose() }
    } catch { $null }
}

# Checks that every expected file exists in the staged release and that executables are x64.
function Test-Staged {
    param([string[]]$Files, [string]$Base = $StageApp)
    foreach ($f in $Files) {
        $p = Join-Path $Base $f
        if (-not (Test-Path $p)) { throw "Expected output is missing: $f" }
        if ($p -match '\.(exe|dll)$' -and (Get-Item $p) -is [IO.FileInfo]) {
            $arch = Get-PeArch $p
            if ($arch -ne $TargetArch) { throw "$f is not a valid $TargetArch Windows executable (found: $arch)." }
        }
    }
}

# Moves the current contents of a release folder into Releases\Archive\<label>.
function Move-ToArchive([string]$Dir, [string]$Label) {
    if (-not (Test-Path $Dir)) { return }
    $items = @(Get-ChildItem -LiteralPath $Dir -Force)
    if ($items.Count -eq 0) { return }
    $dest = Join-Path $ArchiveDir $Label
    New-Item -ItemType Directory -Force $dest | Out-Null
    foreach ($i in $items) { Move-Item -LiteralPath $i.FullName -Destination $dest -Force }
}

# Only after a fully successful build: the staged files replace the current release,
# and the previous release is kept in Releases\Archive.
function Publish-Staged {
    $stamp = Get-Date -Format 'yyyy-MM-dd_HHmmss'
    $prev = 'previous'
    if (Test-Path $ReportFile) {
        $m = Select-String -Path $ReportFile -Pattern '^Version\s*:\s*(\S+)' | Select-Object -First 1
        if ($m) { $prev = $m.Matches[0].Groups[1].Value -replace '[^\w\.\-]', '_' }
    }
    $label = "$prev`_$stamp"
    Move-ToArchive $AppDir (Join-Path $label 'App')
    New-Item -ItemType Directory -Force $AppDir | Out-Null
    Get-ChildItem -LiteralPath $StageApp -Force | Move-Item -Destination $AppDir -Force
    # Files the program itself creates next to the .exe (settings, user documents) are
    # carried over from the previous release so running from Releases\App keeps them.
    $UserFiles = Get-Variable -Name KeepUserFiles -ValueOnly -ErrorAction SilentlyContinue
    foreach ($u in @($UserFiles)) {
        if (-not $u) { continue }
        $old = Join-Path (Join-Path (Join-Path $ArchiveDir $label) 'App') $u
        $new = Join-Path $AppDir $u
        if ((Test-Path $old) -and -not (Test-Path $new)) {
            Copy-Item $old $new -Recurse -Force
            Add-Note "Kept $u from the previous release."
        }
    }
    if ((Test-Path $StageInst) -and @(Get-ChildItem $StageInst).Count) {
        Move-ToArchive $InstallerDir (Join-Path $label 'Installer')
        New-Item -ItemType Directory -Force $InstallerDir | Out-Null
        Get-ChildItem -LiteralPath $StageInst -Force | Move-Item -Destination $InstallerDir -Force
    }
    if ($KeepArchives -gt 0 -and (Test-Path $ArchiveDir)) {
        Get-ChildItem $ArchiveDir -Directory | Sort-Object Name -Descending |
            Select-Object -Skip $KeepArchives | ForEach-Object {
                Write-Host "  Removing old archive $($_.Name) (-KeepArchives $KeepArchives)"
                Remove-Item -LiteralPath $_.FullName -Recurse -Force
            }
    }
}

function New-PortableZip {
    $zip = Join-Path $PortableDir "$ProjectName-$Version-$TargetArch-portable.zip"
    New-Item -ItemType Directory -Force $PortableDir | Out-Null
    $old = @(Get-ChildItem $PortableDir -Filter '*.zip' -ErrorAction SilentlyContinue)
    $tmp = Join-Path $Staging 'portable.zip'
    Compress-Archive -Path (Join-Path $AppDir '*') -DestinationPath $tmp -CompressionLevel Optimal -Force
    if ($old.Count) {
        $dest = Join-Path $ArchiveDir ("portable_" + (Get-Date -Format 'yyyy-MM-dd_HHmmss'))
        New-Item -ItemType Directory -Force $dest | Out-Null
        $old | Move-Item -Destination $dest -Force
    }
    Move-Item $tmp $zip -Force
    return $zip
}

function Write-Report([string]$Status, [string]$ErrorText) {
    New-Item -ItemType Directory -Force $Releases | Out-Null
    if ($Status -ne 'SUCCEEDED') {
        $prevText = if (Test-Path $ReportFile) { Get-Content $ReportFile -Raw } else { "(no successful build yet)`r`n" }
        $prevText = ($prevText -split "`r?`n" | Where-Object { $_ -notmatch '^!!' }) -join "`r`n"
        $head = "!! LAST BUILD ATTEMPT FAILED  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')`r`n!! $ErrorText`r`n!! The release below is the last successful one and was left unchanged.`r`n`r`n"
        Set-Content -Path $ReportFile -Value ($head + $prevText) -Encoding UTF8
        return
    }
    $lines = @(
        "Build report - $ProjectName"
        "==========================================================="
        "Result         : SUCCEEDED"
        "Version        : $Version"
        "Built          : $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') (took $([int]((Get-Date) - $Started).TotalSeconds) s)"
        "Configuration  : Release"
        "Architecture   : $TargetArch"
        "Build system   : $BuildSystem"
        "Computer       : $env:COMPUTERNAME"
        "Project root   : $Root"
        ""
        "Files in Releases\App"
        "-----------------------------------------------------------"
    )
    Get-ChildItem $AppDir -Recurse -File | Sort-Object FullName | ForEach-Object {
        $rel = $_.FullName.Substring($AppDir.Length + 1)
        $arch = if ($_.Extension -in '.exe', '.dll', '.vst3') { Get-PeArch $_.FullName } else { $null }
        $lines += ('{0,-60} {1,12:N0} bytes{2}' -f $rel, $_.Length, $(if ($arch) { "  [$arch]" } else { '' }))
    }
    $lines += ''
    $lines += 'Main outputs'
    $lines += '-----------------------------------------------------------'
    foreach ($m in $MainOutputs) {
        $p = Join-Path $AppDir $m
        if (Test-Path $p -PathType Leaf) {
            $lines += "$p"
            $lines += "    SHA-256 $((Get-FileHash $p -Algorithm SHA256).Hash)"
        } else { $lines += "$p" }
    }
    foreach ($d in @($InstallerDir, $PortableDir)) {
        if (Test-Path $d) {
            Get-ChildItem $d -File -Recurse -Include *.msi, *.msix, *.zip, *.exe | ForEach-Object {
                $lines += "$($_.FullName)"
                $lines += "    SHA-256 $((Get-FileHash $_.FullName -Algorithm SHA256).Hash)"
            }
        }
    }
    if ($script:Notes.Count) { $lines += ''; $lines += 'Notes'; $lines += '-----------------------------------------------------------'; $lines += ($script:Notes | ForEach-Object { "- $_" }) }
    Set-Content -Path $ReportFile -Value $lines -Encoding UTF8
}

function Show-Result {
    Write-Host ''
    Write-Host "[$ProjectName] Release $Version built successfully." -ForegroundColor Green
    foreach ($m in $MainOutputs) { Write-Host "  App       : $(Join-Path $AppDir $m)" }
    if (Test-Path $InstallerDir) { Get-ChildItem $InstallerDir -File -Recurse -Include *.msi, *.msix, *.exe | ForEach-Object { Write-Host "  Installer : $($_.FullName)" } }
    if (Test-Path $PortableDir)  { Get-ChildItem $PortableDir -File -Filter *.zip | ForEach-Object { Write-Host "  Portable  : $($_.FullName)" } }
    Write-Host "  Report    : $ReportFile"
}

# Runs the project-specific build (Invoke-ProjectBuild, defined above this block)
# and publishes the result. On any failure the existing release is left as it was.
function Start-Release {
    Write-Step "Project root: $Root"
    foreach ($d in $AppDir, $InstallerDir, $PortableDir, $ArchiveDir) { New-Item -ItemType Directory -Force $d | Out-Null }
    if (Test-Path $Staging) { Remove-Item $Staging -Recurse -Force }
    New-Item -ItemType Directory -Force $StageApp, $StageInst | Out-Null
    try {
        Invoke-ProjectBuild
        Write-Step 'Verifying the staged release'
        Test-Staged -Files $ExpectedFiles
        Write-Step 'Publishing to Releases\App'
        Publish-Staged
        if ($Package -and $MakePortable) {
            Write-Step 'Creating the portable ZIP'
            $z = New-PortableZip
            Add-Note "Portable package: $z"
        }
        Write-Report 'SUCCEEDED'
        Show-Result
        $code = 0
    } catch {
        Write-Host ''
        Write-Host "[$ProjectName] BUILD FAILED: $($_.Exception.Message)" -ForegroundColor Red
        Write-Host "[$ProjectName] The last successful release in $AppDir was not changed." -ForegroundColor Yellow
        Write-Report 'FAILED' $_.Exception.Message
        $code = 1
    } finally {
        if (Test-Path $Staging) { Remove-Item $Staging -Recurse -Force -ErrorAction SilentlyContinue }
    }
    exit $code
}

Start-Release

