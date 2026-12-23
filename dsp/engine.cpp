#include "engine.h"
#include <algorithm>
#include <cmath>

namespace bimba {
namespace {
constexpr double pi = 3.14159265358979323846;
}

uint16_t scaleMask(int root, Scale scale) {
    // Intervals above the root, bit 0 = root.
    static constexpr uint16_t shapes[] = {
        0b101010110101, // major
        0b010110101101, // natural minor
        0b100110101101, // harmonic minor
        0b010010101001, // minor pentatonic
        0b001010010101, // major pentatonic
        0b010011101001, // blues
        0b111111111111  // chromatic
    };
    const unsigned shape = shapes[static_cast<int>(scale)];
    const int r = ((root % 12) + 12) % 12;
    return static_cast<uint16_t>(((shape << r) | (shape >> (12 - r))) & 0x0FFF);
}

Scale parentScale(Scale scale) {
    switch (scale) {
        case Scale::majorPentatonic: return Scale::major;
        case Scale::minorPentatonic:
        case Scale::blues:
        case Scale::chromatic: return Scale::minor;
        default: return scale;
    }
}

int harmonyNote(int note, int steps, int root, Scale scale) {
    const uint16_t parent = scaleMask(root, parentScale(scale)), allowed = scaleMask(root, scale);
    auto in = [](uint16_t mask, int k) { return ((mask >> (((k % 12) + 12) % 12)) & 1) != 0; };
    const int direction = steps > 0 ? 1 : -1;
    int k = note;
    while (!in(parent, k)) --k; // a note outside the key counts from the degree below
    for (int left = std::abs(steps); left > 0;) {
        k += direction;
        if (in(parent, k)) --left;
    }
    while (!in(allowed, k)) k += direction;
    return k;
}

void Engine::Biquad::lowpass(double cutoff, double sampleRate) {
    const double w = 2.0 * pi * cutoff / sampleRate, alpha = std::sin(w) / (2.0 * 0.7071), c = std::cos(w);
    const double a0 = 1.0 + alpha;
    b0 = b2 = static_cast<float>((1.0 - c) / 2.0 / a0);
    b1 = static_cast<float>((1.0 - c) / a0);
    a1 = static_cast<float>(-2.0 * c / a0);
    a2 = static_cast<float>((1.0 - alpha) / a0);
    z1 = z2 = 0.0f;
}

void Engine::Biquad::peak(double centre, double q, double gainDb, double sampleRate) {
    const double w = 2.0 * pi * std::min(centre, 0.45 * sampleRate) / sampleRate, alpha = std::sin(w) / (2.0 * q);
    const double amp = std::pow(10.0, gainDb / 40.0), a0 = 1.0 + alpha / amp;
    b0 = static_cast<float>((1.0 + alpha * amp) / a0);
    b1 = a1 = static_cast<float>(-2.0 * std::cos(w) / a0);
    b2 = static_cast<float>((1.0 - alpha * amp) / a0);
    a2 = static_cast<float>((1.0 - alpha / amp) / a0);
    z1 = z2 = 0.0f;
}

void Engine::Biquad::highShelf(double cutoff, double gainDb, double sampleRate) {
    const double w = 2.0 * pi * std::min(cutoff, 0.45 * sampleRate) / sampleRate, c = std::cos(w);
    const double amp = std::pow(10.0, gainDb / 40.0), r = std::sin(w) * std::sqrt(2.0 * amp);
    const double a0 = (amp + 1) - (amp - 1) * c + r;
    b0 = static_cast<float>(amp * ((amp + 1) + (amp - 1) * c + r) / a0);
    b1 = static_cast<float>(-2.0 * amp * ((amp - 1) + (amp + 1) * c) / a0);
    b2 = static_cast<float>(amp * ((amp + 1) + (amp - 1) * c - r) / a0);
    a1 = static_cast<float>(2.0 * ((amp - 1) - (amp + 1) * c) / a0);
    a2 = static_cast<float>(((amp + 1) - (amp - 1) * c - r) / a0);
    z1 = z2 = 0.0f;
}

void Engine::Biquad::highpass(double cutoff, double sampleRate) {
    const double w = 2.0 * pi * cutoff / sampleRate, alpha = std::sin(w) / (2.0 * 0.7071), c = std::cos(w), a0 = 1.0 + alpha;
    b0 = b2 = static_cast<float>((1.0 + c) / 2.0 / a0);
    b1 = static_cast<float>(-(1.0 + c) / a0);
    a1 = static_cast<float>(-2.0 * c / a0);
    a2 = static_cast<float>((1.0 - alpha) / a0);
    z1 = z2 = 0.0f;
}

float Engine::Biquad::tick(float x) {
    const float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
}

void Engine::prepare(double sampleRate, Range range, Mode mode) {
    sr = sampleRate;
    for (auto* v : { &in[0], &in[1], &mono, &dec, &wet[0], &wet[1], &wetSum, &extra[0], &extra[1] })
        v->assign(ringSize, 0.0f);
    yin.assign(8192, 0.0f);
    // Room delays in milliseconds; the right side is a little longer, so the tail is wide.
    static constexpr double combMs[] = { 25.3, 26.9, 29.0, 30.7 }, diffuserMs[] = { 12.6, 10.0 };
    for (int ch = 0; ch < 2; ++ch) {
        for (int i = 0; i < 4; ++i)
            combs[ch][i].buffer.assign(static_cast<size_t>((combMs[i] + 0.7 * ch) * sampleRate / 1000.0), 0.0f);
        for (int i = 0; i < 2; ++i)
            diffusers[ch][i].buffer.assign(static_cast<size_t>((diffuserMs[i] + 0.4 * ch) * sampleRate / 1000.0), 0.0f);
    }
    frames.assign(frameCount, {});
    marks.assign(markCount, {});
    configure(range, mode);
}

void Engine::configure(Range range, Mode mode) {
    static constexpr double limits[3][2] = { { 70, 350 }, { 100, 600 }, { 160, 1000 } };
    const double fmin = limits[static_cast<int>(range)][0], fmax = limits[static_cast<int>(range)][1];
    decimation = std::max(1, static_cast<int>(sr / 22050.0));
    tauMin = std::max(2, static_cast<int>(sr / decimation / fmax));
    tauMax = static_cast<int>(std::ceil(sr / decimation / fmin));
    hop = std::max(1, static_cast<int>(std::lround(sr * 0.0025)));
    fadeSamples = std::max(1, static_cast<int>(std::lround(sr * 0.004)));
    quality = mode == Mode::quality;
    const int live = tauMax * decimation + static_cast<int>(std::lround(sr * 0.0005));
    latencySamples = quality ? static_cast<int>(std::lround(sr * 0.080)) : live;
    reset();
}

void Engine::reset() {
    for (auto* v : { &in[0], &in[1], &mono, &dec, &wet[0], &wet[1], &wetSum, &extra[0], &extra[1] })
        std::fill(v->begin(), v->end(), 0.0f);
    for (auto& f : antiAlias)
        f.lowpass(0.4 * sr / decimation, sr);
    // Fitted so a tuned dry take matches the median tone balance of the six reference vocals.
    for (int ch = 0; ch < 2; ++ch) {
        toneFilters[ch][0].highpass(217.0, sr);
        toneFilters[ch][1].highpass(217.0, sr);
        toneFilters[ch][2].peak(1749.0, 0.88, 10.1, sr);
        toneFilters[ch][3].peak(3267.0, 2.0, -12.0, sr);
        toneFilters[ch][4].highShelf(3665.0, 11.1, sr);
        for (auto* lines : { &combs[ch][0], &combs[ch][1], &combs[ch][2], &combs[ch][3], &diffusers[ch][0], &diffusers[ch][1] }) {
            std::fill(lines->buffer.begin(), lines->buffer.end(), 0.0f);
            lines->at = 0;
            lines->low = 0.0f;
        }
    }
    envelope = level = power = 0.0f;
    duck = 1.0f;

    n = numFrames = numMarks = 0;
    chainId = octavePending = 0;
    chainOpen = detVoiced = active = false;
    lastPeriod = wetGain = correction = 0.0f;
    synthPos = synthPeriod = grainHalf = heldSeconds = 0.0;
    current = {};
    std::fill(std::begin(extraPos), std::end(extraPos), 0.0);
}

// 4-point Hermite interpolation.
float Engine::read(const std::vector<float>& ring, double pos) const {
    const auto i = static_cast<int64_t>(std::floor(pos));
    const float f = static_cast<float>(pos - static_cast<double>(i));
    const float y0 = ring[(i - 1) & ringMask], y1 = ring[i & ringMask], y2 = ring[(i + 1) & ringMask], y3 = ring[(i + 2) & ringMask];
    const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * f + c2) * f + c1) * f + y1;
}

