#include "keydetect.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace bimba {
namespace {
constexpr double pi = 3.14159265358979323846;

void fft(std::vector<std::complex<float>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const auto step = std::polar(1.0, -2.0 * pi / static_cast<double>(len));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0);
            for (size_t k = 0; k < len / 2; ++k, w *= step) {
                const auto u = a[i + k], v = a[i + k + len / 2] * std::complex<float>(w);
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}
} // namespace

KeyResult analyseKey(const float* mono, size_t numSamples, double sampleRate) {
    KeyResult result;
    // Average down to about 11 kHz; only content below 1.2 kHz is used.
    const int down = std::max(1, static_cast<int>(sampleRate / 11025.0));
    const double sr = sampleRate / down;
    std::vector<float> x(numSamples / static_cast<size_t>(down));
    for (size_t i = 0; i < x.size(); ++i) {
        float sum = 0.0f;
        for (int k = 0; k < down; ++k) sum += mono[i * static_cast<size_t>(down) + static_cast<size_t>(k)];
        x[i] = std::isfinite(sum) ? sum / static_cast<float>(down) : 0.0f;
    }

    constexpr size_t size = 8192;
    struct Peak { float midi, weight, hz; size_t frame; };
    std::vector<Peak> peaks;
    std::vector<std::complex<float>> spec(size);
    std::vector<float> mag(size / 2);
    for (size_t start = 0; start + size <= x.size(); start += size / 4) {
        for (size_t i = 0; i < size; ++i)
            spec[i] = x[start + i] * static_cast<float>(0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(i) / size));
        fft(spec);
        float loudest = 0.0f;
        const auto lo = static_cast<size_t>(45.0 * size / sr), hi = std::min(size / 2 - 2, static_cast<size_t>(1200.0 * size / sr));
        for (size_t i = 0; i < size / 2; ++i) mag[i] = std::abs(spec[i]);
        for (size_t i = lo; i <= hi; ++i) loudest = std::max(loudest, mag[i]);
        if (loudest < 1.0f) continue;
        for (size_t i = std::max<size_t>(lo, 1); i <= hi; ++i) {
            if (mag[i] < 0.05f * loudest || mag[i] <= mag[i - 1] || mag[i] < mag[i + 1]) continue;
            const double a = std::log(mag[i - 1] + 1e-9f), b = std::log(mag[i] + 1e-9f), c = std::log(mag[i + 1] + 1e-9f);
            const double den = a - 2.0 * b + c, shift = den < 0 ? 0.5 * (a - c) / den : 0.0;
            const double hz = (static_cast<double>(i) + shift) * sr / size;
            peaks.push_back({ static_cast<float>(69.0 + 12.0 * std::log2(hz / 440.0)), std::sqrt(mag[i] / loudest), static_cast<float>(hz), start });
        }
    }
    if (peaks.size() < 20) return result;

    std::complex<double> z(0.0);
    double total = 0.0;
    for (const auto& p : peaks) {
        z += static_cast<double>(p.weight) * std::polar(1.0, 2.0 * pi * p.midi);
        total += p.weight;
    }
    if (std::abs(z) / total < 0.05) return result; // peaks sit on no common grid: not pitched
    const double offset = std::arg(z) / (2.0 * pi);
    result.tuningCents = static_cast<float>(offset * 100.0);

    double chroma[12] {};
    for (const auto& p : peaks) {
        const int note = static_cast<int>(std::lround(p.midi - offset));
        chroma[((note % 12) + 12) % 12] += p.weight;
    }

    // The strongest note under 200 Hz in each frame: in bass-heavy beats it tends to be the key's root.
    double bass[12] {};
    double bassTotal = 0.0;
    for (size_t i = 0; i < peaks.size();) {
        const size_t frame = peaks[i].frame;
        const Peak* strongest = nullptr;
        for (; i < peaks.size() && peaks[i].frame == frame; ++i)
            if (peaks[i].hz < 200.0f && (strongest == nullptr || peaks[i].weight > strongest->weight))
                strongest = &peaks[i];
        if (strongest != nullptr) {
            const int note = static_cast<int>(std::lround(strongest->midi - offset));
            bass[((note % 12) + 12) % 12] += strongest->weight;
            bassTotal += strongest->weight;
        }
    }

    // Krumhansl-Kessler key profiles.
    static constexpr double profiles[2][12] = {
        { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 },
        { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 }
    };
    struct Score { double r; int root; bool minor; };
    std::vector<Score> scores;
    double chromaMean = 0.0;
    for (const double c : chroma) chromaMean += c / 12.0;
    for (int mode = 0; mode < 2; ++mode) {
        double mean = 0.0;
        for (const double v : profiles[mode]) mean += v / 12.0;
        for (int root = 0; root < 12; ++root) {
            double xy = 0.0, xx = 0.0, yy = 0.0;
            for (int i = 0; i < 12; ++i) {
                const double a = chroma[(root + i) % 12] - chromaMean, b = profiles[mode][i] - mean;
                xy += a * b;
                xx += a * a;
                yy += b * b;
            }
            scores.push_back({ xy / std::sqrt(xx * yy + 1e-12) + 0.25 * bass[root] / (bassTotal + 1e-12), root, mode == 1 });
        }
    }
    std::sort(scores.begin(), scores.end(), [](const Score& a, const Score& b) { return a.r > b.r; });
    double sum = 0.0;
    for (const auto& s : scores) sum += std::exp(10.0 * s.r);
    for (size_t i = 0; i < result.top.size(); ++i)
        result.top[i] = { scores[i].root, scores[i].minor, static_cast<float>(std::exp(10.0 * scores[i].r) / sum) };
    result.valid = true;
    return result;
}

