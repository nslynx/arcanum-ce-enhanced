#!/usr/bin/env python3
import argparse
import hashlib
import json
import re
from pathlib import Path

from analyze_mve_translation import (
    DLG_ID,
    DLG_RECORD,
    MES_ID,
    MES_RECORD,
    load_resources,
    printf_tokens,
)
from arcanum_dat import write_dat


def normalize_text(text):
    return re.sub(r"\s+", " ", text).strip()


def dlg_matches(text):
    matches = list(DLG_RECORD.finditer(text))
    if len(matches) != len(DLG_ID.findall(text)):
        return None
    identifiers = [int(match.group(1)) for match in matches]
    if len(set(identifiers)) != len(identifiers):
        return None
    return matches


def mes_matches(text):
    matches = list(MES_RECORD.finditer(text))
    if len(matches) != len(MES_ID.findall(text)):
        return None
    identifiers = [int(match.group(1)) for match in matches]
    if len(set(identifiers)) != len(identifiers):
        return None
    return matches


def unique_translation(target, same_id_match, candidates, field, russian_by_id):
    if same_id_match is not None:
        english_id = int(same_id_match.group(1))
        russian_match = russian_by_id.get(english_id)
        if russian_match is not None and normalize_text(same_id_match.group(field)) == target:
            return russian_match.group(field)

    translations = set()
    for candidate in candidates:
        russian_match = russian_by_id.get(int(candidate.group(1)))
        if russian_match is not None:
            translations.add(russian_match.group(field))
    if len(translations) == 1:
        return translations.pop()
    return None


def translate_dlg(gog, english, russian):
    gog_records = dlg_matches(gog)
    english_records = dlg_matches(english)
    russian_records = dlg_matches(russian)
    if gog_records is None or english_records is None or russian_records is None:
        return None, 0, 0

    english_by_id = {int(match.group(1)): match for match in english_records}
    russian_by_id = {int(match.group(1)): match for match in russian_records}
    replacements = []
    matched = 0
    total = 0

    for gog_match in gog_records:
        gog_id = int(gog_match.group(1))
        same_id_match = english_by_id.get(gog_id)
        for field in (2, 3):
            original = gog_match.group(field)
            target = normalize_text(original)
            if not target:
                continue
            total += 1
            candidates = [
                match for match in english_records
                if normalize_text(match.group(field)) == target
            ]
            translation = unique_translation(target, same_id_match, candidates, field, russian_by_id)
            if translation is None or printf_tokens(translation) != printf_tokens(original):
                continue
            matched += 1
            if translation != original:
                replacements.append((gog_match.span(field), translation))

    result = gog
    for (start, end), translation in reversed(replacements):
        result = result[:start] + translation + result[end:]
    return result, matched, total


def translate_mes(gog, english, russian):
    gog_records = mes_matches(gog)
    english_records = mes_matches(english)
    russian_records = mes_matches(russian)
    if gog_records is None or english_records is None or russian_records is None:
        return None, 0, 0

    english_by_id = {int(match.group(1)): match for match in english_records}
    russian_by_id = {int(match.group(1)): match for match in russian_records}
    replacements = []
    matched = 0
    total = len(gog_records)

    for gog_match in gog_records:
        gog_id = int(gog_match.group(1))
        original = gog_match.group(2)
        target = normalize_text(original)
        same_id_match = english_by_id.get(gog_id)
        candidates = [
            match for match in english_records
            if normalize_text(match.group(2)) == target
        ]
        translation = unique_translation(target, same_id_match, candidates, 2, russian_by_id)
        if translation is None or printf_tokens(translation) != printf_tokens(original):
            continue
        matched += 1
        if translation != original:
            replacements.append((gog_match.span(2), translation))

    result = gog
    for (start, end), translation in reversed(replacements):
        result = result[:start] + translation + result[end:]
    return result, matched, total


def encode(text):
    return text.encode("cp1251", "surrogateescape")


def build(output_dir):
    enhanced_root = Path(__file__).resolve().parents[1]
    workspace = enhanced_root.parent
    mve_root = workspace / "ArcanumWorks"
    gog_root = workspace / "Arcanum GOG"

    russian = load_resources(mve_root, "mve")
    english = load_resources(mve_root, "mve-en")
    gog = load_resources(gog_root, "gog")

    translated_files = {}
    coverage = {}
    file_stats = {}
    for path in sorted(set(gog) & set(english) & set(russian)):
        if path.endswith(".dlg"):
            translator = translate_dlg
            kind = "dlg"
        elif path.endswith(".mes"):
            translator = translate_mes
            kind = "mes"
        else:
            continue

        translated, matched, total = translator(gog[path], english[path], russian[path])
        stats = {"matched": matched, "total": total}
        file_stats[path] = stats
        current = coverage.setdefault(kind, {"matched": 0, "total": 0})
        current["matched"] += matched
        current["total"] += total
        if translated is not None and translated != gog[path]:
            translated_files[path] = encode(translated)

    english_files = {
        path: encode(text)
        for path, text in english.items()
        if path.endswith((".dlg", ".mes"))
    }

    output_dir.mkdir(parents=True, exist_ok=True)
    russian_path = output_dir / "mve-ru-gog.dat"
    english_path = output_dir / "mve-en.dat"
    write_dat(russian_path, translated_files)
    write_dat(english_path, english_files)

    source_paths = [
        mve_root / "ArcanumA_Language.dat",
        mve_root / "ArcanumC_ModpackLanguage.dat",
        mve_root / "GPS_SYSTEM/EngLang/ArcanumA_Language.dat",
        mve_root / "GPS_SYSTEM/EngLang/SEM/ArcanumC_ModpackLanguage.dat",
        mve_root / "GPS_SYSTEM/EngLang/Modules/Arcanum.patch0",
        gog_root / "arcanum3.dat",
        gog_root / "Arcanum4.dat",
        gog_root / "modules/Arcanum.dat",
        gog_root / "modules/Arcanum.PATCH0",
    ]
    sources = [
        {
            "path": str(path.relative_to(workspace)),
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        }
        for path in source_paths
    ]

    manifest = {
        "format": 1,
        "mapping": "GOG English -> MVE English -> MVE Russian; GOG IDs and DLG commands are preserved",
        "sources": sources,
        "coverage": coverage,
        "files": file_stats,
        "outputs": {},
    }
    for name, path, files in (
        ("mve-ru-gog.dat", russian_path, translated_files),
        ("mve-en.dat", english_path, english_files),
    ):
        manifest["outputs"][name] = {
            "file_count": len(files),
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        }

    manifest_path = output_dir / "translation-manifest.json"
    manifest_path.write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )

    for kind, stats in sorted(coverage.items()):
        matched = stats["matched"]
        total = stats["total"]
        percent = 100.0 * matched / total if total else 100.0
        print(f"{kind.upper()} coverage: {matched}/{total} ({percent:.1f}%)")
    print(f"Russian on GOG: {russian_path} ({len(translated_files)} files)")
    print(f"English on MVE: {english_path} ({len(english_files)} files)")
    print(f"Manifest: {manifest_path}")


def main():
    enhanced_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(
        description="Build language packs using MVE English as a semantic bridge; never renumber GOG resources."
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=enhanced_root / "out" / "mve-languages",
    )
    args = parser.parse_args()
    build(args.output_dir.resolve())


if __name__ == "__main__":
    main()
