
import struct
import zlib
import sys
from pathlib import Path

MAGIC = b"DCA1"
HEADER_FORMAT = "<4sQQI"
HEADER_SIZE = struct.calcsize(HEADER_FORMAT)


def add_position(index, data, positions):
    if index + 3 > len(data):
        return

    key = data[index:index + 3]
    bucket = positions.setdefault(key, [])

    bucket.append(index)

    while bucket and index - bucket[0] > 255:
        bucket.pop(0)


def find_backref(data, index, positions):
    if index + 3 > len(data):
        return 0, 0

    key = data[index:index + 3]
    bucket = positions.get(key)

    if not bucket:
        return 0, 0

    best_length = 0
    best_distance = 0

    maximum = min(66, len(data) - index)

    for previous in reversed(bucket):
        distance = index - previous

        if distance > 255:
            break

        length = 3

        while length < maximum:
            if data[previous + length] != data[index + length]:
                break

            length += 1

        if length > best_length:
            best_length = length
            best_distance = distance

            if length == maximum:
                break

    return best_length, best_distance


def find_run(data, index):
    if index >= len(data):
        return 0

    maximum = min(66, len(data) - index)
    length = 1

    while length < maximum:
        if data[index + length] != data[index]:
            break

        length += 1

    return length


def compress(data):
    data = bytes(data)

    output = bytearray()
    positions = {}

    index = 0
    size = len(data)

    while index < size:

        # First check for repeated bytes.
        run_length = find_run(data, index)

        if run_length >= 3:
            output.append(0x40 | (run_length - 3))
            output.append(data[index])

            index += run_length
            continue

        # Check for a back-reference.
        match_length, distance = find_backref(
            data,
            index,
            positions
        )

        if match_length >= 3:
            output.append(0x80 | (match_length - 3))
            output.append(distance)

            for position in range(index, index + match_length):
                add_position(position, data, positions)

            index += match_length
            continue

        # No match: build a raw packet.
        start = index

        while index < size and index - start < 64:

            run_length = find_run(data, index)

            if run_length >= 3:
                break

            match_length, distance = find_backref(
                data,
                index,
                positions
            )

            if match_length >= 3:
                break

            add_position(index, data, positions)
            index += 1

        raw_length = index - start

        output.append(raw_length - 1)
        output.extend(data[start:index])

    return bytes(output)


def decompress(data):
    data = bytes(data)

    output = bytearray()
    index = 0

    while index < len(data):

        control = data[index]
        index += 1

        packet_type = control >> 6
        value = control & 0x3F

        if packet_type == 0:
            # Raw packet.
            length = value + 1

            if index + length > len(data):
                raise ValueError("Incomplete raw packet")

            output.extend(data[index:index + length])
            index += length

        elif packet_type == 1:
            # Repeated-byte packet.
            length = value + 3

            if index >= len(data):
                raise ValueError("Incomplete repeat packet")

            byte = data[index]
            index += 1

            output.extend(bytes([byte]) * length)

        elif packet_type == 2:
            # Back-reference packet.
            length = value + 3

            if index >= len(data):
                raise ValueError("Incomplete back-reference")

            distance = data[index]
            index += 1

            if distance == 0 or distance > len(output):
                raise ValueError("Invalid back-reference distance")

            for _ in range(length):
                output.append(output[-distance])

        else:
            raise ValueError("Reserved packet type")

    return bytes(output)


def compress_file(source, destination):
    original = Path(source).read_bytes()
    packed = compress(original)

    checksum = zlib.crc32(original) & 0xFFFFFFFF

    header = struct.pack(
        HEADER_FORMAT,
        MAGIC,
        len(original),
        len(packed),
        checksum
    )

    Path(destination).write_bytes(header + packed)

    print(f"Original size: {len(original)}")
    print(f"Compressed size: {len(packed)}")


def decompress_file(source, destination):
    data = Path(source).read_bytes()

    if len(data) < HEADER_SIZE:
        raise ValueError("DCA file is too small")

    magic, original_size, packed_size, checksum = struct.unpack(
        HEADER_FORMAT,
        data[:HEADER_SIZE]
    )

    if magic != MAGIC:
        raise ValueError("Not a DCA1 file")

    packed = data[HEADER_SIZE:]

    if len(packed) != packed_size:
        raise ValueError("Packed size mismatch")

    original = decompress(packed)

    if len(original) != original_size:
        raise ValueError("Original size mismatch")

    actual_checksum = zlib.crc32(original) & 0xFFFFFFFF

    if actual_checksum != checksum:
        raise ValueError("Checksum mismatch")

    Path(destination).write_bytes(original)

    print(f"Decompressed size: {len(original)}")


def main():
    if len(sys.argv) != 4:
        print("DCA-1 Compression Tool")
        print("Commands:")
        print("  python dca.py compress INPUT OUTPUT")
        print("  python dca.py decompress INPUT OUTPUT")
        return

    command = sys.argv[1].lower()

    if command == "compress":
        compress_file(sys.argv[2], sys.argv[3])

    elif command == "decompress":
        decompress_file(sys.argv[2], sys.argv[3])

    else:
        print("Unknown command")


if __name__ == "__main__":
    main()