float analyseBpm(const float* mono, size_t numSamples, double sampleRate) {
    const int down = std::max(1, static_cast<int>(sampleRate / 11025.0));
    const double sr = sampleRate / down;
    constexpr size_t size = 1024, hop = 64;
    const size_t length = numSamples / static_cast<size_t>(down);
    if (length < static_cast<size_t>(4.0 * sr)) return 0.0f;

    // Onset strength: how much louder each bin got since the previous frame.
    std::vector<std::complex<float>> spec(size);
    std::vector<float> previous(size / 2, 0.0f), onset;
    for (size_t start = 0; start + size <= length; start += hop) {
        for (size_t i = 0; i < size; ++i) {
            float sum = 0.0f;
            for (int k = 0; k < down; ++k) sum += mono[(start + i) * static_cast<size_t>(down) + static_cast<size_t>(k)];
            if (!std::isfinite(sum)) sum = 0.0f;
            spec[i] = sum / static_cast<float>(down) * static_cast<float>(0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(i) / size));
        }
        fft(spec);
        float flux = 0.0f;
        for (size_t i = 1; i < size / 2; ++i) {
            const float level = std::log1p(10.0f * std::abs(spec[i]));
            flux += std::max(0.0f, level - previous[i]);
            previous[i] = level;
        }
        onset.push_back(flux);
    }
    onset[0] = 0.0f;

    // Keep only what stands above the last and next 0.2 s.
    const double rate = sr / hop;
    const int reach = static_cast<int>(0.2 * rate), count = static_cast<int>(onset.size());
    std::vector<double> running(onset.size() + 1, 0.0), pulse(onset.size(), 0.0);
    for (int i = 0; i < count; ++i) running[static_cast<size_t>(i) + 1] = running[static_cast<size_t>(i)] + onset[static_cast<size_t>(i)];
    double energy = 0.0;
    for (int i = 0; i < count; ++i) {
        const int lo = std::max(0, i - reach), hi = std::min(count, i + reach + 1);
        const double local = (running[static_cast<size_t>(hi)] - running[static_cast<size_t>(lo)]) / (hi - lo);
        pulse[static_cast<size_t>(i)] = std::max(0.0, onset[static_cast<size_t>(i)] - local);
        energy += pulse[static_cast<size_t>(i)] * pulse[static_cast<size_t>(i)];
    }
    if (energy <= 1e-9) return 0.0f;

    // Self-similarity at every lag up to 16 beats of the slowest tempo (or half the recording).
    const int maxLag = std::min(count / 2, static_cast<int>(16.0 * 60.0 / 70.0 * rate));
    std::vector<double> same(static_cast<size_t>(maxLag) + 2, 0.0);
    for (int lag = 1; lag <= maxLag; ++lag) {
        double sum = 0.0;
        for (int i = 0; i + lag < count; ++i) sum += pulse[static_cast<size_t>(i)] * pulse[static_cast<size_t>(i + lag)];
        same[static_cast<size_t>(lag)] = sum / (count - lag) / (energy / count);
    }

    // A tempo is right when the pattern repeats at every whole number of its beats.
    double best = 0.0, bestScore = 0.0, bestRaw = 0.0;
    for (double bpm = 70.0; bpm <= 200.0; bpm += 0.05) {
        const double beat = 60.0 / bpm * rate;
        double sum = 0.0;
        int used = 0;
        for (int k = 1; k <= 16 && k * beat < maxLag; ++k, ++used) {
            const double at = k * beat;
            const auto i = static_cast<size_t>(at);
            const double f = at - static_cast<double>(i), v = same[i] + f * (same[i + 1] - same[i]);
            sum += k % 4 == 0 ? 2.0 * v : v; // bars repeat more strongly than single beats
            if (k % 4 == 0) ++used;
        }
        if (used == 0) continue;
        const double raw = sum / used;
        const double octaves = std::log2(bpm / 145.0) / 0.6; // rap and trap sit around here
        const double score = raw * std::exp(-0.5 * octaves * octaves);
        if (score > bestScore) { bestScore = score; best = bpm; bestRaw = raw; }
    }
    if (bestRaw < 0.05) return 0.0f;
    // Produced beats are set in whole or half BPM.
    const double half = std::round(best * 2.0) / 2.0;
    return static_cast<float>(std::abs(half - best) <= 0.2 ? half : best);
}

} // namespace bimba
