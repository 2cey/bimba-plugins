#include "TonePlugin.h"

const juce::StringArray ToneProcessor::keyNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
const juce::StringArray ToneProcessor::scaleNames { "Major", "Minor", "Harmonic minor", "Minor pentatonic", "Major pentatonic", "Blues", "Chromatic" };

ToneProcessor::ToneProcessor()
    : AudioProcessor(BusesProperties()
          .withInput("Input", juce::AudioChannelSet::stereo(), true)
          .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      exportFolder(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Bimba-Tone")) {}

ToneProcessor::~ToneProcessor() {
    ++wanted; // a queued render gives up at once
    worker.removeAllJobs(true, 60000);
}

bool ToneProcessor::isBusesLayoutSupported(const BusesLayout& buses) const {
    const auto in = buses.getMainInputChannelSet();
    return in == buses.getMainOutputChannelSet()
        && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

std::shared_ptr<const ToneProcessor::Take> ToneProcessor::take() const {
    const juce::ScopedLock lock(swap);
    return current;
}

std::shared_ptr<const ToneProcessor::Tuned> ToneProcessor::tuned() const {
    const juce::ScopedLock lock(swap);
    return result;
}

bool ToneProcessor::load(const juce::File& file) {
    // shortcut: decodes on the message thread; a few minutes of vocal takes well under a second.
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate < 8000.0 || reader->sampleRate > 384000.0 || reader->lengthInSamples <= 0
        || static_cast<double>(reader->lengthInSamples) > reader->sampleRate * 60.0 * longestMinutes)
        return false;
    auto next = std::make_shared<Take>();
    next->rate = reader->sampleRate;
    next->file = file;
    next->mono = reader->numChannels < 2;
    next->audio.setSize(2, static_cast<int>(reader->lengthInSamples));
    next->audio.clear();
    // An MP3's length is often a guess that runs past the real end, and the read then reports failure.
    const bool complete = reader->read(&next->audio, 0, next->audio.getNumSamples(), 0, true, true);
    if (!complete && next->audio.getMagnitude(0, next->audio.getNumSamples()) <= 0.0f) return false;

    std::shared_ptr<const Tuned> old;
    {
        const juce::ScopedLock lock(swap);
        playing = false;
        position = 0.0;
        current = std::move(next);
        old.swap(result);
    }
    render();
    return true;
}

void ToneProcessor::render() {
    const auto source = take();
    if (source == nullptr) return;
    const int id = ++wanted;
    worker.addJob([this, source, id, notes = mask, band = voice] {
        if (id != wanted.load()) return; // a newer request is queued behind this one
        auto next = std::make_shared<Tuned>();
        next->take = source;
        const auto length = static_cast<size_t>(source->audio.getNumSamples());
        const float* left = source->audio.getReadPointer(0);
        const float* right = source->audio.getReadPointer(1);
        next->pitch = bimba::trackPitch(left, right, length, source->rate, band);
        next->notes = bimba::centreNotes(next->pitch, notes, source->rate);
        next->audio.setSize(2, source->audio.getNumSamples());
        bimba::renderNotes(left, right, next->audio.getWritePointer(0), next->audio.getWritePointer(1), length,
                           source->rate, band, next->notes);
        std::shared_ptr<const Tuned> old = std::move(next);
        {
            const juce::ScopedLock lock(swap);
            if (current == source) result.swap(old);
        }
        finished = id;
    });
}

void ToneProcessor::setKey(int newRoot, int newScale) {
    root = juce::jlimit(0, 11, newRoot);
    shape = juce::jlimit(0, scaleNames.size() - 1, newScale);
    mask = bimba::scaleMask(root, static_cast<bimba::Scale>(shape));
    render();
}

void ToneProcessor::toggleNote(int pitchClass) {
    const auto next = static_cast<uint16_t>(mask ^ (1u << pitchClass));
    if (next == 0) return;
    mask = next;
    render();
}

void ToneProcessor::setRange(bimba::Range next) {
    voice = next;
    render();
}

juce::File ToneProcessor::exportTake() {
    const auto now = tuned();
    if (now == nullptr || busy()) return {};
    if (now == exported && exportedFile.existsAsFile()) return exportedFile;
    if (!exportFolder.createDirectory()) return {};
    // A new name each time: a file already in a project is never overwritten.
    const auto name = now->take->file.getFileNameWithoutExtension() + " (" + keyNames[root] + " " + scaleNames[shape].toLowerCase() + ").wav";
    const auto file = exportFolder.getChildFile(name).getNonexistentSibling();
    bool written = false;
    {
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        if (stream == nullptr) return {};
        juce::WavAudioFormat format;
        const auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions()
            .withSampleRate(now->take->rate)
            .withNumChannels(now->take->mono ? 1 : 2)
            .withBitsPerSample(32)
            .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        written = writer != nullptr && writer->writeFromAudioSampleBuffer(now->audio, 0, now->audio.getNumSamples()) && writer->flush();
    }
    if (!written) {
        file.deleteFile();
        return {};
    }
    exported = now;
    exportedFile = file;
    return file;
}

void ToneProcessor::play(bool on) {
    const auto source = take();
    if (source == nullptr) return;
    if (on && position.load() >= (source->audio.getNumSamples() - 1) / source->rate) position = 0.0;
    playing = on;
}

// Passes audio through; while previewing, plays the take instead.
void ToneProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    if (!playing.load()) return;
    buffer.clear();
    const juce::ScopedTryLock lock(swap);
    if (!lock.isLocked() || current == nullptr) return;
    const bool dry = original.load();
    if (!dry && result == nullptr) return; // still rendering the first time
    const auto& source = dry ? current->audio : result->audio;
    const int length = source.getNumSamples();
    // shortcut: linear resampling, preview only; the exported file is at the take's own rate.
    const double step = current->rate / hostRate;
    double at = position.load() * current->rate;
    for (int i = 0; i < buffer.getNumSamples(); ++i, at += step) {
        const int a = static_cast<int>(at);
        if (a + 1 >= length) {
            playing = false;
            break;
        }
        const float f = static_cast<float>(at - a);
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch) {
            const int from = juce::jmin(ch, 1);
            buffer.setSample(ch, i, source.getSample(from, a) * (1.0f - f) + source.getSample(from, a + 1) * f);
        }
    }
    position = at / current->rate;
}

