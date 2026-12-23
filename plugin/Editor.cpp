#include "Editor.h"
#include "BinaryData.h"
#include "Layers.h"

using neon::bold;
using neon::glow;
using neon::pink;
using neon::hotWhite;
using neon::purple;
using neon::panelColour;
using neon::wellColour;
using neon::dimText;

namespace {

juce::String noteName(int midi) {
    return BimbaProcessor::keyNames[((midi % 12) + 12) % 12] + juce::String(midi / 12 - 1);
}


juce::Path musicNote(float size) {
    juce::Path p;
    p.addEllipse(0.0f, size * 0.72f, size * 0.38f, size * 0.28f);
    p.addRectangle(size * 0.31f, 0.0f, size * 0.07f, size * 0.86f);
    p.addTriangle(size * 0.38f, 0.0f, size * 0.72f, size * 0.34f, size * 0.38f, size * 0.22f);
    return p;
}

} // namespace

BimbaPanel::BimbaPanel(BimbaProcessor& p) : processor(p) {
    const std::pair<const char*, int> files[] = {
        { BinaryData::bg_png, BinaryData::bg_pngSize }, { BinaryData::man_png, BinaryData::man_pngSize },
        { BinaryData::left_png, BinaryData::left_pngSize }, { BinaryData::right_png, BinaryData::right_pngSize },
        { BinaryData::hand_png, BinaryData::hand_pngSize }, { BinaryData::title_png, BinaryData::title_pngSize }
    };
    for (size_t i = 0; i < plates.size(); ++i)
        plates[i] = juce::ImageCache::getFromMemory(files[i].first, files[i].second);
    auto& state = processor.apvts;

    addKnob(knobs[0], "speed", "SPEED", { 22, 558, 112, 134 });
    addKnob(knobs[1], "formant", "FORMANT", { 138, 558, 112, 134 });
    addKnob(knobs[2], "amount", "AMOUNT", { 256, 572, 56, 102 });
    addKnob(knobs[3], "stabilizer", "STABILIZER", { 312, 572, 62, 102 });
    addKnob(knobs[4], "detune", "DETUNE", { 374, 572, 56, 102 });
    addKnob(knobs[5], "in_gain", "INPUT", { 430, 572, 56, 102 });
    addKnob(knobs[6], "out_gain", "OUTPUT", { 486, 572, 56, 102 });
    addKnob(knobs[7], "wide", "WIDE", { 784, 558, 112, 134 });
    addKnob(knobs[8], "humanize", "HUMANIZE", { 900, 558, 112, 134 });
    const char* harmonyIds[] = { "h3up", "h5up", "h3down", "h8down" };
    const char* harmonyTitles[] = { "3RD UP", "5TH UP", "3RD DN", "OCT DN" };
    for (size_t i = 0; i < 4; ++i) {
        const int x = 1020 + static_cast<int>(i) * 63;
        auto& button = harmonyButtons[i];
        button.setButtonText(harmonyTitles[i]);
        button.setClickingTogglesState(true);
        button.setBounds(x + 2, 576, 59, 24);
        button.onClick = [this] { processor.undo.beginNewTransaction(); };
        addAndMakeVisible(button);
        harmonyLinks[i] = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state, juce::String(harmonyIds[i]) + "_on", button);
        addKnob(knobs[9 + i], juce::String(harmonyIds[i]) + "_level", {}, { x + 3, 604, 57, 74 });
    }
    addKnob(knobs[13], "spread", "SPREAD", { 1274, 590, 60, 90 });
    addKnob(knobs[14], "tone", "VOCAL CHAIN", { 1212, 394, 118, 104 });
    addKnob(knobs[15], "gate", "GATE", { 14, 434, 74, 76 });
    addKnob(knobs[16], "flange", "FLANGER", { 91, 434, 74, 76 });
    addKnob(knobs[17], "delay", "DELAY", { 168, 434, 74, 76 });

    presetBox.addItemList(BimbaProcessor::presetNames, 1);
    presetBox.setSelectedItemIndex(processor.presetIndex(), juce::dontSendNotification);
    presetBox.onChange = [this] { processor.loadPreset(presetBox.getSelectedItemIndex()); };
    scaleBox.addItemList(BimbaProcessor::scaleNames, 1);
    rangeBox.addItemList({ "Low voice", "Mid voice", "High voice" }, 1);
    scaleLink = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(state, "scale", scaleBox);
    rangeLink = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(state, "range", rangeBox);
    bypassButton.setClickingTogglesState(true);
    bypassLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state, "bypass", bypassButton);

    auto step = [this](int by) {
        const int count = BimbaProcessor::presetNames.size();
        presetBox.setSelectedItemIndex((presetBox.getSelectedItemIndex() + by + count) % count);
    };
    previous.onClick = [step] { step(-1); };
    next.onClick = [step] { step(1); };
    learnButton.onClick = [this] {
        if (processor.learnState() == BimbaProcessor::Learn::listening) {
            processor.cancelLearn();
        } else if (!processor.display.sidechain) {
            say("Route the beat to the sidechain, or drop its WAV/MP3 here");
        } else {
            processor.startLearn();
            say("Play the beat for 12 seconds");
        }
    };
    voiceButton.onClick = [this] {
        if (processor.voiceLearnState() == BimbaProcessor::Learn::listening) {
            processor.cancelVoiceLearn();
        } else {
            processor.startVoiceLearn();
            say("Sing or rap for 10 seconds, with pauses");
        }
    };
    modeButton.onClick = [this] {
        processor.undo.beginNewTransaction();
        processor.setParam("mode", processor.param("mode") > 0.5f ? 0.0f : 1.0f);
    };
    undoButton.onClick = [this] { processor.undo.undo(); };
    redoButton.onClick = [this] { processor.undo.redo(); };
    aButton.onClick = [this] { processor.selectSlot(0); };
    bButton.onClick = [this] { processor.selectSlot(1); };

    const std::pair<juce::Component*, juce::Rectangle<int>> places[] = {
        { &previous, { 14, 523, 26, 28 } }, { &presetBox, { 44, 523, 176, 28 } }, { &next, { 224, 523, 26, 28 } },
        { &learnButton, { 262, 523, 118, 28 } }, { &scaleBox, { 390, 523, 150, 28 } }, { &rangeBox, { 550, 523, 112, 28 } },
        { &modeButton, { 672, 523, 92, 28 } }, { &latencyLabel, { 768, 523, 150, 28 } }, { &undoButton, { 930, 523, 58, 28 } },
        { &redoButton, { 992, 523, 58, 28 } }, { &aButton, { 1066, 523, 34, 28 } }, { &bButton, { 1104, 523, 34, 28 } },
        { &bypassButton, { 1230, 523, 100, 28 } }, { &statusLabel, { 1020, 682, 312, 24 } },
        { &voiceButton, { 14, 408, 228, 24 } }
    };
    for (const auto& [component, bounds] : places) {
        component->setBounds(bounds);
        addAndMakeVisible(component);
    }
    setSize(width, height);
    tick();
}