// YIN on the decimated signal, refined at full rate. The voicing limits lean towards tuning over passing through.
void Engine::analyse() {
    const int64_t m = n / decimation;          // newest decimated sample
    const int64_t c = m - tauMax;              // analysis center
    const int window = tauMax;
    Frame frame { c * decimation, 0.0f, false };

    double energy = 0.0;
    for (int i = -window / 2; i < window / 2; ++i) {
        const float v = dec[(c + i) & ringMask];
        energy += static_cast<double>(v) * v;
    }
    const bool loud = energy / std::max(1, window) > 2.5e-7; // about -66 dBFS: quiet takes still tune

    if (loud) {
        double running = 0.0;
        yin[0] = 1.0f;
        for (int tau = 1; tau <= tauMax; ++tau) {
            const int64_t start = c - (window + tau) / 2;
            float d = 0.0f;
            for (int i = 0; i < window; ++i) {
                const float diff = dec[(start + i) & ringMask] - dec[(start + i + tau) & ringMask];
                d += diff * diff;
            }
            running += d;
            yin[tau] = running > 0.0 ? static_cast<float>(d * tau / running) : 1.0f;
        }

        auto localMin = [this](int tau) {
            while (tau + 1 <= tauMax && yin[tau + 1] < yin[tau]) ++tau;
            return tau;
        };
        int best = -1;
        for (int tau = tauMin; tau <= tauMax; ++tau)
            if (yin[tau] < 0.15f) { best = localMin(tau); break; }
        if (best < 0) {
            best = tauMin;
            for (int tau = tauMin + 1; tau <= tauMax; ++tau)
                if (yin[tau] < yin[best]) best = tau;
        }

        // Octave protection: keep the previous period through short octave jumps.
        const float prevTau = lastPeriod / static_cast<float>(decimation);
        if (detVoiced && prevTau > 0.0f && std::abs(std::log2(static_cast<float>(best) / prevTau)) > 0.8f) {
            const int lo = std::max(tauMin, static_cast<int>(prevTau * 0.9f));
            const int hi = std::min(tauMax, static_cast<int>(prevTau * 1.1f) + 1);
            int near = lo;
            for (int tau = lo + 1; tau <= hi; ++tau)
                if (yin[tau] < yin[near]) near = tau;
            if (octavePending < 4 && yin[near] < 0.4f) {
                best = near;
                ++octavePending;
            }
        } else {
            octavePending = 0;
        }

        const float aperiodicity = yin[best];
        detVoiced = aperiodicity < (detVoiced ? 0.55f : 0.3f);

        if (detVoiced) {
            auto parabola = [](double a, double b, double cc) {
                const double den = a - 2.0 * b + cc;
                return den > 1e-12 ? std::clamp(0.5 * (a - cc) / den, -1.0, 1.0) : 0.0;
            };
            double coarse = best;
            if (best > 1 && best < tauMax)
                coarse += parabola(yin[best - 1], yin[best], yin[best + 1]);
            coarse *= decimation;

            const int mid = static_cast<int>(std::lround(coarse)), span = decimation + 1;
            const int len = 2 * mid;
            auto difference = [&](int tau) {
                const int64_t start = frame.center - (len + tau) / 2;
                float d = 0.0f;
                for (int i = 0; i < len; ++i) {
                    const float diff = mono[(start + i) & ringMask] - mono[(start + i + tau) & ringMask];
                    d += diff * diff;
                }
                return d;
            };
            int fine = mid;
            float fineD = difference(mid);
            for (int tau = std::max(2, mid - span); tau <= mid + span; ++tau) {
                const float d = difference(tau);
                if (d < fineD) { fineD = d; fine = tau; }
            }
            frame.period = static_cast<float>(fine + parabola(difference(fine - 1), fineD, difference(fine + 1)));
            frame.voiced = true;
            lastPeriod = frame.period;
        }
    } else {
        detVoiced = false;
        octavePending = 0;
    }

    frames[static_cast<size_t>(numFrames % frameCount)] = frame;
    ++numFrames;
}

