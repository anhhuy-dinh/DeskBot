/*
 * Portions Copyright (c) Meta Platforms, Inc. and affiliates.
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
 *
 * Modified for DeskBot: esp32/main/voice.c's Wi-Fi voice turn (wifi_turn, record,
 * reply), rewritten in C++ for the pet: an energy endpoint (core/voice_endpoint)
 * instead of the button release, a tap to end or cancel, reply text paged on screen
 * and logged (spoken by DeskBot's muse_voice, not the SDK's TTS path), state
 * polled by the pet task through atomics.
 */
// Talking to Muse from the pet: one voice note per turn, from the mic to Muse's chat and
// its reply back as text (muse_glue's Voice* API, the SDK voice.c's push-to-talk turn
// with an energy endpoint in place of the button release).
//
// The turn runs on its own task (PSRAM stack, core 1, priority 2): mic frames (16 kHz
// mono, AudioService::ReadMicPcm) go to VoiceAudio until the endpoint
// (core/voice_endpoint) hears 1.2 s of quiet after speech, a Stop(), or 20 s; then it
// drains the reply (VoiceEvent / VoiceRead, paced in real time so the captions keep
// reading pace), keeps the caption page on show and logs the whole reply text. The
// session hands each reply message to muse_voice, which speaks it (when set up; its
// connection is opened while Muse thinks, voice::Prepare); the turn stays in kReplying
// until the speech has been heard. What the user said is never logged
// or kept.
//
// Any task may call these. The pet task polls GetState()/Text() and draws; the talk task
// never touches LVGL.
#pragma once

#include <cstdint>
#include <string>

namespace pet::muse::talk {

enum class State : int {
    kIdle,
    kListening,  // recording the note
    kSending,    // the note is over; Muse hasn't acknowledged it yet
    kThinking,   // Muse has it; no reply text yet
    kReplying,   // reply text on show (Text())
    kError,      // the turn failed or heard nothing; Text() says why (shown briefly)
};
const char* StateName(State s);

// Why a turn could not start.
enum class StartResult { kStarted, kBusy, kNotReady, kNoTask };
// Starts a turn (the task on first use). kNotReady when Muse isn't paired or the chat
// isn't up (no Wi-Fi, session not running).
StartResult Start();
// Ends the note now and sends what was recorded (a tap while listening).
void Stop();
// Abandons the turn: nothing is sent, or the reply is dropped (and its speech stopped).
void Cancel();
// Stops the reply's speech for the rest of the turn (a tap hiding the captions); the
// captions and the log go on.
void Hush();

// The turn's state; `version` changes with every state or text change.
State GetState(uint32_t* version = nullptr);
// The caption page on show (kReplying), or the error (kError). Empty otherwise.
std::string Text();
// How long the note has been recording, from its first frame sent (0 unless kListening,
// and 0 during the mic's warm-up). A tap ends the note once it has 0.5 s of audio, and
// cancels it before that: a tap that comes in under 500 ms here never sends.
uint32_t ListeningMs();
// True from Start() until the turn is over (listening through replying and speaking).
bool Busy();
// One line for the console: state, timings and levels (never the words).
std::string StatusLine();

}  // namespace pet::muse::talk
