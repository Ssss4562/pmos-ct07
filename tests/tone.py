"""Quiet 800 Hz speaker check with 20 ms ramps, 48 kHz stereo S32_LE."""
import math
import struct
import sys
for i in range(48000):
    envelope = max(0, min(1, (i - 4800) / 960, (43200 - i) / 960))
    x = int(0.06 * (2**31 - 1) * envelope * math.sin(math.tau * i / 60))
    sys.stdout.buffer.write(struct.pack("<ii", x, x))
