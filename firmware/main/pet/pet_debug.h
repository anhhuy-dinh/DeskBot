// USB serial developer console for the pet (see pet_debug.cc for commands).
#pragma once

namespace pet {
class PetDisplay;
void StartDebugConsole(PetDisplay* display);
}  // namespace pet
