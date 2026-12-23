"""Stream Apple's chunked XZ package payload to bsdtar."""
import lzma
import struct
import sys


def unpack(source, destination):
    if source.read(4) != b"pbzx":
        raise ValueError("Missing pbzx header")
    block_size, = struct.unpack(">Q", source.read(8))
    while header := source.read(16):
        raw_size, size = struct.unpack(">QQ", header)
        if not 0 < raw_size <= block_size or size > block_size:
            raise ValueError("Invalid pbzx block size")
        data = source.read(size)
        if len(data) != size:
            raise EOFError("Truncated pbzx block")
        if size != raw_size:
            data = lzma.decompress(data)
        if len(data) != raw_size:
            raise ValueError("Unexpected pbzx block length")
        destination.write(data)


if __name__ == "__main__":
    unpack(sys.stdin.buffer, sys.stdout.buffer)
