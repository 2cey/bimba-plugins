// Minimal WAV I/O for the offline renderer: PCM 16/24/32 and float 32 in, float 32 out.
#pragma once
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

struct Wav {
    int sampleRate = 48000;
    std::vector<float> left, right; // mono files have right == left
};

inline Wav readWav(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
    auto u16 = [&](size_t p) { return static_cast<uint32_t>(d[p] | (d[p + 1] << 8)); };
    auto u32 = [&](size_t p) { return u16(p) | (u16(p + 2) << 16); };
    if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0)
        throw std::runtime_error("not a WAV file: " + path);

    uint32_t format = 0, channels = 0, bits = 0;
    Wav w;
    for (size_t p = 12; p + 8 <= d.size();) {
        const size_t size = std::min<size_t>(u32(p + 4), d.size() - p - 8), body = p + 8;
        if (std::memcmp(d.data() + p, "fmt ", 4) == 0 && size >= 16) {
            format = u16(body);
            channels = u16(body + 2);
            w.sampleRate = static_cast<int>(u32(body + 4));
            bits = u16(body + 14);
            if (format == 0xFFFE && size >= 26) format = u16(body + 24);
        } else if (std::memcmp(d.data() + p, "data", 4) == 0) {
            const bool isFloat = format == 3 && bits == 32;
            if (channels < 1 || !(isFloat || (format == 1 && (bits == 16 || bits == 24 || bits == 32))))
                throw std::runtime_error("unsupported WAV format: " + path);
            const size_t bytes = bits / 8, frame = bytes * channels, count = size / frame;
            auto sample = [&](size_t at) {
                if (isFloat) {
                    float v;
                    std::memcpy(&v, d.data() + at, 4);
                    return v;
                }
                uint32_t v = 0;
                for (size_t b = 0; b < bytes; ++b) v |= static_cast<uint32_t>(d[at + b]) << (8 * b + 32 - bits);
                return static_cast<float>(static_cast<int32_t>(v) / 2147483648.0);
            };
            for (size_t i = 0; i < count; ++i) {
                w.left.push_back(sample(body + i * frame));
                w.right.push_back(sample(body + i * frame + (channels > 1 ? bytes : 0)));
            }
        }
        p = body + size + (size & 1);
    }
    if (w.left.empty()) throw std::runtime_error("no audio in " + path);
    return w;
}

inline void writeWav(const std::string& path, const Wav& w) {
    std::ofstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + path);
    auto put = [&](uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) f.put(static_cast<char>((v >> (8 * i)) & 0xFF));
    };
    const auto data = static_cast<uint32_t>(w.left.size() * 8);
    f.write("RIFF", 4); put(36 + data, 4); f.write("WAVEfmt ", 8);
    put(16, 4); put(3, 2); put(2, 2); put(static_cast<uint32_t>(w.sampleRate), 4);
    put(static_cast<uint32_t>(w.sampleRate) * 8, 4); put(8, 2); put(32, 2);
    f.write("data", 4); put(data, 4);
    for (size_t i = 0; i < w.left.size(); ++i) {
        f.write(reinterpret_cast<const char*>(&w.left[i]), 4);
        f.write(reinterpret_cast<const char*>(&w.right[i]), 4);
    }
}
