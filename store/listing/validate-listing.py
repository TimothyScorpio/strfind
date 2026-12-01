#!/usr/bin/env python
"""Validate the localized Store-listing copy and screenshots.

Run from the repository root:

    python store/listing/validate-listing.py

Checks:
  * all five Store languages are present;
  * short description <= 270 (recommended display limit) and <= 1000 (field limit);
  * description <= 10,000;
  * <= 20 product features, each <= 200 characters;
  * <= 7 keywords;
  * screenshot captions <= 200 characters;
  * every screenshot is a 1920x1080 PNG that exists on disk.

Exits 1 if any check fails.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
LANGUAGES = ("zh-CN", "en-US", "ja-JP", "ko-KR", "zh-TW")
SHOT_NAMES = ("01-results.png", "02-code-search.png", "03-regex.png", "04-file-filters.png")


def section(text: str, name: str) -> str:
    pattern = rf"^## {re.escape(name)}\s*\n+```\s*\n(.*?)\n```"
    match = re.search(pattern, text, re.M | re.S)
    if not match:
        raise ValueError(f"missing section: {name}")
    return match.group(1).strip()


def main() -> int:
    failures: list[str] = []
    for lang in LANGUAGES:
        path = HERE / "locales" / f"{lang}.md"
        if not path.exists():
            failures.append(f"{lang}: missing {path}")
            continue
        text = path.read_text(encoding="utf-8")
        name = section(text, "Product name")
        short = section(text, "Short description")
        desc = section(text, "Description")
        features = [line.strip() for line in section(text, "Product features").splitlines() if line.strip()]
        keywords = [line.strip() for line in section(text, "Keywords").splitlines() if line.strip()]

        if name != "StrFind":
            failures.append(f"{lang}: product name is {name!r}, expected 'StrFind'")
        if len(short) > 270:
            failures.append(f"{lang}: short description is {len(short)} chars (recommended <= 270)")
        if len(short) > 1000:
            failures.append(f"{lang}: short description is {len(short)} chars (field limit 1000)")
        if len(desc) > 10_000:
            failures.append(f"{lang}: description is {len(desc)} chars (limit 10,000)")
        if len(features) > 20:
            failures.append(f"{lang}: {len(features)} features (limit 20)")
        if any(len(f) > 200 for f in features):
            failures.append(f"{lang}: a product feature exceeds 200 chars")
        if len(keywords) > 7:
            failures.append(f"{lang}: {len(keywords)} keywords (limit 7)")

        captions = re.findall(r"^\| \d+ \| `[^`]+` \| (.+?) \|$", text, re.M)
        if len(captions) != 4:
            failures.append(f"{lang}: expected 4 screenshot captions, found {len(captions)}")
        if any(len(c) > 200 for c in captions):
            failures.append(f"{lang}: a screenshot caption exceeds 200 chars")

        for shot in SHOT_NAMES:
            image_path = HERE / "screenshots" / lang / shot
            if not image_path.exists():
                failures.append(f"{lang}: missing screenshot {image_path}")
                continue
            with Image.open(image_path) as image:
                if image.size != (1920, 1080):
                    failures.append(f"{lang}: {shot} is {image.size}, expected (1920, 1080)")
                if image.format != "PNG":
                    failures.append(f"{lang}: {shot} is {image.format}, expected PNG")

        print(
            f"{lang}: short={len(short)} desc={len(desc)} features={len(features)} "
            f"keywords={len(keywords)} captions={len(captions)}"
        )

    for asset, size in (("AppTile_300x300.png", (300, 300)), ("Hero_1920x1080.png", (1920, 1080))):
        path = HERE / asset
        if not path.exists():
            failures.append(f"missing asset {asset}")
            continue
        with Image.open(path) as image:
            if image.size != size:
                failures.append(f"{asset} is {image.size}, expected {size}")
            if image.format != "PNG":
                failures.append(f"{asset} is {image.format}, expected PNG")
        print(f"asset {asset}: {size[0]}x{size[1]}")

    if failures:
        print("\nFAIL")
        for failure in failures:
            print(f"  - {failure}")
        return 1
    print("\nOK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