bool Engine::voicedAt(int64_t time) const {
    const int64_t reach = static_cast<int64_t>(sr * 0.004);
    int yes = 0, total = 0;
    for (int64_t i = numFrames - 1; i >= 0 && i > numFrames - frameCount; --i) {
        const Frame& f = frameAt(i);
        if (f.center > time + reach) continue;
        if (f.center < time - reach && total > 0) break;
        ++total;
        yes += f.voiced ? 1 : 0;
        if (f.center < time - reach) break;
    }
    return total > 0 && yes * 2 >= total;
}

// Median detected period around a time; 0 if nothing voiced is near.
float Engine::periodAt(int64_t time) const {
    const int64_t reach = static_cast<int64_t>(sr * 0.006), wideReach = static_cast<int64_t>(sr * 0.040);
    float near[16], wide[64];
    int numNear = 0, numWide = 0;
    float latest = 0.0f;
    for (int64_t i = numFrames - 1; i >= 0 && i > numFrames - frameCount; --i) {
        const Frame& f = frameAt(i);
        if (f.center < time - wideReach) {
            if (latest == 0.0f && f.voiced) latest = f.period;
            break;
        }
        if (!f.voiced || f.center > time + wideReach) continue;
        if (numWide < 64) wide[numWide++] = f.period;
        if (std::abs(f.center - time) <= reach && numNear < 16) near[numNear++] = f.period;
        if (latest == 0.0f && f.center <= time + reach) latest = f.period;
    }
    auto median = [](float* v, int count) {
        std::nth_element(v, v + count / 2, v + count);
        return v[count / 2];
    };
    const float result = numNear > 0 ? median(near, numNear) : latest;
    // With lookahead, an isolated octave jump is replaced by its surroundings.
    if (quality && numWide > 4 && result > 0.0f) {
        const float context = median(wide, numWide);
        if (std::abs(std::log2(result / context)) > 0.8f) return context;
    }
    return result;
}

