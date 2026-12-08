#!/usr/bin/env python3
import argparse
import hashlib
import json
import re
import struct
from pathlib import Path

from arcanum_dat import extract, read_catalog, read_files, write_dat
from arcanum_pro import load_fields, parse_typed

SOURCE_HASHES = {
    "Arcanum.patch7": "534c14058585b250c80bb02f047c68b75618882b197220673a98ca809a191b13",
    "Arcanum.patch8": "770cf31938358eb8736092381c7e92bfda18a65f709a6fd81dfda4c86543522b",
}
EXPECTED_OVERLAP = {
    r"mes\item_effect.mes",
    r"rules\schematic.mes",
    r"rules\SpellList.mes",
}
BOOMERANG_PROTOTYPE = r"proto\006223 - Weapon.pro"
BOOMERANG_HIT_SCRIPT = r"scr\30331_Charged_Boomerang_HIT.scr"
MVE_MASK = 1
GRENADE_MASK = 2
TECH_MASK = 4

OUTPUT_VALUES = {
    2610: (5, 6), 2620: (5, 6), 2630: (4, 5), 2640: (3, 4), 2650: (3, 4),
    4620: (3, 4), 4630: (3, 4), 4660: (1, 3), 4670: (1, 3), 4680: (1, 3),
}
WEIGHTS = [
    (15152, 15132, 20, 10, "Explosive"),
    (15154, 15134, 20, 15, "Dynamite"),
    (15170, 15150, 20, 5, "Flash"),
    (15171, 15151, 20, 5, "Smoke"),
    (15172, 15152, 20, 10, "Stun"),
    (15173, 15153, 20, 15, "Fire Obstruction"),
    (15182, 15162, 30, 10, "Hallucination"),
    (15183, 15163, 30, 10, "Electrocution"),
    (15184, 15164, 30, 15, "Concussion"),
    (15185, 15165, 30, 10, "Knock Out Gas"),
    (15186, 15166, 30, 10, "Mustard Gas"),
    (15193, 15173, 50, 15, "Time Bomb"),
    (15194, 15174, 50, 15, "Plastique"),
]
GOG_ARCHIVES = [
    "modules/Arcanum.PATCH0", "modules/Arcanum.dat", "Arcanum4.dat",
    "arcanum3.dat", "arcanum2.dat", "arcanum1.dat",
]
MVE_COMMON_ARCHIVES = ["ArcanumC_ModpackCommon.dat", "ArcanumA_Rules.dat"]
MVE_LANGUAGE_ARCHIVES = ["ArcanumC_ModpackLanguage.dat", "ArcanumA_Language.dat"]
MVE_EN_LANGUAGE_ARCHIVES = [
    "GPS_SYSTEM/EngLang/SEM/ArcanumC_ModpackLanguage.dat",
    "GPS_SYSTEM/EngLang/ArcanumA_Language.dat",
]


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def normalized_names(files):
    return {name.lower() for name in files}


def remove_legacy_boomerang_script(files):
    if BOOMERANG_HIT_SCRIPT not in files:
        raise ValueError(f"Missing expected input: {BOOMERANG_HIT_SCRIPT}")
    del files[BOOMERANG_HIT_SCRIPT]

    prototype = bytearray(files[BOOMERANG_PROTOTYPE])
    for counters in (0x000A0501, 0x010A0500):
        script = struct.pack("<III", 0, counters, 30331)
        if prototype.count(script) != 1:
            raise ValueError(f"Unexpected Charged Boomerang script state: {counters:#x}")
        prototype = prototype.replace(script, b"\0" * 12, 1)
    files[BOOMERANG_PROTOTYPE] = bytes(prototype)


def read_first(game_root, relative_path, archive_names):
    for name in archive_names:
        path = game_root / name
        if not path.is_file():
            continue
        data, entries = read_catalog(path)
        entry = next((item for item in entries if item[0].lower() == relative_path.lower()), None)
        if entry is not None:
            return extract(data, entry)
    physical = game_root / "data" / Path(*relative_path.split("\\"))
    if physical.is_file():
        return physical.read_bytes()
    raise KeyError(relative_path)


