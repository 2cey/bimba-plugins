#pragma once
#include "Look.h"
#include "Processor.h"

/** Everything, laid out at the mockup's 1344 x 756; the editor scales it. */
class BimbaPanel final : public juce::Component {
public:
    explicit BimbaPanel(BimbaProcessor&);
    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void tick();
    void showKeyGuesses();
    void say(const juce::String& message);

    static constexpr int width = 1344, height = 756, artHeight = 516;

private:
    struct Knob {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> link;
    };
    void addKnob(Knob&, const juce::String& id, const juce::String& title, juce::Rectangle<int>);
    void paintArt(juce::Graphics&);
    void paintDial(juce::Graphics&);
    void paintKeyboard(juce::Graphics&);
    void paintMeters(juce::Graphics&);
    void paintBadges(juce::Graphics&);
    void keyMenu();

    BimbaProcessor& processor;
    std::array<juce::Image, 6> plates; // background, then the characters from back to front
    juce::Point<float> look; // smoothed viewpoint, -1..1 each way

    std::array<Knob, 18> knobs;
    std::array<juce::TextButton, 4> harmonyButtons;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>, 4> harmonyLinks;
    juce::ComboBox presetBox, scaleBox, rangeBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> scaleLink, rangeLink;
    juce::TextButton previous { "<" }, next { ">" }, learnButton { "LEARN KEY" }, voiceButton { "LEARN VOICE" }, modeButton, undoButton { "UNDO" }, redoButton { "REDO" },
        aButton { "A" }, bButton { "B" }, bypassButton { "BYPASS" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassLink;
    juce::Label latencyLabel, statusLabel;

    float time = 0.0f, inMeter = 0.0f, outMeter = 0.0f, energy = 0.0f;
    int statusTicks = 0;
};

class BimbaEditor final : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer {
public:
    explicit BimbaEditor(BimbaProcessor&);
    ~BimbaEditor() override;
    void resized() override;
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&, int, int) override;

private:
    void timerCallback() override;
    BimbaProcessor& processor;
    NeonLook look;
    BimbaPanel panel;
};