float Engine::sungPitch() const {
    const int64_t t = n - latencySamples;
    if (t < 0 || !voicedAt(t)) return 0.0f;
    const float period = periodAt(t);
    return period > 0.0f ? static_cast<float>(69.0 + 12.0 * std::log2(sr / period / 440.0)) : 0.0f;
}

void Engine::startChain(double around, float period) {
    const auto lo = static_cast<int64_t>(around - 0.5 * period), hi = static_cast<int64_t>(around + 0.5 * period);
    int64_t peak = lo;
    for (int64_t i = lo + 1; i <= hi; ++i)
        if (mono[i & ringMask] > mono[peak & ringMask]) peak = i;
    ++chainId;
    chainOpen = true;
    marks[static_cast<size_t>(numMarks % markCount)] = { static_cast<double>(peak), period, chainId };
    ++numMarks;
}

// Each new mark is the point one period on whose surroundings best match the previous mark's.
void Engine::extendMarks() {
    if (numFrames == 0) return;
    const Frame& newest = frameAt(numFrames - 1);

    for (int guard = 0; guard < 64; ++guard) {
        if (!chainOpen) {
            if (!newest.voiced) return;
            const double around = static_cast<double>(newest.center) - newest.period;
            if (around + newest.period >= static_cast<double>(n)) return;
            startChain(around, newest.period);
            continue;
        }
        const Mark last = markAt(numMarks - 1);
        const auto expected = static_cast<int64_t>(last.pos + last.period);
        if (!voicedAt(std::min(expected, newest.center))) { chainOpen = false; return; }
        float period = periodAt(std::min(expected, newest.center));
        if (period <= 0.0f) period = last.period;
        const double next = last.pos + period;
        if (next + 0.7 * period + 4 >= static_cast<double>(n)) return;

        const int half = static_cast<int>(0.5f * period), reach = std::max(1, static_cast<int>(0.15f * period));
        const auto ref = static_cast<int64_t>(std::llround(last.pos));
        const auto base = static_cast<int64_t>(std::llround(next));
        auto score = [&](int offset) {
            float xy = 0.0f, yy = 1e-9f;
            for (int i = -half; i <= half; i += 1) {
                const float a = mono[(ref + i) & ringMask], b = mono[(base + offset + i) & ringMask];
                xy += a * b;
                yy += b * b;
            }
            return xy / std::sqrt(yy);
        };
        const int step = decimation;
        int best = 0;
        float bestScore = score(0);
        for (int o = -reach; o <= reach; o += step) {
            const float s = score(o);
            if (s > bestScore) { bestScore = s; best = o; }
        }
        for (int o = best - step + 1, end = best + step; o < end; ++o) {
            const float s = score(o);
            if (s > bestScore) { bestScore = s; best = o; }
        }
        const float a = score(best - 1), b = score(best + 1), den = a - 2.0f * bestScore + b;
        const float frac = den < -1e-9f ? std::clamp(0.5f * (a - b) / den, -0.5f, 0.5f) : 0.0f;
        // ref was rounded, so carry the previous mark's fraction forward.
        const double pos = static_cast<double>(base + best) + frac + (last.pos - static_cast<double>(ref));
        marks[static_cast<size_t>(numMarks % markCount)] = { pos, period, chainId };
        ++numMarks;
    }
}