void BimbaPanel::addKnob(Knob& knob, const juce::String& id, const juce::String& title, juce::Rectangle<int> area) {
    knob.label.setText(title, juce::dontSendNotification);
    knob.label.setJustificationType(juce::Justification::centred);
    knob.label.setFont(bold(area.getWidth() > 100 ? 17.0f : 11.0f));
    knob.label.setMinimumHorizontalScale(0.7f);
    knob.label.setBorderSize({});
    knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, juce::jmin(area.getWidth(), 76), 18);
    knob.slider.setTitle(title.isEmpty() ? processor.apvts.getParameter(id)->getName(40) : title);
    // Ctrl-drag for fine control.
    knob.slider.setVelocityModeParameters(0.35, 1, 0.0, true, juce::ModifierKeys::ctrlModifier);
    knob.slider.onDragStart = [this] { processor.undo.beginNewTransaction(); };
    const int labelHeight = title.isEmpty() ? 0 : 18;
    knob.label.setBounds(area.withHeight(labelHeight));
    knob.slider.setBounds(area.withTrimmedTop(labelHeight));
    addAndMakeVisible(knob.label);
    addAndMakeVisible(knob.slider);
    knob.link = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, id, knob.slider);
    const auto* parameter = processor.apvts.getParameter(id);
    knob.slider.setDoubleClickReturnValue(true, parameter->convertFrom0to1(parameter->getDefaultValue()));
    // Set after the attachment, which installs its own formatting.
    const int decimals = id == "formant" || id.endsWith("gain") ? 1 : 0;
    const auto unit = parameter->getLabel();
    knob.slider.textFromValueFunction = [decimals, unit, gate = id == "gate"](double value) {
        if (gate && value <= -79.5) return juce::String("OFF");
        const auto number = decimals > 0 ? juce::String(value, decimals) : juce::String(juce::roundToInt(value));
        return unit == "%" ? number + unit : number + " " + unit;
    };
    knob.slider.updateText();
}

