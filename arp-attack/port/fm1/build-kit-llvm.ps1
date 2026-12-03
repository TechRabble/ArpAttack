# SPDX-License-Identifier: GPL-3.0-only
# Arp Attack P0: build the M-VAVE FM1 Open V14 app with the open pi32v2-llvm
# toolchain (clang + ld.lld) instead of JieLi's pinned "PI32v2 clang 4.0.1 r3".
#
# Mirrors sdk/Build.ps1 (FM1 Open V14) with these differences:
#   * no LTO: app units are compiled to native objects and linked by ld.lld;
#   * JieLi-only options are mapped as documented by pi32v2-isa docs/DROPIN.md
#     (-fallow-pointer-null -> -fno-delete-null-pointer-checks, -mfprev1 dropped);
#   * the link map is lld's, so firmware checks read symbols via llvm-nm.
# The kit directory is never modified; all output goes to -Out.
# Nothing is flashed: the result is an ELF, a report and (with -Package) a .fwsc.
[CmdletBinding()]
param(
    [string]$Kit = (Join-Path $PSScriptRoot '..\..\..\Study\FM1-Open-V14-Development-Kit'),
    [string]$Toolchain = (Join-Path $PSScriptRoot '..\..\..\toolchain\pi32v2-llvm-23.1.6-2'),
    [string]$Out = (Join-Path $PSScriptRoot '..\..\..\build\fm1-open-v14-llvm'),
    [string[]]$ExtraSources = @(),
    [string[]]$ExtraIncludes = @(),
    [string[]]$ExcludeSources = @(),          # kit app files replaced by ours, e.g. 'screen.c'
    [string]$PackageName = 'FM1_ARP_ATTACK_P0',      # package file name
    [string[]]$ExtraFlags = @(),              # appended for ExtraSources only (e.g. '-O1')
    [hashtable]$KitFlags = @{},               # extra flags per kit file, e.g. @{'midi_router.c' = @('-Dx=y')}
    [string]$UsbMidiName = '',                # rename the USB MIDI port ("USB-Midi"), 1-8 ASCII characters
    [switch]$Package
)
$ErrorActionPreference = 'Stop'
$Kit = [IO.Path]::GetFullPath($Kit); $Toolchain = [IO.Path]::GetFullPath($Toolchain); $Out = [IO.Path]::GetFullPath($Out)
$sdk = Join-Path $Kit 'sdk'
$bin = Join-Path $Toolchain 'bin'
$utf8 = New-Object Text.UTF8Encoding $false
function Write-Text($file, $text) { [IO.File]::WriteAllText($file, $text, $utf8) }
function Hash($file) { (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant() }
function Hash-Text($text) {
    $a = [Security.Cryptography.SHA256]::Create()
    try { (($a.ComputeHash([Text.Encoding]::UTF8.GetBytes($text)) | ForEach-Object { $_.ToString('x2') }) -join '') } finally { $a.Dispose() }
}
function Run($program, [string[]]$arguments) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $output = & $program @arguments 2>&1; $code = $LASTEXITCODE } finally { $ErrorActionPreference = $old }
    if ($output) { $output | ForEach-Object { Write-Host "  $_" } }
    if ($code -ne 0) { throw "$([IO.Path]::GetFileName($program)) failed ($code)" }
}

