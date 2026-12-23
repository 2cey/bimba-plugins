// Engine tests. Output pitch is measured by a separate autocorrelation estimator, not the engine's detector.
#include "../dsp/chain.h"
#include "../dsp/engine.h"
#include "../dsp/keydetect.h"
#include "../dsp/tone.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

using namespace bimba;
using Signal = std::vector<float>;
constexpr double pi = 3.14159265358979323846;
static int failures = 0;

static void check(bool ok, const char* name, const char* detail) {
    std::printf("[%s] %s: %s\n", ok ? "PASS" : "FAIL", name, detail);
    if (!ok) ++failures;
}
#define CHECK(cond, name, ...) do { char d[256]; std::snprintf(d, sizeof d, __VA_ARGS__); check(cond, name, d); } while (0)

static double midiHz(double midi) { return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0); }
static double hzMidi(double hz) { return 69.0 + 12.0 * std::log2(hz / 440.0); }

// Additive vowel: harmonics of f0(t) shaped by three formants.
static Signal voice(double sr, double seconds, const std::function<double(double)>& hz) {
    Signal x(static_cast<size_t>(sr * seconds));
    double phase = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double f = hz(static_cast<double>(i) / sr);
        phase += 2.0 * pi * f / sr;
        double v = 0.0;
        for (int k = 1; k * f < 5000.0; ++k) {
            const double h = k * f;
            double gain = 0.15;
            for (const auto [centre, width, level] : { std::tuple { 700.0, 130.0, 1.0 }, { 1200.0, 170.0, 0.6 }, { 2600.0, 250.0, 0.3 } })
                gain += level / (1.0 + std::pow((h - centre) / width, 2.0));
            v += gain / k * std::sin(k * phase);
        }
        x[i] = static_cast<float>(0.25 * v);
    }
    return x;
}

struct Run {
    Signal out;                                   // latency-compensated left channel
    std::vector<State> states;                    // one per block
    int latency = 0;
};

static Run run(const Signal& x, double sr, const Params& p, Range range = Range::mid, Mode mode = Mode::live, int block = 64) {
    Engine e;
    e.prepare(sr, range, mode);
    Run r;
    r.latency = e.latency();
    Signal in = x;
    in.resize(x.size() + static_cast<size_t>(r.latency), 0.0f);
    Signal l(in.size()), rr(in.size());
    for (size_t i = 0; i < in.size(); i += static_cast<size_t>(block)) {
        const int count = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), in.size() - i));
        e.process(&in[i], &in[i], &l[i], &rr[i], count, p);
        r.states.push_back(e.state());
    }
    r.out.assign(l.begin() + r.latency, l.end());
    return r;
}

// Frequency near `guess` from normalised autocorrelation over 30 ms centred on `at`.
static double measureHz(const Signal& x, double sr, size_t at, double guess) {
    const int window = static_cast<int>(sr * 0.030), lo = static_cast<int>(sr / guess * 0.93), hi = static_cast<int>(sr / guess * 1.07) + 1;
    if (at < static_cast<size_t>(window / 2 + hi) || at + static_cast<size_t>(window / 2 + hi + 2) >= x.size()) return 0.0;
    auto score = [&](int lag) {
        const size_t start = at - static_cast<size_t>((window + lag) / 2);
        double xy = 0, xx = 0, yy = 0;
        for (int i = 0; i < window; ++i) {
            const double a = x[start + static_cast<size_t>(i)], b = x[start + static_cast<size_t>(i + lag)];
            xy += a * b; xx += a * a; yy += b * b;
        }
        return xy / std::sqrt(xx * yy + 1e-20);
    };
    int best = lo;
    double bestScore = score(lo);
    for (int lag = lo + 1; lag <= hi; ++lag)
        if (const double s = score(lag); s > bestScore) { bestScore = s; best = lag; }
    if (best == lo || best == hi) return 0.0;
    const double a = score(best - 1), b = score(best + 1), den = a - 2.0 * bestScore + b;
    return sr / (best + (den < 0 ? 0.5 * (a - b) / den : 0.0));
}

