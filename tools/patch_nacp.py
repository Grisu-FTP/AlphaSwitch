#!/usr/bin/env python3
"""Sets the account-save fields of a control.nacp that nacptool has no flags for.

    patch_nacp.py <file.nacp> [--user-save BYTES] [--user-journal BYTES]

`nacptool --create` writes the name, author, version and title ID. The fields
that make a title own a per-user save -- `user_account_save_data_size` and its
journal -- and that make it ask the player which user is playing are not
reachable from its command line, so they are written here, at the offsets of
libnx's `NacpStruct`:

    0x3025  startup_user_account              1 = a user must be selected at launch
    0x3080  user_account_save_data_size       u64
    0x3088  user_account_save_data_journal_size  u64

The save holds only each player's settings.ini, so a megabyte is generous.
"""
import argparse
import struct
import sys

STARTUP_USER_ACCOUNT = 0x3025
USER_SAVE_SIZE = 0x3080
USER_SAVE_JOURNAL = 0x3088


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("nacp")
    parser.add_argument("--user-save", type=lambda v: int(v, 0), default=0x100000)
    parser.add_argument("--user-journal", type=lambda v: int(v, 0), default=0x80000)
    args = parser.parse_args()

    with open(args.nacp, "r+b") as f:
        data = bytearray(f.read())
        if len(data) != 0x4000:
            print(f"{args.nacp}: not a NACP ({len(data)} bytes)", file=sys.stderr)
            return 1
        data[STARTUP_USER_ACCOUNT] = 1
        struct.pack_into("<Q", data, USER_SAVE_SIZE, args.user_save)
        struct.pack_into("<Q", data, USER_SAVE_JOURNAL, args.user_journal)
        f.seek(0)
        f.write(data)
    return 0


if __name__ == "__main__":
    sys.exit(main())
