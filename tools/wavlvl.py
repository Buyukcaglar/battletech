# SPDX-License-Identifier: GPL-3.0-or-later
"""Sound level (RMS, peak) of each second of a 16-bit .wav.  Usage: python tools/wavlvl.py FILE"""
import sys, wave
import numpy as np
w = wave.open(sys.argv[1])
d = np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float)
n = w.getframerate() * w.getnchannels()
print(' '.join('%d/%d' % (np.sqrt(np.mean(d[i:i + n] ** 2)), abs(d[i:i + n]).max()) for i in range(0, len(d) - n, n)))
