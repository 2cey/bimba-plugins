#include "Processor.h"
#include "ReadBeat.h"
#include "Editor.h"

const juce::StringArray BimbaProcessor::presetNames { "MAX ROBOTIC", "Wide Hook", "High Formant", "Deep Demon", "Harmony Stack", "Slightly Human" };
const juce::StringArray BimbaProcessor::keyNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
const juce::StringArray BimbaProcessor::scaleNames { "Major", "Minor", "Harmonic minor", "Minor pentatonic", "Major pentatonic", "Blues", "Chromatic" };

namespace {
const char* const harmonyIds[] = { "h3up", "h5up", "h3down", "h8down" };
}

juce::AudioProcessorValueTreeState::ParameterLayout BimbaProcessor::layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout all;
    auto number = [&all](const char* id, const char* name, float lo, float hi, float step, float def, const char* unit, float skew = 1.0f) {
        all.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id, 1 }, name,
            juce::NormalisableRange<float> { lo, hi, step, skew }, def, juce::AudioParameterFloatAttributes().withLabel(unit)));
    };
    auto choice = [&all](const char* id, const char* name, const juce::StringArray& items, int def) {
        all.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id, 1 }, name, items, def));
    };
    auto toggle = [&all](const char* id, const char* name) {
        all.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id, 1 }, name, false));
    };
    number("speed", "Speed", 0, 200, 0.1f, 0, "ms", 0.5f);
    number("amount", "Amount", 0, 100, 0.1f, 100, "%");
    number("humanize", "Humanize", 0, 100, 0.1f, 0, "%");
    number("stabilizer", "Note Stabilizer", 0, 100, 0.1f, 18, "%");
    number("formant", "Formant", -12, 12, 0.1f, 0, "st");
    number("detune", "Detune", -100, 100, 1, 0, "c");
    number("wide", "Wide", 0, 100, 0.1f, 0, "%");
    number("tone", "Vocal Chain", 0, 100, 0.1f, 100, "%"); // the id is from 1.x projects
    number("gate", "Noise Gate", -80, -20, 0.5f, -60, "dB");
    number("flange", "Flanger", 0, 100, 0.1f, 100, "%");
    number("delay", "Delay", 0, 100, 0.1f, 100, "%");
    number("voice_db", "Voice Level", -60, 0, 0.1f, -18, "dB");
    number("eq_low", "Low Mid Fix", -6, 6, 0.1f, 0, "dB");
    number("eq_presence", "Presence Fix", -6, 6, 0.1f, 0, "dB");
    number("eq_air", "Air Fix", -6, 6, 0.1f, 0, "dB");
    number("spread", "Harmony Spread", 0, 100, 0.1f, 60, "%");
    static const char* names[] = { "3rd Up", "5th Up", "3rd Down", "Octave Down" };
    static const float levels[] = { 60, 50, 60, 60 };
    for (int i = 0; i < 4; ++i) {
        const juce::String id = harmonyIds[i];
        all.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id + "_on", 1 }, juce::String(names[i]) + " On", false));
        all.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id + "_level", 1 }, juce::String(names[i]) + " Level",
            juce::NormalisableRange<float> { 0, 100, 0.1f }, levels[i], juce::AudioParameterFloatAttributes().withLabel("%")));
    }
    choice("key", "Key", keyNames, 0);
    choice("scale", "Scale", scaleNames, 1);
    choice("range", "Voice Range", { "Low", "Mid", "High" }, 1);
    choice("mode", "Mode", { "Live", "Quality" }, 0);
    number("in_gain", "Input Gain", -24, 24, 0.1f, 0, "dB");
    number("out_gain", "Output Gain", -24, 24, 0.1f, 0, "dB");
    toggle("bypass", "Bypass");
    return all;
}

BimbaProcessor::BimbaProcessor()
    : AudioProcessor(BusesProperties()
          .withInput("Input", juce::AudioChannelSet::stereo(), true)
          .withInput("Sidechain", juce::AudioChannelSet::stereo(), false)
          .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, &undo, "BimbaTune", layout()) {
    startTimerHz(20);
}

