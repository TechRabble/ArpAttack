# SPDX-License-Identifier: GPL-3.0-only
# Build the FM-1 port, boot it headless in fm1-emu, and check the boot record
# (aa_boot_check: math self-test, boot simulation note-ons, queue max, drops).
# Run after every compiler or core change; exits non-zero on a failed check.
#   -Wake   TEST BUILD with the 10 kHz interrupt dispatcher wake (AA_FM1_IRQ_WAKE)
#   -Keys   fm1-emu input script, e.g. '1000-1300:n0,1000-1300:n4,1000-1300:n7,1500:PLAY'
#   -Live   also read the live timing record (aa_live) at the end of the run
#   -Snap   fm1-emu screenshot times in ms (build\emu\work\lcd_MS.bmp)
#   -Tag    suffix for the package name and build folder (variant builds side by side)
param([string]$Name = '', [int]$Ms = 3000, [string[]]$Flags = @(), [switch]$NoBuild, [switch]$Wake,
      [string]$Keys = '', [switch]$Live, [string]$Snap = '', [string]$Tag = '')
$ErrorActionPreference = 'Stop'
$r = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
# The firmware file is named from the version in aa_version.h, e.g. ARP_ATTACK_1.1.0.fwsc.
$ver = [regex]::Match([IO.File]::ReadAllText("$PSScriptRoot\aa_version.h"), '(?m)^#define AA_VERSION "(\d+\.\d+\.\d+)"')
if (!$ver.Success) { throw 'AA_VERSION missing from aa_version.h' }
if (!$Name) { $Name = 'ARP_ATTACK_' + $ver.Groups[1].Value + $(if ($Wake) { '_WAKE' } else { '' }) + $(if ($Tag) { '_' + $Tag.ToUpper() } else { '' }) }
$out = Join-Path $r ('build\fm1-arp-attack-p1' + $(if ($Wake) { '-wake' } else { '' }) + $(if ($Tag) { '-' + $Tag.ToLower() } else { '' }))
if (!$NoBuild) {
    $core = Get-ChildItem "$r\arp-attack\core\*.c" | ForEach-Object FullName
    $src = @("$r\arp-attack\port\fm1\aa_fm1_ui.c", "$r\arp-attack\port\fm1\aa_fm1_store.c",
             "$r\arp-attack\port\fm1\aa_fm1_sounds.c", "$r\arp-attack\port\fm1\aa_fm1_kit_stubs.c") + $core
    $exclude = @('screen.c', 'presets.c', 'samples.c', 'transfer.c')
    if ($Wake) { $src += "$r\arp-attack\port\fm1\aa_fm1_panel.c"; $exclude += 'panel.c'; $Flags += '-DAA_FM1_IRQ_WAKE' }
    & "$r\arp-attack\port\fm1\build-kit-llvm.ps1" -Out $out -ExcludeSources $exclude -ExtraSources $src `
        -ExtraIncludes @("$r\arp-attack\core") -PackageName $Name -ExtraFlags $Flags -Package -UsbMidiName 'FM-1' `
        -KitFlags @{ 'midi_router.c' = @('-Dfm1_app_midi_received=aa_kit_midi_received') } | Out-Null   # MIDI in: aa_fm1_midiin.inc
}
$nm = "$r\toolchain\pi32v2-llvm-23.1.6-2\bin\llvm-nm.exe"
$syms = & $nm "$out\sdk.elf"
function Addr($n) { ($syms | Select-String " $n$").ToString().Split(' ')[0] }
$emu = "$r\toolchain\fm1-emu-0.5.1\fm1-emu-0.5.1-windows-x86_64\fm1-emu.exe"
function Dump([string]$sym, [int]$n) {
    $a = @('--fwsc', "$out\generated\$Name.fwsc", '--ms', $Ms, '--quiet', '--dump', $sym, $n)
    if ($Keys) { $a += @('--keys', $Keys) }
    if ($Snap) { $a += @('--snap', $Snap) }
    Push-Location (Join-Path $r 'build\emu')
    try { $d = & $emu @a 2>&1 } finally { Pop-Location }
    $w = @(); foreach ($line in $d) { if ($line -match '^\s+0x[0-9a-f]+:\s+(.*)$') { $w += $Matches[1].Trim() -split '\s+' } }
    if ($w.Count -lt $n) { Write-Host 'Dump incomplete:'; $d | Write-Host; exit 2 }
    0..($n - 1) | ForEach-Object { [int32][Convert]::ToUInt32($w[$_], 16) }
}
# One emulator run: with -Live, dump the span covering both records (they are both in .bss).
$bootA = [Convert]::ToUInt32((Addr 'aa_boot_check'), 16)
if ($Live) {
    $liveA = [Convert]::ToUInt32((Addr 'aa_live'), 16)
    $lo = [Math]::Min($bootA, $liveA); $span = ([Math]::Max($bootA, $liveA) - $lo) / 4 + 20
    if ($span -gt 4096) { throw "aa_boot_check and aa_live are too far apart ($span words)" }
    $all = Dump ('{0:x}' -f $lo) $span
    $v = $all[(($bootA - $lo) / 4)..(($bootA - $lo) / 4 + 3)]
    $L = $all[(($liveA - $lo) / 4)..(($liveA - $lo) / 4 + 19)]
} else {
    $v = Dump ('{0:x}' -f $bootA) 4
}
$ok = $v[0] -eq 0 -and $v[1] -ge 170 -and $v[1] -le 190 -and $v[2] -lt 64 -and $v[3] -eq 0
Write-Host ("boot check: math {0}  note-ons {1} (PC 180)  queue max {2} (PC 12)  dropped {3}  => {4}" -f `
    $(if ($v[0]) { "FAIL $($v[0])" } else { 'pass' }), $v[1], $v[2], $v[3], $(if ($ok) { 'PASS' } else { 'FAIL' }))
if ($Live) {
    $names = '<50us','<100us','<250us','<500us','<1ms','<2ms','<5ms','>=5ms'
    $n = ($L[1..8] | Measure-Object -Sum).Sum
    Write-Host ("live: {0} events dispatched, max lateness {1} us, wakes {2}, messages {3}, passes {4}" -f $n, $L[0], $L[9], $L[10], $L[11])
    if ($Wake) { Write-Host ("wake: request-to-pass delay max {0} us, mean {1} us; pushed by the minimum gap {2}; armed for a blocked event {3}; max wait before a due event {4} us; repeated requests {5}" -f $L[12], $L[13], $L[14], $L[15], $L[16], $L[19]) }
    Write-Host ("early sends: max {0} us, {1} events 50 us or more early" -f $L[17], $L[18])
    $acc = 0
    for ($i = 0; $i -lt 8; ++$i) {
        $acc += $L[1 + $i]
        Write-Host ("  {0,-7} {1,5}  cumulative {2,6:P1}" -f $names[$i], $L[1 + $i], $(if ($n) { $acc / $n } else { 0 }))
    }
}
if (!$ok) { exit 1 }
