// Muse Link setup, the application side: what the Muse gadget SDK's esp32/main/app.c
// does for a Wi-Fi Link build (CONFIG_MUSE_ENABLED, device_info wifi "required") in
// on_provision / accept_pairing_credentials, the confirm prompt and its timeouts,
// wifi_scan, unpair and get_device_info, ported onto DeskBot's NVS store and xiaozhi's
// Wi-Fi. The BLE transport is ble_server.c; the handshake is link_pairing.c.
// Used by muse_pairing.cc; the public API is muse_pairing.h.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "ble_server.h"

namespace pet::muse::provision {

// Identity (identity.c): STA-MAC derived, fixed for the boot.
const char* SetupNodeId();  // "gadget-xxxxxx"
const char* BleName();      // "MuseGadget-XXXXXX"

// link_pairing_init() with this boot's identity and the SDK token (copied; may be
// ""). Call before the BLE stack starts.
void InitPairing(const std::string& sdk_token);

const ble_callbacks_t* Callbacks();

// open_setup_window(): advertise Link setup unless already set up.
void OpenSetupWindow(const char* reason);
// The BLE stack is going down: any prompt and its timers end.
void OnBleStopping();

// app_confirm_pairing_press() for a tap (no talk key). True when it confirmed.
bool ConfirmPress(int64_t pressed_after_us);

// reset_setup_with_gate_held(): erase the pairing (SDK token and Wi-Fi kept) and tell
// a connected phone "unpaired". False when another setup operation runs or the
// erase failed.
bool ResetSetup(const char* source);

// The setup-operation gate (operation_gate_take/give in app.c): setup, unpair and
// the account calls that read or replace the device tokens (muse_account.cc) take
// it. Up to wait_ms; true once held, and each true is given back.
bool GateTake(int wait_ms, const char* operation);
void GateGive();
// As ResetSetup(), for a caller that holds the gate (a revoked device token,
// muse_account.cc). Sends the "unpaired" BLE status (a no-op with BLE off) and
// tells the chat session (ChatPairingChanged).
bool ResetSetupGateHeld(const char* source);

// For StatusLine(): the setup stage and the last UI status word.
std::string StageText();

void SetPromptCallback(std::function<void(bool)> cb);
void SetPairedCallback(std::function<void()> cb);
// Fired once auth_ok went out; BLE stops afterwards (muse_pairing.cc).
void SetSetupDoneHook(std::function<void()> hook);
// The "ble=" word muse status shows (advertising / off ...).
void SetBleUi(const char* state);

}  // namespace pet::muse::provision