void ToneProcessor::getStateInformation(juce::MemoryBlock& data) {
    juce::XmlElement xml("BimbaTone");
    xml.setAttribute("key", root);
    xml.setAttribute("scale", shape);
    xml.setAttribute("notes", static_cast<int>(mask));
    xml.setAttribute("range", static_cast<int>(voice));
    if (const auto source = take()) xml.setAttribute("file", source->file.getFullPathName());
    copyXmlToBinary(xml, data);
}

void ToneProcessor::setStateInformation(const void* data, int size) {
    const auto xml = getXmlFromBinary(data, size);
    if (xml == nullptr || !xml->hasTagName("BimbaTone")) return;
    root = juce::jlimit(0, 11, xml->getIntAttribute("key"));
    shape = juce::jlimit(0, scaleNames.size() - 1, xml->getIntAttribute("scale", 1));
    mask = static_cast<uint16_t>(xml->getIntAttribute("notes") & 0x0FFF);
    if (mask == 0) mask = bimba::scaleMask(root, static_cast<bimba::Scale>(shape));
    voice = static_cast<bimba::Range>(juce::jlimit(0, 2, xml->getIntAttribute("range")));
    const juce::String path = xml->getStringAttribute("file");
    if (juce::File::isAbsolutePath(path) && juce::File(path).existsAsFile()) load(juce::File(path));
    else render();
}

juce::AudioProcessorEditor* ToneProcessor::createEditor() { return new ToneEditor(*this); }

