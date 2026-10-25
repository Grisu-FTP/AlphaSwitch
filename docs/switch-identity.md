# Switch identity — the contract with AlphaComputer

AlphaComputer names a player by an **identity string** and binds it to an **ed25519 public key** on
first contact (trust on first use), exactly as it does for `3ds:` and `wiiu:`. This file is what
the Switch build sends, so the server can learn the `switch:` namespace. The reference for the
shape is `core/net/ac_identity.{hpp,cpp}` (`switchDeviceIdentity`) and its test
(`tests/ac_identity_test.cpp`).

## The string

```
switch:u-3f9a1c0e8b7d4a2f6c5e0d1b7a8f2e40
        └┬┘└─────────────┬─────────────┘
       "u-"        32 lowercase hex = 16 bytes
```

* Namespace `switch:`. A 3DS (`3ds:000123456789`) and a Wii U (`wiiu:0123456789` /
  `wiiu:u-…`) are different namespaces, so a person on several consoles is several identities, and
  the same bytes under another namespace are a different identity.
* The `u-` shape is the same as the Wii U's: it is not a number, so it cannot collide with the
  digits form below.
* **Reserved:** `switch:` followed by 12 decimal digits is a Switch friend code
  (`SW-1234-5678-9012`) for the day a title can read one. The server may accept the shape now; this
  build never sends it.

## Why it isn't a friend code

The request was to identify a console by its friend code plus a key. A Switch title can't read its
friend code: libnx exposes no call for it, nor for the *network service account id* it is derived
from (checked against libnx's `acc.h`, `friends.h` and `friends_la.h` — the id appears only as an
*input* to the "show user details" and "send friend request" applets). What a title can read is the
local account, `AccountUid` (128 bits, one per user per console).

## How the 16 bytes are made

```
bytes = SHA-512( "AlphaSwitch switch user id v1" || AccountUid (16 bytes) )[0:16]
```

Stable for one user on one console, different for every user, and never the raw account id. Because
the account id is per console, **the same Nintendo account on two consoles is two identities**; the
server's account linking (the Profile screen) is what joins them.

If the account service gives no user at all the identity is empty and the console cannot go
online (`identityName()` returns ""), rather than every such console sharing one all-zero identity.

## The key

Created on first online use with the console's random-number service (`randomGet`, i.e. `csrng`),
**32 raw bytes, no header**, as for the other consoles. It is stored *per user*:

* installed title: `save:/identity.key` in that user's own save data;
* Homebrew Menu: `sdmc:/alpha/users/<32 hex>/identity.key`.

So two people sharing a console each have their own identity and key and cannot read each other's.

## `platform_name`

The login's display name is the account nickname (`AccountProfileBase.nickname`, UTF-8), run
through `net::usernameFrom` for the in-game name. Empty if the account service has none, and the
server's `Player#A1B2` fallback applies.

## What the server needs to do

1. Accept `switch:u-<32 hex>` in whatever canonicalises identities (lowercase hex, exactly 32).
2. Optionally accept `switch:<12 digits>` as the reserved friend-code form.
3. Keep `switch:` distinct from `3ds:` and `wiiu:` (already the rule for the other two).