void BimbaPanel::say(const juce::String& message) {
    statusLabel.setText(message, juce::dontSendNotification);
    statusTicks = 150;
}

void BimbaPanel::tick() {
    time += 1.0f / 30.0f;
    auto& d = processor.display;
    inMeter = juce::jmax(d.inPeak.exchange(0.0f), inMeter * 0.82f);
    outMeter = juce::jmax(d.outPeak.exchange(0.0f), outMeter * 0.82f);
    energy += (juce::jlimit(0.0f, 1.0f, outMeter * 2.5f) - energy) * 0.3f;

    // The view follows the mouse; left alone it sways, so the depth still reads.
    juce::Point<float> target(std::sin(time * 0.55f), 0.6f * std::sin(time * 0.41f));
    if (isMouseOver(true)) {
        const auto mouse = getMouseXYRelative().toFloat();
        target = { juce::jlimit(-1.0f, 1.0f, mouse.x / (width * 0.5f) - 1.0f),
                   juce::jlimit(-1.0f, 1.0f, mouse.y / (artHeight * 0.5f) - 1.0f) };
    }
    look += (target - look) * 0.08f;

    const bool quality = processor.param("mode") > 0.5f;
    modeButton.setButtonText(quality ? "QUALITY" : "LIVE");
    modeButton.setToggleState(!quality, juce::dontSendNotification);
    const double sr = processor.getSampleRate();
    latencyLabel.setText("Latency " + (sr > 0 ? juce::String(processor.getLatencySamples() * 1000.0 / sr, 1) + " ms" : juce::String("--")),
                         juce::dontSendNotification);
    aButton.setToggleState(processor.slot() == 0, juce::dontSendNotification);
    bButton.setToggleState(processor.slot() == 1, juce::dontSendNotification);
    undoButton.setEnabled(processor.undo.canUndo());
    redoButton.setEnabled(processor.undo.canRedo());

    const auto learn = processor.learnState();
    learnButton.setToggleState(learn == BimbaProcessor::Learn::listening, juce::dontSendNotification);
    learnButton.setButtonText(learn == BimbaProcessor::Learn::listening
                                  ? "LISTENING " + juce::String(juce::roundToInt(processor.learnProgress() * 100.0f)) + "%"
                                  : juce::String("LEARN KEY"));
    if (learn == BimbaProcessor::Learn::ready) {
        processor.cancelLearn();
        showKeyGuesses();
    }
    const auto voice = processor.voiceLearnState();
    voiceButton.setToggleState(voice == BimbaProcessor::Learn::listening, juce::dontSendNotification);
    voiceButton.setButtonText(voice == BimbaProcessor::Learn::listening
                                  ? "LISTENING " + juce::String(juce::roundToInt(processor.voiceProgress() * 100.0f)) + "%"
                                  : juce::String("LEARN VOICE"));
    if (voice == BimbaProcessor::Learn::ready) {
        say(processor.voiceProfile().valid ? "Learned your voice" : "No voice heard: play your take and retry");
        processor.cancelVoiceLearn();
    }
    if (statusTicks > 0 && --statusTicks == 0)
        statusLabel.setText({}, juce::dontSendNotification);
    repaint();
}