static int nearestAllowed(double midi, uint16_t mask) {
    int best = -1;
    for (int k = static_cast<int>(midi) - 12; k <= static_cast<int>(midi) + 12; ++k)
        if ((mask >> (k % 12)) & 1)
            if (best < 0 || std::abs(midi - k) < std::abs(midi - best)) best = k;
    return best;
}

// Gliding voice: share of steady output frames within 5 cents of the right note.
static void gliding(double sr, Range range, Mode mode, double formant, const char* label) {
    Params p;
    const uint16_t mask = scaleMask(0, Scale::minor);
    p.formantSemitones = static_cast<float>(formant);
    const double lowNote = range == Range::low ? 45.0 : range == Range::mid ? 50.0 : 60.0;
    auto midi = [lowNote](double t) { return lowNote + 12.0 * (t / 8.0) + 0.25 * std::sin(2 * pi * 5.0 * t); };
    const Run r = run(voice(sr, 8.0, [&](double t) { return midiHz(midi(t)); }), sr, p, range, mode);

    int good = 0, total = 0;
    double worst = 0.0;
    for (double t = 0.2; t < 7.8; t += 0.005) {
        const int note = nearestAllowed(midi(t), mask);
        bool steady = true; // input stays clearly on this note for +-40 ms
        for (double d = -0.040; d <= 0.040; d += 0.005) {
            const double m = midi(t + d);
            if (nearestAllowed(m - 0.25, mask) != note || nearestAllowed(m + 0.25, mask) != note) steady = false;
        }
        if (!steady) continue;
        const double f = measureHz(r.out, sr, static_cast<size_t>(t * sr), midiHz(note));
        const double cents = f > 0 ? std::abs(hzMidi(f) - note) * 100.0 : 1000.0;
        ++total;
        if (cents <= 5.0) ++good; else worst = std::max(worst, cents);
    }
    const double share = total > 0 ? 100.0 * good / total : 0.0;
    CHECK(share >= 95.0, label, "%.1f%% of %d steady frames within 5 cents (worst miss %.0f)", share, total, worst);
}

static void vibrato(double sr) {
    Params p;
    p.keyRoot = 9;
    const Run r = run(voice(sr, 4.0, [](double t) { return midiHz(57.0 + 0.4 * std::sin(2 * pi * 5.5 * t)); }), sr, p);
    double lo = 1e9, hi = -1e9;
    for (double t = 0.3; t < 3.7; t += 0.005) {
        const double f = measureHz(r.out, sr, static_cast<size_t>(t * sr), 220.0);
        const double cents = f > 0 ? (hzMidi(f) - 57.0) * 100.0 : 1000.0;
        lo = std::min(lo, cents); hi = std::max(hi, cents);
    }
    CHECK(hi - lo < 5.0, "vibrato +-40 cents flattened", "output spans %.2f cents (%.2f to %.2f)", hi - lo, lo, hi);
}

static void noteChange(double sr) {
    Params p;
    p.keyRoot = 9;
    const Run r = run(voice(sr, 2.0, [](double t) { return midiHz(t < 1.0 ? 57.0 : 59.0); }), sr, p, Range::mid, Mode::live, 16);
    int64_t decided = 0;
    for (const auto& s : r.states)
        if (s.targetNote == 59) { decided = s.noteChangedAt; break; }
    double reached = -1.0;
    for (size_t at = static_cast<size_t>(decided) - static_cast<size_t>(0.02 * sr); at < r.out.size(); at += 16) {
        const double f = measureHz(r.out, sr, at, midiHz(59));
        if (f > 0 && std::abs(hzMidi(f) - 59.0) < 0.10) { reached = (static_cast<double>(at) - static_cast<double>(decided)) / sr * 1000.0; break; }
    }
    CHECK(decided > 0 && reached > -20.0 && reached <= 15.0, "note change", "new pitch %.1f ms after the engine picked it", reached);
}