bool BimbaProcessor::isBusesLayoutSupported(const BusesLayout& buses) const {
    const auto in = buses.getMainInputChannelSet(), side = buses.getChannelSet(true, 1);
    auto monoOrStereo = [](const juce::AudioChannelSet& s) { return s == juce::AudioChannelSet::mono() || s == juce::AudioChannelSet::stereo(); };
    return monoOrStereo(in) && (side.isDisabled() || monoOrStereo(side)) && buses.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void BimbaProcessor::prepareToPlay(double sampleRate, int) {
    range = static_cast<bimba::Range>(static_cast<int>(param("range")));
    mode = static_cast<bimba::Mode>(static_cast<int>(param("mode")));
    engine.prepare(sampleRate, range, mode);
    chain.prepare(sampleRate);
    voiceState = Learn::idle;
    voicePos = 0;
    hostRate = sampleRate;
    voiceBuffer.assign(static_cast<size_t>(sampleRate * voiceSeconds), 0.0f);
    latencySamples = engine.latency();
    setLatencySamples(engine.latency());
    for (auto& d : delay)
        d.assign(delaySize, 0.0f);
    clock = 0;
    numHeld = 0;
    for (auto* g : { &inGain, &outGain, &bypassMix })
        g->reset(sampleRate, 0.01);
    inGain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(param("in_gain")));
    outGain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(param("out_gain")));
    bypassMix.setCurrentAndTargetValue(param("bypass") > 0.5f ? 1.0f : 0.0f);

    learn = Learn::idle;
    learnStep = juce::jmax(1, static_cast<int>(sampleRate / 22050.0));
    learnRate = sampleRate / learnStep;
    learnLength = static_cast<size_t>(learnRate * 12.0);
    learnBuffer.assign(learnLength, 0.0f);
    learnPos = 0;
}

void BimbaProcessor::handle(const juce::MidiMessage& m) {
    if (m.isAllNotesOff() || m.isAllSoundOff()) {
        numHeld = 0;
        return;
    }
    if (!m.isNoteOnOrOff()) return;
    const int note = m.getNoteNumber();
    int kept = 0;
    for (int i = 0; i < numHeld; ++i)
        if (held[static_cast<size_t>(i)] != note) held[static_cast<size_t>(kept++)] = held[static_cast<size_t>(i)];
    numHeld = kept;
    if (m.isNoteOn()) held[static_cast<size_t>(numHeld++)] = note;
}

