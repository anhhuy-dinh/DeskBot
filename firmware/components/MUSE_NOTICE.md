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
| `link_pairing.{c,h}` | `esp32/main/` | Dropped the `esp_efuse.h` and ESP ECDSA PSA driver includes (community pairing only; the eFuse signer stays compiled out); includes `muse_compat.h` for the `CONFIG_HOMEHUB_PAIRING_AUTH_EPOCH` Kconfig default. The confirmed (`PAIRING_TIMEOUT_US`) and provisioning (`PAIRING_PROVISIONING_TIMEOUT_US`) deadlines are 10 min instead of 120 s, so a slow Wi-Fi password entry in the app doesn't end the setup (`muse_provision.cc`'s confirmed-idle timer matches). Crypto, transcript, records and state machine otherwise unchanged. Header unchanged. |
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
| `main/pet/muse/chat/muse_chat_session.cpp` | `esp32/components/muse/` | No MP3 decoder: `MUSE_CHAT_MP3` (0) leaves out `minimp3.h`, the decoder state, `decode()`'s MP3 half, the 128 KB MP3 and PCM buffers and the MP3 self-test (nothing opens a TTS stream: `start_tts` paces replies silently in the reference too). `s_turn`/`s_pending` are allocated in PSRAM by `muse_hatch_start()` and reached through `#define`s with their old names (DeskBot keeps `.bss` internal, so `EXT_RAM_BSS_ATTR` would not move them). The session task runs on core 1 at priority 3, not core 0 at 5: there it starved DeskBot's main loop, whose AXP2101 I2C read then timed out and aborted (keep this when re-porting). A refused WebSocket upgrade logs the edge's `Proxy-Status` header (response headers only, capped at 400 bytes). Privacy: the transcript log line (`heard: "..."`) logs only its byte count (`heard: N bytes`), never the words. Adds `muse_hatch_running()` (true once `muse_hatch_start()` has started the task), so DeskBot's `StartChat()` only counts the session as started when it really runs. A failed `muse_hatch_start()` frees what it allocated (queues, stream buffers, turn state, PSRAM buffers) and clears `s_cmds`, so a later call can retry (it used to return at once forever). `start_tts()` hands each voice-turn message's text to `muse_chat_reply_message()` (DeskBot's own Gemini TTS, `pet/muse/muse_voice.cc`, speaks it on the side) and still paces the message silently, so captions and the turn's end work as before. Everything else unchanged. |
| `main/pet/muse/chat/muse_chat_text.c` | `esp32/components/muse/` | `muse_hatch_console()` first hands the event to `muse_chat_console_event()` (DeskBot's reply callback). |
| `main/pet/muse/chat/muse_chat_priv.h` | `esp32/components/muse/` | Declares `muse_chat_console_event()` and `muse_chat_reply_message()`. |
| `main/pet/muse/chat/muse_chat.c` | `esp32/components/muse/` | None. |
| `main/pet/muse/chat/muse_chat.h` | `esp32/components/muse/` | Declares `muse_hatch_running()`. |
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
  with a reply callback, voice notes, presence). `StartChat()` marks the chat
  started only once `muse_hatch_running()` says the session task runs.
  `muse_state_page` sizes caption pages for the pet's talk bubble (20 x 3).
  `muse_chat_reply_message()` hands each voice-turn reply message to `muse_voice`.
- `muse_talk.{h,cc}`: `esp32/main/voice.c`'s Wi-Fi voice turn (`wifi_turn`,
  `record`, `reply`) for the pet: a double tap on the face (or `muse talk`)
  records 16 kHz mono from the mic (`AudioService::ReadMicPcm`, a DeskBot hook)
  until an energy endpoint (`core/voice_endpoint`: 1.2 s of quiet after speech,
  20 s cap, 6 s with no speech), a tap ends it (a tap before 0.5 s of recorded
  audio cancels); the mic input is released (`AudioService::ReleaseMic`) as soon
  as the note ends; the reply's caption pages are shown at reading pace (the
  pacing clock restarts whenever the reply stream runs dry between messages) and
  the whole reply text is logged; the turn then waits (still replying) until the
  spoken reply has played, and a tap during the reply stops the speech. Its task (6 KB
  stack) and buffers are in PSRAM, core 1, priority 2. What the user said is never
  logged or shown.
- `muse_account.{h,cc}`: `esp32/main/app.c`'s device-token upkeep
  (`ensure_access_token_ready`, `fetch_vms_with_refresh`), VM choice and
  `app_hatch_vm_credentials` / `hatch_vm_task`, on an internal-RAM helper task.
  No legacy-token migration or minting (DeskBot's setup always stores a pair);
  a refreshed pair's expiry is also used to refresh proactively once the wall
  clock says it has passed (the stale token is kept if that refresh is refused).

DeskBot's own code, not from the SDK: `muse_voice.{h,cc}` speaks the reply messages
with Google's Gemini API TTS (streamed 24 kHz PCM; the parsing, retry policy and
mouth envelope are in `pet/core/tts_stream.*`, host-tested).