static void octaves(double sr, Range range, double lowHz, double highHz, const char* label) {
    Engine e;
    e.prepare(sr, range);
    auto hz = [=](double t) { return lowHz * std::pow(highHz / lowHz, 0.5 - 0.5 * std::cos(2 * pi * t / 5.0)); };
    const Signal x = voice(sr, 10.0, hz);
    Params p;
    Signal l(64), r(64);
    int wrong = 0, total = 0;
    for (size_t i = 0; i + 64 <= x.size(); i += 64) {
        e.process(&x[i], &x[i], l.data(), r.data(), 64, p);
        const double t = (static_cast<double>(i + 64) - e.latency()) / sr;
        if (t < 0.1 || !e.state().voiced) continue;
        ++total;
        if (std::abs(e.state().detectedMidi - hzMidi(hz(t))) > 6.0) ++wrong;
    }
    const double share = total > 0 ? 100.0 * wrong / total : 100.0;
    CHECK(total > 5000 && share < 1.0, label, "%.2f%% octave errors over %d voiced blocks", share, total);
}

static Signal noise(size_t count, float level) {
    Signal x(count);
    uint32_t s = 12345;
    for (auto& v : x) {
        s = s * 1664525u + 1013904223u;
        v = level * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
    }
    return x;
}

static void latencyAndPassThrough(double sr) {
    const Signal x = noise(static_cast<size_t>(sr), 0.3f);
    for (const Range range : { Range::low, Range::mid, Range::high })
        for (const Mode mode : { Mode::live, Mode::quality }) {
            const Run r = run(x, sr, {}, range, mode);
            double worst = 0.0;
            for (size_t i = 0; i < x.size(); ++i) worst = std::max(worst, static_cast<double>(std::abs(r.out[i] - x[i])));
            const double ms = r.latency / sr * 1000.0;
            const double limit = mode == Mode::quality ? 80.01 : range == Range::low ? 20.0 : 12.0;
            CHECK(worst == 0.0 && ms <= limit, "latency + unvoiced pass-through", "range %d mode %d: %d samples (%.1f ms), max error %g",
                  static_cast<int>(range), static_cast<int>(mode), r.latency, ms, worst);
        }
}

static void blockSizes(double sr) {
    Signal x = voice(sr, 2.0, [](double t) { return 180.0 * std::pow(1.5, t / 2.0); });
    const Signal n = noise(x.size(), 0.2f);
    for (size_t i = x.size() / 3; i < x.size() / 2; ++i) x[i] = n[i]; // a consonant in the middle
    const Run a = run(x, sr, {}, Range::mid, Mode::live, 1);
    for (const int block : { 64, 511, 2048 }) {
        const Run b = run(x, sr, {}, Range::mid, Mode::live, block);
        double worst = 0.0;
        for (size_t i = 0; i < x.size(); ++i) worst = std::max(worst, static_cast<double>(std::abs(a.out[i] - b.out[i])));
        CHECK(worst == 0.0, "block size equivalence", "block %d vs 1: max difference %g", block, worst);
    }
}

static void robustness() {
    for (const double sr : { 44100.0, 192000.0 }) {
        const size_t count = static_cast<size_t>(sr);
        Signal dc(count, 0.8f), clipped = voice(sr, 1.0, [](double) { return 150.0; }), silence(count, 0.0f), bad(count, 0.1f);
        for (auto& v : clipped) v = std::clamp(v * 20.0f, -1.0f, 1.0f);
        bad[100] = std::nanf("");
        bad[200] = INFINITY;
        const std::pair<const char*, Signal> cases[] = { { "silence", silence }, { "noise", noise(count, 1.0f) }, { "dc", dc }, { "clipped", clipped }, { "nan/inf input", bad } };
        for (const auto& [name, x] : cases) {
            Params p;
            p.formantSemitones = 12.0f;
            const Run r = run(x, sr, p, Range::low, Mode::live, 4096);
            double peak = 0.0;
            bool finite = true;
            for (const float v : r.out) { finite = finite && std::isfinite(v); peak = std::max(peak, static_cast<double>(std::abs(v))); }
            CHECK(finite && peak < 2.0, "robustness", "%s at %.0f Hz: peak %.2f", name, sr, peak);
        }
    }
}

