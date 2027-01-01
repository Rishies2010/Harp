
#!/usr/bin/env python3

import random
import re
import struct
import subprocess
import shutil
from pathlib import Path

TARGET = 40
OUTPUT = Path("extra-fonts")

# Preferred OpenType weights, in order.
WEIGHTS = {
    600: 0,
    500: 1,
    700: 2,
}


def inspect_ttf(path, expected_weight):
    """Require a static TrueType-outline font with the correct weight."""

    try:
        data = path.read_bytes()

        if len(data) < 12:
            return False

        # Reject collections and non-TrueType outlines.
        if data[:4] not in (b"\x00\x01\x00\x00", b"true"):
            return False

        count = struct.unpack_from(">H", data, 4)[0]
        tables = {}

        for i in range(count):
            pos = 12 + i * 16
            tag = data[pos:pos + 4]
            offset, size = struct.unpack_from(">II", data, pos + 8)

            if offset + size > len(data):
                return False

            tables[tag] = (offset, size)

        # Require TrueType outlines.
        if b"glyf" not in tables or b"loca" not in tables:
            return False

        # Reject variable fonts.
        if b"fvar" in tables:
            return False

        if b"OS/2" not in tables:
            return False

        offset, size = tables[b"OS/2"]

        if size < 6:
            return False

        actual_weight = struct.unpack_from(
            ">H", data, offset + 4
        )[0]

        return actual_weight == expected_weight

    except (OSError, ValueError, struct.error):
        return False


def has_english(charset):
    """Require printable ASCII characters."""

    ranges = []

    for token in charset.split():
        try:
            if "-" in token:
                start, end = token.split("-", 1)
                ranges.append((int(start, 16), int(end, 16)))
            else:
                value = int(token, 16)
                ranges.append((value, value))
        except ValueError:
            continue

    return any(
        start <= 0x20 and end >= 0x7E
        for start, end in ranges
    )


def discover():
    print("[*] Scanning installed fonts with Fontconfig...")

    result = subprocess.run(
        [
            "fc-list",
            "--format",
            "%{family}\t%{style}\t%{file}\t%{weight}\t%{charset}\n"
        ],
        capture_output=True,
        text=True,
        check=True
    )

    families = {}

    for line in result.stdout.splitlines():
        fields = line.split("\t", 4)

        if len(fields) != 5:
            continue

        family, style, filename, weight, charset = fields

        family = family.split(",")[0].strip()
        style_lower = style.lower()

        path = Path(filename)

        if not family or path.suffix.lower() != ".ttf":
            continue

        if not path.is_file():
            continue

        # Exclude italic, oblique and other non-upright faces.
        if "italic" in style_lower or "oblique" in style_lower:
            continue

        if not has_english(charset):
            continue

        try:
            numeric_weight = int(weight)
        except ValueError:
            continue

        # Identify actual style rather than guessing from filenames.
        if "semibold" in style_lower or "demibold" in style_lower:
            expected = 600
        elif "medium" in style_lower:
            expected = 500
        elif re.search(r"\bbold\b", style_lower):
            expected = 700
        else:
            continue

        if numeric_weight not in (100, 180, 200, 80, 180, 200):
            # Fontconfig weight values vary by version.
            # The actual OS/2 weight is checked below.
            pass

        if not inspect_ttf(path, expected):
            continue

        candidate = {
            "family": family,
            "style": style,
            "path": path.resolve(),
            "weight": expected,
        }

        current = families.get(family)

        if current is None or WEIGHTS[expected] < WEIGHTS[current["weight"]]:
            families[family] = candidate

    return list(families.values())


def main():
    if OUTPUT.exists() and any(OUTPUT.iterdir()):
        print("[!] extra-fonts already contains files.")
        print("[!] Move or remove it before running again.")
        return

    OUTPUT.mkdir(exist_ok=True)

    fonts = discover()

    print(f"[+] Found {len(fonts)} eligible unique families.")

    random.shuffle(fonts)

    selected = fonts[:TARGET]

    if len(selected) < TARGET:
        print(
            f"[!] Only {len(selected)} qualifying families found. "
            "No duplicates or fake weights will be used."
        )

    manifest = [
        "ZenOS Harp - Random Local Font Collection",
        "Static TrueType | Latin ASCII | Upright",
        "=" * 65,
        ""
    ]

    for index, font in enumerate(selected, 1):
        destination = OUTPUT / f"extra{index}.ttf"

        shutil.copy2(font["path"], destination)

        manifest.append(
            f"extra{index}.ttf | {font['family']} | "
            f"{font['style']} | weight={font['weight']} | "
            f"{font['path']}"
        )

        print(
            f"[{index:02}/{len(selected):02}] "
            f"{font['family']} ({font['style']})"
        )

    (OUTPUT / "manifest.txt").write_text(
        "\n".join(manifest) + "\n",
        encoding="utf-8"
    )

    print("\n[+] Collection complete.")
    print(f"[+] Fonts: {len(selected)}")
    print(f"[+] Directory: {OUTPUT.resolve()}")


if __name__ == "__main__":
    main()
