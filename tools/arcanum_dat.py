import struct
import zlib
from pathlib import Path


def read_catalog(path):
    data = Path(path).read_bytes()
    format_id, _ = struct.unpack_from("<ii", data, len(data) - 12)
    if format_id not in (0x44415420, 0x44415431):
        raise ValueError(f"Unsupported DAT format: {path}")

    entry_table_offset = struct.unpack_from("<i", data, len(data) - 4)[0]
    position = len(data) - 4 - entry_table_offset
    entry_table_size = struct.unpack_from("<i", data, position)[0]
    position += 4
    data_base = len(data) - entry_table_size - entry_table_offset
    count = struct.unpack_from("<i", data, position)[0]
    position += 4

    entries = []
    for _ in range(count):
        name_size = struct.unpack_from("<i", data, position)[0]
        position += 4
        name = data[position:position + name_size].rstrip(b"\0").decode("ascii")
        position += name_size
        position += 4
        flags, size, compressed_size, offset = struct.unpack_from("<iiii", data, position)
        position += 16
        entries.append((name, flags, size, compressed_size, data_base + offset))
    return data, entries


def extract(data, entry):
    _, _, size, compressed_size, offset = entry
    raw = data[offset:offset + compressed_size]
    try:
        blob = zlib.decompress(raw)
    except zlib.error:
        blob = raw
    if len(blob) != size:
        raise ValueError("DAT entry size mismatch")
    return blob


def read_files(path):
    data, entries = read_catalog(path)
    return {
        entry[0]: extract(data, entry)
        for entry in entries
        if entry[1] != 1024
    }


def verify_engine_catalog(entries):
    names = [entry[0].lower() for entry in entries]
    if len(names) != len(set(names)):
        raise ValueError("Duplicate DAT paths")
    if names != sorted(names):
        raise ValueError("DAT catalog is not globally sorted")

    for entry, target in zip(entries, names):
        left = 0
        right = len(entries) - 1
        while left <= right:
            middle = (left + right) // 2
            if names[middle] < target:
                left = middle + 1
            elif names[middle] > target:
                right = middle - 1
            else:
                break
        else:
            raise ValueError(f"Engine binary search failed: {entry[0]}")


def write_dat(path, files):
    normalized = {
        name.replace("/", "\\"): bytes(blob)
        for name, blob in files.items()
    }
    if len(normalized) != len(files):
        raise ValueError("Duplicate normalized DAT paths")

    directories = set()
    for name in normalized:
        parts = name.split("\\")[:-1]
        for index in range(len(parts)):
            directories.add("\\".join(parts[:index + 1]))

    data = bytearray()
    records = []
    for name in sorted(directories):
        records.append((name, 1024, 0, 0, 0))
    for name in sorted(normalized):
        blob = normalized[name]
        compressed = zlib.compress(blob)
        records.append((name, 2, len(blob), len(compressed), len(data)))
        data.extend(compressed)
    records.sort(key=lambda record: record[0].lower())

    entries = bytearray()
    name_table_size = 0
    for name, flags, size, compressed_size, offset in records:
        encoded = name.encode("ascii") + b"\0"
        name_table_size += len(encoded)
        entries.extend(struct.pack("<i", len(encoded)))
        entries.extend(encoded)
        entries.extend(struct.pack("<iiiii", 0, flags, size, compressed_size, offset))

    table_size = len(entries)
    file_size = len(data) + 8 + table_size + 12
    entry_table_offset = file_size - 4 - len(data)
    entry_table_size = file_size - entry_table_offset

    output = Path(path)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as stream:
        stream.write(data)
        stream.write(struct.pack("<ii", entry_table_size, len(records)))
        stream.write(entries)
        stream.write(struct.pack("<iii", 0x44415420, name_table_size, entry_table_offset))

    packed = output.read_bytes()
    _, entries_read = read_catalog(output)
    verify_engine_catalog(entries_read)
    actual = {
        entry[0]: extract(packed, entry)
        for entry in entries_read
        if entry[1] != 1024
    }
    if actual != normalized:
        raise ValueError(f"DAT verification failed: {output}")
