// DeskBot's side of the Muse Link control session (control/noise_control.cpp, ported
// from the Muse gadget SDK; see components/MUSE_NOTICE.md). As the SDK's app.c does
// for a Wi-Fi Link: once paired and on Wi-Fi, the device keeps one control session
// open to its VM (Noise host from the pairing), registers there (link.register) and
// keeps it alive; the session reconnects by itself, and a keeper task here refetches
// the VM and its token when the session can't start or the edge refuses the token.
// This is what makes Muse see the bot online (the chat session alone doesn't
// register it).
//
// The keeper and the session run on tasks with PSRAM stacks (core 1): they never
// read flash, so the pairing comes from RAM copies made here (StartLink /
// LinkPairingChanged, called from tasks with internal-RAM stacks), and the VM token
// from account::HatchVmCredentials (which does its NVS work on a helper task).
// Nothing here logs a token.
#pragma once

#include <string>

namespace pet::muse {

// Reads the pairing into RAM and starts the keeper (once; later calls only re-read the
// pairing and restart the session, as LinkPairingChanged). Internal-RAM stack.
void StartLink();
// The pairing changed (paired, forgotten, revoked): re-read it into RAM; the keeper
// then ends the session and, if still paired, starts one for the new pairing. Doesn't
// block (it may run inside the account API's own helper task). Internal-RAM stack.
void LinkPairingChanged();
bool LinkStarted();
// The server sent node.unpaired on the control session (the pairing was removed in
// the Muse app); cleared by the call. The pet then forgets the pairing, as the SDK's
// ws_unpaired_task does.
bool TakeServerUnpaired();
// The pet's erase after TakeServerUnpaired() failed (gate busy): ask again next tick.
void RearmServerUnpaired();
// session.ping: one link.heartbeat on the registered session. False when there's none.
bool LinkPing();
// Lines for `muse link` (no secrets): the keeper and the session.
std::string LinkStatusLine();
// One short line for `muse status`.
std::string LinkShortStatus();

}  // namespace pet::muse
