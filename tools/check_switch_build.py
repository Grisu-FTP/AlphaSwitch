#!/usr/bin/env python3
"""Check that a finished Switch build carries what a console will look for.

    tools/check_switch_build.py <build dir> <version> [--target switch|switch2] [--nsp file.nsp]

An NRO that lost its icon or an NSP with another version's title ID both build
without a word and only show up on a console, so CI reads them back here:

    NRO   has its asset section, this repository's icon, and a NACP with this
          version's name, its title ID, the per-user save the title needs and
          the local-wireless ID the Switch and Switch 2 builds share
    NPDM  names this version's title ID in both of the places a title checks
    NSP   is a well-formed PFS0 holding program, control and meta NCAs

The manifest's title ID is the expected value throughout. An NCA's own header
is encrypted with console keys, so the NSP's contents are counted, not opened.
Standard library only, like the rest of tools/.
"""

import argparse
import json
import pathlib
import struct
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent

NACP_SIZE = 0x4000
NACP_NAME = (0x0, 0x200)
NACP_AUTHOR = (0x200, 0x300)
NACP_SAVE_OWNER = 0x3078
NACP_USER_SAVE_SIZE = 0x3080
NACP_LOCAL_COMMUNICATION_ID = 0x30B0


def fail(message: str) -> None:
    sys.exit(f"check_switch_build: {message}")


def u64(data: bytes, offset: int) -> int:
    return struct.unpack_from("<Q", data, offset)[0]


def text(field: bytes) -> str:
    return field.split(b"\0", 1)[0].decode("utf-8")


def check_nacp(nacp: bytes, manifest: dict, title_id: int) -> None:
    if len(nacp) != NACP_SIZE:
        fail(f"the NRO's NACP is {len(nacp):#x} bytes, not {NACP_SIZE:#x}")
    name = text(nacp[slice(*NACP_NAME)])
    if name != manifest["appTitle"]:
        fail(f"the NACP is titled {name!r}, not {manifest['appTitle']!r}")
    author = text(nacp[slice(*NACP_AUTHOR)])
    if author != manifest["packaging"]["author"]:
        fail(f"the NACP's author is {author!r}, not {manifest['packaging']['author']!r}")
    owner = u64(nacp, NACP_SAVE_OWNER)
    if owner != title_id:
        fail(f"the NACP's save owner is {owner:016X}, not {title_id:016X}")
    if u64(nacp, NACP_USER_SAVE_SIZE) == 0:
        fail("the NACP has no per-user save size (tools/patch_nacp.py did not run)")
    # The Switch 1 title ID on either console, so that the two can meet.
    shared = int(manifest["packaging"]["titleId"], 16)
    local = u64(nacp, NACP_LOCAL_COMMUNICATION_ID)
    if local != shared:
        fail(f"the NACP's local communication ID is {local:016X}, not {shared:016X}")


def check_nro(path: pathlib.Path, manifest: dict, title_id: int) -> None:
    data = path.read_bytes()
    if data[0x10:0x14] != b"NRO0":
        fail(f"{path.name} is not an NRO")
    size = struct.unpack_from("<I", data, 0x18)[0]
    if data[size:size + 4] != b"ASET":
        fail(f"{path.name} has no asset section, so no icon or title")
    icon_at, icon_size, nacp_at, nacp_size = struct.unpack_from("<QQQQ", data, size + 8)
    icon = data[size + icon_at:size + icon_at + icon_size]
    if icon != (REPO / "packaging" / "icon.jpg").read_bytes():
        fail(f"{path.name} does not carry packaging/icon.jpg")
    check_nacp(data[size + nacp_at:size + nacp_at + nacp_size], manifest, title_id)


def check_npdm(path: pathlib.Path, title_id: int) -> None:
    data = path.read_bytes()
    if data[:4] != b"META":
        fail(f"{path} is not an NPDM")
    aci, _, acid, _ = struct.unpack_from("<IIII", data, 0x70)
    if data[aci:aci + 4] != b"ACI0" or data[acid + 0x200:acid + 0x204] != b"ACID":
        fail(f"{path} has no ACI0/ACID")
    found = {u64(data, aci + 0x10), u64(data, acid + 0x210), u64(data, acid + 0x218)}
    if found != {title_id}:
        fail(f"the NPDM names {sorted(f'{v:016X}' for v in found)}, not {title_id:016X}")


def check_nsp(path: pathlib.Path) -> None:
    data = path.read_bytes()
    if data[:4] != b"PFS0":
        fail(f"{path.name} is not a PFS0")
    count, strings = struct.unpack_from("<II", data, 4)
    table = 0x10 + count * 0x18
    names = []
    for index in range(count):
        offset, size, name_at, _ = struct.unpack_from("<QQII", data, 0x10 + index * 0x18)
        name = text(data[table + name_at:table + strings])
        if size == 0 or table + strings + offset + size > len(data):
            fail(f"{path.name}: {name} is empty or runs past the end of the file")
        names.append(name)
    ncas = [n for n in names if n.endswith(".nca")]
    if len(ncas) < 3 or sum(n.endswith(".cnmt.nca") for n in ncas) != 1:
        fail(f"{path.name} should hold program, control and meta NCAs, and holds {names}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=pathlib.Path, help="the version's build directory")
    parser.add_argument("version", help="version id, e.g. a1.1.2")
    parser.add_argument("--target", choices=("switch", "switch2"), default="switch",
                        help="which console's build this is (names, title ID)")
    parser.add_argument("--nsp", type=pathlib.Path, help="the packed title, if there is one")
    args = parser.parse_args()

    manifest = json.loads((REPO / "versions" / f"{args.version}.json").read_text())
    name = "AlphaSwitch"
    if args.target == "switch2":
        # The same overrides tools/configure.py applies.
        override = manifest["switch2"]
        manifest = {**manifest, "appTitle": override.get("appTitle", manifest["appTitle"])}
        title_id = int(override["titleId"], 16)
        name = "AlphaSwitch2"
    else:
        title_id = int(manifest["packaging"]["titleId"], 16)

    check_nro(args.build / f"{name}-{args.version}.nro", manifest, title_id)
    check_npdm(args.build / ".dkp-generated" / "alphaswitch_exefs" / "main.npdm", title_id)
    if args.nsp is not None:
        check_nsp(args.nsp)
    print(f"{args.version}: NRO and NPDM carry {title_id:016X}"
          + (f", {args.nsp.name} is well formed" if args.nsp is not None else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
