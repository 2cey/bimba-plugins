// Host-style checks of Bimba-Tone. `tonetests --snapshot out.png [vocal]` renders the interface instead;
// `tonetests --render vocal out-folder key scale` tunes a file and prints where it went.
#include "TonePlugin.h"
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char* name) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

static void settle(const ToneProcessor& p) {
    for (int i = 0; i < 12000 && p.busy(); ++i) juce::Thread::sleep(10);
}

// A sung-like tone a quarter tone above A3, two seconds, mono 24-bit at 44.1 kHz.
static juce::File vocal() {
    const double sr = 44100.0;
    juce::AudioBuffer<float> a(1, static_cast<int>(sr * 2));
    double phase = 0.0;
    for (int i = 0; i < a.getNumSamples(); ++i) {
        phase += juce::MathConstants<double>::twoPi * 226.4 / sr;
        a.setSample(0, i, static_cast<float>(0.2 * (std::sin(phase) + 0.5 * std::sin(2 * phase) + 0.3 * std::sin(3 * phase))));
    }
    const auto file = juce::File::createTempFile(".wav");
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    juce::WavAudioFormat format;
    const auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions().withSampleRate(sr).withNumChannels(1).withBitsPerSample(24));
    if (writer != nullptr) writer->writeFromAudioSampleBuffer(a, 0, a.getNumSamples());
    return file;
}

static int heldNote(const ToneProcessor& p) {
    const auto t = p.tuned();
    return t != nullptr && !t->notes.empty() ? t->notes[t->notes.size() / 2] : -1;
}

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    const auto here = juce::File::getCurrentWorkingDirectory();
    ToneProcessor p;
    p.prepareToPlay(48000.0, 512);

    if (argc >= 6 && juce::String(argv[1]) == "--render") {
        p.exportFolder = here.getChildFile(argv[3]);
        p.setKey(ToneProcessor::keyNames.indexOf(argv[4]), ToneProcessor::scaleNames.indexOf(argv[5], true));
        const auto start = juce::Time::getMillisecondCounter();
        if (!p.load(here.getChildFile(juce::String::fromUTF8(argv[2])))) return 1;
        settle(p);
        const auto seconds = p.take()->audio.getNumSamples() / p.take()->rate;
        std::printf("%s\n%.1f s of audio in %.1f s\n", p.exportTake().getFullPathName().toRawUTF8(), seconds,
                    (juce::Time::getMillisecondCounter() - start) / 1000.0);
        return 0;
    }
    if (argc >= 3 && juce::String(argv[1]) == "--snapshot") {
        if (argc > 3) { p.load(here.getChildFile(argv[3])); settle(p); }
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

    juce::AudioBuffer<float> block(2, 512);
    juce::MidiBuffer midi;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 512; ++i) block.setSample(ch, i, 0.25f);
    p.processBlock(block, midi);
    check(block.getSample(0, 100) == 0.25f, "audio passes through when not previewing");

    const auto file = vocal();
    p.setKey(9, 1); // A minor
    check(p.load(file), "reads a vocal");
    settle(p);
    check(heldNote(p) == 57, "centres on A");

    p.toggleNote(9);
    settle(p);
    check(heldNote(p) == 59, "with A turned off, goes to B");
    for (int i = 0; i < 12; ++i)
        if ((p.notes() >> i) & 1) p.toggleNote(i);
    check(p.notes() != 0, "the last note cannot be turned off");
    p.setKey(9, 1);
    settle(p);

    p.play(true);
    block.clear();
    p.processBlock(block, midi);
    check(block.getMagnitude(0, 512) > 0.01f && p.playSeconds() > 0.01, "preview plays the tuned take");
    p.play(false);

    p.exportFolder = juce::File::createTempFile("tone");
    const auto first = p.exportTake();
    check(first.existsAsFile() && p.exportTake() == first, "exports once per render");
    p.toggleNote(9);
    settle(p);
    const auto second = p.exportTake();
    check(second.existsAsFile() && second != first && first.existsAsFile(), "a new render never overwrites an export");

    ToneProcessor exported;
    check(exported.load(first) && exported.take()->mono && exported.take()->rate == 44100.0
              && exported.take()->audio.getNumSamples() == p.take()->audio.getNumSamples(),
          "export keeps length, rate and channels");

    juce::MemoryBlock data;
    p.getStateInformation(data);
    ToneProcessor reopened;
    reopened.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    settle(reopened);
    check(reopened.notes() == p.notes() && heldNote(reopened) == 59, "project reopens with the same notes");
    check(!reopened.load(juce::File(__FILE__)) && reopened.take() != nullptr, "a file that is not audio changes nothing");

    p.exportFolder.deleteRecursively();
    file.deleteFile();
    std::printf("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
