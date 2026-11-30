# Arp Attack

A generative MIDI performance instrument for the M-VAVE FM-1. A VST3 MIDI effect will follow. Licence: GPLv3.

- `core/`: the portable musical and timing engine (C11, no platform calls).
- `tests/host/`: host tests. On Windows, run `tests\host\build.cmd` (needs Visual Studio 18 with the C++ tools).
- `port/fm1/`: (not yet) the FM-1 app layer on the FM1 Open V14 SDK.

Design documents are in `../docs/`. Phase 3 results are in `../docs/Arp-Attack-Phase3-Log.md`.
