#!/usr/bin/env python3
import re
import sys
from pathlib import Path

from arcanum_dat import extract, read_catalog

DLG_RECORD = re.compile(
    r"^[ \t]*\{(\d+)\}\{([^{}]*)\}\{([^{}]*)\}\{([^{}]*)\}\{([^{}]*)\}\{([^{}]*)\}\{([^{}]*)\}",
    re.MULTILINE,
)
DLG_ID = re.compile(r"^[ \t]*\{(\d+)\}", re.MULTILINE)
MES_RECORD = re.compile(r"^\{(\d+)\}\{([^\r\n]*)\}", re.MULTILINE)
MES_ID = re.compile(r"^\{(\d+)\}", re.MULTILINE)
PRINTF_TOKEN = re.compile(r"%(?:\d+\$)?[-+0 #]*\d*(?:\.\d+)?(?:hh|h|ll|l|L|z|j|t)?[diuoxXfFeEgGaAcspn%]")


def load_resources(root, kind):
    if kind == "mve":
        names = ["ArcanumA_Language.dat", "ArcanumC_ModpackLanguage.dat"]
        names += ["Modules/Arcanum.dat"]
        names += [f"Modules/Arcanum.patch{index}" for index in range(7)]
    elif kind == "mve-en":
        names = [
            "GPS_SYSTEM/EngLang/ArcanumA_Language.dat",
            "GPS_SYSTEM/EngLang/SEM/ArcanumC_ModpackLanguage.dat",
            "Modules/Arcanum.dat",
            "GPS_SYSTEM/EngLang/Modules/Arcanum.patch0",
        ]
        names += [f"Modules/Arcanum.patch{index}" for index in range(1, 7)]
    else:
        names = ["arcanum1.dat", "arcanum2.dat", "arcanum3.dat", "Arcanum4.dat"]
        names += ["modules/Arcanum.dat", "modules/Arcanum.PATCH0"]

    resources = {}
    for name in names:
        path = root / name
        if not path.is_file():
            continue
        data, entries = read_catalog(path)
        for entry in entries:
            lower = entry[0].lower()
            if not lower.endswith((".dlg", ".mes")):
                continue
            resources[lower] = extract(data, entry).decode("cp1251", "surrogateescape")
    return resources


def parse_dlg(text):
    records = []
    for match in DLG_RECORD.finditer(text):
        fields = match.groups()
        commands = tuple(re.sub(r"\s+", " ", value).strip() for value in fields[3:])
        records.append((int(fields[0]), commands))
    all_ids = [int(value) for value in DLG_ID.findall(text)]
    if len(records) != len(all_ids):
        return None
    return records


def parse_mes(text):
    records = [(int(match.group(1)), match.group(2)) for match in MES_RECORD.finditer(text)]
    all_ids = [int(value) for value in MES_ID.findall(text)]
    if len(records) != len(all_ids):
        return None
    return records


def printf_tokens(text):
    return PRINTF_TOKEN.findall(text)


def compare_dlg(mve, gog, path):
    mve_records = parse_dlg(mve)
    gog_records = parse_dlg(gog)
    if mve_records is None or gog_records is None:
        return "unparsed"
    return "safe" if mve_records == gog_records else "ambiguous"


def compare_mes(mve, gog, path):
    mve_records = parse_mes(mve)
    gog_records = parse_mes(gog)
    if mve_records is None or gog_records is None:
        return "unparsed", []

    mve_ids = [number for number, _ in mve_records]
    gog_ids = [number for number, _ in gog_records]
    if len(set(mve_ids)) != len(mve_ids) or len(set(gog_ids)) != len(gog_ids):
        return "duplicate-ids", []

    mve_set = set(mve_ids)
    gog_set = set(gog_ids)
    if mve_set != gog_set:
        if gog_set <= mve_set and mve_set - gog_set:
            if min(mve_set - gog_set) > max(gog_set, default=-1):
                return "append-only", []
        return "ambiguous", []

    gog_text = dict(gog_records)
    mismatched = [
        number
        for number, text in mve_records
        if printf_tokens(text) != printf_tokens(gog_text[number])
    ]
    return ("format-mismatch" if mismatched else "safe"), mismatched


def main():
    enhanced_root = Path(__file__).resolve().parents[1]
    workspace = enhanced_root.parent
    mve = load_resources(workspace / "ArcanumWorks", "mve")
    gog = load_resources(workspace / "Arcanum GOG", "gog")

    dlg_results = {}
    for path in sorted(set(mve) & set(gog)):
        if path.endswith(".dlg"):
            dlg_results[path] = compare_dlg(mve[path], gog[path], path)

    mes_results = {}
    format_mismatches = {}
    for path in sorted(set(mve) & set(gog)):
        if path.endswith(".mes"):
            result, mismatched = compare_mes(mve[path], gog[path], path)
            mes_results[path] = result
            if mismatched:
                format_mismatches[path] = mismatched

    print(f"MVE resources: {len(mve)}; GOG resources: {len(gog)}")
    for label, results in (("DLG", dlg_results), ("MES", mes_results)):
        print(f"\n{label}:")
        for result in sorted(set(results.values())):
            paths = [path for path, value in results.items() if value == result]
            print(f"  {result}: {len(paths)}")
            if result in ("ambiguous", "unparsed", "duplicate-ids"):
                for path in paths[:30]:
                    print(f"    {path}")
                if len(paths) > 30:
                    print(f"    ... and {len(paths) - 30} more")

    print("\nMES printf mismatches:")
    if not format_mismatches:
        print("  none")
    for path, numbers in format_mismatches.items():
        print(f"  {path}: {numbers}")

    mve_only = sorted(path for path in set(mve) - set(gog) if path.endswith((".dlg", ".mes")))
    gog_only = sorted(path for path in set(gog) - set(mve) if path.endswith((".dlg", ".mes")))
    print(f"\nMVE-only resources: {len(mve_only)}")
    for path in mve_only[:30]:
        print(f"  {path}")
    if len(mve_only) > 30:
        print(f"  ... and {len(mve_only) - 30} more")
    print(f"GOG-only resources: {len(gog_only)}")
    for path in gog_only[:30]:
        print(f"  {path}")
    if len(gog_only) > 30:
        print(f"  ... and {len(gog_only) - 30} more")

    if any(value in ("unparsed", "duplicate-ids") for value in mes_results.values()):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
