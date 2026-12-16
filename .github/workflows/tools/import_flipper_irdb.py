#!/usr/bin/env python3
"""Convert Lucaslhm/Flipper-IRDB .ir files into Cardputer IR Pocket CSV.

Usage:
  git clone --depth 1 https://github.com/Lucaslhm/Flipper-IRDB.git
  python3 tools/import_flipper_irdb.py Flipper-IRDB --out sdcard/IRRemote/remotes.csv

Only parsed protocols supported by this firmware are imported. Raw timing files,
unknown protocols and values wider than the app's address/command fields are skipped.
"""

from __future__ import annotations

import argparse
import csv
import re
from pathlib import Path

SUPPORTED = {
    "NEC": "NEC",
    "NECEXT": "NEC",
    "NEC2": "NEC2",
    "SAMSUNG": "SAMSUNG",
    "SAMSUNG32": "SAMSUNG",
    "SONY": "SONY",
    "SIRC": "SONY",
    "SIRC15": "SONY",
    "SIRC20": "SONY",
    "RC5": "RC5",
    "RC6": "RC6",
    "LG": "LG",
    "JVC": "JVC",
    "PANASONIC": "PANASONIC",
    "DENON": "DENON",
    "SHARP": "SHARP",
    "ONKYO": "ONKYO",
}

CATEGORY_WORDS = {
    "projector": "projector",
    "projectors": "projector",
    "tv": "tv",
    "tvs": "tv",
    "television": "tv",
    "televisions": "tv",
    "monitor": "tv",
    "monitors": "tv",
    "tv_tuner": "tv",
    "tv_tuners": "tv",
    "universal_tv_remotes": "tv",
    "audio": "audio",
    "soundbar": "audio",
    "soundbars": "audio",
    "audio_and_video_receivers": "audio",
    "receivers": "audio",
    "receiver": "audio",
    "dvd": "audio",
    "dvd_players": "audio",
    "bluray": "audio",
    "blu-ray": "audio",
    "blu-ray_players": "audio",
    "cd_players": "audio",
    "streaming_devices": "audio",
    "cable_boxes": "audio",
}


def parse_int(value: str) -> int:
    value = value.strip()
    if not value:
        return 0
    try:
        return int(value, 0)
    except ValueError:
        return int(value, 16)


def sanitize(value: str) -> str:
    return re.sub(r"[;\r\n\t]+", " ", value).strip()


def path_metadata(path: Path, root: Path) -> tuple[str, str, str]:
    rel = path.relative_to(root)
    parts = list(rel.parts[:-1])
    lower = [p.lower().replace(" ", "") for p in parts]
    category = "other"
    cat_index = -1
    for i, part in enumerate(lower):
        if part in CATEGORY_WORDS:
            category = CATEGORY_WORDS[part]
            cat_index = i
            break
    brand = parts[cat_index + 1] if cat_index >= 0 and cat_index + 1 < len(parts) else (parts[-1] if parts else "Unknown")
    model = path.stem.replace("_", " ").replace("-", " ")
    return category, sanitize(brand), sanitize(model)


def parse_blocks(text: str):
    # Flipper files contain a header followed by blank-line-separated signal blocks.
    for block in re.split(r"\n\s*\n", text):
        fields = {}
        for raw in block.splitlines():
            line = raw.strip()
            if not line or line.startswith("#") or ":" not in line:
                continue
            key, value = line.split(":", 1)
            fields[key.strip().lower()] = value.strip()
        if fields:
            yield fields


def convert(root: Path, out_file: Path) -> tuple[int, int]:
    rows = []
    skipped = 0
    for path in root.rglob("*.ir"):
        category, brand, model = path_metadata(path, root)
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            skipped += 1
            continue
        for fields in parse_blocks(text):
            # File-level metadata blocks (Filetype/Version) are not signal records.
            if "protocol" not in fields:
                continue
            if fields.get("type", "parsed").lower() != "parsed":
                skipped += 1
                continue
            raw_proto = fields.get("protocol", "").upper().replace("_", "")
            proto = SUPPORTED.get(raw_proto)
            if not proto:
                skipped += 1
                continue
            try:
                address = parse_int(fields.get("address", "0"))
                command = parse_int(fields.get("command", "0"))
                bits = int(fields.get("bits", "32"), 10)
            except ValueError:
                skipped += 1
                continue
            # Current firmware's parsed-code record uses 16-bit address and command.
            if not (0 <= address <= 0xFFFF and 0 <= command <= 0xFFFF and 1 <= bits <= 32):
                skipped += 1
                continue
            name = sanitize(fields.get("name", "Command")) or "Command"
            rows.append((category, brand, model, name, proto, f"0x{address:X}", f"0x{command:X}", bits))

    # Stable deduplication keeps one row for each exact function/protocol tuple.
    seen = set()
    unique = []
    for row in rows:
        key = (row[0].lower(), row[1].lower(), row[3].lower(), row[4], row[5], row[6], row[7])
        if key in seen:
            continue
        seen.add(key)
        unique.append(row)
    unique.sort(key=lambda r: (r[0], r[1].lower(), r[3].lower(), r[2].lower()))

    out_file.parent.mkdir(parents=True, exist_ok=True)
    with out_file.open("w", newline="", encoding="utf-8") as f:
        writer = csv.writer(f, delimiter=";", lineterminator="\n")
        writer.writerow(("category", "brand", "model", "function", "protocol", "address", "command", "bits"))
        writer.writerows(unique)
    return len(unique), skipped


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("irdb", type=Path, help="Path to cloned Flipper-IRDB repository")
    parser.add_argument("--out", type=Path, default=Path("sdcard/IRRemote/remotes.csv"))
    args = parser.parse_args()
    root = args.irdb.resolve()
    if not root.is_dir():
        parser.error(f"not a directory: {root}")
    count, skipped = convert(root, args.out)
    print(f"Wrote {count} parsed codes to {args.out}")
    print(f"Skipped/unsupported records: {skipped}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