def read_prototype(game_root, file_number):
    prefix = f"{file_number:06d} - "
    physical = list((game_root / "data" / "proto").glob(prefix + "*.pro"))
    if len(physical) > 1:
        raise ValueError(f"Multiple physical prototypes for {file_number}")
    if physical:
        return physical[0].read_bytes(), "proto\\" + physical[0].name

    for name in GOG_ARCHIVES:
        path = game_root / name
        if not path.is_file():
            continue
        data, entries = read_catalog(path)
        matches = [
            entry for entry in entries
            if entry[0].lower().startswith("proto\\" + prefix.lower())
            and entry[0].lower().endswith(".pro")
        ]
        if len(matches) > 1:
            raise ValueError(f"Multiple archived prototypes for {file_number} in {name}")
        if matches:
            return extract(data, matches[0]), matches[0][0]
    raise KeyError(f"Prototype {file_number}")


def append_entries(data, entries):
    for number, text in entries:
        if f"{{{number}}}".encode("ascii") in data:
            raise ValueError(f"MES entry already exists: {number}")
        if data and not data.endswith(b"\n"):
            data += b"\r\n"
        data += f"{{{number}}}{{{text}}}\r\n".encode("cp1251")
    return data


def replace_once(data, old, new):
    if data.count(old) != 1:
        raise ValueError(f"Expected one occurrence, got {data.count(old)}: {old!r}")
    return data.replace(old, new, 1)


def replace_damage(line, value):
    result, count = re.subn(rb"Dmg: \d+-\d+", f"Dmg: {value}".encode("ascii"), line, count=1)
    if count != 1:
        raise ValueError(f"Damage component not found: {line!r}")
    return result


def add_disintegrator_spell(data):
    component_ids = {
        13055: 6805,
        13056: 6806,
        13057: 6809,
        13058: 6810,
        13059: 6811,
        13060: 6812,
        13061: 6813,
        13062: 6814,
        13063: 6815,
    }
    lines = []
    fire_line = None
    for number in (13050, 13051, 13053, *range(13055, 13064)):
        pattern = rb"(?m)^\{" + str(number).encode("ascii") + rb"\}\{[^\r\n]*\}"
        match = re.search(pattern, data)
        if match is None:
            raise ValueError(f"Missing spell component {number}")
        target = component_ids.get(number, number - 6250)
        line = match.group(0).replace(f"{{{number}}}".encode("ascii"), f"{{{target}}}".encode("ascii"), 1)
        if number == 13055:
            line = replace_damage(line, "50-150")
        elif number == 13056:
            line = replace_damage(line, "25-65")
            fire_line = match.group(0).replace(b"{13056}", b"{6807}", 1)
            fire_line = replace_once(fire_line, b"DmgType: Dmg_Magic", b"DmgType: Dmg_Fire")
            fire_line = replace_damage(fire_line, "25-50")
        lines.append(line)
    if fire_line is None:
        raise ValueError("Missing Disintegrator fire component")
    electric_line = replace_once(fire_line, b"{6807}", b"{6808}")
    electric_line = replace_once(electric_line, b"DmgType: Dmg_Fire", b"DmgType: Dmg_Electrical")
    lines.insert(2, b"{6802}{Is_Tech: 1}")
    lines.append(fire_line)
    lines.append(electric_line)

    def line_number(line):
        return int(re.match(rb"\{(\d+)\}", line).group(1))

    lines.sort(key=line_number)
    expected = [6800, 6801, 6802, 6803, *range(6805, 6816)]
    if [line_number(line) for line in lines] != expected:
        raise ValueError("Invalid Disintegrator spell layout")
    existing = [int(number) for number in re.findall(rb"(?m)^\{(68[0-4]\d)\}\{", data)]
    if existing != [6800, 6801, 6803, 6805, 6807]:
        raise ValueError(f"Unexpected placeholder spell layout: {existing}")
    pattern = rb"(?m)^\{68[0-4]\d\}\{[^\r\n]*\}(?:\r?\n|$)"
    data, removed = re.subn(pattern, b"", data)
    if removed != 5:
        raise ValueError(f"Unexpected placeholder count: {removed}")
    anchor = b"{6850}"
    if data.count(anchor) != 1:
        raise ValueError("Missing spell insertion anchor")
    return data.replace(anchor, b"\r\n".join(lines) + b"\r\n" + anchor, 1)


