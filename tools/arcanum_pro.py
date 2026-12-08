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
    body = re.search(r"typedef enum ObjectField\s*\{(.*?)\}\s*ObjectField;", header, re.S).group(1)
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


def parse_typed(data, fields, type_name):
    reader = Reader(data)
    version = reader.i32()
    if version != 119:
        raise ValueError(f"Unsupported prototype version: {version}")
    reader.skip(48)
    object_type = reader.i32()
    selected = list(range(1, 37)) + field_block(fields, "ITEM") + field_block(fields, type_name)
    for padding in range(0, 1601, 4):
        current = Reader(data)
        current.pos = reader.pos + padding
        values = {}
        positions = {}
        try:
            for index in selected:
                positions[index] = current.pos
                values[index] = read_field(current, fields[index]["type"])
            if current.pos == len(data):
                return object_type, values, positions
        except (struct.error, IndexError, ValueError):
            pass
    raise ValueError("No valid prototype padding")