void BimbaPanel::showKeyGuesses() {
    const auto result = processor.learnResult();
    if (!result.valid) {
        say("No notes heard: check the beat is playing");
        return;
    }
    juce::PopupMenu menu;
    menu.addSectionHeader("Likely keys (click to use)");
    juce::Component::SafePointer<BimbaPanel> safe(this);
    for (const auto& guess : result.top)
        menu.addItem(BimbaProcessor::keyNames[guess.root] + (guess.minor ? " minor   " : " major   ")
                         + juce::String(juce::roundToInt(guess.confidence * 100.0f)) + "%",
                     [safe, guess] { if (safe != nullptr) safe->processor.applyKey(guess); });
    const int cents = juce::roundToInt(result.tuningCents);
    menu.addSeparator();
    menu.addItem("Set Detune to " + juce::String(cents > 0 ? "+" : "") + juce::String(cents) + " cents (beat tuning)",
                 [safe, cents] {
                     if (safe == nullptr) return;
                     safe->processor.undo.beginNewTransaction();
                     safe->processor.setParam("detune", static_cast<float>(cents));
                 });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(learnButton));
}

void BimbaPanel::keyMenu() {
    juce::PopupMenu menu, scales;
    juce::Component::SafePointer<BimbaPanel> safe(this);
    auto set = [safe](const char* id, int value) {
        return [safe, id, value] {
            if (safe == nullptr) return;
            safe->processor.undo.beginNewTransaction();
            safe->processor.setParam(id, static_cast<float>(value));
        };
    };
    for (int i = 0; i < 12; ++i)
        menu.addItem(BimbaProcessor::keyNames[i], true, i == static_cast<int>(processor.param("key")), set("key", i));
    for (int i = 0; i < BimbaProcessor::scaleNames.size(); ++i)
        scales.addItem(BimbaProcessor::scaleNames[i], true, i == static_cast<int>(processor.param("scale")), set("scale", i));
    menu.addSeparator();
    menu.addSubMenu("Scale", scales);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(juce::Rectangle<int>(10, 272, 108, 126))));
}

void BimbaPanel::mouseUp(const juce::MouseEvent& e) {
    if (juce::Rectangle<int>(8, 272, 110, 128).contains(e.getPosition()))
        keyMenu();
    else if (juce::Rectangle<int>(1206, 298, 130, 90).contains(e.getPosition()))
        presetBox.getSelectedItemIndex() == 0 ? processor.loadPreset(0) : presetBox.setSelectedItemIndex(0);
}

void BimbaPanel::paint(juce::Graphics& g) {
    g.fillAll(panelColour);
    paintArt(g);
    for (const auto& area : { juce::Rectangle<float>(1208.0f, 390.0f, 126.0f, 112.0f), juce::Rectangle<float>(10.0f, 402.0f, 236.0f, 110.0f) }) {
        g.setColour(panelColour.withAlpha(0.92f));
        g.fillRoundedRectangle(area, 8.0f);
        g.setColour(pink);
        g.drawRoundedRectangle(area, 8.0f, 1.5f);
    }
    g.setColour(pink);
    g.fillRect(0, artHeight, width, 2);
    g.setGradientFill(juce::ColourGradient(pink.withAlpha(0.22f), 0.0f, artHeight + 2.0f, pink.withAlpha(0.0f), 0.0f, artHeight + 30.0f, false));
    g.fillRect(0, artHeight + 2, width, 28);
    g.setColour(wellColour);
    g.fillRect(0, 557, width, 1);
    g.setColour(dimText);
    g.setFont(bold(12.0f));
    g.drawText("HARMONY", 1020, 559, 250, 16, juce::Justification::centred);
}

