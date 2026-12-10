# Muse gadget SDK components

`noise_core/`, `network_proxy/` and `secure_random/` come from Meta's
[muse-gadget-sdk](https://github.com/facebookincubator/muse-gadget-sdk)
(`esp32/components/`, commit `be0773abb4d39e365eacdc7f0c9337255814edd4`,
2026-12-09). They are licensed under the Apache License 2.0; each file keeps
its original copyright and license header.

DeskBot uses them for the Muse voice assistant (`main/pet/muse/`, enabled by
`CONFIG_PET_MUSE`). Changes made for DeskBot are listed below.

## Changes

- `noise_core/`, `network_proxy/`, `secure_random/`: none, copied as is.

## Files ported into `main/pet/muse/` (Muse Link setup v5 pairing)

From the same commit. Each keeps its Apache-2.0 header; a changed file says
"Modified for DeskBot" in it.

| File | From | Changes |
| --- | --- | --- |
| `link_pairing.{c,h}` | `esp32/main/` | Dropped the `esp_efuse.h` and ESP ECDSA PSA driver includes (community pairing only; the eFuse signer stays compiled out); includes `muse_compat.h` for the `CONFIG_HOMEHUB_PAIRING_AUTH_EPOCH` Kconfig default. Crypto, transcript, records and state machine unchanged. Header unchanged. |
| `pairing_transcript.{c,h}` | `esp32/main/` | None. |
| `pairing_signer_policy.{c,h}` | `esp32/main/` | None. |
| `token_fp.{c,h}` | `esp32/main/` | None. |
| `wifi_known_auth.h` | `esp32/main/` | None. |
| `device_key.{c,h}` | `esp32/main/` | None. `muse_store` stores provision_v2's optional device key with its helpers, under the reference's NVS keys. |
| `muse_server_hosts.h` | `esp32/components/muse/` | None. |
| `ble_server.{c,h}` | `esp32/main/` | Trimmed to the Link setup service of a Wi-Fi Link build: no companion services (musegadgets/HID), SAFE identity, bench hooks, adv pacing, re-setup gap, GATT database hash, BLE watchdog, factory-test service, OTA action (`device.ota` now answers `error_unknown_action`), SMP bond store; `ble_callbacks_t` lost `on_ota`. Advertising is Link setup only, before setup (flags byte `0x00`/`0x01`). Provision worker stack 6 KB (no TLS during setup here); its stale stack comment replaced. TX mutex created once so the stack can restart. C++ guards in the header. |

DeskBot glue: `muse_compat.{c,h}` (no-op stack monitor,
internal-RAM helper tasks, `config_setup_complete()` over `muse_store`),
`muse_provision.{h,cc}` (the `app.c` / `identity.c` setup flow ported onto
`muse_store` and xiaozhi Wi-Fi), `muse_setup_wifi.{h,cc}` (the join, scan and
failure-reason rules of `wifi_mgr.c` on xiaozhi's `WifiManager`/`SsidManager`),
`muse_pairing.{h,cc}` (public API). `muse_provision.cc` and
`muse_setup_wifi.cc` are derived from the SDK's code and carry its Apache-2.0
header with a "Modified for DeskBot" line.

Test data: `test/pet_host/muse_pairing_vectors.h` is generated from the SDK's
`esp32/tests/vectors/link_pairing_v5.json` (public synthetic vectors, Apache-2.0)
and checks `pairing_transcript.c` on the host.
