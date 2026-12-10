// Muse account API: the VM list and device token refresh, as the Muse gadget SDK's
// esp32/main/app.c does them over vm_api.c (fetch_vms_with_refresh, the VM choice of
// vm_connect.h, app_hatch_vm_credentials). Each call runs on a task of its own with an
// internal-RAM stack, since it reads and writes NVS: any task may call it, the chat
// session's PSRAM-stack task included. Blocking (network). Nothing here logs a token.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

extern "C" {
#include "chat/muse_link.h"  // muse_device_auth_t
}

namespace pet::muse::account {

// One fetch_vms entry, without its token.
struct VmSummary {
    std::string id;     // vm_id, or the first label of its URL
    std::string name;
    bool is_default = false;  // the account's default VM
    bool setup = false;       // the VM the phone named at setup (setup_vm)
    bool bound = false;       // the VM the device key is bound to
    bool target = false;      // the one the chat session connects to (vm_connect.h)
};

// The VMs the paired account can reach, with refresh on a refused token (a 401 on
// the refresh itself unpairs: the pairing is dead). binding gets "none", "standard",
// "attested (unsupported)" or "unusable" (the device key's state). Returns the count, or <0 (the
// vm_api.h error codes, or -1 when not paired / busy).
int ListVms(std::vector<VmSummary>* out, std::string* binding);

// app_hatch_vm_credentials(): the VM to chat with (want_vm, or the vm_connect.h choice),
// its token (*vm_token, malloc'd; the caller frees it), the Noise host the device's
// credentials may go to, and how to authenticate there (*auth is set even on failure).
bool HatchVmCredentials(const char* want_vm, char* vm_id, size_t id_cap, char* vm_name, size_t name_cap,
                        char** vm_token, char* host, size_t host_cap, muse_device_auth_t* auth);

// Set once a refresh came back 401 and the pairing was erased (cleared by the call).
bool TakePairingRevoked();

}  // namespace pet::muse::account
