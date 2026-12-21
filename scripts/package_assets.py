"""Build the Relay release archives and pin their checksums in assets/manifest.json."""

import argparse
import hashlib
import json
import re
from pathlib import Path
from zipfile import ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"
RELAY = ASSETS / "images" / "Relay"


def collect_images():
    packs = {"animations": [], "environment": [], "indoor": [], "sprites": []}
    groups = {"Animation": "animations", "Environment": "environment", "Indoor": "indoor"}
    for path in RELAY.rglob("*"):
        if path.suffix.lower() not in (".png", ".jpg"):
            continue
        parts = path.relative_to(RELAY).parts
        if parts[:2] in (("Animation", "Frames"), ("Environment", "Tiles")):
            continue
        if path.is_symlink() or not path.is_file():
            raise SystemExit(f"Expected a regular file: {path}")
        packs[groups.get(parts[0], "sprites")].append(path)

    for level in ("RelayColdStorage", "RelayLastMile"):
        packs["environment"].append(ASSETS / "levels" / f"{level}.png")
    return packs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", help="New GitHub release tag, e.g. assets-v1.0.0")
    args = parser.parse_args()
    if not re.fullmatch(r"assets-v[0-9]+\.[0-9]+\.[0-9]+", args.version):
        parser.error("Use a release tag like assets-v1.0.0")
    output = ROOT / "build" / args.version
    output.mkdir(parents=True, exist_ok=False)
    packages = []
    for name, paths in collect_images().items():
        if not paths:
            raise SystemExit(f"Missing {name} images. Start from a fully populated checkout.")
        archive = output / f"relay-{name}.zip"
        with ZipFile(archive, "w") as bundle:
            for path in sorted(paths, key=lambda p: p.as_posix()):
                # Fixed timestamps and permissions keep unchanged packs byte-identical.
                info = ZipInfo(path.relative_to(ASSETS).as_posix())
                info.create_system = 3
                info.external_attr = 0o100644 << 16
                bundle.writestr(info, path.read_bytes())

        digest = hashlib.sha256()
        with archive.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
        packages.append({"name": archive.name, "sha256": digest.hexdigest()})
        print(f"{archive.name}: {len(paths)} files")

    manifest = {"version": args.version, "packages": packages}
    (ASSETS / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
