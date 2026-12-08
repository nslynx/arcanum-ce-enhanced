import re
import struct
from pathlib import Path


class Reader:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def i32(self):
        value = struct.unpack_from("<i", self.data, self.pos)[0]
        self.pos += 4
        return value

    def u8(self):
        value = self.data[self.pos]
        self.pos += 1
        return value

    def skip(self, size):
        self.pos += size


def read_array(reader):
    size, count, _ = reader.i32(), reader.i32(), reader.i32()
    data_position = reader.pos
    reader.skip(size * count)
    raw = reader.data[data_position:reader.pos]
    count = reader.i32()
    reader.skip(count * 4)
    return {"size": size, "count": count, "raw": raw, "data_position": data_position}


def read_field(reader, field_type):
    if field_type == "OD_TYPE_INT32":
        return reader.i32()
    if field_type == "OD_TYPE_INT64":
        if reader.u8():
            value = struct.unpack_from("<q", reader.data, reader.pos)[0]
            reader.skip(8)
            return value
        return None
    if field_type == "OD_TYPE_HANDLE":
        if reader.u8():
            reader.skip(2)
            reader.skip(24)
        return None
    if field_type == "OD_TYPE_STRING":
        if reader.u8():
            size = reader.i32()
            reader.skip(size + 1)
        return None
    if field_type.endswith("_ARRAY"):
        if reader.u8():
            return read_array(reader)
        return None
    raise ValueError(field_type)


def load_fields():
    root = Path(__file__).resolve().parents[1]
    header = (root / "src" / "game" / "obj.h").read_text(encoding="utf-8")
    source = (root / "src" / "game" / "obj.cpp").read_text(encoding="utf-8")
    body = re.search(r"(?:typedef\s+)?enum ObjectField\s*\{(.*?)\}(?:\s*ObjectField)?\s*;", header, re.S).group(1)
    fields = []
    index = 0
    for match in re.finditer(r"^\s*(OBJ_F_[A-Z0-9_]+)(?:\s*=\s*(\d+))?\s*,", body, re.M):
        if match.group(2) is not None:
            index = int(match.group(2))
        fields.append({"idx": index, "name": match.group(1), "type": "?"})
        index += 1
    by_name = {field["name"]: field for field in fields}
    for match in re.finditer(r"object_fields\[(OBJ_F_[A-Z0-9_]+)\]\.type\s*=\s*(OD_TYPE_[A-Z0-9_]+);", source):
        by_name[match.group(1)]["type"] = match.group(2)
    return fields


def field_block(fields, name):
    begin = next(field["idx"] for field in fields if field["name"] == "OBJ_F_" + name + "_BEGIN")
    end = next(field["idx"] for field in fields if field["name"] == "OBJ_F_" + name + "_END")
    return list(range(begin + 1, end))


def available_fields(fields, object_type, type_name):
    common = list(range(1, 37))
    if object_type == 15:
        return common + field_block(fields, "CRITTER") + field_block(fields, "PC")
    if object_type == 16:
        return common + field_block(fields, "CRITTER") + field_block(fields, "NPC")
    if 5 <= object_type <= 14:
        return common + field_block(fields, "ITEM") + field_block(fields, type_name)
    return common + field_block(fields, type_name)


def parse_typed(data, fields, type_name, with_spans=False):
    reader = Reader(data)
    version = reader.i32()
    if version != 119:
        raise ValueError(f"Unsupported prototype version: {version}")
    reader.skip(48)
    object_type = reader.i32()
    selected = available_fields(fields, object_type, type_name)
    for padding in range(0, 1601, 4):
        current = Reader(data)
        current.pos = reader.pos + padding
        values = {}
        positions = {}
        ends = {}
        try:
            for index in selected:
                positions[index] = current.pos
                values[index] = read_field(current, fields[index]["type"])
                ends[index] = current.pos
            remaining = len(data) - current.pos
            if remaining == 0 or (remaining == 4 and data[current.pos:] == b"\0" * 4):
                if with_spans:
                    return object_type, values, positions, ends
                return object_type, values, positions
        except (struct.error, IndexError, ValueError):
            pass
    raise ValueError("No valid prototype padding")


OBJECT_TYPE_NAMES = [
    "WALL", "PORTAL", "CONTAINER", "SCENERY", "PROJECTILE", "WEAPON",
    "AMMO", "ARMOR", "GOLD", "FOOD", "SCROLL", "KEY", "KEY_RING",
    "WRITTEN", "GENERIC", "PC", "NPC", "TRAP", "UNIQUE_NPC",
]


def prototype_type_name(data):
    object_type = struct.unpack_from("<i", data, 52)[0]
    if object_type < 0 or object_type >= len(OBJECT_TYPE_NAMES):
        raise ValueError(f"Unexpected prototype object type: {object_type}")
    return OBJECT_TYPE_NAMES[object_type]


def comparable_field(value):
    if isinstance(value, dict) and "raw" in value:
        return value["size"], value["count"], value["raw"]
    return value


def copy_prototype_fields(source, destination, fields, type_name, field_names):
    source_type, source_values, source_starts, source_ends = parse_typed(
        source, fields, type_name, with_spans=True
    )
    destination_type, destination_values, destination_starts, destination_ends = parse_typed(
        destination, fields, type_name, with_spans=True
    )
    if source_type != destination_type:
        raise ValueError(f"Prototype type mismatch: {source_type} != {destination_type}")

    by_name = {field["name"]: field["idx"] for field in fields}
    selected = []
    for name in sorted(field_names):
        index = by_name[name]
        if index not in source_values or index not in destination_values:
            raise ValueError(f"Field is not serialized for {type_name}: {name}")
        if comparable_field(source_values[index]) != comparable_field(destination_values[index]):
            selected.append(index)
    if not selected:
        return destination, []

    modified = destination
    for index in sorted(selected, key=destination_starts.__getitem__, reverse=True):
        replacement = source[source_starts[index]:source_ends[index]]
        modified = (
            modified[:destination_starts[index]]
            + replacement
            + modified[destination_ends[index]:]
        )

    _, actual_values, _ = parse_typed(modified, fields, type_name)
    selected_set = set(selected)
    for index, actual in actual_values.items():
        expected = source_values[index] if index in selected_set else destination_values[index]
        if comparable_field(actual) != comparable_field(expected):
            raise ValueError(
                f"Prototype field verification failed for {type_name} {fields[index]['name']}"
            )
    return modified, [fields[index]["name"] for index in selected]
