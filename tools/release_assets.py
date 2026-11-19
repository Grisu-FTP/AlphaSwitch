#!/usr/bin/env python3
"""Write the release notes for one GitHub release.

Every push to main that produces binaries becomes a release tagged ``R<n>``,
holding every version's ``.nro`` (Switch and Switch 2) and, when the run had console keys to pack one
with, its ``.nsp``. This turns the files in a directory into that release's
body: one section per version, with a link and a checksum for each file.

The links are *predicted* rather than read back from GitHub. A release asset's
address is fixed by the tag and the file name alone --

    https://github.com/<repo>/releases/download/<tag>/<file>

-- so the notes can be written before the release exists. Nothing here talks to
the network. Standard library only, like the rest of tools/.

Usage:
    python3 tools/release_assets.py --repo owner/name --tag R47 \\
        --dir dist --notes notes.md
"""

import argparse
import hashlib
import json
import pathlib
import sys


def asset_url(repo: str, tag: str, filename: str) -> str:
    return f"https://github.com/{repo}/releases/download/{tag}/{filename}"


def display_name(root: pathlib.Path, version: str) -> str:
    """The manifest's display name, falling back to the bare version id.

    A missing or unreadable manifest is not worth failing a release over --
    the id is already a usable heading.
    """
    manifest = root / "versions" / f"{version}.json"
    try:
        return json.loads(manifest.read_text())["display"]
    except (OSError, ValueError, KeyError):
        return version


def sha256(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


# (console, file-name prefix). The Switch 2 build is named AlphaSwitch2R<n>...,
# which cannot be mistaken for AlphaSwitchR<n>...: the character after
# "AlphaSwitch" differs.
CONSOLES = (("Switch", "AlphaSwitch"), ("Switch 2", "AlphaSwitch2"))


def versions_in(directory: pathlib.Path, tag: str) -> list[tuple[str, str, pathlib.Path]]:
    """Every (console, version, nro path) in the directory, by file name.

    Artifacts are named ``AlphaSwitch<tag><version>.nro`` (Switch) or
    ``AlphaSwitch2<tag><version>.nro`` (Switch 2), so stripping the prefix
    leaves the version id. Anything that does not match is ignored rather than
    guessed at. Sorted by version, then console.
    """
    found = []
    for nro in sorted(directory.glob("*.nro")):
        for console, name in CONSOLES:
            prefix = f"{name}{tag}"
            if nro.stem.startswith(prefix):
                found.append((console, nro.stem[len(prefix):], nro))
                break
        else:
            print(f"skipping {nro.name}: not named AlphaSwitch[2]{tag}<version>.nro", file=sys.stderr)
    return sorted(found, key=lambda build: (build[1], build[0]))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", required=True, help="owner/name")
    parser.add_argument("--tag", required=True, help="release tag, e.g. R47")
    parser.add_argument("--dir", required=True, type=pathlib.Path,
                        help="directory holding the built .nro/.nsp files")
    parser.add_argument("--notes", required=True, type=pathlib.Path,
                        help="where to write the release body")
    parser.add_argument("--root", default=pathlib.Path("."), type=pathlib.Path,
                        help="repository root, for versions/*.json")
    args = parser.parse_args()

    builds = versions_in(args.dir, args.tag)
    if not builds:
        print(f"no AlphaSwitch[2]{args.tag}<version>.nro files in {args.dir}", file=sys.stderr)
        return 1

    lines = [
        f"Build **{args.tag}** of every supported Minecraft version.",
        "",
        "The build number is shared: the same `R` means the same source revision "
        "for every version below, so a version whose code did not change this "
        "push still gets a build here. That is deliberate -- it is what makes "
        "\"am I up to date?\" answerable without knowing which version you run.",
        "",
        "## Installing",
        "",
        "**NRO (Homebrew Menu):** download the `.nro` and copy it to "
        "`sdmc:/switch/`. Several versions coexist there by file name.",
        "",
        "**Which console:** `AlphaSwitch...` files are the Switch (libnx) build; "
        "`AlphaSwitch2...` files are the native Switch 2 build (libounce), "
        "provided as an `.nro` only.",
        "",
    ]
    if any(nro.with_suffix(".nsp").exists() for _, _, nro in builds):
        lines += [
            "**NSP (installed title):** install the `.nsp` with a title installer. "
            "Each Minecraft version has its own title ID, so several can be "
            "installed side by side. NSPs are built for the Switch only; the "
            "Switch 2 build is an NRO.",
            "",
        ]

    for console, version, nro in builds:
        lines += [f"## {display_name(args.root, version)} ({console})", ""]
        for binary in (nro, nro.with_suffix(".nsp")):
            if binary.exists():
                lines += [
                    f"[`{binary.name}`]({asset_url(args.repo, args.tag, binary.name)})",
                    "",
                    f"`sha256  {sha256(binary)}`",
                    "",
                ]

    args.notes.write_text("\n".join(lines))
    print(f"wrote {args.notes} for {len(builds)} build(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
