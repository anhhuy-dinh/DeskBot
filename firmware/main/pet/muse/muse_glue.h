// DeskBot's side of the Muse chat session (chat/muse_chat_session.cpp, ported from the
// Muse gadget SDK; see components/MUSE_NOTICE.md). As the SDK's Voice PE
// (main/voice_muse_chat.c), DeskBot borrows the session without the Muse UI: the
// session always uses the paired account, its Noise host and its VM.
//
// The session runs on its own task with a PSRAM stack: it never reads flash, so
// what it asks for comes from RAM copies made here (StartChat / ChatPairingChanged,
// called from tasks with internal-RAM stacks). Its callbacks run on that task: they
// must not block, touch LVGL or read flash. The pet polls state through atomics.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace pet::muse {

// Reads the pairing into RAM and starts the session task (once; later calls only
// re-read the pairing, as ChatPairingChanged; after a failed start the next call retries). The task connects when a turn
// needs it (Wi-Fi up, paired) and drops an idle connection after 10 minutes. Call from a task with an internal-RAM stack.
void StartChat();
// The pairing changed (paired, forgotten, revoked): re-read it into RAM and make a
// running session forget its VM and connection. Internal-RAM stack.
void ChatPairingChanged();
bool ChatStarted();
// Paired, Wi-Fi up and the session running: a turn can start.
bool ChatReady();
// One line, no secrets: the session's state, its detail and VM, Muse's presence.
std::string ChatStatusLine();

// ---- Typed turns ----

enum class ReplyEvent {
    kSent,         // the text went up
    kBusy,         // Muse started or stopped working on it (no text)
    kText,         // a piece of a reply message (a delta)
    kFinal,        // a message's whole text, when the pieces didn't add up to it
    kMessageDone,  // a reply message ended
    kDone,         // the turn ended (no text)
    kError,        // the turn failed; text says why
};
// Called on the session task for every typed-turn event; text may be nullptr.
using ReplyCallback = std::function<void(ReplyEvent event, const char* text)>;
void SetReplyCallback(ReplyCallback cb);
// Sends a typed turn; the reply comes to the callback (and as "@chat" lines on the
// console, the reference's protocol). False when the session isn't running.
bool SendText(const std::string& text);
void CancelText();

// ---- Voice notes (16 kHz mono PCM16; one voice task drives these) ----
// Begin opens the note (POST /chat/stream, a streamed WAV in base64); Audio adds
// speech in order; End sends the rest; Cancel abandons the turn. The reply comes as
// VoiceEvent()s: muse_hatch_ev_t values (chat/muse_chat.h), with their text.
enum class VoiceEv { kNone, kHeard, kReply, kDone, kError, kSent };
bool VoiceBegin();
void VoiceAudio(const int16_t* pcm, size_t frames);
void VoiceEnd();
void VoiceCancel();
VoiceEv VoiceEvent(char* text, size_t cap);
// The reply's "speech" (silence pacing the captions; muse_voice speaks the messages on
// the side). The voice task must
// drain it while a voice reply runs, or the turn never finishes.
size_t VoiceRead(int16_t* pcm, size_t frames, int wait_ms);
// The page of reply text shown after `played` frames of VoiceRead (kCaptionCols x
// kCaptionLines, consecutive pages overlap by a line); false before there is any.
bool VoiceCaption(size_t played, char* out, size_t cap);
constexpr int kCaptionCols = 20;
constexpr int kCaptionLines = 3;

// ---- Muse's own status (agent.status), for the pet to poll ----
// muse_presence_t (chat/muse_state.h): 0 unknown, 1 idle, 2 busy, 3 approval,
// 4 no credits. The version changes with each update.
int Presence(uint32_t* version = nullptr);
std::string PresenceText();

// The account API erased a revoked pairing (muse_account.cc); cleared by the call.
bool TakePairingRevoked();

}  // namespace pet::muse