// Each harmony alone is (output with it) - (output without it).
static void harmonies(double sr, Scale scale, double sung, const char* label) {
    const Signal x = voice(sr, 2.0, [sung](double) { return midiHz(sung); });
    Params off;
    off.keyRoot = 9;
    off.scale = scale;
    const Run base = run(x, sr, off);
    const int leadNote = nearestAllowed(sung, scaleMask(9, scale));
    static constexpr const char* names[] = { "3rd up", "5th up", "3rd down", "octave down" };
    for (int h = 0; h < numHarmonies; ++h) {
        Params p = off;
        p.harmonyOn[h] = true;
        p.harmonyLevel[h] = 1.0f;
        p.harmonySpread = 0.0f;
        const Run r = run(x, sr, p);
        Signal only(r.out.size());
        for (size_t i = 0; i < only.size(); ++i) only[i] = r.out[i] - base.out[i];
        const int want = h == octaveDown ? leadNote - 12 : harmonyNote(leadNote, h == thirdUp ? 2 : h == fifthUp ? 4 : -2, 9, scale);
        const bool allowed = ((scaleMask(9, scale) >> (want % 12)) & 1) != 0;
        const double f = measureHz(only, sr, static_cast<size_t>(sr), midiHz(want));
        const double cents = f > 0 ? (hzMidi(f) - want) * 100.0 : 1000.0;
        CHECK(allowed && std::abs(cents) <= 5.0, label, "%s is note %d, %.2f cents off", names[h], want, cents);
    }
}

static void wide(double sr) {
    const Signal x = voice(sr, 3.0, [](double t) { return 200.0 + 8.0 * t; });
    auto monoDb = [&](float amount, double& difference) {
        Params p;
        p.wide = amount;
        Engine e;
        e.prepare(sr);
        Signal l(x.size()), r(x.size());
        e.process(x.data(), x.data(), l.data(), r.data(), static_cast<int>(x.size()), p);
        double power = 0, side = 0;
        for (size_t i = x.size() / 6; i < x.size(); ++i) {
            const double m = 0.5 * (l[i] + r[i]), s = 0.5 * (l[i] - r[i]);
            power += m * m;
            side += s * s;
        }
        difference = 10.0 * std::log10(side / power + 1e-12);
        return 10.0 * std::log10(power);
    };
    double sideOff = 0, sideHalf = 0, sideFull = 0;
    const double off = monoDb(0.0f, sideOff), half = monoDb(0.5f, sideHalf), full = monoDb(1.0f, sideFull);
    CHECK(sideOff < -100.0, "wide 0 is centre only", "side/mid %.0f dB", sideOff);
    CHECK(sideFull > sideHalf && sideHalf > -20.0, "wide adds stereo", "side/mid %.1f dB at 50%%, %.1f dB at 100%%", sideHalf, sideFull);
    CHECK(half > off - 1.0 && full > off - 1.0, "wide holds up in mono", "mono level %+.1f dB at 50%%, %+.1f dB at 100%%", half - off, full - off);
}

// Four-chord loop in a known key, detuned by a known amount.
static void keyFinding(double sr, int root, bool minor, double cents) {
    const int third = minor ? 3 : 4;
    const std::vector<int> chords[] = { { 0, third, 7 }, { 5, minor ? 8 : 9, 12 }, { 7, 11, 14 }, { 0, third, 7 } };
    Signal x(static_cast<size_t>(sr * 12.0));
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / sr;
        const auto& chord = chords[static_cast<size_t>(t / 3.0) % 4];
        double v = std::sin(2 * pi * midiHz(36 + root + chord[0] % 12 + cents / 100.0) * t);
        for (const int semi : chord)
            for (int k = 1; k <= 3; ++k)
                v += std::sin(2 * pi * k * midiHz(60 + root + semi + cents / 100.0) * t) / (3.0 * k);
        x[i] = static_cast<float>(0.15 * v);
    }
    const KeyResult r = analyseKey(x.data(), x.size(), sr);
    CHECK(r.valid && r.top[0].root == root && r.top[0].minor == minor && std::abs(r.tuningCents - cents) <= 4.0, "key detection",
          "want %d %s %+.0f c, got %d %s %+.1f c (%.0f%%)", root, minor ? "minor" : "major", cents, r.top[0].root,
          r.top[0].minor ? "minor" : "major", r.tuningCents, 100.0f * r.top[0].confidence);
    CHECK(!analyseKey(noise(x.size(), 0.3f).data(), x.size(), sr).valid, "key detection", "noise gives no key");
}