void ToneEditor::DragOut::mouseDrag(const juce::MouseEvent& e) {
    if (dragged || e.getDistanceFromDragStart() < 8 || !isEnabled()) return;
    dragged = true;
    const auto out = file();
    if (out.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles({ out.getFullPathName() }, false, this);
}

ToneEditor::ToneEditor(ToneProcessor& p) : AudioProcessorEditor(p), processor(p), plates(art::load()) {
    setLookAndFeel(&look);
    keyBox.addItemList(ToneProcessor::keyNames, 1);
    scaleBox.addItemList(ToneProcessor::scaleNames, 1);
    rangeBox.addItemList({ "Low voice", "Mid voice", "High voice" }, 1);
    keyBox.onChange = [this] { processor.setKey(keyBox.getSelectedItemIndex(), processor.scale()); };
    scaleBox.onChange = [this] { processor.setKey(processor.key(), scaleBox.getSelectedItemIndex()); };
    rangeBox.onChange = [this] { processor.setRange(static_cast<bimba::Range>(rangeBox.getSelectedItemIndex())); };
    for (size_t i = 0; i < noteButtons.size(); ++i) {
        noteButtons[i].setButtonText(ToneProcessor::keyNames[static_cast<int>(i)]);
        noteButtons[i].onClick = [this, i] { processor.toggleNote(static_cast<int>(i)); };
        addAndMakeVisible(noteButtons[i]);
    }
    openButton.onClick = [this] {
        chooser = std::make_unique<juce::FileChooser>("Pick a vocal", juce::File(), "*.wav;*.mp3;*.flac;*.ogg;*.aif;*.aiff");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [this](const juce::FileChooser& c) {
                                 if (c.getResult().existsAsFile()) open(c.getResult());
                             });
    };
    playButton.onClick = [this] { processor.play(!processor.isPlaying()); };
    originalButton.setClickingTogglesState(true);
    originalButton.setToggleState(processor.original, juce::dontSendNotification);
    originalButton.onClick = [this] { processor.original = originalButton.getToggleState(); };
    dragButton.file = [this] { return processor.exportTake(); };
    dragButton.onClick = [this] {
        if (dragButton.dragged) return;
        const auto out = processor.exportTake();
        if (out.existsAsFile()) out.revealToUser();
        else juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Bimba-Tone",
                                                    "Could not write to " + processor.exportFolder.getFullPathName());
    };
    for (auto* c : std::initializer_list<juce::Component*> { &keyBox, &scaleBox, &rangeBox, &openButton, &playButton, &originalButton, &dragButton })
        addAndMakeVisible(c);
    setSize(width, height);
    timerCallback();
    startTimerHz(30);
}

ToneEditor::~ToneEditor() { setLookAndFeel(nullptr); }

void ToneEditor::resized() {
    keyBox.setBounds(16, 268, 84, 32);
    scaleBox.setBounds(108, 268, 180, 32);
    rangeBox.setBounds(296, 268, 130, 32);
    openButton.setBounds(434, 268, 222, 32);
    for (size_t i = 0; i < noteButtons.size(); ++i)
        noteButtons[i].setBounds(16 + static_cast<int>(i) * 640 / 12, 308, 640 / 12 - 2, 30);
    playButton.setBounds(16, 454, 130, 40);
    originalButton.setBounds(154, 454, 170, 40);
    dragButton.setBounds(332, 454, 324, 40);
}

void ToneEditor::open(const juce::File& file) {
    if (!processor.load(file))
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Bimba-Tone",
                                               "Could not read that file (WAV, MP3, FLAC, OGG or AIFF, up to 20 minutes).");
}

bool ToneEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    // Not our own export: letting go of a drag over this window must not tune it twice.
    return files.size() == 1 && !juce::File(files[0]).isAChildOf(processor.exportFolder)
        && juce::File(files[0]).hasFileExtension("wav;mp3;flac;ogg;aif;aiff");
}

