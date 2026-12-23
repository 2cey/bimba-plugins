// Host-style checks of Bimba-Key. `keytests --snapshot out.png [beat]` renders the interface instead.
#include "KeyPlugin.h"
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char* name, const juce::String& detail = {}) {
    std::printf("[%s] %s %s\n", ok ? "PASS" : "FAIL", name, detail.toRawUTF8());
    if (!ok) ++failures;
}

// A minor chords over a kick at 140 BPM, one chord a bar.
static juce::AudioBuffer<float> beat(double sr, double seconds) {
    juce::AudioBuffer<float> a(2, static_cast<int>(sr * seconds));
    const int chords[][3] = { { 57, 60, 64 }, { 62, 65, 69 }, { 64, 67, 71 }, { 57, 60, 64 } };
    const double beatLength = 60.0 / 140.0;
    juce::Random random(3);
    for (int i = 0; i < a.getNumSamples(); ++i) {
        const double t = i / sr, since = std::fmod(t, beatLength);
        const auto& chord = chords[static_cast<int>(t / (4 * beatLength)) % 4];
        double v = std::sin(juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz(chord[0] - 24) * t);
        for (const int note : chord) v += std::sin(juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz(note) * t);
        v = 0.08 * v + 0.6 * std::exp(-since * 25) * std::sin(juce::MathConstants<double>::twoPi * 55 * since)
            + 0.1 * std::exp(-std::fmod(t, beatLength / 2) * 120) * (random.nextFloat() * 2 - 1);
        a.setSample(0, i, static_cast<float>(v));
        a.setSample(1, i, static_cast<float>(v));
    }
    return a;
}

static void describe(const KeyProcessor& p, const char* what) {
    const auto& k = p.key.top[0];
    check(p.state() == KeyProcessor::State::ready && p.key.valid && k.root == 9 && k.minor && std::abs(p.bpm - 140.0f) <= 0.5f
              && std::abs(p.key.tuningCents) <= 4.0f,
          what, "root " + juce::String(k.root) + (k.minor ? " minor, " : " major, ") + juce::String(p.bpm, 2) + " BPM, "
                    + juce::String(p.key.tuningCents, 1) + " cents");
}

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    const double sr = 48000.0;
    const auto audio = beat(sr, 24.0);

    KeyProcessor p;
    p.setRateAndBufferSizeDetails(sr, 512);
    p.prepareToPlay(sr, 512);

    if (argc >= 3 && juce::String(argv[1]) == "--read") { // says which beat files can be read
        for (int i = 2; i < argc; ++i) {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[i]));
            KeyProcessor one;
            std::printf("%s  %s\n", one.analyseFile(file) ? "read  " : "FAILED", file.getFileName().toRawUTF8());
        }
        return 0;
    }

    if (argc >= 3 && juce::String(argv[1]) == "--snapshot") {
        const auto here = juce::File::getCurrentWorkingDirectory();
        if (argc > 3) p.analyseFile(here.getChildFile(argv[3]));
        std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
        editor->addToDesktop(0);
        editor->setVisible(true);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(400);
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds(), true, 1.0f);
        const auto file = here.getChildFile(argv[2]);
        file.deleteFile();
        juce::FileOutputStream stream(file);
        return stream.openedOk() && juce::PNGImageFormat().writeImageToStream(image, stream) ? 0 : 1;
    }

    p.listen();
    bool untouched = true, early = false;
    double earlyAt = 0.0;
    bimba::KeyGuess earlyKey;
    juce::MidiBuffer midi;
    for (int start = 0; start + 512 <= audio.getNumSamples(); start += 512) {
        juce::AudioBuffer<float> block(2, 512);
        for (int ch = 0; ch < 2; ++ch) block.copyFrom(ch, 0, audio, ch, start, 512);
        p.processBlock(block, midi);
        p.service();
        if (!early && p.state() == KeyProcessor::State::listening && p.hasResult()) {
            early = true;
            earlyAt = p.heardSeconds();
            earlyKey = p.key.top[0];
        }
        for (int i = 0; i < 512; ++i) untouched = untouched && block.getSample(0, i) == audio.getSample(0, start + i);
    }
    check(untouched, "audio passes through untouched");
    check(early && earlyAt < 5.1 && earlyKey.root == 9 && earlyKey.minor, "shows the key after 5 seconds, while still listening");
    check(p.state() == KeyProcessor::State::ready && std::abs(p.heardSeconds() - 8.0) < 0.1, "finishes by itself after 8 seconds");
    describe(p, "finds key, tempo and tuning from the track");

    const auto file = juce::File::createTempFile(".wav");
    {
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat format;
        const auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions().withSampleRate(sr).withNumChannels(2).withBitsPerSample(24));
        if (writer != nullptr) writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples());
    }
    KeyProcessor dropped;
    check(dropped.analyseFile(file), "reads a dropped file");
    describe(dropped, "finds key, tempo and tuning from the file");
    file.deleteFile();

    juce::MemoryBlock data;
    dropped.getStateInformation(data);
    KeyProcessor reopened;
    reopened.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    describe(reopened, "keeps the result when the project reopens");

    // A synthetic MP3 with tags after the audio, as many downloaded beats have.
    KeyProcessor tagged;
    check(tagged.analyseFile(juce::File(__FILE__).getSiblingFile("tagged.mp3")) && tagged.state() == KeyProcessor::State::ready,
          "reads an MP3 whose guessed length runs past its end");

    p.listen();
    p.stop();
    check(p.state() == KeyProcessor::State::idle, "stopping too early analyses nothing");

    std::printf("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