static void midiLock(double sr) {
    Params p;
    p.midiNote = 64;
    const Run r = run(voice(sr, 2.0, [](double) { return 220.0; }), sr, p);
    const double f = measureHz(r.out, sr, static_cast<size_t>(sr), midiHz(64));
    CHECK(f > 0 && std::abs(hzMidi(f) - 64) * 100 <= 5.0, "midi note locks the voice", "%.2f cents from E4", f > 0 ? (hzMidi(f) - 64) * 100 : 1000.0);
}

static void chainClean(double sr) {
    Signal x = voice(sr, 3.0, [](double) { return 220.0; });
    for (size_t i = 0; i < x.size(); ++i) x[i] *= 0.05f; // a quiet take
    x.resize(static_cast<size_t>(sr * 8.0), 0.0f);
    ChainParams p;
    p.amount = 1.0f;
    auto through = [&](const Signal& in, const ChainParams& params) {
        VocalChain chain;
        chain.prepare(sr);
        Signal l = in, r = in;
        for (size_t i = 0; i < in.size(); i += 512)
            chain.process(&l[i], &r[i], static_cast<int>(std::min<size_t>(512, in.size() - i)), params);
        return l;
    };
    auto rms = [sr](const Signal& s, double from, double to) {
        double sum = 0;
        for (auto i = static_cast<size_t>(from * sr); i < static_cast<size_t>(to * sr); ++i) sum += static_cast<double>(s[i]) * s[i];
        return 10 * std::log10(sum / ((to - from) * sr) + 1e-20);
    };
    const Signal out = through(x, p);
    double peak = 0;
    bool finite = true;
    for (const float v : out) {
        finite = finite && std::isfinite(v);
        peak = std::max(peak, std::abs(static_cast<double>(v)));
    }
    CHECK(finite && peak <= 0.9 && rms(out, 1.5, 3.0) > rms(x, 1.5, 3.0) + 8.0, "chain lifts a quiet voice under the limiter",
          "%.1f dB in, %.1f dB out, peak %.2f", rms(x, 1.5, 3.0), rms(out, 1.5, 3.0), peak);
    CHECK(rms(out, 7.0, 8.0) < -90.0, "chain echoes die away", "%.0f dB at 4 s after the voice stops", rms(out, 7.0, 8.0));

    Signal pure(static_cast<size_t>(sr * 3.0));
    for (size_t i = 0; i < pure.size(); ++i) pure[i] = static_cast<float>(0.2 * std::sin(2.0 * 3.14159265358979 * 220.0 * i / sr));
    ChainParams still = p;
    still.flange = still.delay = 0.0f;
    const Signal toned = through(pure, still);
    auto at = [&](double hz) { // level of one frequency over whole cycles of 220 Hz
        double re = 0, im = 0;
        for (auto i = static_cast<size_t>(sr * 2.0); i < static_cast<size_t>(sr * 2.5); ++i) {
            const double a = 2.0 * 3.14159265358979 * hz * i / sr;
            re += toned[i] * std::cos(a);
            im += toned[i] * std::sin(a);
        }
        return std::sqrt(re * re + im * im);
    };
    double overtones = 0;
    for (int h = 2; h <= 12; ++h) overtones += std::pow(at(220.0 * h), 2);
    CHECK(std::sqrt(overtones) / at(220.0) < 0.02, "chain does not distort", "%.1f%% harmonic distortion on a pure tone",
          100.0 * std::sqrt(overtones) / at(220.0));

    Signal hiss = noise(static_cast<size_t>(sr * 2.0), 0.0005f);
    p.gateDb = -50.0f;
    p.delay = 0.0f;
    CHECK(rms(through(hiss, p), 1.0, 2.0) < -90.0, "gate silences the background", "%.0f dB out", rms(through(hiss, p), 1.0, 2.0));
    p.amount = 0.0f;
    CHECK(through(x, p) == x, "chain at zero changes nothing", "bit exact");
}