void BimbaPanel::paintOverChildren(juce::Graphics& g) {
    paintDial(g);
    paintKeyboard(g);
    paintMeters(g);
}

// The mockup art in depth layers: each character moves on its own and casts a shadow.
void BimbaPanel::paintArt(juce::Graphics& g) {
    {
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(0, 0, width, artHeight);
        const float pulse = 0.5f + 0.5f * std::sin(time * 4.2f);

        // Where a layer sits this frame. Nearer layers shift more when the view moves.
        auto place = [this](float depth, float dx, float dy, float scale, float angle, juce::Point<float> pivot) {
            return juce::AffineTransform::rotation(angle, pivot.x, pivot.y)
                .scaled(scale, scale, pivot.x, pivot.y)
                .translated(dx - look.x * depth, dy - look.y * depth * 0.4f);
        };
        const auto wave = [this](float speed, float offset) { return std::sin(time * speed + offset); };
        const float poke = 4.0f * wave(2.1f, 0.0f) + 12.0f * energy;
        const std::array<juce::AffineTransform, 6> at {
            place(-3.0f, 0.0f, 0.0f, 1.016f, 0.0f, { 672.0f, 258.0f }),
            place(4.0f, 0.0f, 9.0f, 1.0f + 0.007f * wave(1.7f, 0.0f) + 0.022f * energy, 0.008f * wave(0.9f, 0.0f), { 672.0f, 420.0f }),
            place(8.0f, 0.0f, 6.0f + 4.0f * wave(2.6f, 0.0f) - 10.0f * energy, 1.0f, 0.018f * wave(1.3f, 0.0f), { 380.0f, 380.0f }),
            place(8.0f, 0.0f, 6.0f + 4.0f * wave(2.6f, 3.14f) - 10.0f * energy, 1.0f, -0.018f * wave(1.3f, 1.0f), { 920.0f, 380.0f }),
            place(13.0f, 0.86f * poke, 5.0f - 0.5f * poke, 1.0f + 0.012f * energy, 0.0f, { 230.0f, 430.0f }),
            // The title only ever grows from its bottom edge, so nothing shows beneath it.
            place(16.0f, 0.0f, 8.0f, 1.0f + 0.004f * wave(3.2f, 0.0f) + 0.022f * energy, 0.0f, { 672.0f, 516.0f })
        };
        const std::array<juce::Point<int>, 6> origin { juce::Point<int>(0, 0), { layers::manX, layers::manY },
            { layers::leftX, layers::leftY }, { layers::rightX, layers::rightY }, { layers::handX, layers::handY },
            { layers::titleX, layers::titleY } };
        auto eyes = [&](size_t layer, juce::Point<float> one, juce::Point<float> two) {
            for (const auto eye : { one, two })
                glow(g, eye.transformedBy(at[layer]), 24.0f + 14.0f * pulse + 26.0f * energy, hotWhite, 0.35f + 0.3f * energy);
        };

        for (size_t i = 0; i < plates.size(); ++i) {
            const auto transform = juce::AffineTransform::translation(origin[i].toFloat()).followedBy(at[i]);
            if (i > 0) { // two faint silhouettes make a soft shadow that slides against the view
                const float sx = 5.0f + 7.0f * look.x;
                g.setColour(juce::Colours::black.withAlpha(0.22f));
                g.drawImageTransformed(plates[i], transform.translated(sx, 8.0f), true);
                g.setColour(juce::Colours::black.withAlpha(0.12f));
                g.drawImageTransformed(plates[i], transform.translated(sx * 1.8f, 14.0f), true);
            }
            g.setOpacity(1.0f);
            g.drawImageTransformed(plates[i], transform);
            if (i == 0) glow(g, { 672.0f, 60.0f }, 260.0f + 60.0f * energy, pink, 0.06f + 0.05f * pulse + 0.14f * energy);
            if (i == 1) eyes(1, { 637.0f, 119.0f }, { 711.0f, 125.0f });
            if (i == 2) eyes(2, { 408.0f, 124.0f }, { 465.0f, 122.0f });
        }

        // Notes drifting up both sides.
        for (int i = 0; i < 10; ++i) {
            const float phase = std::fmod(time * (0.07f + 0.012f * static_cast<float>(i % 4)) + 0.137f * static_cast<float>(i), 1.0f);
            const float x = (i % 2 == 0 ? 60.0f : 1090.0f) + static_cast<float>((i * 97) % 200) + 16.0f * std::sin(time * 2.0f + static_cast<float>(i));
            const float y = static_cast<float>(artHeight) - phase * (artHeight + 40.0f);
            const float size = 24.0f + static_cast<float>((i * 7) % 18) + 10.0f * energy;
            auto note = musicNote(size);
            note.applyTransform(juce::AffineTransform::rotation(0.25f * std::sin(time + static_cast<float>(i)), size * 0.3f, size * 0.5f).translated(x, y));
            const float alpha = std::sin(phase * juce::MathConstants<float>::pi);
            g.setColour(pink.withAlpha(0.45f * alpha));
            g.strokePath(note, juce::PathStrokeType(5.0f));
            g.setColour(hotWhite.withAlpha(0.95f * alpha));
            g.fillPath(note);
        }
        // Twinkles.
        static constexpr float stars[][2] = { { 322, 62 }, { 1040, 40 }, { 1288, 388 }, { 236, 150 }, { 1140, 505 }, { 470, 300 }, { 885, 95 }, { 150, 470 } };
        int i = 0;
        for (const auto& s : stars) {
            const float twinkle = std::pow(juce::jmax(0.0f, std::sin(time * 2.3f + 1.7f * static_cast<float>(i++))), 4.0f);
            juce::Path star;
            star.addStar({ s[0], s[1] }, 4, 2.0f, 5.0f + 12.0f * twinkle);
            g.setColour(juce::Colours::white.withAlpha(0.2f + 0.8f * twinkle));
            g.fillPath(star);
        }
        // Lightning flickers, one side at a time.
        const float flash = std::fmod(time, 3.3f);
        if (flash < 0.22f) {
            const bool leftSide = static_cast<int>(time / 3.3f) % 2 == 0;
            juce::Random random(static_cast<juce::int64>(time / 3.3f) + 7);
            juce::Point<float> at(leftSide ? 90.0f : 1254.0f, 0.0f);
            juce::Path bolt;
            bolt.startNewSubPath(at);
            while (at.y < 250.0f) {
                at += { random.nextFloat() * 70.0f - 35.0f, 22.0f + random.nextFloat() * 26.0f };
                bolt.lineTo(at);
            }
            const float alpha = 1.0f - flash / 0.22f;
            g.setColour(pink.withAlpha(0.45f * alpha));
            g.strokePath(bolt, juce::PathStrokeType(9.0f));
            g.setColour(juce::Colours::white.withAlpha(alpha));
            g.strokePath(bolt, juce::PathStrokeType(2.5f));
        }
    }
    paintBadges(g);
}

