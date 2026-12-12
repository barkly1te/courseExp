#!/usr/bin/env python3
"""Install the repository's SFA-PIE sources in an ns-3 traffic-control module."""

import argparse
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
FILES = (
    "model/sfa-pie-queue-disc.cc",
    "model/sfa-pie-queue-disc.h",
    "test/sfa-pie-queue-disc-test-suite.cc",
)


def sync_ns3_mod(ns3_dir: Path, repo_root: Path = REPO_ROOT) -> bool:
    """Return whether any source or CMake registration changed."""
    module = ns3_dir / "src" / "traffic-control"
    cmake = module / "CMakeLists.txt"
    original = cmake.read_bytes()
    lines = original.decode("utf-8").splitlines(keepends=True)
    for entry in FILES:
        if any(line.strip() == entry for line in lines):
            continue
        anchor = entry.replace("sfa-", "")
        for index, line in enumerate(lines):
            if line.strip() == anchor:
                lines.insert(index + 1, line.replace(anchor, entry))
                break
        else:
            raise ValueError(f"Missing {anchor} in {cmake}")

    changed = False
    for entry in FILES:
        target = module / entry
        content = (repo_root / "ns3-mod" / target.name).read_bytes()
        if not target.exists() or target.read_bytes() != content:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
            changed = True

    updated = "".join(lines).encode("utf-8")
    if updated != original:
        cmake.write_bytes(updated)
        changed = True
    return changed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ns3-dir", type=Path, required=True)
    args = parser.parse_args()
    print("SFA-PIE synced" if sync_ns3_mod(args.ns3_dir) else "SFA-PIE already up to date")