static void learning(double sr) {
    Signal x = noise(static_cast<size_t>(sr * 6.0), 0.001f);
    const Signal sung = voice(sr, 2.0, [](double t) { return midiHz(43.0 + 3.0 * t); }); // G2 upwards: a deep voice
    for (size_t i = 0; i < sung.size(); ++i) x[static_cast<size_t>(sr) + i] += 0.3f * sung[i];
    const VoiceProfile v = learnVoice(x.data(), x.size(), sr);
    CHECK(v.valid && v.range == Range::low && v.gateDb > -65.0f && v.gateDb < v.levelDb - 19.0f, "learns a deep voice",
          "level %.1f dB, gate %.1f dB, range %d", v.levelDb, v.gateDb, static_cast<int>(v.range));
    const Signal quiet = noise(static_cast<size_t>(sr * 4.0), 0.001f);
    CHECK(!learnVoice(quiet.data(), quiet.size(), sr).valid, "learns nothing from background noise", "rejected");
}

// Kick on the beat, hat on the eighths, snare on 2 and 4.
static Signal drums(double sr, double seconds, double bpm) {
    Signal x(static_cast<size_t>(sr * seconds), 0.0f);
    const Signal hiss = noise(x.size(), 1.0f);
    const double eighth = 30.0 / bpm * sr;
    for (int hit = 0; hit * eighth < static_cast<double>(x.size()); ++hit) {
        const auto start = static_cast<size_t>(hit * eighth);
        const bool kick = hit % 8 == 0 || hit % 8 == 5, snare = hit % 4 == 2;
        for (size_t i = 0; i < static_cast<size_t>(0.15 * sr) && start + i < x.size(); ++i) {
            const double t = static_cast<double>(i) / sr;
            double v = 0.15 * std::exp(-t * 120) * hiss[start + i];
            if (kick) v += 0.7 * std::exp(-t * 18) * std::sin(2 * 3.14159265358979 * 55 * t);
            if (snare) v += 0.4 * std::exp(-t * 30) * hiss[start + i];
            x[start + i] += static_cast<float>(v);
        }
    }
    return x;
}

static void tempo() {
    for (const double bpm : { 92.0, 128.0, 144.0, 171.0 }) {
        const Signal x = drums(44100, 20.0, bpm);
        const double got = analyseBpm(x.data(), x.size(), 44100);
        const bool ok = std::abs(got - bpm) <= 0.5 || std::abs(got - 2 * bpm) <= 1.0; // under 100 may read double
        CHECK(ok, "tempo", "want %.0f, got %.2f BPM", bpm, got);
    }
    const Signal nothing(44100 * 10, 0.0f);
    CHECK(analyseBpm(nothing.data(), nothing.size(), 44100) == 0.0f, "tempo", "silence gives no tempo");
}