// Live KEY and MAX badges, covering the painted ones.
void BimbaPanel::paintBadges(juce::Graphics& g) {
    auto badge = [&g](juce::Rectangle<float> area) {
        g.setColour(juce::Colour(0xff120c1c)); // opaque: the painted badge underneath must not show
        g.fillRoundedRectangle(area, 10.0f);
        g.setColour(pink.withAlpha(0.35f));
        g.drawRoundedRectangle(area, 10.0f, 6.0f);
        g.setColour(pink);
        g.drawRoundedRectangle(area, 10.0f, 2.0f);
    };
    badge({ 10.0f, 272.0f, 106.0f, 126.0f });
    g.setColour(juce::Colours::white);
    g.setFont(bold(19.0f));
    g.drawText("KEY", 10, 280, 106, 22, juce::Justification::centred);
    g.setColour(pink);
    g.setFont(bold(46.0f));
    g.drawText(BimbaProcessor::keyNames[static_cast<int>(processor.param("key"))], 10, 302, 106, 50, juce::Justification::centred);
    g.setColour(dimText);
    g.setFont(bold(11.0f));
    g.drawFittedText(BimbaProcessor::scaleNames[static_cast<int>(processor.param("scale"))], 14, 354, 98, 28, juce::Justification::centred, 2);

    badge({ 1208.0f, 300.0f, 126.0f, 86.0f });
    juce::Path crown;
    crown.startNewSubPath(1250, 328);
    for (const auto& pt : { juce::Point<float>(1246, 309), { 1259, 318 }, { 1271, 306 }, { 1283, 318 }, { 1296, 309 }, { 1292, 328 } })
        crown.lineTo(pt);
    crown.closeSubPath();
    g.setColour(pink);
    g.fillPath(crown);
    g.setColour(juce::Colours::white);
    g.setFont(bold(40.0f));
    g.drawText("MAX", 1208, 332, 126, 46, juce::Justification::centred);
}

