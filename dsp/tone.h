// Bimba-Tone: whole-take pitch centering. Every sung note is held dead flat on an allowed note and changes are instant.
// Allocates: run these off the audio thread.
#pragma once
#include "engine.h"
#include <cstddef>

namespace bimba {

inline constexpr int toneHop = 64; // samples per entry of a pitch or note track

/** Sung pitch in MIDI notes, one per hop; 0 where unvoiced. */
std::vector<float> trackPitch(const float* left, const float* right, size_t length, double sampleRate, Range range);

/** The note for each hop, only from `noteMask` (bit 0 = C, not empty); -1 where unvoiced. */
std::vector<int> centreNotes(const std::vector<float>& pitch, uint16_t noteMask, double sampleRate);

/** Writes the take with its voiced parts moved to `notes`. Outputs have `length` samples and line up with the input. */
void renderNotes(const float* left, const float* right, float* outLeft, float* outRight, size_t length,
                 double sampleRate, Range range, const std::vector<int>& notes);

} // namespace bimba