// Picks the note and output period for the synthesis mark at `time`.
bool Engine::decide(int64_t time, const Params& p) {
    if (!voicedAt(time)) return false;
    const float period = periodAt(time);
    if (period <= 0.0f) return false;

    const float midi = static_cast<float>(69.0 + 12.0 * std::log2(sr / period / 440.0)) - p.detuneCents / 100.0f;
    const uint16_t mask = scaleMask(p.keyRoot, p.scale);
    auto allowed = [mask](int note) { return ((mask >> (((note % 12) + 12) % 12)) & 1) != 0; };

    int note = current.targetNote;
    if (p.midiNote >= 0) {
        note = p.midiNote;
    } else {
        const int base = static_cast<int>(std::floor(midi));
        int candidate = -1;
        for (int k = base - 11; k <= base + 12; ++k)
            if (allowed(k) && (candidate < 0 || std::abs(midi - k) < std::abs(midi - candidate)))
                candidate = k;
        const float margin = 2.0f * p.stabilizerCents / 100.0f;
        if (note < 0 || !allowed(note) || std::abs(midi - note) - std::abs(midi - candidate) > margin)
            note = candidate;
    }
    if (note != current.targetNote) {
        current.targetNote = note;
        current.noteChangedAt = time;
        heldSeconds = 0.0;
    }

    const double dt = synthPeriod > 0.0 ? synthPeriod / sr : period / sr;
    heldSeconds += dt;
    const float want = static_cast<float>(note) - midi;
    const float alpha = p.speedMs <= 0.0f ? 1.0f : static_cast<float>(1.0 - std::exp(-dt / (p.speedMs / 1000.0 / 2.3)));
    correction += (want - correction) * alpha;
    const float drift = p.humanize * static_cast<float>(std::clamp((heldSeconds - 0.2) / 0.4, 0.0, 1.0));
    const float out = midi + correction * p.amount * (1.0f - drift);

    synthPeriod = sr / (440.0 * std::pow(2.0, (out - 69.0) / 12.0 + p.detuneCents / 1200.0));
    current.voiced = true;
    current.detectedMidi = midi;
    current.correctionCents = (out - midi) * 100.0f;
    return true;
}

// Nearest analysis mark to `time` whose grain is fully received, from the current voiced stretch.
const Engine::Mark* Engine::markNear(double time, double reach) const {
    if (numMarks == 0) return nullptr;
    const int chain = markAt(numMarks - 1).chain;
    const Mark* best = nullptr;
    for (int64_t i = numMarks - 1; i >= 0 && i > numMarks - markCount; --i) {
        const Mark& m = markAt(i);
        if (m.chain != chain) break;
        if (m.pos + m.period * reach + 3.0 > static_cast<double>(n)) continue;
        if (best != nullptr && std::abs(m.pos - time) >= std::abs(best->pos - time)) break;
        best = &m;
    }
    return best;
}

// Adds the lead grain for synthPos: one analysis period, windowed, read at the formant rate.
void Engine::placeGrain(int64_t emitted, const Params& p) {
    const double rate = std::pow(2.0, std::clamp(p.formantSemitones, -12.0f, 12.0f) / 12.0);
    const Mark* mark = markNear(synthPos, std::max(1.0, rate));
    if (mark == nullptr) return;

    const double half = mark->period;
    grainHalf = half;
    const auto first = std::max(emitted, static_cast<int64_t>(std::ceil(synthPos - half)));
    const auto last = static_cast<int64_t>(std::floor(synthPos + half));
    for (int64_t i = first; i <= last; ++i) {
        const double u = static_cast<double>(i) - synthPos;
        const float w = 0.5f + 0.5f * static_cast<float>(std::cos(pi * u / half));
        const double source = mark->pos + u * rate;
        for (int ch = 0; ch < 2; ++ch)
            wet[ch][i & ringMask] += w * read(in[ch], source);
        wetSum[i & ringMask] += w;
    }
}

