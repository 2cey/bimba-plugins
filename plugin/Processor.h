#pragma once
#include "chain.h"
#include "engine.h"
#include "keydetect.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>

/** What the interface reads; written by the audio thread. */
struct Display {
    std::atomic<float> inPeak { 0.0f }, outPeak { 0.0f }, detected { 0.0f }, cents { 0.0f };
    std::atomic<int> note { -1 };
    std::atomic<bool> voiced { false }, sidechain { false };
};

class BimbaProcessor final : public juce::AudioProcessor, private juce::Timer {
public:
    enum class Learn { idle, listening, captured, ready };

    BimbaProcessor();
    ~BimbaProcessor() override = default;

    void prepareToPlay(double sampleRate, int maxBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer& m) override { run(b, m, false); }
    void processBlockBypassed(juce::AudioBuffer<float>& b, juce::MidiBuffer& m) override { run(b, m, true); }
    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Bimba-Tune"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter("bypass"); }

    static const juce::StringArray presetNames, keyNames, scaleNames;
    void loadPreset(int index);
    int presetIndex() const { return currentPreset; }
    void setParam(const juce::String& id, float value);
    float param(const juce::String& id) const { return apvts.getRawParameterValue(id)->load(); }
    void selectSlot(int slot); // A/B
    int slot() const { return currentSlot; }

    // Key finding. None of these change the key on their own.
    void startLearn();
    Learn learnState() const { return learn.load(); }
    float learnProgress() const { return learnLength > 0 ? static_cast<float>(learnPos.load()) / static_cast<float>(learnLength) : 0.0f; }
    void cancelLearn() { learn = Learn::idle; }
    const bimba::KeyResult& learnResult() const { return result; }
    bool analyseFile(const juce::File&);
    void applyKey(const bimba::KeyGuess&);

    // Voice learning: a few seconds of the dry input set the gate, level, tone correction and range.
    static constexpr double voiceSeconds = 10.0;
    void startVoiceLearn();
    void cancelVoiceLearn() { voiceState = Learn::idle; }
    Learn voiceLearnState() const { return voiceState.load(); }
    float voiceProgress() const { return voiceBuffer.empty() ? 0.0f : static_cast<float>(voicePos.load()) / static_cast<float>(voiceBuffer.size()); }
    const bimba::VoiceProfile& voiceProfile() const { return profile; }

    /** Message-thread upkeep: reports a latency change, analyses a finished LEARN. Runs on a timer. */
    void service();

    juce::UndoManager undo;
    juce::AudioProcessorValueTreeState apvts;
    Display display;

private:
    static constexpr int chunk = 512, delaySize = 1 << 16, delayMask = delaySize - 1;
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    void timerCallback() override { service(); }
    void run(juce::AudioBuffer<float>&, juce::MidiBuffer&, bool forceBypass);
    void handle(const juce::MidiMessage&);

    bimba::Engine engine;
    bimba::VocalChain chain;
    float bpm = 120.0f; // from the host, for the chain's delay

    std::vector<float> voiceBuffer;
    std::atomic<size_t> voicePos { 0 };
    std::atomic<Learn> voiceState { Learn::idle };
    bimba::VoiceProfile profile;
    double hostRate = 0.0;
    bimba::Range range = bimba::Range::mid;
    bimba::Mode mode = bimba::Mode::live;
    std::atomic<int> latencySamples { 0 };

    std::array<float, chunk> workL {}, workR {};
    std::vector<float> delay[2];
    int64_t clock = 0;
    juce::SmoothedValue<float> inGain, outGain, bypassMix;

    std::array<int, 128> held {}; // MIDI notes, newest last
    int numHeld = 0;

    std::vector<float> learnBuffer;
    size_t learnLength = 0;
    std::atomic<size_t> learnPos { 0 };
    std::atomic<Learn> learn { Learn::idle };
    int learnStep = 1, learnCount = 0;
    float learnSum = 0.0f;
    double learnRate = 0.0;
    bimba::KeyResult result;

    juce::ValueTree slots[2];
    int currentSlot = 0, currentPreset = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BimbaProcessor)
};
