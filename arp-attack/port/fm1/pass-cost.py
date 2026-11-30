# SPDX-License-Identifier: GPL-3.0-only
"""Where core 0's time goes while Arp Attack plays, per function, in fm1-emu.

Plays the package (PLAY at 1500 ms), traces every instruction in a window of
--ms_len ms starting at AT ms and counts core 0's instructions per function.
Reports them per 10 ms (one control pass) so builds can be compared; the
emulator runs about 479,000 steps per ms (both cores, one instruction each).
Run: python -I pass-cost.py <build folder> <package.fwsc> [AT_ms LEN_ms]
"""
import bisect, os, re, subprocess, sys
from collections import Counter

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
EMU = os.path.join(ROOT, 'toolchain', 'fm1-emu-0.5.1', 'fm1-emu-0.5.1-windows-x86_64', 'fm1-emu.exe')
NM = os.path.join(ROOT, 'toolchain', 'pi32v2-llvm-23.1.6-2', 'bin', 'llvm-nm.exe')
STEPS_PER_MS = 479000
build, fwsc = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
at, length = (int(sys.argv[3]), int(sys.argv[4])) if len(sys.argv) > 4 else (2000, 20)
s0, s1 = at * STEPS_PER_MS, (at + length) * STEPS_PER_MS
env = dict(os.environ, FM1_TRACE_RANGE=f'{s0}:{s1}')
p = subprocess.Popen([EMU, '--fwsc', fwsc, '--ms', str(at + length + 5), '--keys', '1500-1560:PLAY', '--quiet'],
                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, cwd=os.path.join(ROOT, 'build', 'emu'))
pcs = Counter()
for line in p.stdout:
    if line.startswith('T ') and ' c0 ' in line[:24]:
        pcs[line.split(None, 4)[3]] += 1
p.wait()
nm = subprocess.run([NM, '-n', os.path.join(build, 'sdk.elf')], capture_output=True, text=True).stdout.split('\n')
syms = [(int(f[0], 16), f[-1]) for f in (l.split() for l in nm) if len(f) >= 3 and f[1] in 'tTwW']
addrs = [s for s, _ in syms]
per = Counter()
for pc, n in pcs.items():
    i = bisect.bisect_right(addrs, int(pc, 16)) - 1
    per[syms[i][1] if i >= 0 else '?'] += n
total = sum(per.values()); scale = 10.0 / length
SCREEN = {'pset', 'fill', 'glyph_at', 'text_at', 'line2', 'ring', 'paint_text', 'draw_icon', 'paint_tiles',
          'paint_band', 'fnv', 'band_sum', 'set_line', 'set_cols', 'pages_compose', 'tile_set', 'fmt_value',
          'body_tracks', 'voice_short', 'voice_name', 'voice_name_read', 'track_colours', 'glyph_for', 'put_s', 'put_u',
          'paint_line', 'fm1_screen_blit', 'control_pass', 'groove_screen_control', 'memcpy', 'memset', 'strlen'}
UI = sorted(((n, f) for f, n in per.items() if f in SCREEN), reverse=True)
scr = sum(n for f, n in per.items() if f in SCREEN)
print(f'{os.path.basename(fwsc)}: {at}-{at + length} ms playing; core 0 ran {total * scale:,.0f} instructions per 10 ms')
print(f'  UI and screen functions: {scr * scale:,.0f} per 10 ms')
for f, n in per.most_common(22): print(f'  {n * scale:11,.0f}  {f}')
print('  UI detail:', ', '.join(f'{f} {n * scale:,.0f}' for n, f in UI[:10]))
