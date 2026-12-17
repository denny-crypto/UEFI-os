import os
import sys
import struct
import zlib
import tempfile
import time
from pathlib import Path, PurePosixPath

import dca

# DCF5 format version
MAGIC = b"DCF5"
VERSION_MAJOR = 1
VERSION_MINOR = 0

FILE = 1
DIRECTORY = 2

METHOD_STORED = 0
METHOD_DCA = 1
METHOD_CHUNKED = 2

CHUNK_SIZE = 1024 * 1024

# Header fields:
# magic, major version, minor version, entry count,
# directory size, data size, archive creation timestamp
HEADER_FORMAT = "<4sHHIQQQ"
ENTRY_FORMAT = "<BBHQQIQI"
CHUNK_FORMAT = "<BII"

HEADER_SIZE = struct.calcsize(HEADER_FORMAT)
ENTRY_SIZE = struct.calcsize(ENTRY_FORMAT)
CHUNK_HEADER_SIZE = struct.calcsize(CHUNK_FORMAT)


def read_exact(file, size):
    data = file.read(size)

    if len(data) != size:
        raise ValueError("Unexpected end of archive")

    return data


def validate_archive_name(name):
    if not name or "\x00" in name or "\\" in name or ":" in name:
        raise ValueError("Invalid archive filename")

    path = PurePosixPath(name)

    if path.is_absolute():
        raise ValueError("Absolute archive paths are not allowed")

    if any(part in ("", ".", "..") for part in name.split("/")):
        raise ValueError("Unsafe archive path")

    return path


def create_archive(folder_name, archive_name):
    folder = Path(folder_name)

    if not folder.is_dir():
        raise FileNotFoundError(f"Folder not found: {folder}")

    entries = []
    total_data_size = 0
    archive_created = int(time.time())

    with tempfile.TemporaryFile(mode="w+b") as spool:
        for path in sorted(folder.rglob("*")):
            if path.is_symlink():
                raise ValueError(f"Symbolic links are not supported: {path}")

            name = path.relative_to(folder).as_posix()
            name_bytes = name.encode("utf-8")

            if len(name_bytes) > 65535:
                raise ValueError(f"Filename is too long: {name}")

            modified = int(path.stat().st_mtime)

            if path.is_dir():
                entries.append((
                    DIRECTORY,
                    METHOD_STORED,
                    name,
                    0,
                    0,
                    0,
                    modified,
                    0
                ))

            elif path.is_file():
                original_size = 0
                packed_size = 0
                checksum = 0

                with open(path, "rb") as source:
                    while True:
                        chunk = source.read(CHUNK_SIZE)

                        if not chunk:
                            break

                        compressed = dca.compress(chunk)

                        if len(compressed) < len(chunk):
                            method = METHOD_DCA
                            packed = compressed
                        else:
                            method = METHOD_STORED
                            packed = chunk

                        chunk_header = struct.pack(
                            CHUNK_FORMAT,
                            method,
                            len(chunk),
                            len(packed)
                        )

                        spool.write(chunk_header)
                        spool.write(packed)

                        original_size += len(chunk)
                        packed_size += len(chunk_header) + len(packed)
                        checksum = zlib.crc32(chunk, checksum)

                checksum &= 0xFFFFFFFF

                entries.append((
                    FILE,
                    METHOD_CHUNKED,
                    name,
                    original_size,
                    packed_size,
                    checksum,
                    modified,
                    0
                ))

                total_data_size += packed_size

        directory = bytearray()

        for entry in entries:
            kind, method, name, original_size, packed_size, checksum, modified, attributes = entry
            name_bytes = name.encode("utf-8")

            directory.extend(struct.pack(
                ENTRY_FORMAT,
                kind,
                method,
                len(name_bytes),
                original_size,
                packed_size,
                checksum,
                modified,
                attributes
            ))

            directory.extend(name_bytes)

        header = struct.pack(
            HEADER_FORMAT,
            MAGIC,
            VERSION_MAJOR,
            VERSION_MINOR,
            len(entries),
            len(directory),
            total_data_size,
            archive_created
        )

        with open(archive_name, "wb") as archive:
            archive.write(header)
            archive.write(directory)

            spool.seek(0)

            while True:
                chunk = spool.read(CHUNK_SIZE)

                if not chunk:
                    break

                archive.write(chunk)

    file_count = sum(1 for entry in entries if entry[0] == FILE)

    print("DCF5 archive created!")
    print(f"Version: {VERSION_MAJOR}.{VERSION_MINOR}")
    print(f"Entries: {len(entries)}")
    print(f"Files: {file_count}")
    print(f"Created: {time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(archive_created))}")
    print(f"Archive size: {Path(archive_name).stat().st_size}")