// Harmony voices and Wide doubles: the same marks and pitch as the lead, at their own spacing.
void Engine::placeExtras(int64_t emitted, const Params& p) {
    static constexpr int steps[] = { 2, 4, -2, 0 };
    static constexpr float pans[] = { 1.0f, -1.0f, -0.6f, 0.0f };

    for (int v = 0; v < numExtras; ++v) {
        float semitones = 0.0f, cents = 0.0f, delayMs = 0.0f, formant = 0.0f, pan = 0.0f, level = 0.0f;
        if (v < numHarmonies) {
            if (p.harmonyOn[v] && current.targetNote >= 0) {
                const int note = current.targetNote;
                semitones = v == octaveDown ? -12.0f : static_cast<float>(harmonyNote(note, steps[v], p.keyRoot, p.scale) - note);
                pan = pans[v] * p.harmonySpread;
                level = p.harmonyLevel[v];
            }
        } else {
            const bool leftSide = v == numHarmonies;
            cents = leftSide ? -9.0f : 8.0f;
            delayMs = leftSide ? 13.0f : 21.0f;
            formant = leftSide ? -0.4f : 0.4f;
            pan = leftSide ? -0.9f : 0.9f;
            level = 0.7f * p.wide;
        }

        const double delay = delayMs * sr / 1000.0;
        double& pos = extraPos[v];
        if (level <= 0.0f) {
            pos = synthPos + delay;
            continue;
        }
        if (pos < static_cast<double>(emitted) || pos > synthPos + delay + 4.0 * synthPeriod)
            pos = std::max(static_cast<double>(emitted), synthPos + delay);

        const double period = synthPeriod / std::pow(2.0, semitones / 12.0 + cents / 1200.0);
        const double rate = std::pow(2.0, std::clamp(p.formantSemitones + formant, -12.0f, 12.0f) / 12.0);
        const double angle = (pan + 1.0) * pi / 4.0;
        const float gainL = level * static_cast<float>(std::sqrt(2.0) * std::cos(angle));
        const float gainR = level * static_cast<float>(std::sqrt(2.0) * std::sin(angle));

        for (int guard = 0; pos - grainHalf <= static_cast<double>(emitted + 1) && guard < 64; ++guard) {
            const Mark* mark = markNear(pos - delay, std::max(1.0, rate));
            if (mark == nullptr) break;
            const double half = mark->period;
            // Overlapping grains add up; scale by the average overlap to keep the level.
            const float overlap = static_cast<float>(std::min(1.0, period / half));
            const auto first = std::max(emitted, static_cast<int64_t>(std::ceil(pos - half)));
            const auto last = static_cast<int64_t>(std::floor(pos + half));
            for (int64_t i = first; i <= last; ++i) {
                const double u = static_cast<double>(i) - pos;
                const float w = overlap * (0.5f + 0.5f * static_cast<float>(std::cos(pi * u / half)));
                const float x = w * read(mono, mark->pos + u * rate);
                extra[0][i & ringMask] += gainL * x;
                extra[1][i & ringMask] += gainR * x;
            }
            pos += period;
        }
    }
}

