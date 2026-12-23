// Shared look of the Bimba plugins.
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

namespace neon {
inline const juce::Colour pink { 0xffff2fb3 }, hotWhite { 0xffffd6f2 }, purple { 0xff8a3ffc }, panelColour { 0xff15101e },
    wellColour { 0xff211a2e }, dimText { 0xffb9a9cf };

inline juce::Font bold(float size) { return juce::Font(juce::FontOptions(size, juce::Font::bold)); }

inline void glow(juce::Graphics& g, juce::Point<float> at, float radius, juce::Colour colour, float alpha) {
    g.setGradientFill(juce::ColourGradient(colour.withAlpha(alpha), at, colour.withAlpha(0.0f), at.translated(radius, 0.0f), true));
    g.fillEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(at));
}
} // namespace neon

struct NeonLook final : juce::LookAndFeel_V4 {
    NeonLook();
    void drawRotarySlider(juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    juce::Font getTextButtonFont(juce::TextButton&, int) override;
};

inline NeonLook::NeonLook() {
    using namespace neon;
    setColour(juce::Slider::textBoxTextColourId, hotWhite);
    setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour(juce::Slider::textBoxBackgroundColourId, wellColour);
    setColour(juce::Label::textColourId, dimText);
    setColour(juce::ComboBox::backgroundColourId, wellColour);
    setColour(juce::ComboBox::outlineColourId, purple.withAlpha(0.6f));
    setColour(juce::ComboBox::textColourId, hotWhite);
    setColour(juce::ComboBox::arrowColourId, pink);
    setColour(juce::TextButton::textColourOffId, dimText);
    setColour(juce::TextButton::textColourOnId, juce::Colours::white);
    setColour(juce::PopupMenu::backgroundColourId, panelColour);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, pink.withAlpha(0.8f));
}

inline void NeonLook::drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float position, float start, float end, juce::Slider& slider) {
    using namespace neon;
    const auto area = juce::Rectangle<int>(x, y, w, h).toFloat().reduced(3.0f);
    const float radius = juce::jmin(area.getWidth(), area.getHeight()) * 0.5f, angle = start + position * (end - start);
    const auto centre = area.getCentre();
    const float line = juce::jmax(3.0f, radius * 0.13f);

    juce::Path track, value;
    track.addCentredArc(centre.x, centre.y, radius - line, radius - line, 0.0f, start, end, true);
    g.setColour(purple.withAlpha(0.28f));
    g.strokePath(track, juce::PathStrokeType(line, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Bipolar knobs light from the middle.
    const bool bipolar = slider.getMinimum() < 0.0;
    value.addCentredArc(centre.x, centre.y, radius - line, radius - line, 0.0f, bipolar ? (start + end) * 0.5f : start, angle, true);
    g.setColour(pink.withAlpha(0.3f));
    g.strokePath(value, juce::PathStrokeType(line * 2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(pink);
    g.strokePath(value, juce::PathStrokeType(line, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float cap = radius - line * 2.3f;
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff3a2f4d), centre.x, centre.y - cap, juce::Colour(0xff0d0a13), centre.x, centre.y + cap, false));
    g.fillEllipse(juce::Rectangle<float>(cap * 2.0f, cap * 2.0f).withCentre(centre));
    const auto dot = centre.getPointOnCircumference(cap * 0.68f, angle);
    glow(g, dot, cap * 0.35f, pink, 0.8f);
    g.setColour(hotWhite);
    g.fillEllipse(juce::Rectangle<float>(cap * 0.2f, cap * 0.2f).withCentre(dot));
}

inline void NeonLook::drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour&, bool over, bool down) {
    using namespace neon;
    const auto area = button.getLocalBounds().toFloat().reduced(1.0f);
    const bool on = button.getToggleState();
    g.setColour(on ? pink.withAlpha(0.85f) : down ? purple.withAlpha(0.5f) : wellColour);
    g.fillRoundedRectangle(area, 5.0f);
    g.setColour(on || over ? pink : purple.withAlpha(0.6f));
    g.drawRoundedRectangle(area, 5.0f, 1.3f);
}

inline juce::Font NeonLook::getTextButtonFont(juce::TextButton&, int height) { return neon::bold(juce::jmin(14.0f, static_cast<float>(height) * 0.55f)); }

