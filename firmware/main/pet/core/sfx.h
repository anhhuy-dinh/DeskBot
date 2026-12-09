// Procedural "funny" sound effects: tiny synthesizer, no audio files. Pure logic (host-tested).
#pragma once

#include <cstdint>
#include <vector>

#include "mood.h"

namespace pet {

// Renders a sound as mono 16-bit PCM at `sample_rate`. `seed` varies noise and pitch slightly
// so repeated sounds do not feel canned. Returns an empty vector for Sound::None.
std::vector<int16_t> SynthesizeSfx(Sound s, int sample_rate, uint32_t seed = 1);

}  // namespace pet
