// The vocal chain after the tune: gate, flanger, two EQs, compressor, loudness glue, delay, limiter. Also learns a voice.
// Settings follow a mixer preset the rapper uses (without its distortion effect). No added latency.
#pragma once
#include "biquad.h"
#include "engine.h"
#include <array>
#include <cstddef>
#include <vector>

namespace bimba {

struct ChainParams {
    float amount = 0.0f;        // 0..1, the whole chain against the unprocessed voice
    float gateDb = -60.0f;      // quieter than this is silenced; -80 is off
    float flange = 1.0f;        // 0..1
    float delay = 1.0f;         // 0..1, a dotted eighth that bounces left and right
    float bpm = 120.0f;
    float voiceDb = -18.0f;     // how loud the voice is, where levelling starts from
    std::array<float, 3> toneDb {}; // learnt correction: low mids, presence, air
};

class VocalChain {
public:
    /** Allocates. Call off the audio thread. */
    void prepare(double sampleRate);
    void reset();
    void process(float* left, float* right, int numSamples, const ChainParams& params);

private:
    static constexpr int numBands = 13, numFixes = 3;
    struct Side {
        std::array<Biquad, numBands> bands;
        std::array<Biquad, numFixes> fixes;
        std::vector<float> flange, echo;
        float echoLow = 0.0f, essLow = 0.0f;
    };

    std::array<Side, 2> sides;
    std::array<float, numFixes> fixedDb {};
    double sr = 48000.0, lfo = 0.0;
    size_t flangeAt = 0, echoAt = 0;
    float power = 0.0f, level = 0.0f, gatePeak = 0.0f, gate = 1.0f;
    int hold = 0;
    float compEnv = 0.0f, glueEnv = 0.0f, limit = 1.0f, essEnv = 0.0f, wholeEnv = 0.0f;

    void design(const std::array<float, numFixes>& toneDb);
};

struct VoiceProfile {
    bool valid = false;         // false if no voice stands out from the background
    float levelDb = -18.0f;     // RMS while singing
    float gateDb = -60.0f;
    std::array<float, 3> toneDb {};
    Range range = Range::mid;
};

/** Measures a few seconds of the dry voice, pauses included. Allocates: run off the audio thread. */
VoiceProfile learnVoice(const float* mono, size_t numSamples, double sampleRate);

} // namespace bimba