void BimbaProcessor::run(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, bool forceBypass) {
    juce::ScopedNoDenormals noDenormals;
    const int total = buffer.getNumSamples();
    auto input = getBusBuffer(buffer, true, 0);
    auto output = getBusBuffer(buffer, false, 0);
    const bool mono = input.getNumChannels() < 2;

    // The sidechain can share memory with the outputs, so read it first.
    const auto* side = getBus(true, 1);
    const bool hasSide = side != nullptr && side->isEnabled();
    display.sidechain = hasSide;
    if (hasSide && learn.load() == Learn::listening) {
        auto sc = getBusBuffer(buffer, true, 1);
        size_t pos = learnPos.load();
        for (int i = 0; i < total && pos < learnLength; ++i) {
            learnSum += 0.5f * (sc.getSample(0, i) + sc.getSample(sc.getNumChannels() - 1, i));
            if (++learnCount == learnStep) {
                learnBuffer[pos++] = learnSum / static_cast<float>(learnStep);
                learnSum = 0.0f;
                learnCount = 0;
            }
        }
        learnPos = pos;
        if (pos >= learnLength) learn = Learn::captured;
    }

    if (voiceState.load() == Learn::listening) {
        size_t pos = voicePos.load();
        for (int i = 0; i < total && pos < voiceBuffer.size(); ++i)
            voiceBuffer[pos++] = 0.5f * (input.getSample(0, i) + input.getSample(mono ? 0 : 1, i));
        voicePos = pos;
        if (pos >= voiceBuffer.size()) voiceState = Learn::captured;
    }

    const auto wantRange = static_cast<bimba::Range>(static_cast<int>(param("range")));
    const auto wantMode = static_cast<bimba::Mode>(static_cast<int>(param("mode")));
    if (wantRange != range || wantMode != mode) {
        range = wantRange;
        mode = wantMode;
        engine.configure(range, mode);
        latencySamples = engine.latency();
    }

    bimba::Params p;
    p.speedMs = param("speed");
    p.amount = param("amount") / 100.0f;
    p.humanize = param("humanize") / 100.0f;
    p.stabilizerCents = param("stabilizer");
    p.formantSemitones = param("formant");
    p.detuneCents = param("detune");
    p.keyRoot = static_cast<int>(param("key"));
    p.scale = static_cast<bimba::Scale>(static_cast<int>(param("scale")));
    p.wide = param("wide") / 100.0f;
    p.harmonySpread = param("spread") / 100.0f;
    static const juce::String on[] = { "h3up_on", "h5up_on", "h3down_on", "h8down_on" };
    static const juce::String level[] = { "h3up_level", "h5up_level", "h3down_level", "h8down_level" };
    for (int i = 0; i < 4; ++i) {
        p.harmonyOn[i] = param(on[i]) > 0.5f;
        p.harmonyLevel[i] = param(level[i]) / 100.0f;
    }
    bimba::ChainParams fx;
    fx.amount = param("tone") / 100.0f;
    fx.gateDb = param("gate");
    fx.flange = param("flange") / 100.0f;
    fx.delay = param("delay") / 100.0f;
    fx.voiceDb = param("voice_db");
    fx.toneDb = { param("eq_low"), param("eq_presence"), param("eq_air") };
    if (auto* head = getPlayHead())
        if (const auto now = head->getPosition())
            if (const auto tempo = now->getBpm()) bpm = static_cast<float>(*tempo);
    fx.bpm = bpm;
    inGain.setTargetValue(juce::Decibels::decibelsToGain(param("in_gain")));
    outGain.setTargetValue(juce::Decibels::decibelsToGain(param("out_gain")));
    bypassMix.setTargetValue(forceBypass || param("bypass") > 0.5f ? 1.0f : 0.0f);

    float inPeak = 0.0f, outPeak = 0.0f;
    const int latency = engine.latency();
    auto event = midi.cbegin();
    // Split at MIDI events and into fixed chunks, so any host block size works.
    for (int start = 0; start < total;) {
        for (; event != midi.cend() && (*event).samplePosition <= start; ++event)
            handle((*event).getMessage());
        int count = juce::jmin(chunk, total - start);
        if (event != midi.cend())
            count = juce::jmin(count, juce::jmax(1, (*event).samplePosition - start));
        p.midiNote = numHeld > 0 ? held[static_cast<size_t>(numHeld - 1)] : -1;

        const float* inL = input.getReadPointer(0, start);
        const float* inR = input.getReadPointer(mono ? 0 : 1, start);
        for (int i = 0; i < count; ++i) {
            const float l = inL[i], r = inR[i], g = inGain.getNextValue();
            const auto at = static_cast<size_t>((clock + i) & delayMask);
            delay[0][at] = l;
            delay[1][at] = r;
            workL[static_cast<size_t>(i)] = l * g;
            workR[static_cast<size_t>(i)] = r * g;
            inPeak = juce::jmax(inPeak, std::abs(l * g));
        }
        engine.process(workL.data(), workR.data(), workL.data(), workR.data(), count, p);
        chain.process(workL.data(), workR.data(), count, fx);

        float* outL = output.getWritePointer(0, start);
        float* outR = output.getWritePointer(1, start);
        for (int i = 0; i < count; ++i, ++clock) {
            const float g = outGain.getNextValue(), b = bypassMix.getNextValue();
            const auto at = static_cast<size_t>((clock - latency) & delayMask);
            const float dryL = clock >= latency ? delay[0][at] : 0.0f, dryR = clock >= latency ? delay[1][at] : 0.0f;
            const float wetL = workL[static_cast<size_t>(i)] * g, wetR = workR[static_cast<size_t>(i)] * g;
            outL[i] = b >= 1.0f ? dryL : wetL + (dryL - wetL) * b;
            outR[i] = b >= 1.0f ? dryR : wetR + (dryR - wetR) * b;
            outPeak = juce::jmax(outPeak, std::abs(outL[i]), std::abs(outR[i]));
        }
        start += count;
    }
    for (; event != midi.cend(); ++event)
        handle((*event).getMessage());

    const auto state = engine.state();
    display.inPeak = juce::jmax(display.inPeak.load(), inPeak);
    display.outPeak = juce::jmax(display.outPeak.load(), outPeak);
    display.voiced = state.voiced;
    display.detected = state.detectedMidi;
    display.cents = state.correctionCents;
    display.note = state.targetNote;
}

void BimbaProcessor::service() {
    if (latencySamples.load() != getLatencySamples())
        setLatencySamples(latencySamples.load());
    if (learn.load() == Learn::captured) {
        result = bimba::analyseKey(learnBuffer.data(), learnBuffer.size(), learnRate);
        learn = Learn::ready;
    }
    if (voiceState.load() == Learn::captured) {
        // shortcut: analysed on the message thread, well under a second for 10 s of audio.
        profile = bimba::learnVoice(voiceBuffer.data(), voiceBuffer.size(), hostRate);
        if (profile.valid) {
            undo.beginNewTransaction("learn voice");
            const float gain = param("in_gain"); // the chain hears the voice after the input gain
            setParam("gate", profile.gateDb + gain);
            setParam("voice_db", profile.levelDb + gain);
            setParam("eq_low", profile.toneDb[0]);
            setParam("eq_presence", profile.toneDb[1]);
            setParam("eq_air", profile.toneDb[2]);
            setParam("range", static_cast<float>(profile.range));
        }
        voiceState = Learn::ready;
    }
}

