// Second-order filter. Designing keeps the state, so a setting can change while audio runs.
#pragma once
#include <algorithm>
#include <cmath>

namespace bimba {

struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

    void clear() { z1 = z2 = 0.0f; }

    void lowpass(double cutoff, double sampleRate, double q = 0.7071) {
        const double w = angle(cutoff, sampleRate), alpha = std::sin(w) / (2.0 * q), c = std::cos(w);
        set((1.0 - c) / 2.0, 1.0 - c, (1.0 - c) / 2.0, 1.0 + alpha, -2.0 * c, 1.0 - alpha);
    }
    void highpass(double cutoff, double sampleRate, double q = 0.7071) {
        const double w = angle(cutoff, sampleRate), alpha = std::sin(w) / (2.0 * q), c = std::cos(w);
        set((1.0 + c) / 2.0, -(1.0 + c), (1.0 + c) / 2.0, 1.0 + alpha, -2.0 * c, 1.0 - alpha);
    }
    void peak(double centre, double q, double gainDb, double sampleRate) {
        const double w = angle(centre, sampleRate), alpha = std::sin(w) / (2.0 * q), c = std::cos(w);
        const double amp = std::pow(10.0, gainDb / 40.0);
        set(1.0 + alpha * amp, -2.0 * c, 1.0 - alpha * amp, 1.0 + alpha / amp, -2.0 * c, 1.0 - alpha / amp);
    }
    void highShelf(double cutoff, double gainDb, double sampleRate) {
        const double w = angle(cutoff, sampleRate), c = std::cos(w);
        const double amp = std::pow(10.0, gainDb / 40.0), r = std::sin(w) * std::sqrt(2.0 * amp);
        set(amp * ((amp + 1) + (amp - 1) * c + r), -2.0 * amp * ((amp - 1) + (amp + 1) * c), amp * ((amp + 1) + (amp - 1) * c - r),
            (amp + 1) - (amp - 1) * c + r, 2.0 * ((amp - 1) - (amp + 1) * c), (amp + 1) - (amp - 1) * c - r);
    }
    float tick(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

private:
    static double angle(double hz, double sampleRate) {
        return 2.0 * 3.14159265358979323846 * std::min(hz, 0.45 * sampleRate) / sampleRate;
    }
    void set(double n0, double n1, double n2, double d0, double d1, double d2) {
        b0 = static_cast<float>(n0 / d0);
        b1 = static_cast<float>(n1 / d0);
        b2 = static_cast<float>(n2 / d0);
        a1 = static_cast<float>(d1 / d0);
        a2 = static_cast<float>(d2 / d0);
    }
};

} // namespace bimba