void BimbaPanel::paintDial(juce::Graphics& g) {
    const juce::Point<float> centre(672.0f, 655.0f);
    const float radius = 91.0f;
    const auto& d = processor.display;
    const bool voiced = d.voiced.load();
    const float cents = juce::jlimit(-100.0f, 100.0f, d.cents.load());

    g.setColour(juce::Colour(0xff0e0915));
    g.fillEllipse(juce::Rectangle<float>(radius * 2, radius * 2).withCentre(centre));
    g.setColour(pink.withAlpha(0.18f + 0.25f * energy));
    g.drawEllipse(juce::Rectangle<float>(radius * 2 - 6, radius * 2 - 6).withCentre(centre), 12.0f);
    g.setColour(pink);
    g.drawEllipse(juce::Rectangle<float>(radius * 2 - 6, radius * 2 - 6).withCentre(centre), 3.0f);
    g.setColour(purple.withAlpha(0.5f));
    g.drawEllipse(juce::Rectangle<float>(radius * 2 - 30, radius * 2 - 30).withCentre(centre), 1.5f);

    // Correction arc: from the top, one full side per semitone.
    if (voiced && std::abs(cents) > 0.5f) {
        juce::Path arc;
        arc.addCentredArc(centre.x, centre.y, radius - 15, radius - 15, 0.0f, 0.0f, cents / 100.0f * juce::MathConstants<float>::pi * 0.85f, true);
        g.setColour(hotWhite);
        g.strokePath(arc, juce::PathStrokeType(7.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const int note = d.note.load();
    const int detected = juce::roundToInt(d.detected.load());
    g.setColour(dimText);
    g.setFont(bold(12.0f));
    g.drawText(voiced ? "HEARD " + noteName(detected) : juce::String("WAITING"), juce::Rectangle<float>(140, 18).withCentre(centre.translated(0, -40)), juce::Justification::centred);
    g.setColour(voiced ? juce::Colours::white : dimText.withAlpha(0.5f));
    g.setFont(bold(52.0f));
    g.drawText(voiced && note >= 0 ? noteName(note) : juce::String("--"), juce::Rectangle<float>(150, 56).withCentre(centre), juce::Justification::centred);
    g.setColour(pink);
    g.setFont(bold(14.0f));
    g.drawText(voiced ? juce::String(cents > 0 ? "+" : "") + juce::String(juce::roundToInt(cents)) + " cents" : juce::String(),
               juce::Rectangle<float>(140, 18).withCentre(centre.translated(0, 40)), juce::Justification::centred);
}

void BimbaPanel::paintKeyboard(juce::Graphics& g) {
    const int root = static_cast<int>(processor.param("key"));
    const auto mask = bimba::scaleMask(root, static_cast<bimba::Scale>(static_cast<int>(processor.param("scale"))));
    const int note = processor.display.voiced ? processor.display.note.load() : -1;
    // Two octaves from C2; notes outside light the same key name inside.
    const int lit = note < 0 ? -1 : (note >= 36 && note < 60) ? note - 36 : ((note % 12) + 12) % 12;
    const float left = 24.0f, top = 696.0f, keyWidth = 36.0f, keyHeight = 54.0f;
    static constexpr int whites[] = { 0, 2, 4, 5, 7, 9, 11 };
    static constexpr int blacks[] = { 1, 3, -1, 6, 8, 10, -1 };

    auto key = [&](int semitone, juce::Rectangle<float> area, bool black) {
        const bool allowed = ((mask >> (semitone % 12)) & 1) != 0;
        g.setColour(semitone == lit ? pink : allowed ? (black ? juce::Colour(0xff5b2bb0) : juce::Colour(0xffc9a8ff))
                                                     : (black ? juce::Colour(0xff17121f) : juce::Colour(0xff6c6478)));
        g.fillRoundedRectangle(area, 2.5f);
        if (semitone == lit)
            glow(g, area.getCentre(), 26.0f, pink, 0.6f);
        g.setColour(panelColour);
        g.drawRoundedRectangle(area, 2.5f, 1.0f);
    };
    for (int i = 0; i < 14; ++i)
        key((i / 7) * 12 + whites[i % 7], { left + static_cast<float>(i) * keyWidth, top, keyWidth, keyHeight }, false);
    for (int i = 0; i < 14; ++i)
        if (blacks[i % 7] >= 0)
            key((i / 7) * 12 + blacks[i % 7], { left + static_cast<float>(i + 1) * keyWidth - 11.0f, top, 22.0f, keyHeight * 0.6f }, true);
}

void BimbaPanel::paintMeters(juce::Graphics& g) {
    auto meter = [&g](float y, const char* title, float level) {
        g.setColour(dimText);
        g.setFont(bold(11.0f));
        g.drawText(title, 784, static_cast<int>(y) - 3, 30, 16, juce::Justification::centredLeft);
        const float db = juce::Decibels::gainToDecibels(level, -60.0f);
        const int lit = juce::roundToInt(juce::jmap(juce::jlimit(-60.0f, 0.0f, db), -60.0f, 0.0f, 0.0f, 32.0f));
        for (int i = 0; i < 32; ++i) {
            g.setColour(i < lit ? (i > 29 ? juce::Colours::white : i > 24 ? pink : purple) : wellColour);
            g.fillRect(818.0f + static_cast<float>(i) * 6.0f, y, 4.0f, 10.0f);
        }
    };
    meter(712.0f, "IN", inMeter);
    meter(732.0f, "OUT", outMeter);
}

BimbaEditor::BimbaEditor(BimbaProcessor& p) : AudioProcessorEditor(p), processor(p), panel(p) {
    setLookAndFeel(&look);
    addAndMakeVisible(panel);
    const double aspect = static_cast<double>(BimbaPanel::width) / BimbaPanel::height;
    const int saved = static_cast<int>(processor.apvts.state.getProperty("uiWidth", BimbaPanel::width * 3 / 4));
    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(aspect);
    setResizeLimits(BimbaPanel::width * 3 / 4, BimbaPanel::height * 3 / 4, BimbaPanel::width * 2, BimbaPanel::height * 2);
    setSize(saved, juce::roundToInt(saved / aspect));
    startTimerHz(30);
}

BimbaEditor::~BimbaEditor() { setLookAndFeel(nullptr); }

void BimbaEditor::resized() {
    panel.setTransform(juce::AffineTransform::scale(static_cast<float>(getWidth()) / BimbaPanel::width));
    processor.apvts.state.setProperty("uiWidth", getWidth(), nullptr);
}

void BimbaEditor::timerCallback() {
    if (isShowing())
        panel.tick();
}

bool BimbaEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    return files.size() == 1 && (files[0].endsWithIgnoreCase(".wav") || files[0].endsWithIgnoreCase(".mp3"));
}

void BimbaEditor::filesDropped(const juce::StringArray& files, int, int) {
    if (!processor.analyseFile(juce::File(files[0])))
        panel.say("Could not read that file");
}
