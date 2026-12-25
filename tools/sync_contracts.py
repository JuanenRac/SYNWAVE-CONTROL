#!/usr/bin/env python3
# =============================================================================
# SYNWAVE - tools/sync_contracts.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Keeps equal to SYNWAVE-CORE the lists of states, codes and permissions, the definitions of the frame to the FPGA and
the test vectors of that frame.

    python tools/sync_contracts.py            # copies them from SYNWAVE-CORE, next to this repository
    python tools/sync_contracts.py --check    # exit 1 when a copy differs from SYNWAVE-CORE

Edit a list in SYNWAVE-CORE, never in the copy. tools/contracts/SOURCE.json records the digest of each copy; the test
`shared_lists` compares it, without SYNWAVE-CORE.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# file inside SYNWAVE-CORE/schemas -> copy of this repository; the record names each by its file name
COPIES = {"generated/shared.hpp": "include/synwave/shared.hpp", "generated/frame.hpp": "include/synwave/frame.hpp",
          "generated/frame-vectors.txt": "tests/frame_vectors.txt", "catalog/can-cases.json": "tests/can_cases.json"}
RECORD = ROOT / "tools" / "contracts" / "SOURCE.json"


def text_of(path: Path) -> str | None:
    return path.read_text(encoding="utf-8").replace("\r\n", "\n") if path.is_file() else None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--core", type=Path, default=ROOT.parent / "SYNWAVE-CORE")
    options = parser.parse_args()
    wanted = {}
    for name in COPIES:
        wanted[name] = text_of(options.core / "schemas" / name)
        if wanted[name] is None:
            print(f"CONTRACTS=FAIL no schemas/{name} in {options.core}", file=sys.stderr)
            return 1
    if options.check:
        differs = [target for name, target in COPIES.items() if wanted[name] != text_of(ROOT / target)]
        print("CONTRACTS=PASS" if not differs else f"CONTRACTS=FAIL differs: {', '.join(differs)}")
        return 1 if differs else 0
    for name, target in COPIES.items():
        (ROOT / target).write_text(wanted[name], encoding="utf-8", newline="\n")
    RECORD.parent.mkdir(parents=True, exist_ok=True)
    record = {"source": "SYNWAVE-CORE",
              "sha256": {Path(name).name: hashlib.sha256(text.encode("utf-8")).hexdigest() for name, text in wanted.items()}}
    RECORD.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"CONTRACTS=PASS copied={len(COPIES)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
