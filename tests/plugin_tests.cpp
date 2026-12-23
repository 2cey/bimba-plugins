// Host-style checks of the real AudioProcessor. `plugintests --snapshot out.png` renders the interface instead.
#include "Editor.h"
#include <cstdio>
#include <functional>

static int failures = 0;
static void check(bool ok, const char* name, const juce::String& detail = {}) {
    std::printf("[%s] %s %s\n", ok ? "PASS" : "FAIL", name, detail.toRawUTF8());
    if (!ok) ++failures;
}

using Audio = juce::AudioBuffer<float>;

static Audio vowel(double sr, double seconds, double hz) {
    Audio a(2, static_cast<int>(sr * seconds));
    double phase = 0.0;
    for (int i = 0; i < a.getNumSamples(); ++i) {
        phase += juce::MathConstants<double>::twoPi * hz / sr;
        double v = 0.0;
        for (int k = 1; k < 12; ++k) v += std::sin(k * phase) / k;
        a.setSample(0, i, static_cast<float>(0.2 * v));
        a.setSample(1, i, static_cast<float>(0.2 * v));
    }
    return a;
}

static Audio noise(int count) {
    Audio a(2, count);
    juce::Random random(42);
    for (int i = 0; i < count; ++i) {
        const float v = random.nextFloat() * 0.4f - 0.2f;
        a.setSample(0, i, v);
        a.setSample(1, i, v);
    }
    return a;
}

// Runs the processor over `in` in blocks; `before` may change parameters or add MIDI.
static Audio play(BimbaProcessor& p, const Audio& in, const std::function<int(int)>& blockAt,
                  const std::function<void(int, juce::MidiBuffer&)>& before = {}) {
    Audio out(2, in.getNumSamples());
    for (int start = 0, index = 0; start < in.getNumSamples(); ++index) {
        const int count = juce::jmin(blockAt(index), in.getNumSamples() - start);
        Audio block(p.getTotalNumInputChannels() > 2 ? p.getTotalNumInputChannels() : 2, count);
        block.clear();
        for (int ch = 0; ch < 2; ++ch) block.copyFrom(ch, 0, in, ch, start, count);
        juce::MidiBuffer midi;
        if (before) before(start, midi);
        p.processBlock(block, midi);
        for (int ch = 0; ch < 2; ++ch) out.copyFrom(ch, start, block, ch, 0, count);
        start += count;
    }
    return out;
}

static std::function<int(int)> fixed(int n) { return [n](int) { return n; }; }

static float maxDifference(const Audio& a, const Audio& b, int from = 0) {
    float worst = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = from; i < a.getNumSamples(); ++i)
            worst = juce::jmax(worst, std::abs(a.getSample(ch, i) - b.getSample(ch, i)));
    return worst;
}

static std::unique_ptr<BimbaProcessor> make(double sr, int block = 128) {
    auto p = std::make_unique<BimbaProcessor>();
    p->setRateAndBufferSizeDetails(sr, block);
    p->prepareToPlay(sr, block);
    return p;
}

// Fundamental near `guess`, by autocorrelation in the middle of the buffer.
static double pitch(const Audio& a, double sr, double guess) {
    const float* x = a.getReadPointer(0);
    const int window = static_cast<int>(sr * 0.04), at = a.getNumSamples() / 2;
    auto score = [&](int lag) {
        double xy = 0, xx = 0, yy = 0;
        for (int i = 0; i < window; ++i) {
            xy += x[at + i] * x[at + i + lag];
            xx += x[at + i] * x[at + i];
            yy += x[at + i + lag] * x[at + i + lag];
        }
        return xy / std::sqrt(xx * yy + 1e-20);
    };
    int best = static_cast<int>(sr / guess * 0.93);
    for (int lag = best; lag <= static_cast<int>(sr / guess * 1.07); ++lag)
        if (score(lag) > score(best)) best = lag;
    const double l = score(best - 1), m = score(best), r = score(best + 1);
    return sr / (best + 0.5 * (l - r) / (l - 2 * m + r));
}

