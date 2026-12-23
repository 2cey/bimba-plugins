#include "KeyPlugin.h"
#include "ReadBeat.h"

namespace {
const char* const noteNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

juce::String keyName(const bimba::KeyGuess& k) { return juce::String(noteNames[k.root]) + (k.minor ? " minor" : " major"); }
juce::String bpmText(float v) { return std::abs(v - std::round(v)) < 0.05f ? juce::String(juce::roundToInt(v)) : juce::String(v, 1); }
} // namespace

KeyProcessor::KeyProcessor()
    : AudioProcessor(BusesProperties()
          .withInput("Input", juce::AudioChannelSet::stereo(), true)
          .withOutput("Output", juce::AudioChannelSet::stereo(), true)) {
    startTimerHz(10);
}

bool KeyProcessor::isBusesLayoutSupported(const BusesLayout& buses) const {
    const auto in = buses.getMainInputChannelSet();
    return in == buses.getMainOutputChannelSet()
        && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void KeyProcessor::prepareToPlay(double sampleRate, int) {
    now = State::idle;
    step = juce::jmax(1, static_cast<int>(sampleRate / 22050.0));
    rate = sampleRate / step;
    heard.assign(static_cast<size_t>(rate * listenSeconds), 0.0f);
    position = 0;
}

void KeyProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    if (now.load() != State::listening || buffer.getNumChannels() == 0) return;
    size_t at = position.load();
    const int right = juce::jmin(1, buffer.getNumChannels() - 1);
    for (int i = 0; i < buffer.getNumSamples() && at < heard.size(); ++i) {
        sum += 0.5f * (buffer.getSample(0, i) + buffer.getSample(right, i));
        if (++count == step) {
            heard[at++] = sum / static_cast<float>(step);
            sum = 0.0f;
            count = 0;
        }
    }
    position = at;
    if (at >= heard.size()) now = State::captured;
}

void KeyProcessor::listen() {
    now = State::idle;
    peeked = false;
    position = 0;
    sum = 0.0f;
    count = 0;
    if (!heard.empty()) now = State::listening;
}

void KeyProcessor::stop() {
    if (now.load() == State::listening)
        now = heardSeconds() >= leastSeconds ? State::captured : State::idle;
}

void KeyProcessor::service() {
    if (now.load() == State::captured)
        analyse(heard.data(), position.load(), rate);
    else if (now.load() == State::listening && !peeked && heardSeconds() >= peekSeconds) {
        // The audio thread only appends past `position`, so what is before it can be read here.
        const size_t length = position.load();
        key = bimba::analyseKey(heard.data(), length, rate);
        bpm = bimba::analyseBpm(heard.data(), length, rate);
        peeked = key.valid || bpm > 0.0f;
    }
}

void KeyProcessor::analyse(const float* mono, size_t length, double sampleRate) {
    key = bimba::analyseKey(mono, length, sampleRate);
    bpm = bimba::analyseBpm(mono, length, sampleRate);
    now = key.valid || bpm > 0.0f ? State::ready : State::failed;
}

bool KeyProcessor::analyseFile(const juce::File& file) {
    // shortcut: analysed on the message thread; 90 s of audio takes about a second.
    juce::AudioBuffer<float> audio;
    double sampleRate = 0.0;
    if (!readBeat(file, audio, sampleRate)) return false;
    analyse(audio.getReadPointer(0), static_cast<size_t>(audio.getNumSamples()), sampleRate);
    return true;
}

void KeyProcessor::getStateInformation(juce::MemoryBlock& data) {
    juce::XmlElement xml("BimbaKey");
    xml.setAttribute("valid", key.valid);
    xml.setAttribute("bpm", bpm);
    xml.setAttribute("cents", key.tuningCents);
    for (int i = 0; i < 3; ++i) {
        const auto& k = key.top[static_cast<size_t>(i)];
        xml.setAttribute("root" + juce::String(i), k.root);
        xml.setAttribute("minor" + juce::String(i), k.minor);
        xml.setAttribute("share" + juce::String(i), k.confidence);
    }
    copyXmlToBinary(xml, data);
}

void KeyProcessor::setStateInformation(const void* data, int size) {
    const auto xml = getXmlFromBinary(data, size);
    if (xml == nullptr || !xml->hasTagName("BimbaKey")) return;
    key.valid = xml->getBoolAttribute("valid");
    bpm = static_cast<float>(xml->getDoubleAttribute("bpm"));
    key.tuningCents = static_cast<float>(xml->getDoubleAttribute("cents"));
    for (int i = 0; i < 3; ++i) {
        auto& k = key.top[static_cast<size_t>(i)];
        k.root = juce::jlimit(0, 11, xml->getIntAttribute("root" + juce::String(i)));
        k.minor = xml->getBoolAttribute("minor" + juce::String(i));
        k.confidence = static_cast<float>(xml->getDoubleAttribute("share" + juce::String(i)));
    }
    if (key.valid || bpm > 0.0f) now = State::ready;
}

juce::AudioProcessorEditor* KeyProcessor::createEditor() { return new KeyEditor(*this); }