void ToneEditor::filesDropped(const juce::StringArray& files, int, int) { open(juce::File(files[0])); }

void ToneEditor::mouseDown(const juce::MouseEvent& e) {
    const auto area = pitchArea();
    if (const auto source = processor.take(); source != nullptr && area.contains(e.getPosition()))
        processor.seek(source->audio.getNumSamples() / source->rate * (e.x - area.getX()) / area.getWidth());
}

void ToneEditor::timerCallback() {
    time += 1.0f / 30.0f;
    keyBox.setSelectedItemIndex(processor.key(), juce::dontSendNotification);
    scaleBox.setSelectedItemIndex(processor.scale(), juce::dontSendNotification);
    rangeBox.setSelectedItemIndex(static_cast<int>(processor.range()), juce::dontSendNotification);
    for (size_t i = 0; i < noteButtons.size(); ++i)
        noteButtons[i].setToggleState(((processor.notes() >> i) & 1) != 0, juce::dontSendNotification);
    const bool loaded = processor.take() != nullptr, ready = processor.tuned() != nullptr && !processor.busy();
    playButton.setEnabled(loaded);
    playButton.setButtonText(processor.isPlaying() ? "STOP" : "PLAY");
    originalButton.setEnabled(loaded);
    dragButton.setEnabled(ready);
    repaint();
}

void ToneEditor::paint(juce::Graphics& g) {
    using namespace neon;
    g.fillAll(panelColour);
    art::paint(g, plates, time, "BIMBA-TONE");
    g.setColour(pink);
    g.fillRect(0, art::height, width, 2);
    paintPitch(g, pitchArea());

    const auto source = processor.take();
    juce::String status = "Drop your whole vocal here";
    if (source != nullptr)
        status = processor.busy() ? "Centring " + source->file.getFileName() + "..."
                                  : source->file.getFileName() + "  -  drag it back to the start of the vocal in the playlist";
    g.setColour(dimText);
    g.setFont(bold(13.0f));
    g.drawFittedText(status, 16, 498, width - 32, 20, juce::Justification::centred, 1);
}

// Sung pitch in grey, held notes in pink.
void ToneEditor::paintPitch(juce::Graphics& g, juce::Rectangle<int> area) {
    using namespace neon;
    g.setColour(wellColour);
    g.fillRoundedRectangle(area.toFloat(), 8.0f);
    const auto now = processor.tuned();
    if (now == nullptr || now->notes.empty()) return;

    int low = 127, high = 0;
    for (const int note : now->notes)
        if (note >= 0) {
            low = juce::jmin(low, note);
            high = juce::jmax(high, note);
        }
    if (high < low) return;
    const float bottom = static_cast<float>(low - 2), span = static_cast<float>(high - low + 4);
    auto y = [&](float midi) { return area.getBottom() - (juce::jlimit(bottom, bottom + span, midi) - bottom) / span * area.getHeight(); };
    for (int x = 0; x < area.getWidth(); ++x) {
        const size_t hop = static_cast<size_t>(x) * now->notes.size() / static_cast<size_t>(area.getWidth());
        if (now->notes[hop] < 0) continue;
        const float at = static_cast<float>(area.getX() + x);
        g.setColour(dimText.withAlpha(0.6f));
        g.fillRect(at, y(now->pitch[hop]) - 1.0f, 1.0f, 2.0f);
        g.setColour(pink);
        g.fillRect(at, y(static_cast<float>(now->notes[hop])) - 2.5f, 1.0f, 5.0f);
    }
    const double seconds = now->audio.getNumSamples() / now->take->rate;
    g.setColour(juce::Colours::white);
    g.fillRect(area.getX() + static_cast<float>(processor.playSeconds() / seconds * area.getWidth()),
               static_cast<float>(area.getY()), 1.5f, static_cast<float>(area.getHeight()));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ToneProcessor(); }