static void latency() {
    for (const double sr : { 44100.0, 96000.0 })
        for (int range = 0; range < 3; ++range)
            for (int mode = 0; mode < 2; ++mode) {
                auto p = make(sr);
                p->setParam("range", static_cast<float>(range));
                p->setParam("mode", static_cast<float>(mode));
                p->setParam("tone", 0.0f); // the delay is found by exact copy of the noise, which Ref Sound recolours
                const Audio in = noise(24000);
                Audio silent(2, 128);
                silent.clear();
                juce::MidiBuffer midi;
                p->processBlock(silent, midi); // the switch happens while running
                p->service();
                const int reported = p->getLatencySamples();
                const Audio out = play(*p, in, fixed(128));
                int measured = -1;
                for (int lag = 0; lag < 9000 && measured < 0; ++lag)
                    if (std::abs(out.getSample(0, lag + 2000) - in.getSample(0, 2000)) < 1e-6f
                        && std::abs(out.getSample(0, lag + 2001) - in.getSample(0, 2001)) < 1e-6f)
                        measured = lag;
                check(std::abs(measured - reported) <= 1, "reported latency matches measured",
                      juce::String(sr) + " Hz range " + juce::String(range) + " mode " + juce::String(mode) + ": " + juce::String(reported) + " vs " + juce::String(measured));
            }
}

static void blocks() {
    const Audio in = vowel(48000, 1.5, 170);
    auto reference = make(48000);
    reference->setParam("wide", 50);
    reference->setParam("h3up_on", 1);
    const Audio a = play(*reference, in, fixed(128));
    juce::Random random(7);
    const std::function<int(int)> sizes[] = { fixed(1), fixed(511), fixed(4096), [&](int) { return 1 + random.nextInt(900); } };
    const char* names[] = { "1", "511", "4096 (above the announced 128)", "random" };
    for (int i = 0; i < 4; ++i) {
        auto p = make(48000);
        p->setParam("wide", 50);
        p->setParam("h3up_on", 1);
        const float worst = maxDifference(a, play(*p, in, sizes[i]));
        check(worst < 1e-6f, "same output for block size", juce::String(names[i]) + ": difference " + juce::String(worst));
    }
}

static void instancesAndOffline() {
    const Audio in = vowel(48000, 1.0, 170);
    auto alone = make(48000), first = make(48000), second = make(48000), offline = make(48000);
    const Audio expected = play(*alone, in, fixed(256));
    second->setParam("formant", 7);
    // Interleave two instances.
    Audio a(2, in.getNumSamples());
    for (int start = 0; start + 256 <= in.getNumSamples(); start += 256) {
        Audio x(2, 256), y(2, 256);
        for (int ch = 0; ch < 2; ++ch) {
            x.copyFrom(ch, 0, in, ch, start, 256);
            y.copyFrom(ch, 0, in, ch, start, 256);
        }
        juce::MidiBuffer midi;
        first->processBlock(x, midi);
        second->processBlock(y, midi);
        for (int ch = 0; ch < 2; ++ch) a.copyFrom(ch, start, x, ch, 0, 256);
    }
    float worst = 0.0f;
    for (int i = 0; i + 256 <= in.getNumSamples(); ++i) worst = juce::jmax(worst, std::abs(a.getSample(0, i) - expected.getSample(0, i)));
    check(worst == 0.0f, "instances do not affect each other", juce::String(worst));
    offline->setNonRealtime(true);
    const float diff = maxDifference(expected, play(*offline, in, fixed(1024)));
    check(diff < 1e-6f, "offline render matches playback", juce::String(diff));
}

static void bypass() {
    const Audio in = vowel(48000, 2.0, 172);
    auto p = make(48000);
    const Audio out = play(*p, in, fixed(64), [&](int start, juce::MidiBuffer&) {
        p->setParam("bypass", start >= 24000 && start < 60000 ? 1.0f : 0.0f);
    });
    const int lag = p->getLatencySamples();
    float error = 0.0f, step = 0.0f, inStep = 0.0f;
    for (int i = 30000; i < 58000; ++i) error = juce::jmax(error, std::abs(out.getSample(0, i) - in.getSample(0, i - lag)));
    for (int i = 4801; i < out.getNumSamples(); ++i) {
        step = juce::jmax(step, std::abs(out.getSample(0, i) - out.getSample(0, i - 1)));
        inStep = juce::jmax(inStep, std::abs(in.getSample(0, i) - in.getSample(0, i - 1)));
    }
    check(error < 1e-6f, "bypass is the input, delayed by the reported latency", juce::String(error));
    check(step < inStep * 2.0f, "bypass switches without clicks", juce::String(step) + " vs input " + juce::String(inStep));
}

