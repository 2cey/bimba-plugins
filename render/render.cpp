// Offline renderer using the plugin's DSP. Output is latency-compensated so it lines up with the input.
#include "../dsp/chain.h"
#include "../dsp/engine.h"
#include "../dsp/keydetect.h"
#include "wav.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--detect") {
        try {
            const Wav beat = readWav(argv[2]);
            std::vector<float> m(beat.left.size());
            for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (beat.left[i] + beat.right[i]);
            const auto r = bimba::analyseKey(m.data(), m.size(), beat.sampleRate);
            static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            for (const auto& k : r.top)
                std::printf("%s %s %.0f%%, ", names[k.root], k.minor ? "minor" : "major", 100.0f * k.confidence);
            std::printf("tuning %+.0f cents, %.2f BPM%s\n", r.tuningCents, bimba::analyseBpm(m.data(), m.size(), beat.sampleRate),
                        r.valid ? "" : " (no pitched content)");
            return 0;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s\n", e.what());
            return 1;
        }
    }
    if (argc < 3 || (argc - 3) % 2 != 0) {
        std::puts("usage: bimbarender in.wav out.wav [--key C] [--scale minor] [--mode live|quality] [--range low|mid|high]\n"
                  "       [--speed ms] [--amount 0..100] [--humanize 0..100] [--stabilizer 0..100] [--formant st] [--detune cents]\n"
                  "       [--wide 0..100] [--spread 0..100] [--harmony 3up|5up|3down|8down]\n"
                  "       [--chain 0..100]\n"
                  "   or: bimbarender --detect beat.wav");
        return 2;
    }
    try {
        std::map<std::string, std::string> opt { { "--key", "C" }, { "--scale", "minor" }, { "--mode", "live" }, { "--range", "mid" },
            { "--speed", "0" }, { "--amount", "100" }, { "--humanize", "0" }, { "--stabilizer", "18" }, { "--formant", "0" }, { "--detune", "0" }, { "--wide", "0" }, { "--spread", "60" }, { "--harmony", "none" },
            { "--chain", "0" } };
        for (int i = 3; i < argc; i += 2) {
            if (!opt.count(argv[i])) throw std::runtime_error(std::string("unknown option ") + argv[i]);
            opt[argv[i]] = argv[i + 1];
        }
        const std::map<std::string, int> keys { { "C", 0 }, { "C#", 1 }, { "D", 2 }, { "D#", 3 }, { "E", 4 }, { "F", 5 },
            { "F#", 6 }, { "G", 7 }, { "G#", 8 }, { "A", 9 }, { "A#", 10 }, { "B", 11 } };
        const std::map<std::string, bimba::Scale> scales { { "major", bimba::Scale::major }, { "minor", bimba::Scale::minor },
            { "harmonic", bimba::Scale::harmonicMinor }, { "minorpent", bimba::Scale::minorPentatonic },
            { "majorpent", bimba::Scale::majorPentatonic }, { "blues", bimba::Scale::blues }, { "chromatic", bimba::Scale::chromatic } };
        const std::map<std::string, bimba::Range> ranges { { "low", bimba::Range::low }, { "mid", bimba::Range::mid }, { "high", bimba::Range::high } };

        bimba::Params p;
        p.keyRoot = keys.at(opt["--key"]);
        p.scale = scales.at(opt["--scale"]);
        p.wide = std::stof(opt["--wide"]) / 100.0f;
        p.harmonySpread = std::stof(opt["--spread"]) / 100.0f;
        const std::map<std::string, int> harmonies { { "none", -1 }, { "3up", bimba::thirdUp }, { "5up", bimba::fifthUp },
            { "3down", bimba::thirdDown }, { "8down", bimba::octaveDown } };
        if (const int h = harmonies.at(opt["--harmony"]); h >= 0) p.harmonyOn[h] = true;
        p.speedMs = std::stof(opt["--speed"]);
        p.amount = std::stof(opt["--amount"]) / 100.0f;
        p.humanize = std::stof(opt["--humanize"]) / 100.0f;
        p.stabilizerCents = std::stof(opt["--stabilizer"]);
        p.formantSemitones = std::stof(opt["--formant"]);
        p.detuneCents = std::stof(opt["--detune"]);

        Wav wav = readWav(argv[1]);
        const size_t length = wav.left.size();
        bimba::ChainParams mix;
        mix.amount = std::stof(opt["--chain"]) / 100.0f;
        if (mix.amount > 0.0f) { // as after pressing LEARN VOICE on this take
            std::vector<float> m(length);
            for (size_t i = 0; i < length; ++i) m[i] = 0.5f * (wav.left[i] + wav.right[i]);
            const auto voice = bimba::learnVoice(m.data(), length, wav.sampleRate);
            if (voice.valid) {
                mix.gateDb = voice.gateDb;
                mix.voiceDb = voice.levelDb;
                mix.toneDb = voice.toneDb;
                std::printf("learned: level %.1f dB, gate %.1f dB, fixes %+.1f %+.1f %+.1f dB\n", voice.levelDb, voice.gateDb,
                            voice.toneDb[0], voice.toneDb[1], voice.toneDb[2]);
            }
        }
        bimba::Engine engine;
        engine.prepare(wav.sampleRate, ranges.at(opt["--range"]), opt["--mode"] == "quality" ? bimba::Mode::quality : bimba::Mode::live);
        const size_t latency = static_cast<size_t>(engine.latency());
        wav.left.resize(length + latency, 0.0f);
        wav.right.resize(length + latency, 0.0f);
        for (size_t i = 0; i < wav.left.size(); i += 512) {
            const int count = static_cast<int>(std::min<size_t>(512, wav.left.size() - i));
            engine.process(&wav.left[i], &wav.right[i], &wav.left[i], &wav.right[i], count, p);
        }
        wav.left.erase(wav.left.begin(), wav.left.begin() + static_cast<std::ptrdiff_t>(latency));
        wav.right.erase(wav.right.begin(), wav.right.begin() + static_cast<std::ptrdiff_t>(latency));
        bimba::VocalChain chain;
        chain.prepare(wav.sampleRate);
        chain.process(wav.left.data(), wav.right.data(), static_cast<int>(length), mix);
        writeWav(argv[2], wav);
        std::printf("%s: %zu samples at %d Hz, latency %.1f ms (compensated)\n", argv[2], length, wav.sampleRate,
                    1000.0 * static_cast<double>(latency) / wav.sampleRate);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