def read_archive(archive_name):
    archive_path = Path(archive_name)
    archive_size = archive_path.stat().st_size

    with open(archive_path, "rb") as archive:
        if archive_size < HEADER_SIZE:
            raise ValueError("Archive is too small")

        header = read_exact(archive, HEADER_SIZE)

        (
            magic,
            major,
            minor,
            count,
            directory_size,
            data_size,
            archive_created
        ) = struct.unpack(HEADER_FORMAT, header)

        if magic != MAGIC:
            raise ValueError("Not a DCF5 archive")

        if major != VERSION_MAJOR:
            raise ValueError(
                f"Unsupported DCF5 major version: {major}"
            )

        if minor > VERSION_MINOR:
            raise ValueError(
                f"Unsupported DCF5 minor version: {minor}"
            )

        data_offset = HEADER_SIZE + directory_size

        if data_offset + data_size != archive_size:
            raise ValueError("Archive size does not match header")

        directory = read_exact(archive, directory_size)

    entries = []
    position = 0
    seen_names = set()

    for _ in range(count):
        if position + ENTRY_SIZE > len(directory):
            raise ValueError("Incomplete directory entry")

        values = struct.unpack(
            ENTRY_FORMAT,
            directory[position:position + ENTRY_SIZE]
        )

        position += ENTRY_SIZE

        (
            kind,
            method,
            name_size,
            original_size,
            packed_size,
            checksum,
            modified,
            attributes
        ) = values

        if name_size == 0 or position + name_size > len(directory):
            raise ValueError("Incomplete or empty filename")

        try:
            name = directory[position:position + name_size].decode("utf-8")
        except UnicodeDecodeError as error:
            raise ValueError("Invalid UTF-8 filename") from error

        position += name_size
        validate_archive_name(name)

        if name in seen_names:
            raise ValueError(f"Duplicate archive path: {name}")

        seen_names.add(name)

        if kind not in (FILE, DIRECTORY):
            raise ValueError("Unknown entry type")

        if kind == FILE:
            if method != METHOD_CHUNKED:
                raise ValueError("Unsupported file storage method")
        else:
            if method != METHOD_STORED:
                raise ValueError("Invalid directory method")

            if original_size != 0 or packed_size != 0 or checksum != 0:
                raise ValueError("Invalid directory metadata")

        entries.append((
            kind,
            method,
            name,
            original_size,
            packed_size,
            checksum,
            modified,
            attributes
        ))

    if position != len(directory):
        raise ValueError("Unexpected extra directory data")

    expected_data_size = sum(
        entry[4] for entry in entries
        if entry[0] == FILE
    )

    if expected_data_size != data_size:
        raise ValueError("File data size mismatch")

    # Prevent a file entry from also being used as a parent directory.
    file_names = {
        entry[2] for entry in entries
        if entry[0] == FILE
    }

    for entry in entries:
        parts = entry[2].split("/")
        for index in range(1, len(parts)):
            parent = "/".join(parts[:index])
            if parent in file_names:
                raise ValueError(
                    f"File path is used as a directory: {parent}"
                )

    return entries, data_offset, archive_created


def read_file_chunks(archive, packed_size):
    remaining = packed_size

    while remaining > 0:
        if remaining < CHUNK_HEADER_SIZE:
            raise ValueError("Incomplete chunk header")

        header = read_exact(archive, CHUNK_HEADER_SIZE)
        remaining -= CHUNK_HEADER_SIZE

        method, raw_size, compressed_size = struct.unpack(
            CHUNK_FORMAT,
            header
        )

        if method not in (METHOD_STORED, METHOD_DCA):
            raise ValueError("Unknown chunk compression method")

        if raw_size == 0 or raw_size > CHUNK_SIZE:
            raise ValueError("Invalid chunk size")

        if compressed_size == 0 or compressed_size > remaining:
            raise ValueError("Invalid compressed chunk size")

        packed = read_exact(archive, compressed_size)
        remaining -= compressed_size

        if method == METHOD_STORED:
            original = packed
        else:
            original = dca.decompress(packed)

        if len(original) != raw_size:
            raise ValueError("Chunk size verification failed")

        yield original