static void state() {
    auto a = make(48000), b = make(48000);
    const std::pair<const char*, float> values[] = { { "key", 7 }, { "scale", 5 }, { "wide", 42 }, { "formant", -3.5f }, { "h8down_on", 1 }, { "range", 0 } };
    for (const auto& [id, v] : values) a->setParam(id, v);
    juce::MemoryBlock data;
    a->getStateInformation(data);
    b->setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    bool same = true;
    for (const auto& [id, v] : values) same = same && std::abs(b->param(id) - v) < 0.01f;
    check(same, "save and reopen restores settings");
    b->setStateInformation("garbage", 7);
    check(std::abs(b->param("wide") - 42) < 0.01f, "junk state is ignored");

    a->loadPreset(3);
    check(a->param("formant") == -5.0f && a->param("h8down_on") == 1.0f && a->param("key") == 7.0f, "preset sets the sound, keeps the key");
    a->selectSlot(1);
    a->setParam("wide", 90);
    a->selectSlot(0);
    const float inA = a->param("wide");
    a->selectSlot(1);
    check(inA != 90.0f && std::abs(a->param("wide") - 90) < 0.01f, "A/B keeps two settings");
}

static void midiAndRates() {
    for (const double sr : { 44100.0, 192000.0 }) {
        auto p = make(sr);
        const Audio in = vowel(sr, 1.2, 220);
        const Audio out = play(*p, in, fixed(300), [](int start, juce::MidiBuffer& midi) {
            if (start == 0) {
                midi.addEvent(juce::MidiMessage::noteOn(1, 52, 0.8f), 0);
                midi.addEvent(juce::MidiMessage::noteOn(1, 64, 0.8f), 100); // newest wins
            }
        });
        const double cents = 1200.0 * std::log2(pitch(out, sr, 329.63) / 329.63);
        check(std::abs(cents) < 5.0, "newest held MIDI note locks the voice", juce::String(sr) + " Hz: " + juce::String(cents, 2) + " cents from E4");
        p->prepareToPlay(96000, 128); // a rate change clears held notes and re-reports latency
        check(p->getLatencySamples() > 0, "survives a sample rate change", juce::String(p->getLatencySamples()) + " samples at 96 kHz");
    }
}

static void sidechainLearn() {
    BimbaProcessor p;
    auto layout = p.getBusesLayout();
    layout.inputBuses.getReference(0) = juce::AudioChannelSet::mono();
    layout.inputBuses.getReference(1) = juce::AudioChannelSet::stereo();
    check(p.setBusesLayout(layout), "mono voice plus stereo sidechain layout");
    p.prepareToPlay(48000, 512);
    p.startLearn();
    juce::MidiBuffer midi;
    const int chords[][3] = { { 57, 60, 64 }, { 62, 65, 69 }, { 64, 67, 71 }, { 57, 60, 64 } };
    for (int64_t start = 0; start < 48000 * 12; start += 512) {
        Audio block(3, 512);
        block.clear();
        const auto& chord = chords[(start / (48000 * 3)) % 4];
        for (int i = 0; i < 512; ++i) {
            const double t = static_cast<double>(start + i) / 48000.0;
            double v = std::sin(juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz(chord[0] - 24) * t);
            for (const int note : chord) v += std::sin(juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz(note) * t);
            block.setSample(1, i, static_cast<float>(0.15 * v));
            block.setSample(2, i, static_cast<float>(0.15 * v));
        }
        p.processBlock(block, midi);
    }
    check(p.learnState() == BimbaProcessor::Learn::captured, "LEARN records 12 s of sidechain");
    p.service();
    const auto r = p.learnResult();
    check(p.learnState() == BimbaProcessor::Learn::ready && r.valid && r.top[0].root == 9 && r.top[0].minor, "LEARN finds A minor",
          BimbaProcessor::keyNames[r.top[0].root] + (r.top[0].minor ? " minor" : " major"));
    check(p.param("key") == 0.0f, "LEARN never changes the key by itself");
}

