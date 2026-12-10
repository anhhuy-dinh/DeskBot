/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * Modified for DeskBot: trimmed to what the chat session (muse_chat.c,
 * muse_chat_session.cpp) uses: the device-auth types and the two Link hooks
 * the Voice PE's main/voice_muse_chat.c provides. DeskBot's versions are in
 * pet/muse/muse_glue.cc. Declarations kept verbatim.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* How a Muse session on the paired VM must authenticate. */
typedef enum {
    MUSE_DEVICE_AUTH_KEYLESS = 0,  /* no device key: the keyless handshake */
    MUSE_DEVICE_AUTH_KEYED,        /* the device-key handshake, never the keyless one */
    MUSE_DEVICE_AUTH_UNUSABLE,     /* keyed, but the stored key is unusable: connect nowhere */
} muse_device_auth_mode_t;

typedef struct {
    muse_device_auth_mode_t mode;
    bool attested;                 /* the bound VM must attest: check its attestation */
    uint8_t key[32];               /* KEYED only; never log it, wipe it when done */
    uint8_t key_id[16];
} muse_device_auth_t;

/* Longest host name the device's control session may use (its buffer is 256). */
#define MUSE_DEVICE_HOST_MAX 255

bool muse_link_hatch_linked(void);
/* Fills the VM whose id is want_vm (empty: the device's preferred VM). *vm_token is heap.
 * host gets the server the device's control session dials, the only one that
 * may receive device credentials; false when it does not fit host_cap.
 * *auth says how to authenticate there; it is set even when this fails. */
bool muse_link_hatch_vm(const char *want_vm, char *vm_id, size_t id_cap, char *vm_name, size_t name_cap,
                        char **vm_token, char *host, size_t host_cap, muse_device_auth_t *auth);

#ifdef __cplusplus
}
#endif