Not ported: `minimp3` and `test_reply.mp3` (DeskBot's speech is raw PCM from its own TTS),
`muse_chat_link.c` (the no-PSRAM backend), `muse_voice_call*` (realtime voice).

## Files ported for the Muse Link control session

From the same commit. The SDK's own firmware keeps a control session to the VM
open whenever it is set up (`esp32/main/noise_control.cpp`, started by `app.c`);
it registers the device (`link.register`), which is what makes the Muse app and
server see it online. DeskBot ports the part a Wi-Fi Link needs for that:
connect, register, keep alive, reconnect, close on unpair. Each file keeps its
Apache-2.0 header; a changed file says "Modified for DeskBot".

| File | From | Changes |
| --- | --- | --- |
| `main/pet/muse/control/noise_control.cpp` | `esp32/main/noise_control.cpp` | Trimmed to the Wi-Fi control session: TLS (certificate bundle, allowed hosts only), WebSocket upgrade, keyless Noise handshake, `POST /api/gadget/control`, `link.register` (node id, BLE name as display name, family `gadget`, model id `muse-gadget-waveshare-s3-175`, model name "DeskBot (...)", SSID), the register reply, `link.heartbeat` (after registration, then daily), WebSocket keepalive pings, the 150 s silence timeout, `node.unpaired` (`ws_unpaired`), `device.health` / `device.guide` / `unsupported` replies, `link.result`, and the reconnect policy (1-15 s backoff, 60 s after an auth refusal, `ws_auth_failed` / `ws_refresh_needed`). Left out: the tunnel and `net.forward`, extra daemon requests, the agent-name fetch, the device-key handshake and its results (DeskBot is built without `CONFIG_HOMEHUB_DEVICE_KEY_AUTH`), the BLE device session and active tasks, error reports, connectivity history (`link_events`, `link_probe`), the session watchdog, power save, TLS session resumption (off in DeskBot's sdkconfig), the command callback and every board, display, voice and app command. Buffers: the reference's no-daemon-requests sizes (12 KB frame scratch, 12 KB outbound scratch, 8 KB BodyChunks), 16 KB WebSocket buffers (not the protocol maximum: only control JSON crosses this session), all from PSRAM; the upgrade request and response buffers and the register JSON prefer PSRAM, and the upgrade request (it holds the bearer) is wiped before it's freed. The session task's 12 KB stack is in PSRAM (`xTaskCreatePinnedToCoreWithCaps`, ended with `vTaskDeleteWithCaps`), on core 1 at priority 3 (reference: any core at 5; core 0 at 5 starved DeskBot's main loop), and its result queue is in PSRAM. `noise_tx_has_dma_headroom()` and its 16 KB / 2 KB reserves are copied in from `noise_tunnel.cpp` / `noise_tunnel_internal.h`. `device.guide` returns DeskBot's own text; `device.health` reports uptime, free memory, SSID and version (battery fields null: the session task never reads the AXP2101). Adds `noise_ctrl_ping()` (one `link.heartbeat` now, as `noise_ctrl_ble_ping()` does over BLE) and `noise_ctrl_link_status()` for the console. |
| `main/pet/muse/control/noise_control.h` | `esp32/main/noise_control.h` | Trimmed to the declarations above; adds `noise_ctrl_ping()` and `noise_ctrl_link_status()`. Kept declarations verbatim. |
| `main/pet/muse/control/noise_upgrade.h` | `esp32/main/` | None. |
| `main/pet/muse/control/ws_mask.h` | `esp32/main/` | None. |
| `main/pet/muse/control/register_family.h` | `esp32/main/` | None (`noise_control.cpp` defines `CONFIG_MUSE_DEVICE_MODEL_ID` / `_NAME` before including it). |

DeskBot glue, derived from the SDK and carrying its Apache-2.0 header with a
"Modified for DeskBot" line: `main/pet/muse/muse_control.{h,cc}`, `app.c`'s
control-session upkeep for a Wi-Fi Link (`noise_ctrl_init`, `connect_vm_target`,
`muse_keep_vm_session`'s 5-60 s retry, and `on_ws_control_status`'s reactions:
refetch the VM token on `ws_auth_failed` / `ws_refresh_needed`, end the session
and forget the pairing on `ws_unpaired`, as `ws_unpaired_task` does) on a keeper
task with a 6 KB PSRAM stack (core 1, priority 2). The VM and its token come
from `muse_account`'s `HatchVmCredentials` (the same choice as the chat
session); the pairing from RAM copies taken by `StartLink()` /
`LinkPairingChanged()`, which are called next to the chat session's hooks
(setup reset, Forget, a revoked token, a new pairing). Console: `muse link`,
`muse link ping`, and a line in `muse status`.

Not ported for the control session: `noise_tunnel*`, `tunnel_relay`,
`tunnel_netif`, `link_events`, `link_probe`, `muse_wdt`, `muse_stack`,
`error_report`, `bug_report`, `fast_gcm`, `mg_ble` (BLE device session).
