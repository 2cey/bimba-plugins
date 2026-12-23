// Key, tuning and tempo estimates of a beat. Allocates: run these off the audio thread.
#pragma once
#include <array>
#include <cstddef>

namespace bimba {

struct KeyGuess {
    int root = 0;              // 0 = C
    bool minor = true;
    float confidence = 0.0f;   // share among all 24 keys, 0..1
};

struct KeyResult {
    std::array<KeyGuess, 3> top {};
    float tuningCents = 0.0f;  // offset of the beat from A440, -50..50
    bool valid = false;        // false for silence or noise with no pitched content
};

KeyResult analyseKey(const float* mono, size_t numSamples, double sampleRate);

/** Tempo in BPM of a beat at a steady tempo, between 70 and 200; 0 if no pulse is found.
    Needs about 8 seconds. Halves and doubles are ambiguous: it leans towards 100-200. */
float analyseBpm(const float* mono, size_t numSamples, double sampleRate);

} // namespace bimba
