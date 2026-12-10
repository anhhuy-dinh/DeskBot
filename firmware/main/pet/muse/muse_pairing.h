// Muse pairing: lets the Muse phone app set DeskBot up over Bluetooth (Muse Link setup
// v5, community pairing with an on-device confirm) and hand it its Muse credentials.
// Built on the Muse gadget SDK's Link setup code (link_pairing.c, ble_server.c; see
// components/MUSE_NOTICE.md). Nothing here logs a secret.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace pet::muse {

// Starts NimBLE (if it isn't running) and advertises "MuseGadget-XXXXXX" for setup.
// Does nothing visible when already paired (Forget() first). Any task.
void StartPairing();
// Full NimBLE shutdown (host and controller deinit) to free its RAM; StartPairing()
// can bring it back. Called by itself ~2 s after a successful setup. Not from the
// NimBLE host task.
void StopBle();
// Bluetooth after pairing: on (the default) keeps advertising so the phone app
// still sees the device; new pairings are refused until Forget(). Saved in NVS.
// StartKeptBle() brings it up at boot on a paired device when it's on. Any task
// with an internal-RAM stack.
void SetBleAfterPairing(bool on);
void StartKeptBle();
bool IsPaired();
// Erases the Muse credentials (the SDK token stays) and goes back to setup
// advertising (StartPairing()).
bool Forget();  // false: not erased (the operation gate was busy); nothing changed
// One line, no secrets: paired?, node id, API host, preferred VM, BLE / setup state.
std::string StatusLine();

// Called with true when the "tap to pair" prompt must be shown (after the encrypted
// confirm_required went out and the press was armed) and false when it must go (it
// was confirmed, timed out, or the phone left). From any task (BLE host, esp_timer,
// workers): post to the UI, don't block.
void SetConfirmPromptCallback(std::function<void(bool show)> cb);
// The on-device tap on the prompt (or `muse confirm` on the USB console). True when it
// confirmed the pairing.
bool ConfirmPress();
// The same, with the reference's order check: pressed_after_us (esp_timer_get_time()
// clock) is a time before the press began, e.g. its touch-down; a press that began
// before the prompt was armed confirms nothing.
bool ConfirmPress(int64_t pressed_after_us);
// Called once a setup committed and auth_ok went out to the phone (worker task).
void SetPairedCallback(std::function<void()> cb);

}  // namespace pet::muse
