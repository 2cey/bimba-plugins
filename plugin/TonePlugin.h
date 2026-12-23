// Bimba-Tone: drop a whole vocal in, pick the notes, drag the dead-centred result back to the playlist.
#pragma once
#include "Art.h"
#include "tone.h"
#include <atomic>

class ToneProcessor final : public juce::AudioProcessor {
public:
    struct Take {
        juce::AudioBuffer<float> audio; // always two channels
        double rate = 0.0;
        juce::File file;
        bool mono = false;
    };
    struct Tuned {
        std::shared_ptr<const Take> take;
        juce::AudioBuffer<float> audio;
        std::vector<float> pitch; // sung
        std::vector<int> notes;   // held
    };
    static constexpr double longestMinutes = 20.0;
    static const juce::StringArray keyNames, scaleNames;

    ToneProcessor();
    ~ToneProcessor() override;
    void prepareToPlay(double sampleRate, int) override { hostRate = sampleRate; }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Bimba-Tone"; }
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

    // Message thread only.
    bool load(const juce::File&);
    void setKey(int root, int scale); // resets the allowed notes to that scale
    void toggleNote(int pitchClass);  // the last allowed note cannot be turned off
    void setRange(bimba::Range);
    /** Writes the tuned take as a WAV and returns it; an empty File while rendering or if writing failed. */
    juce::File exportTake();

    int key() const { return root; }
    int scale() const { return shape; }
    uint16_t notes() const { return mask; }
    bimba::Range range() const { return voice; }
    bool busy() const { return finished.load() != wanted.load(); }
    std::shared_ptr<const Take> take() const;
    std::shared_ptr<const Tuned> tuned() const;
    juce::File exportFolder; // Documents\Bimba-Tone

    void play(bool on);
    bool isPlaying() const { return playing.load(); }
    void seek(double seconds) { position = seconds; }
    double playSeconds() const { return position.load(); }
    std::atomic<bool> original { false }; // preview the dry take

private:
    void render();

    juce::CriticalSection swap; // guards current and result
    std::shared_ptr<const Take> current;
    std::shared_ptr<const Tuned> result;

    int root = 0, shape = static_cast<int>(bimba::Scale::minor);
    uint16_t mask = bimba::scaleMask(0, bimba::Scale::minor);
    bimba::Range voice = bimba::Range::low;

    std::atomic<int> wanted { 0 }, finished { 0 };
    std::atomic<bool> playing { false };
    std::atomic<double> position { 0.0 };
    double hostRate = 48000.0;

    std::shared_ptr<const Tuned> exported; // what exportedFile holds
    juce::File exportedFile;

    juce::ThreadPool worker { 1 }; // last: stopped before anything it uses goes away

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ToneProcessor)
};

class ToneEditor final : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer {
public:
    explicit ToneEditor(ToneProcessor&);
    ~ToneEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&, int, int) override;

    static constexpr int width = art::width, height = 522;

private:
    // Drag it to the playlist; a plain click shows the file in Explorer.
    struct DragOut final : juce::TextButton {
        using juce::TextButton::TextButton;
        std::function<juce::File()> file;
        bool dragged = false;
        void mouseDown(const juce::MouseEvent& e) override { dragged = false; juce::TextButton::mouseDown(e); }
        void mouseDrag(const juce::MouseEvent&) override;
    };

    void timerCallback() override;
    void open(const juce::File&);
    void paintPitch(juce::Graphics&, juce::Rectangle<int>);
    static juce::Rectangle<int> pitchArea() { return { 16, 346, width - 32, 100 }; }

    ToneProcessor& processor;
    NeonLook look;
    art::Plates plates;
    juce::ComboBox keyBox, scaleBox, rangeBox;
    juce::TextButton openButton { "OPEN VOCAL..." }, playButton { "PLAY" }, originalButton { "HEAR ORIGINAL" };
    std::array<juce::TextButton, 12> noteButtons;
    DragOut dragButton { "DRAG TO PLAYLIST" };
    std::unique_ptr<juce::FileChooser> chooser;
    float time = 0.0f;
};
