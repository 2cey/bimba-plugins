#include "chain.h"
#include "tone.h"
#include <algorithm>
#include <cmath>

namespace bimba {
namespace {
constexpr double pi = 3.14159265358979323846;

enum class Kind { highpass, peak, shelf };
struct Band { Kind kind; double hz, gainDb, q; };

// The preset's two parametric EQs. Q is estimated from their width knobs.
constexpr Band presetBands[] = {
    { Kind::highpass, 76, 0, 0.66 }, { Kind::peak, 188, -3.6, 6.0 }, { Kind::peak, 550, -2.5, 2.0 },
    { Kind::peak, 2690, -1.5, 2.7 }, { Kind::peak, 7430, -3.0, 2.0 }, { Kind::shelf, 7600, 18.0, 0 },
    { Kind::highpass, 37, 0, 0.62 }, { Kind::peak, 147, 0.9, 1.0 }, { Kind::peak, 336, -2.25, 1.1 },
    { Kind::peak, 816, -0.67, 1.3 }, { Kind::peak, 2080, -1.0, 1.3 }, { Kind::peak, 11200, -1.7, 1.0 },
    { Kind::shelf, 6610, 2.5, 0 }
};

float fromDb(float db) { return std::pow(10.0f, db / 20.0f); }

// Read `delay` samples behind `at`.
float behind(const std::vector<float>& ring, size_t at, double delay) {
    const double from = static_cast<double>(at + ring.size()) - delay;
    const auto i = static_cast<size_t>(from);
    const float f = static_cast<float>(from - static_cast<double>(i));
    return ring[i % ring.size()] * (1.0f - f) + ring[(i + 1) % ring.size()] * f;
}
} // namespace

void VocalChain::prepare(double sampleRate) {
    sr = sampleRate;
    for (auto& side : sides) {
        side.flange.assign(static_cast<size_t>(sr * 0.02) + 4, 0.0f);
        side.echo.assign(static_cast<size_t>(sr * 3.0) + 4, 0.0f);
        static_assert(std::size(presetBands) == numBands);
        for (int i = 0; i < numBands; ++i) {
            const Band& b = presetBands[i];
            Biquad& f = side.bands[static_cast<size_t>(i)];
            if (b.kind == Kind::highpass) f.highpass(b.hz, sr, b.q);
            else if (b.kind == Kind::peak) f.peak(b.hz, b.q, b.gainDb, sr);
            else f.highShelf(b.hz, b.gainDb, sr);
        }
    }
    design({});
    reset();
}

void VocalChain::design(const std::array<float, numFixes>& toneDb) {
    fixedDb = toneDb;
    for (auto& side : sides) {
        side.fixes[0].peak(330.0, 0.8, toneDb[0], sr);
        side.fixes[1].peak(3200.0, 0.8, toneDb[1], sr);
        side.fixes[2].highShelf(6000.0, toneDb[2], sr);
    }
}

void VocalChain::reset() {
    for (auto& side : sides) {
        for (auto& f : side.bands) f.clear();
        for (auto& f : side.fixes) f.clear();
        std::fill(side.flange.begin(), side.flange.end(), 0.0f);
        std::fill(side.echo.begin(), side.echo.end(), 0.0f);
        side.echoLow = side.essLow = 0.0f;
    }
    essEnv = wholeEnv = 0.0f;
    lfo = 0.0;
    flangeAt = echoAt = 0;
    power = level = gatePeak = compEnv = glueEnv = 0.0f;
    gate = limit = 1.0f;
    hold = 0;
}

void VocalChain::process(float* left, float* right, int numSamples, const ChainParams& p) {
    if (p.amount <= 0.0f || sides[0].echo.empty()) return;
    if (p.toneDb != fixedDb) design(p.toneDb);

    const auto coefficient = [this](double seconds) { return static_cast<float>(1.0 - std::exp(-1.0 / (seconds * sr))); };
    const float powerUp = coefficient(0.004), powerDown = coefficient(0.05), levelUp = coefficient(0.3), levelDown = coefficient(1.5);
    const float gateFall = coefficient(0.03), gateOpen = coefficient(0.001), gateClose = coefficient(0.12);
    const float compUp = coefficient(0.0129), compDown = coefficient(0.2), glueUp = coefficient(0.005), glueDown = coefficient(0.08);
    const float limitBack = coefficient(0.08), essUp = coefficient(0.001), essDown = coefficient(0.05);
    const float openAt = p.gateDb > -79.5f ? fromDb(p.gateDb) : 0.0f, closeAt = openAt * 0.63f;
    const float target = fromDb(-18.0f), threshold = fromDb(-23.3f), makeup = fromDb(10.9f), ceiling = fromDb(-1.0f);
    const double echoDelay = std::clamp(0.75 * 60.0 / std::max(20.0f, p.bpm), 0.05, 2.9) * sr;
    if (level <= 0.0f) level = fromDb(p.voiceDb);

    for (int i = 0; i < numSamples; ++i) {
        const float dry[2] { left[i], right[i] };

        // Loudness of the voice, so the compressor works the same on a quiet microphone as on a hot one.
        const float now = 0.5f * (dry[0] * dry[0] + dry[1] * dry[1]);
        power += (now - power) * (now > power ? powerUp : powerDown);
        const float envelope = std::sqrt(power);
        if (envelope > std::max(openAt, 0.002f)) // silence does not drag the level down
            level += (envelope - level) * (envelope > level ? levelUp : levelDown);
        const float lift = std::clamp(target / std::max(level, 1.0e-4f), 0.25f, 16.0f);

        const float loudest = std::max(std::abs(dry[0]), std::abs(dry[1]));
        gatePeak = loudest > gatePeak ? loudest : gatePeak + (loudest - gatePeak) * gateFall;
        if (gatePeak >= openAt) hold = static_cast<int>(0.1 * sr);
        else if (gatePeak < closeAt && hold > 0) --hold;
        const float open = hold > 0 || openAt == 0.0f ? 1.0f : 0.0f;
        gate += (open - gate) * (open > gate ? gateOpen : gateClose);

        float x[2];
        lfo += 0.6 / sr;
        if (lfo >= 1.0) lfo -= 1.0;
        for (int ch = 0; ch < 2; ++ch) {
            Side& side = sides[static_cast<size_t>(ch)];
            const float in = dry[ch] * gate * lift;
            // Two swept copies per side, the right side a quarter turn later.
            side.flange[flangeAt % side.flange.size()] = in;
            float swept = 0.0f;
            for (int voice = 0; voice < 2; ++voice) {
                const double turn = lfo + 0.25 * ch + 0.5 * voice;
                swept += behind(side.flange, flangeAt % side.flange.size(), (3.0 + 2.0 * voice + 2.0 * std::sin(2.0 * pi * turn)) * sr / 1000.0);
            }
            x[ch] = (in + 0.385f * p.flange * swept) / (1.0f + 0.4f * p.flange);
            for (auto& f : side.bands) x[ch] = f.tick(x[ch]);
            for (auto& f : side.fixes) x[ch] = f.tick(x[ch]);
        }
        ++flangeAt;

        // De-esser: the high shelf makes S and T sharp, so the top is turned down while it outweighs the rest.
        const float essSplit = static_cast<float>(1.0 - std::exp(-2.0 * pi * std::min(5500.0, 0.4 * sr) / sr));
        for (int ch = 0; ch < 2; ++ch) sides[static_cast<size_t>(ch)].essLow += (x[ch] - sides[static_cast<size_t>(ch)].essLow) * essSplit;
        const float top[2] { x[0] - sides[0].essLow, x[1] - sides[1].essLow };
        const float sharp = std::max(std::abs(top[0]), std::abs(top[1])), whole = std::max(std::abs(x[0]), std::abs(x[1]));
        essEnv += (sharp - essEnv) * (sharp > essEnv ? essUp : essDown);
        wholeEnv += (whole - wholeEnv) * (whole > wholeEnv ? essUp : essDown);
        const float over = essEnv / std::max(0.6f * wholeEnv, 1.0e-6f);
        const float ess = over > 1.0f ? std::max(0.35f, 1.0f / over) : 1.0f;
        for (int ch = 0; ch < 2; ++ch) x[ch] -= (1.0f - ess) * top[ch];

        // Compressor: 8:1 above -23.3 dB.
        const float peak = std::max(std::abs(x[0]), std::abs(x[1]));
        compEnv += (peak - compEnv) * (peak > compEnv ? compUp : compDown);
        const float squash = compEnv > threshold ? std::pow(compEnv / threshold, 1.0f / 8.0f - 1.0f) : 1.0f;
        for (float& v : x) v *= squash * makeup * 0.85f;

        // Glue, in place of the one-knob maximiser: a third of the way to evening out what is left. No clipping.
        const float after = std::max(std::abs(x[0]), std::abs(x[1]));
        glueEnv += (after - glueEnv) * (after > glueEnv ? glueUp : glueDown);
        const float boost = std::clamp(std::sqrt(0.25f / std::max(glueEnv, 1.0e-4f)), 0.7f, 2.0f);
        for (float& v : x) v *= 1.0f + 0.33f * (boost - 1.0f);

        const float send = 0.5f * (x[0] + x[1]);
        for (int ch = 0; ch < 2; ++ch) {
            Side& side = sides[static_cast<size_t>(ch)];
            const size_t at = echoAt % side.echo.size();
            const float heard = behind(side.echo, at, echoDelay);
            side.echoLow += (heard - side.echoLow) * 0.4f;
        }
        for (int ch = 0; ch < 2; ++ch) {
            Side& side = sides[static_cast<size_t>(ch)];
            side.echo[echoAt % side.echo.size()] = (ch == 0 ? send : 0.0f) + 0.35f * sides[static_cast<size_t>(1 - ch)].echoLow;
            x[ch] += 0.18f * p.delay * side.echoLow;
        }
        ++echoAt;

        const float highest = std::max(std::abs(x[0]), std::abs(x[1]));
        limit += (1.0f - limit) * limitBack;
        if (highest * limit > ceiling) limit = ceiling / highest;

        float* out[2] { left + i, right + i };
        for (int ch = 0; ch < 2; ++ch)
            *out[ch] = dry[ch] + (x[ch] * limit - dry[ch]) * p.amount;
    }
}

VoiceProfile learnVoice(const float* mono, size_t numSamples, double sampleRate) {
    VoiceProfile profile;
    const auto frame = static_cast<size_t>(sampleRate * 0.02);
    if (frame == 0 || numSamples < frame * 50) return profile;

    std::vector<float> power(numSamples / frame);
    for (size_t i = 0; i < power.size(); ++i) {
        double sum = 0.0;
        for (size_t k = i * frame; k < (i + 1) * frame; ++k) sum += static_cast<double>(mono[k]) * mono[k];
        power[i] = static_cast<float>(sum / static_cast<double>(frame));
    }
    std::vector<float> sorted = power;
    std::sort(sorted.begin(), sorted.end());
    const auto db = [](double p) { return static_cast<float>(10.0 * std::log10(p + 1.0e-12)); };
    const float quiet = db(sorted[sorted.size() / 10]), loud = db(sorted[sorted.size() * 9 / 10]);
    if (loud < -60.0f || loud - quiet < 12.0f) return profile;

    const float singing = loud - 0.5f * (loud - quiet);
    std::vector<bool> voiced(power.size());
    double total = 0.0;
    size_t count = 0;
    for (size_t i = 0; i < power.size(); ++i)
        if ((voiced[i] = db(power[i]) > singing)) {
            total += power[i];
            ++count;
        }
    if (count < 25) return profile; // half a second
    profile.valid = true;
    profile.levelDb = db(total / static_cast<double>(count));
    profile.gateDb = std::clamp(quiet + 8.0f, -80.0f, std::max(-80.0f, profile.levelDb - 20.0f));

    // Balance of the voice against the average spectrum of speech.
    // shortcut: a textbook average, not measured from the reference rapper; refit if the correction sounds wrong.
    const auto energy = [&](double from, double to) {
        Biquad high, low;
        high.highpass(from, sampleRate);
        low.lowpass(to, sampleRate);
        double sum = 1.0e-12;
        for (size_t i = 0; i < power.size() * frame; ++i) {
            const float y = low.tick(high.tick(mono[i]));
            if (voiced[i / frame]) sum += static_cast<double>(y) * y;
        }
        return sum;
    };
    const double mid = energy(500, 2000);
    const double edges[3][2] = { { 200, 500 }, { 2000, 5000 }, { 5000, 10000 } };
    const float want[3] = { 2.0f, -10.0f, -18.0f };
    for (size_t b = 0; b < 3; ++b)
        profile.toneDb[b] = std::clamp(0.5f * (want[b] - db(energy(edges[b][0], edges[b][1]) / mid)), -6.0f, 6.0f);

    // Voice range: the low detector finds how deep the voice goes, the middle one how high it sits.
    const auto spread = [&](Range range) {
        std::vector<float> heard;
        for (const float m : trackPitch(mono, mono, numSamples, sampleRate, range))
            if (m > 0.0f) heard.push_back(440.0f * std::pow(2.0f, (m - 69.0f) / 12.0f));
        std::sort(heard.begin(), heard.end());
        return heard;
    };
    const auto deep = spread(Range::low), middle = spread(Range::mid);
    if (!deep.empty() && !middle.empty()) {
        const float lowest = deep[deep.size() / 20], typical = middle[middle.size() / 2];
        profile.range = lowest < 115.0f && typical < 250.0f ? Range::low : typical > 330.0f ? Range::high : Range::mid;
    }
    return profile;
}

} // namespace bimba