// Tone, compression and room of the reference vocals, without distortion. Works at any input level: it compresses around
// the loudness of the voice it hears, not around a fixed threshold.
void Engine::shapeTone(float& left, float& right, float amount) {
    float x[2] { left, right };
    for (int ch = 0; ch < 2; ++ch) {
        for (auto& f : toneFilters[ch]) x[ch] = f.tick(x[ch]);
        x[ch] *= 1.08f;
    }

    const auto coefficient = [this](double seconds) { return static_cast<float>(1.0 - std::exp(-1.0 / (seconds * sr))); };
    const float now = 0.5f * (x[0] * x[0] + x[1] * x[1]);
    power += (now - power) * coefficient(now > power ? 0.004 : 0.05);
    envelope = std::sqrt(power);
    if (envelope > 0.2f * level) // pauses do not drag the reference level down
        level += (envelope - level) * coefficient(envelope > level ? 0.3 : 3.0);

    if (level > 1.0e-6f) {
        const float gain = std::clamp(std::pow(envelope / level + 1.0e-9f, -0.55f), 0.15f, 4.0f);
        // Peaks are turned down, not clipped: reshaping the wave is what sounds distorted.
        const float highest = gain * std::max(std::abs(x[0]), std::abs(x[1])), ceiling = 4.0f * level;
        duck += (1.0f - duck) * coefficient(0.1);
        if (highest * duck > ceiling) duck = ceiling / highest;
        for (float& v : x) v *= gain * duck;
    }

    const float send = 0.5f * (x[0] + x[1]);
    float* out[2] { &left, &right };
    for (int ch = 0; ch < 2; ++ch) {
        float tail = 0.0f;
        for (Line& line : combs[ch]) {
            const float y = line.buffer[line.at];
            line.low += (y - line.low) * 0.6f;
            line.buffer[line.at] = send + 0.82f * line.low;
            if (++line.at == line.buffer.size()) line.at = 0;
            tail += y;
        }
        tail *= 0.25f;
        for (Line& line : diffusers[ch]) {
            const float delayed = line.buffer[line.at], v = tail + 0.5f * delayed;
            line.buffer[line.at] = v;
            if (++line.at == line.buffer.size()) line.at = 0;
            tail = delayed - 0.5f * v;
        }
        *out[ch] += (x[ch] + 0.4f * tail - *out[ch]) * amount;
    }
}

void Engine::process(const float* inL, const float* inR, float* outL, float* outR, int numSamples, const Params& p) {
    for (int k = 0; k < numSamples; ++k, ++n) {
        float l = inL[k], r = inR[k];
        if (!std::isfinite(l)) l = 0.0f;
        if (!std::isfinite(r)) r = 0.0f;
        in[0][n & ringMask] = l;
        in[1][n & ringMask] = r;
        const float m = 0.5f * (l + r);
        mono[n & ringMask] = m;
        const float low = antiAlias[1].tick(antiAlias[0].tick(m));
        if (n % decimation == 0)
            dec[(n / decimation) & ringMask] = decimation > 1 ? low : m;
        if (n % hop == 0)
            analyse();
        extendMarks();

        const int64_t t = n - latencySamples; // output time, in input samples
        if (t < 0) {
            outL[k] = outR[k] = 0.0f;
            continue;
        }
        const bool voicedNow = voicedAt(t);

        if (!active && voicedNow && numMarks > 0) {
            const Mark& newest = markAt(numMarks - 1);
            if (static_cast<double>(t) - newest.pos < 3.0 * newest.period) {
                current.targetNote = -1;
                correction = 0.0f;
                synthPeriod = 0.0;
                if (decide(t, p)) {
                    // Start in phase with the input marks.
                    synthPos = newest.pos - std::floor((newest.pos - static_cast<double>(t)) / newest.period) * newest.period;
                    grainHalf = newest.period;
                    active = true;
                }
            }
        }
        for (int guard = 0; active && synthPos - grainHalf <= static_cast<double>(t + 1) && guard < 64; ++guard) {
            const auto at = std::max(t, static_cast<int64_t>(std::llround(synthPos)));
            if (!decide(at, p) && !voicedNow && wetGain <= 0.0f) {
                active = false;
                break;
            }
            placeGrain(t, p);
            synthPos += synthPeriod;
        }
        if (active)
            placeExtras(t, p);
        if (!voicedNow)
            current.voiced = false;

        const float sum = wetSum[t & ringMask];
        const float target = (active && voicedNow && sum > 0.25f) ? 1.0f : 0.0f;
        const float step = 1.0f / static_cast<float>(fadeSamples);
        wetGain += std::clamp(target - wetGain, -step, step);
        if (!voicedNow && wetGain <= 0.0f)
            active = false;

        const float norm = 1.0f / std::max(1.0f, sum);
        const float dryL = in[0][t & ringMask], dryR = in[1][t & ringMask];
        outL[k] = dryL + (wet[0][t & ringMask] * norm + extra[0][t & ringMask] - dryL) * wetGain;
        outR[k] = dryR + (wet[1][t & ringMask] * norm + extra[1][t & ringMask] - dryR) * wetGain;
        if (p.tone > 0.0f)
            shapeTone(outL[k], outR[k], std::min(p.tone, 1.0f));
        wet[0][t & ringMask] = wet[1][t & ringMask] = wetSum[t & ringMask] = 0.0f;
        extra[0][t & ringMask] = extra[1][t & ringMask] = 0.0f;
    }
}

} // namespace bimba