static void cpu() {
    const double sr = 48000.0;
    const Signal x = voice(sr, 10.0, [](double t) { return 150.0 + 30.0 * std::sin(t); });
    // Fastest of 7 runs: other programs can only make a run slower, never faster.
    auto cost = [&](const Params& p, Range range) {
        double best = 1e9;
        for (int i = 0; i < 7; ++i) {
            const auto start = std::chrono::steady_clock::now();
            run(x, sr, p, range, Mode::live, 128);
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        }
        return best / 10.0;
    };
    for (const Range range : { Range::low, Range::mid }) {
        const double lead = cost({}, range);
        CHECK(lead < 0.10, "cpu, lead voice only", "range %d: %.1f%% of one core at 48 kHz / 128", static_cast<int>(range), lead * 100.0);
        Params p;
        p.wide = 1.0f;
        p.harmonyOn[thirdUp] = p.harmonyOn[fifthUp] = true;
        const double full = cost(p, range);
        CHECK(full < 0.10, "cpu, wide + 2 harmonies", "range %d: %.1f%% of one core at 48 kHz / 128", static_cast<int>(range), full * 100.0);
    }
    ChainParams params;
    params.amount = 1.0f;
    VocalChain chain;
    chain.prepare(sr);
    double best = 1e9;
    for (int i = 0; i < 7; ++i) {
        Signal l = x, r = x;
        const auto start = std::chrono::steady_clock::now();
        for (size_t at = 0; at + 128 <= l.size(); at += 128) chain.process(&l[at], &r[at], 128, params);
        best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
    CHECK(best / 10.0 < 0.05, "cpu, vocal chain", "%.1f%% of one core at 48 kHz / 128", best * 10.0);
}

// Bimba-Tone: two sung notes with wide, off-centre vibrato come out as two dead-flat notes.
static void centring(double sr, uint16_t mask, int second, const char* label) {
    const Signal x = voice(sr, 3.0, [](double t) {
        return midiHz((t < 1.5 ? 57.25 : 59.75) + 0.45 * std::sin(2 * pi * 5.0 * t));
    });
    const auto notes = centreNotes(trackPitch(x.data(), x.data(), x.size(), sr, Range::mid), mask, sr);
    int changes = 0;
    for (size_t i = 1; i < notes.size(); ++i)
        if (notes[i] >= 0 && notes[i - 1] >= 0 && notes[i] != notes[i - 1]) ++changes;
    Signal l(x.size()), r(x.size());
    renderNotes(x.data(), x.data(), l.data(), r.data(), x.size(), sr, Range::mid, notes);
    double worst = 0.0;
    for (double t = 0.2; t < 2.8; t += 0.005) {
        if (std::abs(t - 1.5) < 0.1) continue;
        const int note = t < 1.5 ? 57 : second;
        const double f = measureHz(l, sr, static_cast<size_t>(t * sr), midiHz(note));
        worst = std::max(worst, f > 0 ? std::abs(hzMidi(f) - note) * 100.0 : 1000.0);
    }
    CHECK(changes == 1 && worst < 5.0, label, "%d note change(s), worst %.2f cents off", changes, worst);
}

int main() {
    centring(48000, scaleMask(9, Scale::minor), 60, "tone: flat on A then C");
    centring(48000, static_cast<uint16_t>(scaleMask(9, Scale::minor) & ~1u), 59, "tone: C removed, goes to B");
    gliding(48000, Range::mid, Mode::live, 0, "gliding voice, live mid 48k");
    gliding(48000, Range::mid, Mode::quality, 0, "gliding voice, quality mid 48k");
    gliding(44100, Range::low, Mode::live, 0, "gliding voice, live low 44.1k");
    gliding(96000, Range::high, Mode::live, 0, "gliding voice, live high 96k");
    gliding(192000, Range::mid, Mode::live, 0, "gliding voice, live mid 192k");
    gliding(48000, Range::mid, Mode::live, 5, "formant +5 keeps pitch");
    gliding(48000, Range::mid, Mode::live, -5, "formant -5 keeps pitch");
    vibrato(48000);
    noteChange(48000);
    octaves(48000, Range::mid, 110, 550, "octaves, mid");
    octaves(48000, Range::low, 75, 330, "octaves, low");
    latencyAndPassThrough(48000);
    blockSizes(48000);
    robustness();
    midiLock(48000);
    harmonies(48000, Scale::minor, 57.0, "harmony, A minor");
    harmonies(48000, Scale::minorPentatonic, 62.0, "harmony, A minor pentatonic");
    wide(48000);
    keyFinding(44100, 7, true, 0);
    keyFinding(48000, 3, false, 22);
    keyFinding(44100, 9, true, -31);
    chainClean(48000);
    learning(48000);
    tempo();
    cpu();
    std::printf("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
