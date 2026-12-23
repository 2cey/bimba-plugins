// Hard-tune engine: YIN detection + TD-PSOLA resynthesis. No GUI or framework dependencies.
#pragma once
#include <cstdint>
#include <vector>

namespace bimba {

enum class Range { low, mid, high };
enum class Mode { live, quality };
enum class Scale { major, minor, harmonicMinor, minorPentatonic, majorPentatonic, blues, chromatic };

/** 12-bit mask of allowed pitch classes, bit 0 = C. */
uint16_t scaleMask(int root, Scale scale);

/** Scale that harmony intervals are counted in: itself for 7-note scales, else major or natural minor. */
Scale parentScale(Scale scale);

/** The note `steps` parent-scale degrees from `note`, moved on in the same direction until the scale allows it. */
int harmonyNote(int note, int steps, int root, Scale scale);

enum Harmony { thirdUp, fifthUp, thirdDown, octaveDown, numHarmonies };

struct Params {
    float tone = 0.0f;            // 0..1, the tone, squash and room of the reference vocals
    float speedMs = 0.0f;
    float amount = 1.0f;          // 0..1
    float humanize = 0.0f;        // 0..1
    float stabilizerCents = 18.0f;
    float formantSemitones = 0.0f;
    float detuneCents = 0.0f;
    int keyRoot = 0;              // 0 = C
    Scale scale = Scale::minor;
    int midiNote = -1;            // >= 0 locks the voice to this note
    float wide = 0.0f;            // 0..1, tuned stereo doubles
    bool harmonyOn[numHarmonies] {};
    float harmonyLevel[numHarmonies] { 0.6f, 0.5f, 0.6f, 0.6f };
    float harmonySpread = 0.6f;   // 0..1
};

struct State {
    bool voiced = false;
    float detectedMidi = 0.0f;    // relative to the detuned grid
    int targetNote = -1;
    float correctionCents = 0.0f;
    int64_t noteChangedAt = 0;    // input sample position of the last note change
};

class Engine {
public:
    /** Allocates. Call off the audio thread. */
    void prepare(double sampleRate, Range range = Range::mid, Mode mode = Mode::live);
    /** Switches range or mode without allocating; clears the audio history. */
    void configure(Range range, Mode mode);
    void reset();
    int latency() const { return latencySamples; }
    /** Any block size. inR may equal inL for mono input. In-place is allowed. */
    void process(const float* inL, const float* inR, float* outL, float* outR, int numSamples, const Params& params);
    State state() const { return current; }
    /** Sung pitch in MIDI notes (A440) at the next output sample; 0 where unvoiced. */
    float sungPitch() const;

private:
    static constexpr int ringSize = 1 << 16, ringMask = ringSize - 1;
    static constexpr int frameCount = 512, markCount = 512;

    struct Frame { int64_t center; float period; bool voiced; };
    struct Mark { double pos; float period; int chain; };
    static constexpr int numExtras = numHarmonies + 2; // harmonies, then two doubles
    struct Biquad {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void lowpass(double cutoff, double sampleRate);
        void peak(double centre, double q, double gainDb, double sampleRate);
        void highShelf(double cutoff, double gainDb, double sampleRate);
        void highpass(double cutoff, double sampleRate);
        float tick(float x);
    };

    struct Line { std::vector<float> buffer; size_t at = 0; float low = 0.0f; }; // one delay of the room

    static constexpr int numToneFilters = 5;
    Biquad toneFilters[2][numToneFilters];
    Line combs[2][4], diffusers[2][2];
    float envelope = 0.0f, level = 0.0f, power = 0.0f, duck = 1.0f;

    double sr = 48000.0;
    int decimation = 2, tauMin = 0, tauMax = 0, hop = 120, latencySamples = 0, fadeSamples = 192;
    bool quality = false;

    std::vector<float> in[2], mono, dec, wet[2], wetSum, extra[2], yin;
    double extraPos[numExtras] {};
    std::vector<Frame> frames;
    std::vector<Mark> marks;
    Biquad antiAlias[2];

    int64_t n = 0;                 // absolute input sample index
    int64_t numFrames = 0, numMarks = 0;
    int chainId = 0;
    bool chainOpen = false;
    float lastPeriod = 0.0f;       // detector continuity
    int octavePending = 0;
    bool detVoiced = false;

    bool active = false;           // synthesis running
    double synthPos = 0.0;
    double synthPeriod = 0.0, grainHalf = 0.0;
    float wetGain = 0.0f, correction = 0.0f;
    double heldSeconds = 0.0;
    State current;

    const Frame& frameAt(int64_t index) const { return frames[static_cast<size_t>(index % frameCount)]; }
    const Mark& markAt(int64_t index) const { return marks[static_cast<size_t>(index % markCount)]; }
    float read(const std::vector<float>& ring, double pos) const;
    void analyse();
    void extendMarks();
    void startChain(double around, float period);
    bool voicedAt(int64_t time) const;
    float periodAt(int64_t time) const;
    bool decide(int64_t time, const Params& p);
    void placeGrain(int64_t emitted, const Params& p);
    void placeExtras(int64_t emitted, const Params& p);
    void shapeTone(float& left, float& right, float amount);
    const Mark* markNear(double time, double reach) const;
};

} // namespace bimba