foreach ($tool in @('clang.exe','ld.lld.exe','llvm-nm.exe','llvm-objcopy.exe','llvm-size.exe')) {
    if (!(Test-Path -LiteralPath (Join-Path $bin $tool))) { throw "Toolchain tool missing: $tool" }
}
# --- SDK integrity (same contract as Build.ps1, minus the pinned JieLi toolchain) ---
$manifest = Get-Content -LiteralPath (Join-Path $sdk 'manifest.json') -Encoding UTF8 -Raw | ConvertFrom-Json
if ($manifest.abi -ne 131072) { throw 'This application requires the matching 128-frame SDK.' }
foreach ($file in $manifest.files.PSObject.Properties) {
    $full = Join-Path $Kit $file.Name
    if (!(Test-Path -LiteralPath $full) -or (Hash $full) -ne $file.Value) { throw "SDK payload changed: $($file.Name)" }
}
$synth = Get-Content -LiteralPath (Join-Path $sdk 'synth.json') -Encoding UTF8 -Raw | ConvertFrom-Json
if ($synth.native_sha256 -cne (Hash (Join-Path $sdk 'lib/libfm1_engine.a'))) { throw 'Native engine does not match synth.json.' }
foreach ($entry in $synth.portable_contracts.PSObject.Properties) {
    if ($entry.Value -cne (Hash (Join-Path $Kit ('app/synth/' + $entry.Name)))) { throw "DSP coefficients differ from native kernels: $($entry.Name)" }
}
$versionText = [IO.File]::ReadAllText((Join-Path $Kit 'app/version.h'))
$m = [regex]::Match($versionText, '(?m)^#define FM1_RELEASE_VERSION "(V\d+)"'); if (!$m.Success) { throw 'FM1_RELEASE_VERSION missing' }
$releaseVersion = $m.Groups[1].Value
$m = [regex]::Match($versionText, '(?m)^#define FM1_UPDATE_PRODUCT "(FM-1_8[0-9]{6})"'); if (!$m.Success) { throw 'FM1_UPDATE_PRODUCT missing' }
$firmwareProduct = $m.Groups[1].Value
$userBytes = 536576; $updateFamily = 7

# --- Compile ---
[IO.Directory]::CreateDirectory($Out) | Out-Null
$obj = Join-Path $Out 'obj'; $gen = Join-Path $Out 'generated'
[IO.Directory]::CreateDirectory($obj) | Out-Null; [IO.Directory]::CreateDirectory($gen) | Out-Null
Get-ChildItem -LiteralPath $obj -File | Remove-Item
foreach ($stale in @('sdk.elf','sdk.map','firmware-report.json','package-report.json',"generated/$PackageName.fwsc")) {
    $p = Join-Path $Out $stale; if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p }
}
$flags = @('-target','pi32v2','-integrated-as','-mcpu=r3','-std=gnu11','-Wuninitialized',
    '-Wno-invalid-noreturn','-fno-common','-fno-delete-null-pointer-checks','-fprefer-gnu-section',
    '-femulated-tls','-Wno-shift-negative-value','-Wframe-larger-than=2560','-fms-extensions',
    '-fno-unwind-tables','-ffunction-sections','-fdata-sections','-fmessage-length=0',
    '-cl-single-precision-constant','-mllvm','-pi32v2-large-program=true','-D__GCC_PI32V2__','-O2')
foreach ($dir in @('sdk/include','sdk/include/libc','app/synth','sdk/config','app','app/board')) { $flags += '-I' + (Join-Path $Kit $dir) }
foreach ($dir in $ExtraIncludes) { $flags += '-I' + [IO.Path]::GetFullPath($dir) }
$synthDir = [IO.Path]::GetFullPath((Join-Path $Kit 'app/synth')) + '\'
$sources = @(Get-ChildItem -LiteralPath (Join-Path $Kit 'app') -Recurse -File |
    Where-Object { $_.Extension -in @('.c','.S') -and !$_.FullName.StartsWith($synthDir, [StringComparison]::OrdinalIgnoreCase) -and
                   $_.Name -notin $ExcludeSources } |
    Sort-Object FullName | ForEach-Object { $_.FullName })