void BimbaProcessor::startVoiceLearn() {
    voiceState = Learn::idle;
    voicePos = 0;
    if (!voiceBuffer.empty()) voiceState = Learn::listening;
}

void BimbaProcessor::startLearn() {
    learn = Learn::idle;
    learnPos = 0;
    learnSum = 0.0f;
    learnCount = 0;
    if (learnLength > 0) learn = Learn::listening;
}

bool BimbaProcessor::analyseFile(const juce::File& file) {
    // shortcut: decodes on the message thread; 90 s of audio takes well under a second.
    juce::AudioBuffer<float> audio;
    double sampleRate = 0.0;
    if (!readBeat(file, audio, sampleRate)) return false;
    result = bimba::analyseKey(audio.getReadPointer(0), static_cast<size_t>(audio.getNumSamples()), sampleRate);
    learn = Learn::ready;
    return true;
}

void BimbaProcessor::setParam(const juce::String& id, float value) {
    if (auto* p = apvts.getParameter(id)) {
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->convertTo0to1(value));
        p->endChangeGesture();
    }
}

void BimbaProcessor::applyKey(const bimba::KeyGuess& guess) {
    undo.beginNewTransaction("key");
    setParam("key", static_cast<float>(guess.root));
    setParam("scale", guess.minor ? 1.0f : 0.0f);
    learn = Learn::idle;
}

void BimbaProcessor::loadPreset(int index) {
    currentPreset = juce::jlimit(0, presetNames.size() - 1, index);
    undo.beginNewTransaction("preset");
    // Presets set the sound only: key, range, mode and gains stay as they are.
    struct Preset { float speed, amount, humanize, stabilizer, formant, wide, up3, up5, down3, down8; };
    static constexpr Preset presets[] = {
        { 0, 100, 0, 18, 0, 0, 0, 0, 0, 0 },      // MAX ROBOTIC
        { 0, 100, 0, 18, 0, 60, 0, 0, 0, 0 },     // Wide Hook
        { 0, 100, 0, 18, 4, 0, 0, 0, 0, 0 },      // High Formant
        { 0, 100, 0, 30, -5, 0, 0, 0, 0, 70 },    // Deep Demon
        { 0, 100, 0, 25, 0, 35, 60, 45, 0, 50 },  // Harmony Stack
        { 35, 90, 40, 35, 0, 0, 0, 0, 0, 0 },     // Slightly Human
    };
    const Preset& p = presets[currentPreset];
    setParam("speed", p.speed);
    setParam("amount", p.amount);
    setParam("humanize", p.humanize);
    setParam("stabilizer", p.stabilizer);
    setParam("formant", p.formant);
    setParam("wide", p.wide);
    setParam("tone", 100.0f);
    const float levels[] = { p.up3, p.up5, p.down3, p.down8 };
    for (int i = 0; i < 4; ++i) {
        const juce::String id = harmonyIds[i];
        setParam(id + "_on", levels[i] > 0 ? 1.0f : 0.0f);
        if (levels[i] > 0) setParam(id + "_level", levels[i]);
    }
}

void BimbaProcessor::selectSlot(int next) {
    if (next == currentSlot) return;
    slots[currentSlot] = apvts.copyState();
    currentSlot = next;
    if (slots[next].isValid()) apvts.replaceState(slots[next].createCopy());
}

void BimbaProcessor::getStateInformation(juce::MemoryBlock& data) {
    auto state = apvts.copyState();
    state.setProperty("preset", currentPreset, nullptr);
    if (const auto xml = state.createXml())
        copyXmlToBinary(*xml, data);
}

void BimbaProcessor::setStateInformation(const void* data, int size) {
    const auto xml = getXmlFromBinary(data, size);
    if (xml == nullptr || !xml->hasTagName(apvts.state.getType())) return;
    const auto state = juce::ValueTree::fromXml(*xml);
    currentPreset = juce::jlimit(0, presetNames.size() - 1, static_cast<int>(state.getProperty("preset", 0)));
    apvts.replaceState(state);
}

juce::AudioProcessorEditor* BimbaProcessor::createEditor() { return new BimbaEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new BimbaProcessor(); }
