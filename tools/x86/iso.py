# SPDX-License-Identifier: GPL-3.0-or-later
"""The files in the root of a CD image: ISO, or BIN with raw sectors."""
import struct


class Image:
    def __init__(self, path):
        self.f = open(path, 'rb')
        h = self.f.read(16)
        raw = h[:12] == b'\0' + b'\xff' * 10 + b'\0'
        self.sector, self.skip = (2352, 24 if h[15] == 2 else 16) if raw else (2048, 0)
        v = self.read(16 * 2048, 2048)
        self.files = {}
        if v[1:6] != b'CD001':
            return
        at, size = struct.unpack_from('<I', v, 158)[0], struct.unpack_from('<I', v, 166)[0]
        d = self.read(at * 2048, min(size, 1 << 20))
        i = 0
        while i + 33 < len(d):
            if not d[i]:
                i = (i // 2048 + 1) * 2048
                continue
            if not d[i + 25] & 2:
                name = d[i + 33:i + 33 + d[i + 32]].decode('latin1').split(';')[0].upper()
                self.files[name] = struct.unpack_from('<I', d, i + 2)[0] * 2048, struct.unpack_from('<I', d, i + 10)[0]
            i += d[i]

    def read(self, pos, n):
        out = []
        while n > 0:
            k = min(n, 2048 - pos % 2048)
            self.f.seek(pos // 2048 * self.sector + self.skip + pos % 2048)
            out.append(self.f.read(k))
            pos += k
            n -= k
        return b''.join(out)

    def file(self, name):
        return self.read(*self.files[name])
