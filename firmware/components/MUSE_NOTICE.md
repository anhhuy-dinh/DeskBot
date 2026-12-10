# Muse gadget SDK components

`noise_core/`, `network_proxy/`, `secure_random/` and `noise_device_key_auth/` come from Meta's
[muse-gadget-sdk](https://github.com/facebookincubator/muse-gadget-sdk)
(`esp32/components/`, commit `be0773abb4d39e365eacdc7f0c9337255814edd4`,
2026-12-09). They are licensed under the Apache License 2.0; each file keeps
its original copyright and license header.

DeskBot uses them for the Muse voice assistant (`main/pet/muse/`, enabled by
`CONFIG_PET_MUSE`). Changes made for DeskBot are listed below.

## Changes

- `noise_core/`, `network_proxy/`, `secure_random/`: none, copied as is.
- `noise_device_key_auth/`: none, copied as is. The chat session calls its
  WebSocket close-code and result helpers on every connection; its device-key
  handshake is compiled but never used, since DeskBot is built without
  `CONFIG_HOMEHUB_DEVICE_KEY_AUTH` (as the reference with that option off:
  sessions authenticate with the device tokens alone). Its `noise_device_key_time.c`
  needs `CONFIG_HOMEHUB_SNTP_SERVER`, which `main/Kconfig.projbuild` defines
  (hidden, the reference's default); nothing calls `noise_device_key_time_init()`.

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

## Files ported for the Muse chat session (Phase 3)

From the same commit. The Voice PE build of the SDK borrows Muse's chat session
without the Muse UI (`components/muse/CMakeLists.txt`, `CONFIG_HOMEHUB_VOICE`:
`muse_chat.c`, `muse_account_api.c`, `muse_chat_session.cpp`, `muse_chat_text.c`,
`muse_text.c`, `muse_options.c`, `muse_options_json.c`); DeskBot ports that subset.
Each file keeps its Apache-2.0 header; a changed file says "Modified for DeskBot".
Realtime voice, photo notes, resend, reply review and the WG1200 UI stay compiled
out by their (unset) Kconfig options, as on the Voice PE.

| File | From | Changes |
| --- | --- | --- |
| `main/pet/muse/vm_api.{c,h}` | `esp32/main/` | None. |
| `main/pet/muse/vm_connect.h` | `esp32/main/` | None. |
| `main/pet/muse/chat/muse_chat_session.cpp` | `esp32/components/muse/` | No MP3 decoder: `MUSE_CHAT_MP3` (0) leaves out `minimp3.h`, the decoder state, `decode()`'s MP3 half, the 128 KB MP3 and PCM buffers and the MP3 self-test (nothing opens a TTS stream: `start_tts` paces replies silently in the reference too). `s_turn`/`s_pending` are allocated in PSRAM by `muse_hatch_start()` and reached through `#define`s with their old names (DeskBot keeps `.bss` internal, so `EXT_RAM_BSS_ATTR` would not move them). The session task runs on core 1 at priority 3, not core 0 at 5: there it starved DeskBot's main loop, whose AXP2101 I2C read then timed out and aborted (keep this when re-porting). A refused WebSocket upgrade logs the edge's `Proxy-Status` header (response headers only, capped at 400 bytes). Everything else unchanged. |
| `main/pet/muse/chat/muse_chat_text.c` | `esp32/components/muse/` | `muse_hatch_console()` first hands the event to `muse_chat_console_event()` (DeskBot's reply callback). |
| `main/pet/muse/chat/muse_chat_priv.h` | `esp32/components/muse/` | Declares `muse_chat_console_event()`. |
| `main/pet/muse/chat/muse_chat.{c,h}` | `esp32/components/muse/` | None. |
| `main/pet/muse/chat/muse_account_api.{c,h}` | `esp32/components/muse/` | None (only reached with a Muse token of its own, which DeskBot never has). |
| `main/pet/muse/chat/muse_text.{c,h}` | `esp32/components/muse/` | None. |
| `main/pet/muse/chat/muse_options.{c,h}`, `muse_options_json.c` | `esp32/components/muse/` | None. |
| `main/pet/muse/chat/muse_mem.h` | `esp32/components/muse/` | None. |
| `main/pet/muse/chat/muse_link.h` | `esp32/components/muse/` | Trimmed to the device-auth types and `muse_link_hatch_linked` / `muse_link_hatch_vm`. |
| `main/pet/muse/chat/muse_settings.h` | `esp32/components/muse/` | Trimmed to the size limits and the Muse-server getters. |
| `main/pet/muse/chat/muse_state.h` | `esp32/components/muse/` | Trimmed to the presence type, `muse_presence_from_code`, `muse_state_set_presence` and `muse_state_page`. |
| `main/pet/muse/chat/muse_wifi.h` | `esp32/components/muse/` | Trimmed to `muse_wifi_connected`. |

Build: `main/CMakeLists.txt` compiles `pet/muse/chat/*` with
`-Wframe-larger-than=6144 -Wno-error=format-truncation` (main's own 1536-byte
frame limit is for project code; these run on the session's 48 KB PSRAM stack).
`CONFIG_MUSE_HATCH_COMPACT_BUFFERS` is on (hidden option in `main/Kconfig.projbuild`).

DeskBot glue, derived from the SDK and carrying its Apache-2.0 header with a
"Modified for DeskBot" line:

- `muse_glue.{h,cc}`: `esp32/main/voice_muse_chat.c`'s stand-ins (Link hooks,
  settings, Wi-Fi, presence, node id) on `muse_store` RAM copies, xiaozhi's
  `WifiManager` and `muse_account`, plus the pet's C++ API (start, typed turns
  with a reply callback, voice notes, presence).
- `muse_account.{h,cc}`: `esp32/main/app.c`'s device-token upkeep
  (`ensure_access_token_ready`, `fetch_vms_with_refresh`), VM choice and
  `app_hatch_vm_credentials` / `hatch_vm_task`, on an internal-RAM helper task.
  No legacy-token migration or minting (DeskBot's setup always stores a pair);
  a refreshed pair's expiry is also used to refresh proactively once the wall
  clock says it has passed (the stale token is kept if that refresh is refused).

Not ported: `minimp3` and `test_reply.mp3` (no reply speech yet),
`muse_chat_link.c` (the no-PSRAM backend), `muse_voice_call*` (realtime voice).