$sources += @($ExtraSources | ForEach-Object { [IO.Path]::GetFullPath($_) })
$controlOnly = @('project.c','transfer.c','samples.c','screen.c','presets.c','midi_router.c','fm_factory.c','fm_library.c')
$objects = @(); $i = 0
foreach ($source in $sources) {
    $name = [IO.Path]::GetFileName($source)
    $output = Join-Path $obj (($i++).ToString() + '_' + ($name -replace '[^a-zA-Z0-9._-]', '_') + '.o')
    $options = @($flags) + @('-fwrapv','-fno-fast-math','-ffp-contract=off')
    if ($source.StartsWith($Kit) -and $name -in $controlOnly) { $options += '-Oz' }
    if ($name -eq 'screen.c') { $options += '-fno-inline-functions' }
    if (!$source.StartsWith($Kit)) { $options += $ExtraFlags }
    if ($source.StartsWith($Kit) -and $KitFlags.ContainsKey($name)) { $options += $KitFlags[$name] }
    Write-Host "Compile $($source.Replace($Kit + '\', ''))"
    Run (Join-Path $bin 'clang.exe') (@($options) + @('-c', $source, '-o', $output))
    $objects += $output
}
# Build identity, generated exactly as Build.ps1 does (profile dx7, manifest hash, app file hashes).
$identityInputs = @('dx7', (Hash (Join-Path $sdk 'manifest.json')))
foreach ($file in Get-ChildItem -LiteralPath (Join-Path $Kit 'app') -Recurse -File | Sort-Object FullName) {
    $identityInputs += $file.FullName.Substring($Kit.Length + 1).Replace('\','/') + ':' + (Hash $file.FullName)
}
foreach ($file in $ExtraSources) { $identityInputs += 'extra:' + (Hash $file) }
$buildIdentity = Hash-Text ($identityInputs -join "`n")
$idBytes = for ($k = 0; $k -lt 64; $k += 2) { '0x' + $buildIdentity.Substring($k, 2) }
Write-Text (Join-Path $gen 'build_identity.c') ('#include "layout.h"' + "`n" +
    'const struct fm1_firmware_layout fm1_layout = {' + $userBytes + 'U,' + $updateFamily + 'U};' + "`n" +
    'const unsigned char fm1_build_id[32] = {' + ($idBytes -join ',') + '};' + "`n" +
    'const unsigned char fm1_update_identity[27] = "' + $firmwareProduct + '";' + "`n")
Run (Join-Path $bin 'clang.exe') (@($flags) + @('-c', (Join-Path $gen 'build_identity.c'), '-o', (Join-Path $obj 'build_identity.o')))
$objects += (Join-Path $obj 'build_identity.o')

# --- Link ---
$linker = [IO.File]::ReadAllText((Join-Path $sdk 'config/linker.ld.in')).Replace('@SBC_DECODER@', 'sbc_decoder' + [char]10).Replace('@ACL_TX_EXTRA@', ' + 1024').Replace('@ACL_RX_EXTRA@', ' + 4096')
# ld.lld differences from JieLi's linker (generated copy only; the kit is untouched):
#  * .ram0_bss holds 32-byte DMA buffers; start it on a 32-byte boundary instead of ALIGN(4).
#  * The engine object carries .eh_frame (~57 KB) that nothing references; JieLi's link
#    does not emit it (Build.ps1 rejects the section), so discard it.
$before = $linker
$linker = $linker.Replace('.ram0_bss ALIGN(4) (NOLOAD):', '.ram0_bss ALIGN(32) (NOLOAD):')
if ($linker -eq $before) { throw 'Linker script changed: .ram0_bss patch no longer applies.' }
$linker += "`nSECTIONS { /DISCARD/ : { *(.eh_frame) *(.eh_frame_hdr) } }`n"
Write-Text (Join-Path $gen 'linker.ld') $linker
$elf = Join-Path $Out 'sdk.elf'; $map = Join-Path $Out 'sdk.map'
$link = @('-o', $elf) + $objects + @('--start-group', '--whole-archive', (Join-Path $sdk 'lib/libfm1_engine.a'), '--no-whole-archive',
    (Join-Path $sdk 'lib/libc.a'), (Join-Path $sdk 'lib/libcompiler_rt.a'), '--end-group',
    '--gc-sections', '-T', (Join-Path $gen 'linker.ld'), ('-Map=' + $map),
    '--undefined=connectivity_wl82_bluetooth_start', '--undefined=audio_app_bluetooth_open',
    '--undefined=bt_get_local_name', '--undefined=bt_get_mac_addr')
Write-Text (Join-Path $Out 'link-arguments.json') ($link | ConvertTo-Json)
Write-Host 'Link with ld.lld'
Run (Join-Path $bin 'ld.lld.exe') $link

# --- USB MIDI port name (optional) ---
# The engine library answers string descriptor 9, the name hosts show for the MIDI
# port, from its 18-byte midi_string (UTF-16 "USB-Midi") with a fixed length of 18
# (`r2 = midi_string; r3 = 18` in user_setup_filter). Rewrite both in the ELF: the
# name and bLength in the table, and the immediate 18 (encoded 0x20 + n) in the code.
if ($UsbMidiName) {
    if ($UsbMidiName -notmatch '^[\x20-\x7e]{1,8}$') { throw "UsbMidiName must be 1-8 printable ASCII characters: '$UsbMidiName'" }
    $sym = @{}
    foreach ($line in (& (Join-Path $bin 'llvm-nm.exe') --print-size $elf)) {
        if ($line -cmatch '^([0-9a-fA-F]+) ([0-9a-fA-F]+) [A-Za-z] (midi_string|user_setup_filter)$') {
            $sym[$Matches[3]] = @([Convert]::ToUInt32($Matches[1], 16), [Convert]::ToUInt32($Matches[2], 16))
        }
    }
    if (!$sym.midi_string -or !$sym.user_setup_filter) { throw 'USB name: midi_string or user_setup_filter not found' }
    $eb = [IO.File]::ReadAllBytes($elf)
    $so = [BitConverter]::ToUInt32($eb, 32); $se = [BitConverter]::ToUInt16($eb, 46); $sn = [BitConverter]::ToUInt16($eb, 48)
    function FileOffset([uint32]$va, [int]$len) {
        for ($s = 0; $s -lt $sn; ++$s) {
            $h = $so + $s * $se
            $t = [BitConverter]::ToUInt32($eb, $h + 4); $a = [BitConverter]::ToUInt32($eb, $h + 12)
            $o = [BitConverter]::ToUInt32($eb, $h + 16); $z = [BitConverter]::ToUInt32($eb, $h + 20)
            if ($t -ne 8 -and $a -and $va -ge $a -and $va + $len -le $a + $z) { return [int]($o + $va - $a) }
        }
        throw ("USB name: 0x{0:x} is not in a loaded section" -f $va)
    }
    $old = [Text.Encoding]::Unicode.GetBytes('USB-Midi')
    $str = FileOffset $sym.midi_string[0] 18
    if ($sym.midi_string[1] -ne 18 -or $eb[$str] -ne 18 -or $eb[$str + 1] -ne 3 -or
        [Convert]::ToBase64String([byte[]]$eb[($str + 2)..($str + 17)]) -ne [Convert]::ToBase64String($old)) {
        throw 'USB name: midi_string is not the expected 18-byte "USB-Midi" descriptor'
    }
    # The code that sends it: r2 = midi_string (c2 ff + address) then r3 = 18 (43 32).
    $code = FileOffset $sym.user_setup_filter[0] $sym.user_setup_filter[1]
    $a = [BitConverter]::GetBytes([uint32]$sym.midi_string[0])
    $hits = @()
    for ($i = $code; $i -le $code + $sym.user_setup_filter[1] - 8; ++$i) {
        if ($eb[$i] -eq 0xc2 -and $eb[$i+1] -eq 0xff -and $eb[$i+2] -eq $a[0] -and $eb[$i+3] -eq $a[1] -and
            $eb[$i+4] -eq $a[2] -and $eb[$i+5] -eq $a[3] -and $eb[$i+6] -eq 0x43 -and $eb[$i+7] -eq 0x32) { $hits += $i }
    }
    if ($hits.Count -ne 1) { throw "USB name: expected one 'r2 = midi_string; r3 = 18' in user_setup_filter, found $($hits.Count)" }
    $name = [Text.Encoding]::Unicode.GetBytes($UsbMidiName)
    $len = 2 + $name.Length
    for ($i = 0; $i -lt 18; ++$i) { $eb[$str + $i] = 0 }
    $eb[$str] = $len; $eb[$str + 1] = 3; [Array]::Copy($name, 0, $eb, $str + 2, $name.Length)
    $eb[$hits[0] + 7] = 0x20 + $len
    [IO.File]::WriteAllBytes($elf, $eb)
    Write-Host "USB MIDI port name: $UsbMidiName ($len-byte descriptor)"
}

# --- Firmware checks (port of Build.ps1 Test-Firmware, symbol-based) ---
$info = New-Object 'Collections.Generic.Dictionary[string,object]' ([StringComparer]::Ordinal)
$usbMidi = $false
foreach ($line in (& (Join-Path $bin 'llvm-nm.exe') --print-size $elf)) {
    if ($line -cmatch '^([0-9a-fA-F]+)[ \t]+(([0-9a-fA-F]+)[ \t]+)?([A-Za-z])[ \t]+([^\r]+)') {
        $sz = $null; if ($Matches[3]) { $sz = [Convert]::ToInt64($Matches[3], 16) }
        $info[$Matches[5]] = [pscustomobject]@{address=[Convert]::ToInt64($Matches[1], 16); size=$sz; kind=$Matches[4]}
        if ($Matches[5] -cmatch '^(__fat_|lv_)') { throw "Unexpected runtime linked: $($Matches[5])" }
        if ($Matches[5] -cmatch 'usb.*midi|midi.*usb') { $usbMidi = $true }
    }
}
$problems = New-Object 'Collections.Generic.List[string]'
function Need($cond, $msg) { if (!$cond) { $problems.Add($msg) } }
foreach ($rule in @(@('initcall',4,4), @('early_initcall',16,4), @('late_initcall',4,4), @('platform_initcall',4,4),
        @('module_initcall',4,4), @('sys_event_handler',12,12), @('syscfg_ops',84,28), @('lp_target',72,8),
        @('sys_cpu_timer',16,16), @('clock_critical_handler',16,8), @('vfs_ops',120,120), @('audio_decoder',56,56), @('audio_hwaccel',32,32))) {
    $b = "_$($rule[0])_begin"; $e = "_$($rule[0])_end"
    if (!$info.ContainsKey($b) -or !$info.ContainsKey($e)) { $b = "$($rule[0])_begin"; $e = "$($rule[0])_end" }
    if (!$info.ContainsKey($b) -or !$info.ContainsKey($e)) { $problems.Add("registration range missing: $($rule[0])"); continue }
    $size = $info[$e].address - $info[$b].address
    Need ($size -ge $rule[1] -and ($size % $rule[2]) -eq 0) "registration table invalid: $($rule[0]) ($size bytes)"
}
foreach ($name in @('fm1_r_7919135c9963','fm1_r_1f449c2c7b8f','vSoftwareInterruptISR','fm1_update_init','fm1_update_message',
        'fm1_build_id','fm1_flash_init','sdfile_vfs_ops','syscfg_vm_init','connectivity_wl82_bluetooth_start','ble_profile_init',
        'fm1_ble_set_role','audio_app_usb_microphone_enable','audio_app_usb_speaker_enable','audio_app_bluetooth_open',
        'sbc_decoder','fm1_bluetooth_configure','groove_tuning_capture','groove_project_apply_edit')) {
    Need $info.ContainsKey($name) "required symbol absent: $name"
}
foreach ($name in @('sdp_send_cmd_iotl','sdp_master_packet_handler','gatt_client_discover_primary_services_by_uuid128')) {
    Need ($info.ContainsKey($name) -and $info[$name].size -gt 16) "bluetooth discovery missing or stubbed: $name"
}
foreach ($name in @('fm1_r_dee1ea411566','fm1_r_d16405f329ed','fm1_r_f03cc16d330d','fm1_r_1993f9b103e3','fm1_io_trs_midi_enabled',
        'fm1_r_05431712fb7b','fm1_r_0aa010fe1de1','fm1_r_33d5e5b63b6b','fm1_app_sysex')) {
    Need ($info.ContainsKey($name) -and $info[$name].size) "application callback lost or weak default: $name"
}
Need ($info.ContainsKey('fm1_build_id') -and $info['fm1_build_id'].size -eq 32) 'fm1_build_id must be 32 bytes'
Need ($info.ContainsKey('fm1_update_identity') -and $info['fm1_update_identity'].size -eq 27) 'fm1_update_identity must be 27 bytes'
Need $usbMidi 'USB MIDI runtime missing'
foreach ($name in @('CurrentTCB','highCurrentTCB','xIdleTaskHandle')) { Need ($info.ContainsKey($name) -and $info[$name].size -eq 4) "RTOS ABI invalid: $name" }
foreach ($dir in @('tx','rx')) {
    $b = "acl_${dir}_pool"
    if ($info.ContainsKey($b) -and $info.ContainsKey("${b}_end")) { $acl = $info["${b}_end"].address - $info[$b].address; Need ($acl -ge @{tx=1024;rx=4096}[$dir]) "ACL $dir pool too small ($acl)" }
    else { $problems.Add("controller pool missing: $b") }
}
$heapBytes = $null
if ($info.ContainsKey('_MALLOC_SIZE')) { $heapBytes = $info['_MALLOC_SIZE'].address }
Need ($heapBytes -ge 49152) "runtime heap $heapBytes bytes; need >= 49152"
$extra = @('groove_sequence_render','groove_sequence_clock','groove_sequence_position','groove_sequence_transport','fm1_sea_decode_groups','fm1_codec_sea_mono_s16_run') + @($synth.sram_required)
$sram = @('fm1_r_e7d3da61dac2','fm1_r_1993f9b103e3','fm1_r_05431712fb7b','fm1_r_ffe3f82683f6','fm1_audio_irq','fm1_flash_worker_prepare',
    'fm1_r_7e12ed19990d','fm1_r_74310ca1fed9','fm1_engine_render','fm1_engine_output_level','fm1_audio_copy','fm1_output_mix',
    'fm1_usb_audio_read','fm1_bluetooth_audio_read','fm1_usb_audio_write','cpu_enter_sfc_critical','cpu_exit_sfc_critical',
    'enter_spi_code','exit_spi_code','sfc_drop_cache','fm1_input_tick','fm1_panel_irq','fm1_scan_decode','fm1_key_pin','fm1_encoder_pin','fm1_quadrature') + $extra
foreach ($name in @($synth.sram_optional) + @($synth.native_sram_optional) + @('groove_arp_event','groove_arp_running','engine_note')) {
    if ($info.ContainsKey($name)) { $sram += $name }
}
foreach ($name in $sram) {
    if (!$info.ContainsKey($name)) { $problems.Add("audio/scan symbol absent: $name"); continue }
    $a = $info[$name].address
    Need ($a -ge 0x01c00000 -and $a -lt 0x01c80000) ("not in internal SRAM: {0} @ 0x{1:x}" -f $name, $a)
}
$mapText = [IO.File]::ReadAllText($map)
Need ($mapText.Contains('libfm1_engine.a(')) 'engine archive not in link map'
# ELF entry and allocated sections.
$bytes = [IO.File]::ReadAllBytes($elf)
$entry = [BitConverter]::ToUInt32($bytes, 24)
Need ($entry -eq 0x02000120 -and $info.ContainsKey('_start') -and $info['_start'].address -eq $entry) ("entry 0x{0:x} must be 0x2000120 = _start" -f $entry)
$sections = @(); $appImage = 0
$shoff = [BitConverter]::ToUInt32($bytes, 32); $shentsize = [BitConverter]::ToUInt16($bytes, 46); $shnum = [BitConverter]::ToUInt16($bytes, 48); $shstrndx = [BitConverter]::ToUInt16($bytes, 50)
$strOff = [BitConverter]::ToUInt32($bytes, $shoff + $shstrndx * $shentsize + 16)
for ($s = 0; $s -lt $shnum; ++$s) {
    $h = $shoff + $s * $shentsize
    $type = [BitConverter]::ToUInt32($bytes, $h + 4); $fl = [BitConverter]::ToUInt32($bytes, $h + 8)
    $addr = [BitConverter]::ToUInt32($bytes, $h + 12); $size = [BitConverter]::ToUInt32($bytes, $h + 20)
    if (!($fl -band 2) -or !$size) { continue }
    $n0 = $strOff + [BitConverter]::ToUInt32($bytes, $h); $n1 = $n0; while ($bytes[$n1]) { ++$n1 }
    $name = [Text.Encoding]::ASCII.GetString($bytes, $n0, $n1 - $n0)
    Need ($name -cmatch '^\.(text|data|bss|ram0_data|ram0_bss|boot_info|cache_ram_data|cache_ram_bss)$') "unsupported allocated section: $name"
    if ($type -ne 8 -and $name -cmatch '^\.(text|data|ram0_data|cache_ram_data)$') { $appImage += $size }
    $sections += [ordered]@{name=$name; address=('0x{0:x}' -f $addr); bytes=$size; nobits=($type -eq 8)}
}
$report = [ordered]@{passed=($problems.Count -eq 0); toolchain=(Get-Content -LiteralPath (Join-Path $Toolchain 'VERSION') -Raw);
    release=$releaseVersion; product=$firmwareProduct; build_id=$buildIdentity; elf_sha256=(Hash $elf); app_image_bytes=$appImage;
    runtime_heap_bytes=$heapBytes; sections=$sections; problems=@($problems); board_validation='not performed'}
Write-Text (Join-Path $Out 'firmware-report.json') ($report | ConvertTo-Json -Depth 5)
if ($problems.Count) { $problems | ForEach-Object { Write-Host "CHECK FAILED: $_" }; throw "$($problems.Count) firmware check(s) failed" }
Write-Host "Firmware checks passed: app image $appImage bytes, heap $heapBytes bytes"

# --- Package (no flashing) ---
if ($Package) {
    $image = New-Object IO.MemoryStream
    try {
        foreach ($section in @('text','data','ram0_data','cache_ram_data')) {
            $part = Join-Path $gen "$section.bin"
            Run (Join-Path $bin 'llvm-objcopy.exe') @('-O', 'binary', '-j', ".$section", $elf, $part)
            $b = [IO.File]::ReadAllBytes($part); $image.Write($b, 0, $b.Length); Remove-Item -LiteralPath $part
        }
        Add-Type -Path (Join-Path $sdk 'Package.cs')
        $fwsc = Join-Path $gen "$PackageName.fwsc"
        $layout = [FM1.Package]::Create($image.ToArray(), (Join-Path $sdk 'tools/pack'), $fwsc, $userBytes, $firmwareProduct)
    } finally { $image.Dispose() }
    Write-Text (Join-Path $Out 'package-report.json') ($layout | ConvertTo-Json)
    Write-Host "Packaged $fwsc ($((Get-Item -LiteralPath $fwsc).Length) bytes, SHA-256 $(Hash $fwsc))"
    Write-Host "Layout: image $($layout.FLASH_BIN_SIZE), VM $($layout.VM_REAL_SIZE), user $($layout.user_bytes) of 1 MiB"
}
Write-Host "ELF: $elf"