def upsert_mes_entries(data, entries):
    for number, text in entries:
        replacement = f"{{{number}}}{{{text}}}".encode("cp1251")
        pattern = rb"(?m)^\{" + str(number).encode("ascii") + rb"\}\{[^\r\n]*\}"
        if re.search(pattern, data):
            data, count = re.subn(pattern, replacement, data, count=1)
            if count != 1:
                raise ValueError(f"Cannot replace MES entry {number}")
        else:
            data = append_entries(data, [(number, text)])
    return data


def build_grenade_gog(game_root, text_language, translation_overlay=None):
    files = {}
    schematic = read_first(game_root, r"rules\schematic.mes", GOG_ARCHIVES)
    for schematic_id, (old, new) in OUTPUT_VALUES.items():
        old_entry = f"{{{schematic_id + 6}}}{{{old}}}".encode("ascii")
        new_entry = f"{{{schematic_id + 6}}}{{{new}}}".encode("ascii")
        schematic = replace_once(schematic, old_entry, new_entry)
    files[r"rules\schematic.mes"] = schematic

    spell_list = read_first(game_root, r"rules\SpellList.mes", GOG_ARCHIVES)
    for start, end, old, new in (
        (b"{11305}", b"{11306}", b"Dmg: 10-100", b"Dmg: 10-20"),
        (b"{12955}", b"{12956}", b"Dmg: 5-30", b"Dmg: 30-60"),
        (b"{12956}", b"{12957}", b"Dmg: 1-5", b"Dmg: 10-25"),
        (b"{13055}", b"{13056}", b"Dmg: 25-50", b"Dmg: 70-120"),
    ):
        begin = spell_list.index(start)
        finish = spell_list.index(end, begin + len(start))
        block = spell_list[begin:finish]
        if block.count(old) != 1:
            raise ValueError(f"Unexpected spell damage in {start!r}")
        block = block.replace(old, new)
        spell_list = spell_list[:begin] + block + spell_list[finish:]
    for start, end in ((b"{13005}", b"{13006}"), (b"{13010}", b"{13011}")):
        begin = spell_list.index(start)
        finish = spell_list.index(end, begin + len(start))
        block = spell_list[begin:finish]
        if block.count(b"DmgType: Dmg_Poison") != 1:
            raise ValueError(f"Unexpected damage type in {start!r}")
        block = block.replace(b"DmgType: Dmg_Poison", b"DmgType: Dmg_Acid")
        spell_list = spell_list[:begin] + block + spell_list[finish:]
    files[r"rules\SpellList.mes"] = spell_list

    item_effect = read_first(game_root, r"mes\item_effect.mes", GOG_ARCHIVES)
    if translation_overlay is not None and r"mes\item_effect.mes" in translation_overlay:
        item_effect = translation_overlay[r"mes\item_effect.mes"]
    if text_language == "en":
        effect_entries = [
            (10085, "Acid damage: 10-20"),
            (15163, "D:10-25  ED:30-60"),
            (15164, "D:70-120  FT:15-50"),
            (15166, "Acid damage: 15-25"),
        ]
    else:
        effect_entries = [
            (10085, "Кислотный урон: 10-20"),
            (15163, "УР:10-25  УЭ:30-60"),
            (15164, "УР:70-120  ЭН:15-50"),
            (15166, "Кислотный урон: 15-25"),
        ]
    files[r"mes\item_effect.mes"] = upsert_mes_entries(item_effect, effect_entries)

    fields = load_fields()
    for file_number, description, old_weight, new_weight, name in WEIGHTS:
        data, path = read_prototype(game_root, file_number)
        object_type, values, positions = parse_typed(data, fields, "GENERIC")
        if object_type != 14 or values[23] != description or values[89] != old_weight:
            raise ValueError(f"Unexpected GOG prototype baseline: {name}")
        modified = bytearray(data)
        struct.pack_into("<i", modified, positions[89], new_weight)
        files[path] = bytes(modified)
    return files


