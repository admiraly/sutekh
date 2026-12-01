#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 admiraly
# SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
"""Fetch Clay into <deps>/clay, or verify an existing download offline."""
import argparse
import hashlib
import json
from pathlib import Path
import urllib.request


def main():
    root = Path(__file__).resolve().parents[1] / "third_party"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dest", type=Path, default=root)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    pin = json.loads((root / "clay.lock.json").read_text(encoding="utf-8"))
    repo = pin["origin"].split("github.com/", 1)[1]
    directory = args.dest / "clay"
    try:
        fetched = {}
        for name, expected in pin["files"].items():
            path = directory / name
            if args.check:
                data = path.read_bytes()
            else:
                url = f"https://raw.githubusercontent.com/{repo}/{pin['commit']}/{name}"
                with urllib.request.urlopen(url, timeout=30) as response:
                    data = response.read()
            if hashlib.sha256(data).hexdigest() != expected:
                raise ValueError(f"{name} does not match its pinned SHA-256")
            fetched[path] = data
        if not args.check:
            directory.mkdir(parents=True, exist_ok=True)
            for path, data in fetched.items():
                path.write_bytes(data)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Clay bootstrap: {exc}\n")
    print(f"Verified Clay {pin['version']} in {directory}")


if __name__ == "__main__":
    main()
