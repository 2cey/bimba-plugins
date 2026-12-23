// Bimba-Key: finds a beat's key, tempo and tuning. Audio passes through untouched.
#pragma once
#include "Art.h"
#include "keydetect.h"
#include <atomic>

class KeyProcessor final : public juce::AudioProcessor, private juce::Timer {
public:
    enum class State { idle, listening, captured, ready, failed };
    // Measured on 67 labelled beats: the key is no better after 20 s than after 5, the tempo gains a little up to 8.
    static constexpr double listenSeconds = 8.0, peekSeconds = 5.0, leastSeconds = 4.0;

    KeyProcessor();
    void prepareToPlay(double sampleRate, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Bimba-Key"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    void listen();
    void stop(); // analyses what was heard, if it is long enough
    bool analyseFile(const juce::File&);
    void service(); // message thread: analyses a finished recording, and once on the way there
    bool hasResult() const { return now.load() == State::ready || (now.load() == State::listening && peeked); }
    State state() const { return now.load(); }
    double heardSeconds() const { return rate > 0 ? static_cast<double>(position.load()) / rate : 0.0; }

    // Message-thread results.
    bimba::KeyResult key;
    float bpm = 0.0f;

private:
    void timerCallback() override { service(); }
    void analyse(const float* mono, size_t length, double sampleRate);

    bool peeked = false; // message thread: key and bpm hold an early result of this recording

    std::vector<float> heard;
    std::atomic<size_t> position { 0 };
    std::atomic<State> now { State::idle };
    double rate = 0.0;
    int step = 1, count = 0;
    float sum = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeyProcessor)
};

class KeyEditor final : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer {
public:
    explicit KeyEditor(KeyProcessor&);
    ~KeyEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&, int, int) override;

    static constexpr int width = 672, height = 460, artHeight = 258;

private:
    void timerCallback() override;
    void open(const juce::File&);

    KeyProcessor& processor;
    NeonLook look;
    std::array<juce::Image, 6> plates;
    juce::TextButton listenButton { "LISTEN" }, openButton { "OPEN BEAT..." };
    std::unique_ptr<juce::FileChooser> chooser;
    float time = 0.0f;
};