def build_grenade_mve_english(game_root, accepted):
    files = dict(accepted)
    item_effect = read_first(game_root, r"mes\item_effect.mes", MVE_EN_LANGUAGE_ARCHIVES)
    files[r"mes\item_effect.mes"] = upsert_mes_entries(item_effect, [
        (10085, "Acid damage: 10-20"),
        (15163, "D:10-25  ED:30-60"),
        (15164, "D:70-120  FT:15-50"),
        (15166, "Acid damage: 15-25"),
    ])
    return files


def build_tech_package(base_root, base_archives, text_root, text_archives, accepted, text_language, shared_base=None, translation_overlay=None):
    english = text_language == "en"
    files = dict(accepted)
    remove_legacy_boomerang_script(files)

    def resource(path, archives):
        if shared_base is not None:
            return shared_base[path]
        return read_first(base_root, path, archives)

    def text_resource(path):
        if shared_base is not None and path in shared_base:
            return shared_base[path]
        if translation_overlay is not None and path in translation_overlay:
            return translation_overlay[path]
        return read_first(text_root, path, text_archives)

    spell_list = resource(r"rules\SpellList.mes", base_archives)
    files[r"rules\SpellList.mes"] = add_disintegrator_spell(spell_list)

    schematic = resource(r"rules\schematic.mes", base_archives)
    files[r"rules\schematic.mes"] = append_entries(schematic, [
        (5300, "1016"), (5301, "1017"), (5302, "856"), (5303, "8166"),
        (5304, "15082"), (5305, "8315"), (5306, "1"),
        (5310, "1018"), (5311, "1019"), (5312, "857"), (5313, "6166"),
        (5314, "15073"), (5315, "6203"), (5316, "1"),
        (5320, "1020"), (5321, "1021"), (5322, "858"), (5323, "15164"),
        (5324, "15139"), (5325, "15214"), (5326, "1"),
    ])

    item_effect = text_resource(r"mes\item_effect.mes")
    if english:
        effect_entries = [
            (6203, "D:1-10  FT:1-4  ED:10-20 (when charged)"),
            (8315, "Speed: 0 with magic aptitude; +1 at 0-24, +2 at 25-49, +3 at 50-74, +4 at 75-100"),
            (15214, "D:50-150  FT:25-65  FD:25-50  ED:25-50"),
        ]
    else:
        effect_entries = [
            (6203, "УР:1-10 ЭН:1-4 УЭ:10-20 (при заряде)"),
            (8315, "Скорость: 0 при магической; +1 при 0-24, +2 при 25-49, +3 при 50-74, +4 при 75-100"),
            (15214, "УР:50-150  ЭН:25-65  УО:25-50  УЭ:25-50"),
        ]
    files[r"mes\item_effect.mes"] = append_entries(item_effect, effect_entries)

    if english:
        description_entries = [
            (6203, "Charged Boomerang"),
            (8315, "Mechanical Boots"),
            (14134, "Charged Boomerang"),
            (14135, "Mechanical Boots"),
            (15214, "Vendigroth Disintegrator"),
            (14136, "Vendigroth Disintegrator"),
        ]
        schematic_entries = [
            (1016, "Mechanical Boots"),
            (1017, "Metal Boots and a Large Spring. Speed: 0 with magic aptitude; +1 at 0-24, +2 at 25-49, +3 at 50-74, +4 at 75-100."),
            (1018, "Charged Boomerang"),
            (1019, "A Balanced Boomerang and a Capacitor. Adds 10-20 electrical damage and consumes charges on confirmed hits."),
            (1020, "Vendigroth Disintegrator"),
            (1021, "[The letters on this schematic are faded and barely legible.] ......an experimental charge without equal...... created by Vendigroth's finest weapons engineers...... a concussion grenade and nitroglycerin...... immense destructive power...... use with extreme caution......"),
        ]
    else:
        description_entries = [
            (6203, "Заряженный бумеранг"),
            (8315, "Механические ботинки"),
            (14134, "Заряженный бумеранг"),
            (14135, "Механические ботинки"),
            (15214, "Дезинтегратор Вендигрота"),
            (14136, "Дезинтегратор Вендигрота"),
        ]
        schematic_entries = [
            (1016, "Механические ботинки"),
            (1017, "Металлические ботинки и Большая пружина. Скорость: 0 при магической склонности, +1 при 0-24, +2 при 25-49, +3 при 50-74, +4 при 75-100."),
            (1018, "Заряженный бумеранг"),
            (1019, "Сбалансированный бумеранг и Конденсатор. Добавляет электрический урон 10–20 и использует заряды."),
            (1020, "Дезинтегратор Вендигрота"),
            (1021, "[Буквы на этой схеме очень блеклые и едва различимые.]  ......экспериментальный заряд, не имеющий аналогов...... созданный лучшими оружейниками-взрывотехниками Вендигрота...... фугасная граната и нитроглицерин...... чудовищная разрушительная мощь...... использовать с осторожностью......"),
        ]

    description = text_resource(r"mes\description.mes")
    files[r"mes\description.mes"] = append_entries(description, description_entries)
    schematic_text = text_resource(r"mes\schematic_text.mes")
    files[r"mes\schematic_text.mes"] = append_entries(schematic_text, schematic_entries)
    if shared_base is not None:
        shared_names = {name.lower() for name in EXPECTED_OVERLAP}
        for name, blob in shared_base.items():
            if name.lower() not in shared_names:
                files[name] = blob
    return files


