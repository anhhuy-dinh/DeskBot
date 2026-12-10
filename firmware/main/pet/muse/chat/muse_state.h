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
 * Modified for DeskBot: trimmed to Muse's presence (agent.status) and the
 * reply page size, the parts of the Muse UI state the chat session and its
 * caption helpers call. DeskBot's versions are in pet/muse/muse_glue.cc; the
 * pet polls the presence from there (the chat task never touches LVGL).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Room for a page of reply text; longer captions are cut short. */
#define MUSE_CAPTION_MAX 400

/*
 * What Muse itself is doing, from the chat stream's agent.status: the face
 * shows it in place of Ready while no turn is running, so a request from the
 * phone or a scheduled task shows on the gadget too.
 */
typedef enum {
    MUSE_PRESENCE_UNKNOWN,      /* not connected, or no status yet: Ready */
    MUSE_PRESENCE_IDLE,         /* online: Ready */
    MUSE_PRESENCE_BUSY,         /* responding, working, making something, ... */
    MUSE_PRESENCE_APPROVAL,     /* an action waits for the owner's OK */
    MUSE_PRESENCE_NO_CREDITS,
} muse_presence_t;

/* The server's label, already in the owner's language, kept to whole
 * characters ("Searching weather"; "" when it sent none). */
#define MUSE_PRESENCE_TEXT_MAX 64

/* An agent.status activity_code. Codes the firmware doesn't know are busy, as
 * the API asks; no code at all is unknown. */
static inline muse_presence_t muse_presence_from_code(const char *code)
{
    if (!code || !code[0]) return MUSE_PRESENCE_UNKNOWN;
    if (!strcmp(code, "online") || !strcmp(code, "idle")) return MUSE_PRESENCE_IDLE;
    if (!strcmp(code, "needs_approval")) return MUSE_PRESENCE_APPROVAL;
    if (!strcmp(code, "out_of_credits")) return MUSE_PRESENCE_NO_CREDITS;
    return MUSE_PRESENCE_BUSY;
}

/* Sets Muse's status. */
void muse_state_set_presence(muse_presence_t presence, const char *text);

/* The page for `text`: lines of up to `cols` characters. */
void muse_state_page(const char *text, int *cols, int *lines);

#ifdef __cplusplus
}
#endif
