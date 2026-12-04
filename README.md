# Arp Attack

Generative arpeggiator and sequencer firmware for the M-VAVE FM-1. Hold a chord and an eight-part band follows it: arpeggios, bass, pads, melodies and drums, each in its own rhythm and register. Play it from the FM-1's keys or any MIDI keyboard, and send the eight parts to your DAW or other synths over USB.

Its early days. I've tested it but its probably more of a BETA without additional users. There's a user guide with the release.

**Latest release: [1.2.0](https://github.com/TechRabble/ArpAttack/releases/latest)**: firmware `ARP_ATTACK_1.2.0.fwsc` and the user guide ([PDF](docs/guide/Arp-Attack-User-Guide.pdf)).

## New in 1.2.0

- **GLO › MIDI OUT:** a page listing all eight tracks with the MIDI channel each one sends on over USB. SELECT picks the track and K1 sets its channel (1–16). The FM-1's own sounds keep playing their parts.
- **SAVE + REC:** hold SAVE and tap REC on any page to switch the FM-1's own synth off or on without stopping the band. An orange X on the info line shows when it is off.
- **Version on screen:** GLO › SETUP shows the firmware version (ARP ATTACK 1.2.0), and the firmware file is named after it.
- The FM-1 shows up as **FM-1** in MIDI device lists (the stock firmware calls it USB-Midi).

## Installing

1. Back up your FM-1 with M-Flasher before the first install, so you can always go back to the stock firmware.
2. Download `ARP_ATTACK_1.2.0.fwsc` from the [release](https://github.com/TechRabble/ArpAttack/releases/latest).
3. Put the FM-1 in USB download mode and write the `.fwsc` with M-Flasher's write firmware.
4. After it restarts, GLO › SETUP should read **ARP ATTACK 1.2.0**.

On Windows, if your apps still list the FM-1 as USB-Midi, uninstall it in Device Manager (Sound, video and game controllers) and plug it in again.

## License

GPL-3.0. M-VAVE's FM-1 engine library, which the firmware links with, is not part of this repository.


[![Buy Me a Coffee](https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png)](https://www.buymeacoffee.com/techrabble)