def verify_archive(archive_name):
    entries, data_offset, archive_created = read_archive(archive_name)
    files_checked = 0

    with open(archive_name, "rb") as archive:
        archive.seek(data_offset)

        for entry in entries:
            (
                kind,
                method,
                name,
                original_size,
                packed_size,
                expected_checksum,
                modified,
                attributes
            ) = entry

            if kind == DIRECTORY:
                continue

            actual_size = 0
            checksum = 0

            for chunk in read_file_chunks(archive, packed_size):
                actual_size += len(chunk)
                checksum = zlib.crc32(chunk, checksum)

            checksum &= 0xFFFFFFFF

            if actual_size != original_size:
                raise ValueError(f"Size check failed: {name}")

            if checksum != expected_checksum:
                raise ValueError(f"Checksum failed: {name}")

            files_checked += 1

    print("DCF5 archive is valid!")
    print(f"Version: {VERSION_MAJOR}.{VERSION_MINOR}")
    print(f"Entries checked: {len(entries)}")
    print(f"Files checked: {files_checked}")
    print(
        "Created:",
        time.strftime(
            "%Y-%m-%d %H:%M:%S",
            time.localtime(archive_created)
        )
    )


def list_archive(archive_name):
    entries, data_offset, archive_created = read_archive(archive_name)

    print(f"\nDCF5 Archive: {archive_name}")
    print(f"Version: {VERSION_MAJOR}.{VERSION_MINOR}")
    print(
        "Created:",
        time.strftime(
            "%Y-%m-%d %H:%M:%S",
            time.localtime(archive_created)
        )
    )
    print("-" * 75)
    print(f"{'Type':<12} {'Size':>12} {'Packed':>12} {'Method':<12} Name")
    print("-" * 75)

    total_original = 0
    total_packed = 0

    for entry in entries:
        kind, method, name, original_size, packed_size, checksum, modified, attributes = entry

        if kind == DIRECTORY:
            print(f"{'Directory':<12} {'-':>12} {'-':>12} {'-':<12} {name}")
            continue

        print(
            f"{'File':<12} "
            f"{original_size:>12} "
            f"{packed_size:>12} "
            f"{'Chunked':<12} "
            f"{name}"
        )

        total_original += original_size
        total_packed += packed_size

    print("-" * 75)
    print(f"Original data: {total_original} bytes")
    print(f"Packed data:   {total_packed} bytes")
    print(f"Entries:       {len(entries)}")


def extract_archive(archive_name, destination):
    entries, data_offset, archive_created = read_archive(archive_name)

    destination = Path(destination).resolve()
    destination.mkdir(parents=True, exist_ok=True)

    directories = []

    with open(archive_name, "rb") as archive:
        archive.seek(data_offset)

        for entry in entries:
            (
                kind,
                method,
                name,
                original_size,
                packed_size,
                expected_checksum,
                modified,
                attributes
            ) = entry

            validate_archive_name(name)
            target = (destination / Path(*name.split("/"))).resolve()

            if not target.is_relative_to(destination):
                raise ValueError(f"Unsafe archive path: {name}")

            if kind == DIRECTORY:
                target.mkdir(parents=True, exist_ok=True)
                directories.append((target, modified))
                continue

            target.parent.mkdir(parents=True, exist_ok=True)

            actual_size = 0
            checksum = 0

            with open(target, "wb") as output:
                for chunk in read_file_chunks(archive, packed_size):
                    output.write(chunk)
                    actual_size += len(chunk)
                    checksum = zlib.crc32(chunk, checksum)

            checksum &= 0xFFFFFFFF

            if actual_size != original_size:
                raise ValueError(f"Size check failed: {name}")

            if checksum != expected_checksum:
                raise ValueError(f"Checksum failed: {name}")

            os.utime(target, (modified, modified))

    for directory, modified in reversed(directories):
        os.utime(directory, (modified, modified))

    print(f"Extracted to: {destination}")


def main():
    if len(sys.argv) < 3:
        print("DCF5 Archive Tool")
        print("Commands:")
        print("  python dcf5.py create FOLDER ARCHIVE.dcf")
        print("  python dcf5.py extract ARCHIVE.dcf DESTINATION")
        print("  python dcf5.py verify ARCHIVE.dcf")
        print("  python dcf5.py list ARCHIVE.dcf")
        return

    command = sys.argv[1].lower()

    if command == "create" and len(sys.argv) == 4:
        create_archive(sys.argv[2], sys.argv[3])

    elif command == "extract" and len(sys.argv) == 4:
        extract_archive(sys.argv[2], sys.argv[3])

    elif command == "verify" and len(sys.argv) == 3:
        verify_archive(sys.argv[2])

    elif command == "list" and len(sys.argv) == 3:
        list_archive(sys.argv[2])

    else:
        print("Invalid command or arguments")


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"ERROR: {error}")
        sys.exit(1)