KeyEditor::KeyEditor(KeyProcessor& p) : AudioProcessorEditor(p), processor(p) {
    setLookAndFeel(&look);
    plates = art::load();

    listenButton.onClick = [this] {
        if (processor.state() == KeyProcessor::State::listening) processor.stop();
        else processor.listen();
    };
    openButton.onClick = [this] {
        chooser = std::make_unique<juce::FileChooser>("Pick a beat", juce::File(), "*.wav;*.mp3;*.flac;*.ogg");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [this](const juce::FileChooser& c) {
                                 if (c.getResult().existsAsFile()) open(c.getResult());
                             });
    };
    addAndMakeVisible(listenButton);
    addAndMakeVisible(openButton);
    setSize(width, height);
    startTimerHz(30);
}

KeyEditor::~KeyEditor() { setLookAndFeel(nullptr); }

void KeyEditor::resized() {
    listenButton.setBounds(16, height - 50, 312, 36);
    openButton.setBounds(344, height - 50, 312, 36);
}

void KeyEditor::open(const juce::File& file) {
    if (!processor.analyseFile(file))
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Bimba-Key", "Could not read that file.");
    repaint();
}

bool KeyEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    return files.size() == 1 && (files[0].endsWithIgnoreCase(".wav") || files[0].endsWithIgnoreCase(".mp3"));
}

void KeyEditor::filesDropped(const juce::StringArray& files, int, int) { open(juce::File(files[0])); }

void KeyEditor::timerCallback() {
    if (!isShowing()) return;
    time += 1.0f / 30.0f;
    listenButton.setButtonText(processor.state() == KeyProcessor::State::listening
                                   ? (processor.heardSeconds() >= KeyProcessor::leastSeconds ? "STOP AND ANALYSE" : "CANCEL")
                                   : "LISTEN");
    listenButton.setToggleState(processor.state() == KeyProcessor::State::listening, juce::dontSendNotification);
    repaint();
}

void KeyEditor::paint(juce::Graphics& g) {
    using namespace neon;
    g.fillAll(panelColour);
    art::paint(g, plates, time, "BIMBA-KEY");
    g.setColour(pink);
    g.fillRect(0, artHeight, width, 2);

    const auto state = processor.state();
    const bool ready = processor.hasResult();
    auto card = [&g](juce::Rectangle<int> area, const juce::String& title, const juce::String& value, const juce::String& small) {
        g.setColour(wellColour);
        g.fillRoundedRectangle(area.toFloat(), 8.0f);
        g.setColour(purple.withAlpha(0.6f));
        g.drawRoundedRectangle(area.toFloat(), 8.0f, 1.3f);
        g.setColour(dimText);
        g.setFont(bold(12.0f));
        g.drawText(title, area.withHeight(24), juce::Justification::centred);
        g.setColour(juce::Colours::white);
        g.setFont(bold(32.0f));
        g.drawFittedText(value, area.withTrimmedTop(22).withHeight(42), juce::Justification::centred, 1);
        g.setColour(pink);
        g.setFont(bold(12.0f));
        g.drawFittedText(small, area.withTrimmedTop(66).reduced(6, 0), juce::Justification::centred, 2);
    };

    const auto& k = processor.key;
    const bool hasKey = ready && k.valid;
    const juce::String others = hasKey ? juce::String(juce::roundToInt(k.top[0].confidence * 100)) + "% sure\nor " + keyName(k.top[1])
                                             + ", " + keyName(k.top[2])
                                       : juce::String();
    card({ 16, 272, 272, 112 }, "KEY", hasKey ? keyName(k.top[0]) : "--", others);

    const float bpm = ready ? processor.bpm : 0.0f;
    card({ 300, 272, 176, 112 }, "BPM", bpm > 0 ? bpmText(bpm) : "--",
         bpm > 0 ? "half " + bpmText(bpm / 2) + "   double " + bpmText(bpm * 2) : juce::String());

    const int cents = juce::roundToInt(k.tuningCents);
    card({ 488, 272, 168, 112 }, "DETUNE", hasKey ? (cents > 0 ? "+" : "") + juce::String(cents) : "--",
         hasKey ? juce::String("cents from A440\nset Bimba-Tune Detune") : juce::String());

    juce::String status = "Put me on the beat track and press LISTEN, or drop a WAV / MP3 here";
    if (state == KeyProcessor::State::listening)
        status = "Listening " + juce::String(processor.heardSeconds(), 0) + " / " + juce::String(KeyProcessor::listenSeconds, 0)
                     + (ready ? " s: first result, still checking" : " s: keep the beat playing");
    else if (state == KeyProcessor::State::captured)
        status = "Working it out...";
    else if (state == KeyProcessor::State::failed)
        status = "No notes or pulse heard. Is the beat playing?";
    else if (ready)
        status = "Key is a best guess: check it by ear";
    g.setColour(dimText);
    g.setFont(bold(13.0f));
    g.drawText(status, 16, 387, width - 32, 20, juce::Justification::centred);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KeyProcessor(); }