def validate_package(files, expected_count, tech_enabled, language):
    if len(files) != expected_count:
        raise ValueError(f"Unexpected package file count: {len(files)} != {expected_count}")
    for name in files:
        lower = name.lower()
        if lower.startswith("dlg\\") or lower.endswith(".dlg"):
            raise ValueError(f"Dialogue data is outside the mod packages: {name}")
    item_effect = files[r"mes\item_effect.mes"]
    if tech_enabled:
        anchor = "{15214}{D:50-150" if language == "en" else "{15214}{УР:50-150"
    else:
        anchor = "Acid damage: 10-20" if language == "en" else "Кислотный урон: 10-20"
    if anchor.encode("cp1251") not in item_effect:
        raise ValueError(f"Expected {language} content was not found: {anchor}")


def build(game_root, output_dir):
    source_files = {}
    sources = []
    for name, expected_hash in SOURCE_HASHES.items():
        path = game_root / "Modules" / name
        raw = path.read_bytes()
        actual_hash = sha256(raw)
        if actual_hash != expected_hash:
            raise ValueError(
                f"Unverified {name}: expected {expected_hash}, got {actual_hash}. "
                "Use the accepted MVE-RU inputs or update the manifest deliberately."
            )
        source_files[name] = read_files(path)
        sources.append({"name": name, "sha256": actual_hash})

    gog_root = game_root.parent / "Arcanum GOG"
    for relative in GOG_ARCHIVES:
        path = gog_root / relative
        if path.is_file():
            sources.append({
                "name": path.relative_to(game_root.parent).as_posix(),
                "sha256": sha256(path.read_bytes()),
            })

    grenade_ru = dict(source_files["Arcanum.patch7"])
    accepted_tech = source_files["Arcanum.patch8"]
    overlap = normalized_names(grenade_ru) & normalized_names(accepted_tech)
    if overlap != {name.lower() for name in EXPECTED_OVERLAP}:
        raise ValueError(f"Unexpected patch7/patch8 overlap: {sorted(overlap)}")

    translation_path = Path(__file__).resolve().parents[1] / "out" / "mve-languages" / "mve-ru-gog.dat"
    translation_overlay = read_files(translation_path)
    grenade_mve_en = build_grenade_mve_english(game_root, grenade_ru)
    grenade_gog_en = build_grenade_gog(gog_root, "en")
    grenade_gog_ru = build_grenade_gog(gog_root, "ru", translation_overlay)

    profiles = [
        ("mve-ru", game_root, MVE_COMMON_ARCHIVES, game_root, MVE_LANGUAGE_ARCHIVES, "ru", grenade_ru, None),
        ("mve-en", game_root, MVE_COMMON_ARCHIVES, game_root, MVE_EN_LANGUAGE_ARCHIVES, "en", grenade_mve_en, None),
        ("gog-en", gog_root, GOG_ARCHIVES, gog_root, GOG_ARCHIVES, "en", grenade_gog_en, None),
        ("gog-ru", gog_root, GOG_ARCHIVES, gog_root, GOG_ARCHIVES, "ru", grenade_gog_ru, translation_overlay),
    ]
    packages_by_language = {}
    for name, base_root, base_archives, text_root, text_archives, text_language, grenade, overlay in profiles:
        packages_by_language[name] = {
            GRENADE_MASK: grenade,
            TECH_MASK: build_tech_package(
                base_root, base_archives, text_root, text_archives,
                accepted_tech, text_language, translation_overlay=overlay,
            ),
            GRENADE_MASK | TECH_MASK: build_tech_package(
                base_root, base_archives, text_root, text_archives,
                accepted_tech, text_language, grenade, overlay,
            ),
        }

    outputs = {}
    for language, packages in packages_by_language.items():
        for mask, files in packages.items():
            expected_count = {GRENADE_MASK: 16, TECH_MASK: 37, GRENADE_MASK | TECH_MASK: 50}[mask]
            text_language = "en" if language.endswith("-en") else "ru"
            validate_package(files, expected_count, (mask & TECH_MASK) != 0, text_language)
            relative = Path("Mods") / language / f"mods-{mask}.dat"
            path = output_dir / relative
            write_dat(path, files)
            if read_files(path) != files:
                raise ValueError(f"DAT content mismatch: {path}")
            outputs[relative.as_posix()] = {
                "file_count": len(files),
                "sha256": sha256(path.read_bytes()),
            }

    manifest = {
        "format": 2,
        "target_profiles": ["mve-ru", "mve-en", "gog-en", "gog-ru"],
        "status": "data-only; native mechanics and MVE-Rebalance comparison are still required",
        "module_bits": {
            "mve_rebalance": MVE_MASK,
            "grenade_rebalance": GRENADE_MASK,
            "tech_items": TECH_MASK,
        },
        "available_modules": ["grenade_rebalance", "tech_items"],
        "pending_modules": ["mve_rebalance"],
        "requires_native_mechanics": [
            "charged_boomerang_hit",
            "mechanical_boots_speed",
        ],
        "sources": sources,
        "outputs": outputs,
        "excluded": [
            "dialogue and general translation data",
            "DLL and machine-code patches",
            "legacy Charged Boomerang script 30331",
        ],
    }
    manifest_path = output_dir / "mve-rebalance-manifest.json"
    manifest_path.write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )

    for name, info in sorted(outputs.items()):
        print(f"{name}: {info['file_count']} files, {info['sha256']}")
    print(f"Manifest: {manifest_path}")


def main():
    enhanced_root = Path(__file__).resolve().parents[1]
    workspace_root = enhanced_root.parent
    parser = argparse.ArgumentParser(
        description="Build independent MVE/GOG mod packages in Russian and English without modifying a game installation."
    )
    parser.add_argument(
        "--game-root",
        type=Path,
        default=workspace_root / "ArcanumWorks",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=enhanced_root / "out" / "mve-rebalance",
    )
    args = parser.parse_args()
    build(args.game_root.resolve(), args.output_dir.resolve())


if __name__ == "__main__":
    main()
