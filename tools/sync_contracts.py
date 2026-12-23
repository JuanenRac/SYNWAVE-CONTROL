#!/usr/bin/env python3
# =============================================================================
# SYNWAVE - tools/sync_contracts.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""Keeps include/synwave/shared.hpp equal to the lists of states, codes and permissions that SYNWAVE-CORE writes as code.

    python tools/sync_contracts.py            # copies it from SYNWAVE-CORE, next to this repository
    python tools/sync_contracts.py --check    # exit 1 when the copy differs from SYNWAVE-CORE

Edit a list in SYNWAVE-CORE, never in the copy. tools/contracts/SOURCE.json records the digest of the copy; the test
`shared_lists` compares it, without SYNWAVE-CORE.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = Path("schemas") / "generated" / "shared.hpp"  # inside SYNWAVE-CORE
TARGET = ROOT / "include" / "synwave" / "shared.hpp"
RECORD = ROOT / "tools" / "contracts" / "SOURCE.json"


def text_of(path: Path) -> str | None:
    return path.read_text(encoding="utf-8").replace("\r\n", "\n") if path.is_file() else None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--core", type=Path, default=ROOT.parent / "SYNWAVE-CORE")
    options = parser.parse_args()
    wanted = text_of(options.core / SOURCE)
    if wanted is None:
        print(f"CONTRACTS=FAIL no {SOURCE.as_posix()} in {options.core}", file=sys.stderr)
        return 1
    if options.check:
        same = wanted == text_of(TARGET)
        print("CONTRACTS=PASS" if same else "CONTRACTS=FAIL differs: include/synwave/shared.hpp")
        return 0 if same else 1
    TARGET.write_text(wanted, encoding="utf-8", newline="\n")
    RECORD.parent.mkdir(parents=True, exist_ok=True)
    record = {"source": "SYNWAVE-CORE", "sha256": {"shared.hpp": hashlib.sha256(wanted.encode("utf-8")).hexdigest()}}
    RECORD.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8", newline="\n")
    print("CONTRACTS=PASS copied=1")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