static void voiceLearn() {
    BimbaProcessor p;
    p.prepareToPlay(48000, 512);
    p.startVoiceLearn();
    juce::MidiBuffer midi;
    juce::Random random(1);
    for (int64_t start = 0; start < 48000 * 10; start += 512) {
        Audio block(2, 512);
        for (int i = 0; i < 512; ++i) {
            const double t = static_cast<double>(start + i) / 48000.0;
            double v = 0.001 * (random.nextDouble() - 0.5);
            if (std::fmod(t, 2.0) < 1.2) // phrases with pauses
                for (int harmonic = 1; harmonic <= 8; ++harmonic) v += 0.05 / harmonic * std::sin(juce::MathConstants<double>::twoPi * 100.0 * harmonic * t);
            block.setSample(0, i, static_cast<float>(v));
            block.setSample(1, i, static_cast<float>(v));
        }
        p.processBlock(block, midi);
    }
    check(p.voiceLearnState() == BimbaProcessor::Learn::captured, "LEARN VOICE records 10 s of input");
    p.service();
    check(p.voiceProfile().valid && p.param("gate") != -60.0f && p.param("voice_db") != -18.0f && p.param("range") == 0.0f,
          "LEARN VOICE sets the gate, level and range",
          "gate " + juce::String(p.param("gate"), 1) + " dB, level " + juce::String(p.param("voice_db"), 1) + " dB");
}

static bool snapshot(const juce::File& file, int width, int argHold) {
    auto p = make(48000);
    std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
    editor->setSize(width, juce::roundToInt(width * 756.0 / 1344.0));
    editor->addToDesktop(0);
    editor->setVisible(true);
    // Sing a note through it so the live display has something to show.
    play(*p, vowel(48000, 1.0, 147), fixed(128));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(argHold);
    const auto image = editor->createComponentSnapshot(editor->getLocalBounds(), true, 1.0f);
    file.deleteFile();
    juce::FileOutputStream stream(file);
    return stream.openedOk() && juce::PNGImageFormat().writeImageToStream(image, stream);
}

// Writes the saved state for a chain preset, and reports its peak level on a real recording.
static bool maxState(const juce::File& out, const juce::File& wav, float outGainDb) {
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(wav));
    if (reader == nullptr) return false;
    Audio in(2, static_cast<int>(reader->lengthInSamples));
    reader->read(&in, 0, in.getNumSamples(), 0, true, true);
    for (const bool maxed : { false, true }) {
        auto p = make(reader->sampleRate);
        p->setParam("range", 0); // Low voice
        if (maxed) {
            p->setParam("wide", 100);
            p->setParam("spread", 100);
            for (const char* id : { "h3up", "h5up", "h3down", "h8down" }) {
                p->setParam(juce::String(id) + "_on", 1);
                p->setParam(juce::String(id) + "_level", 100);
            }
            p->setParam("out_gain", outGainDb);
        }
        p->prepareToPlay(reader->sampleRate, 512);
        const Audio result = play(*p, in, fixed(512));
        std::printf("%s peak %.2f dBFS, rms %.2f dBFS\n", maxed ? "maxed:" : "lead only:",
                    juce::Decibels::gainToDecibels(result.getMagnitude(0, result.getNumSamples())),
                    juce::Decibels::gainToDecibels(result.getRMSLevel(0, 0, result.getNumSamples())));
        if (maxed) {
            juce::MemoryBlock data;
            p->getStateInformation(data);
            return out.replaceWithData(data.getData(), data.getSize());
        }
    }
    return false;
}

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc >= 5 && juce::String(argv[1]) == "--max-state") {
        const auto here = juce::File::getCurrentWorkingDirectory();
        return maxState(here.getChildFile(argv[2]), here.getChildFile(argv[3]), juce::String(argv[4]).getFloatValue()) ? 0 : 1;
    }
    if (argc >= 3 && juce::String(argv[1]) == "--snapshot")
        return snapshot(juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]), argc > 3 ? juce::String(argv[3]).getIntValue() : 1344, argc > 4 ? juce::String(argv[4]).getIntValue() : 400) ? 0 : 1;
    latency();
    blocks();
    instancesAndOffline();
    bypass();
    state();
    midiAndRates();
    sidechainLearn();
    voiceLearn();
    std::printf("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
