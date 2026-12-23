// The animated half-size art at the top of Bimba-Key and Bimba-Tone.
#pragma once
#include "BinaryData.h"
#include "Layers.h"
#include "Look.h"
#include <array>

namespace art {
inline constexpr int width = 672, height = 258;
using Plates = std::array<juce::Image, 6>;

inline Plates load() {
    const std::pair<const char*, int> files[] = {
        { BinaryData::bg_png, BinaryData::bg_pngSize }, { BinaryData::man_png, BinaryData::man_pngSize },
        { BinaryData::left_png, BinaryData::left_pngSize }, { BinaryData::right_png, BinaryData::right_pngSize },
        { BinaryData::hand_png, BinaryData::hand_pngSize }, { BinaryData::title_png, BinaryData::title_pngSize }
    };
    Plates plates;
    for (size_t i = 0; i < plates.size(); ++i)
        plates[i] = juce::ImageCache::getFromMemory(files[i].first, files[i].second);
    return plates;
}

inline void paint(juce::Graphics& g, const Plates& plates, float time, const juce::String& title) {
    using namespace neon;
    const juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(0, 0, width, height);
    // The same art layers at half size, bobbing at different depths.
    const juce::Point<int> origin[] = { { 0, 0 }, { layers::manX, layers::manY }, { layers::leftX, layers::leftY },
                                        { layers::rightX, layers::rightY }, { layers::handX, layers::handY },
                                        { layers::titleX, layers::titleY } };
    const float depth[] = { -2.0f, 3.0f, 6.0f, 6.0f, 9.0f, 8.0f };
    for (size_t i = 0; i + 1 < plates.size(); ++i) { // the last plate is the Bimba-Tune title
        const float x = depth[i] * std::sin(time * 0.6f), y = i == 2 || i == 3
            ? 3.0f * std::sin(time * 2.6f + (i == 3 ? 3.14f : 0.0f)) + 3.0f : (i == 0 ? 0.0f : 5.0f);
        auto transform = juce::AffineTransform::translation(origin[i].toFloat()).translated(x, y);
        if (i == 0) transform = transform.scaled(1.02f, 1.02f, 672.0f, 258.0f);
        g.drawImageTransformed(plates[i], transform.scaled(0.5f));
    }
    // Its own name, outlined so it reads over the art.
    juce::GlyphArrangement letters;
    letters.addFittedText(bold(78.0f).italicised(), title, 0.0f, height - 96.0f + 3.0f * std::sin(time * 1.4f),
                          static_cast<float>(width), 90.0f, juce::Justification::centred, 1);
    juce::Path name;
    letters.createPath(name);
    g.setColour(panelColour);
    g.strokePath(name, juce::PathStrokeType(10.0f, juce::PathStrokeType::curved));
    g.setColour(pink);
    g.strokePath(name, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved));
    g.setColour(juce::Colours::white);
    g.fillPath(name);
}
} // namespace art
