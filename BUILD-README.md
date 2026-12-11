# Building Arp Attack (FM-1 firmware)

Arp Attack is firmware for the M-VAVE FM-1, not a Windows program. The release is the firmware file (`.fwsc`) that you load onto the FM-1 with the manufacturer's updater or Firmware Hub, plus the user guide.

## Where to find the finished program

Every release build goes into this project's own `Releases` folder. You never need to look in `bin`, `obj`, `build`, `out` or `dist` for the latest version.

| What | Location |
|---|---|
| Firmware | `F:\~App Projects\Arp\Releases\App\ARP_ATTACK_<version>.fwsc` |
| User guide | `F:\~App Projects\Arp\Releases\App\Arp-Attack-User-Guide.pdf` |
| Installer | None: this project has no installer |
| Portable ZIP | `F:\~App Projects\Arp\Releases\Portable\ArpAttack-<version>-FM-1-firmware-portable.zip` (made with `-Package`) |
| Build report | `F:\~App Projects\Arp\Releases\Build-Report.txt` (version, date, every file, SHA-256 checksums) |

```
Releases\
    App\              the latest firmware and guide (nothing here runs on Windows)
    Installer\        (empty: no installer for this project)
    Portable\         the latest portable ZIP
    Archive\          earlier releases, moved here automatically when a new build succeeds
    Build-Report.txt  what was built, when, and where
```

## What you need installed

- Visual Studio 2026 with the **Desktop development with C++** workload (for the host tests)
- The bundled toolchain in `toolchain\` (pi32v2 LLVM 23.1.6 and the fm1-emu emulator); it is not in git, so keep it
- The FM-1 Open V14 development kit in `Study\FM1-Open-V14-Development-Kit` (checked against its manifest on every build)

## How to build

Open PowerShell in `F:\~App Projects\Arp` and run:

```powershell
.\Build-Release.ps1
```

This builds the firmware and puts it in `Releases\App`. To also make the portable ZIP:

```powershell
.\Build-Release.ps1 -Package
```

**Version numbers:** the version is `AA_VERSION` in `arp-attack\port\fm1\aa_version.h`. Building does not change it; edit it by hand for a new release.

If PowerShell refuses to run the script ("running scripts is disabled"), use:

```powershell
powershell -ExecutionPolicy Bypass -File .\Build-Release.ps1
```

The script stops with an error message and exit code 1 if anything fails. **A failed build never replaces the last good release**: `Releases\App` keeps the previous version, and the top of `Build-Report.txt` says what went wrong.

Old releases pile up in `Releases\Archive`. To keep only the newest few, add `-KeepArchives 3` (for example). Nothing is deleted unless you ask for it.

## How it builds

Build system: The project's own scripts: `arp-attack\tests\host\build.cmd` (host tests) and `arp-attack\port\fm1\emu-run.ps1`, which calls `build-kit-llvm.ps1` and then boots the firmware in the emulator.

1. Builds and runs the 14 host test suites. One failed check stops the release.
1. Builds the firmware into `build\fm1-arp-attack-p1` and checks it fits in flash.
1. Boots it in fm1-emu and checks the boot record (math self-test, 180 note-ons, queue, no drops). A failed boot check stops the release.
1. Copies `ARP_ATTACK_<version>.fwsc` and the PDF guide to `Releases\App`, moves the previous release to `Releases\Archive`, and writes `Releases\Build-Report.txt`.

## Cleaning temporary build files

`build\fm1-arp-attack-p1\obj` holds object files and can be deleted. Leave the other `build\` folders alone: they hold your experimental firmware variants.

Do not delete the `Releases` folder unless you no longer need the built program.

## Older output folders

`build\...\generated` keeps all earlier firmware files (debug builds, variants). They were left as they were. The build is reproducible: the 2026-12-11 release is byte-identical to the 1.2.0 file built on 4 Dec.

## Project-specific notes

- The build never flashes a device. Flashing is always your step.
- The guide PDF is copied as it is; rebuild it with `docs\guide\build_guide.py` when the firmware changes.
