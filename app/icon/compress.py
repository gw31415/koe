"""Recompress PNG payloads after iconutil, which re-encodes its input PNGs."""
from pathlib import Path
from struct import pack, unpack_from
import subprocess
import sys
import tempfile


def compress(source, directory):
    magic, size = unpack_from(">4sI", source)
    if magic != b"icns" or size != len(source):
        raise ValueError("Invalid ICNS header")
    result = bytearray()
    pos = 8
    while pos < size:
        tag, length = unpack_from(">4sI", source, pos)
        if not 8 <= length <= size - pos:
            raise ValueError("Invalid ICNS element")
        data = source[pos + 8:pos + length]
        if data.startswith(b"\x89PNG\r\n\x1a\n"):
            src, dst = directory / "in.png", directory / f"{pos}.png"
            src.write_bytes(data)
            subprocess.run(["xcrun", "pngcrush", "-q", src, dst], check=True)
            data = min(data, dst.read_bytes(), key=len)
        result.extend(pack(">4sI", tag, len(data) + 8))
        result.extend(data)
        pos += length
    return pack(">4sI", magic, len(result) + 8) + result


with tempfile.TemporaryDirectory() as tmp:
    icon = Path(sys.argv[1])
    icon.write_bytes(compress(icon.read_bytes(), Path(tmp)))
