#!/usr/bin/env python3
"""Build metadata for bundled core content."""

import argparse
import io
from pathlib import Path, PurePosixPath
import re
import subprocess
import tarfile
from zlib import crc32


PACKAGE_NAME = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]*\Z")
VERSION = re.compile(r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}\Z")


def modules(root):
    for folder in sorted((root / "modules").iterdir()):
        if not folder.is_dir() or not PACKAGE_NAME.fullmatch(folder.name):
            raise ValueError(f"Invalid module folder: {folder}")
        for release in sorted(folder.iterdir()):
            if not VERSION.fullmatch(release.name) or not (release / "module.nut").is_file():
                raise ValueError(f"Expected a version folder containing module.nut: {release}")
            yield folder.name, release


def package_fingerprints(items):
    packages = {}
    for name, data in items.items():
        parts = PurePosixPath(name).parts
        if len(parts) >= 2:
            packages.setdefault("/".join(parts[:2]), {})["/".join(parts[2:])] = data
        if len(parts) >= 4 and parts[0] == "modules" and VERSION.fullmatch(parts[2]):
            packages.setdefault("/".join(parts[:3]), {})["/".join(parts[3:])] = data
    for package, members in packages.items():
        checksum = 0
        total = 0
        for name, data in sorted(members.items()):
            checksum = crc32(name.encode("utf-8") + b"\0", checksum)
            checksum = crc32(data, checksum)
            total += len(data)
        yield f"{package}\t{len(members)}:{total}:{checksum}"


def historical_fingerprints(repo):
    tags = subprocess.run(
        ["git", "-C", str(repo), "tag", "--list", "v3.*", "3.*", "v4.*", "4.*"],
        capture_output=True, text=True, check=False,
    ).stdout.splitlines()
    for tag in [*tags, "HEAD"]:
        for folder in ("core", "config"):
            result = subprocess.run(
                ["git", "-C", str(repo), "archive", "--format=tar", f"{tag}:{folder}"],
                capture_output=True, check=False,
            )
            if result.returncode:
                continue
            with tarfile.open(fileobj=io.BytesIO(result.stdout)) as archive:
                items = {entry.name: archive.extractfile(entry).read() for entry in archive if entry.isfile()}
                yield from package_fingerprints(items)
            break


def bundle(destination, repo):
    majors = {}
    for name, release in modules(destination):
        majors.setdefault(name, set()).add(int(release.name.split(".", 1)[0]))
    rows = [f"{name} {min(versions)} {max(versions)}\n" for name, versions in majors.items()]
    (destination / ".bundled-modules").write_text("".join(rows), encoding="ascii", newline="\n")
    fingerprints = sorted(set(historical_fingerprints(repo)))
    (destination / ".migration-fingerprints").write_text(
        "".join(f"{record}\n" for record in fingerprints), encoding="utf-8", newline="\n"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    package = commands.add_parser("bundle")
    package.add_argument("destination", type=Path)
    package.add_argument("--repo", type=Path, default=Path("."))
    args = parser.parse_args()
    bundle(args.destination, args.repo)


if __name__ == "__main__":
    main()
