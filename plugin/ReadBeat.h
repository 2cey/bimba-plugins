// Reads a beat file for key and tempo analysis. Used by both plugins.
#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

/** Up to the first 90 seconds as mono in channel 0. False if nothing could be decoded. */
inline bool readBeat(const juce::File& file, juce::AudioBuffer<float>& audio, double& sampleRate) {
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate <= 0) return false;
    sampleRate = reader->sampleRate;
    const int length = static_cast<int>(juce::jmin<juce::int64>(reader->lengthInSamples, static_cast<juce::int64>(sampleRate * 90.0)));
    if (length <= 0) return false;
    audio.setSize(2, length);
    audio.clear();
    // An MP3's length is often a guess that runs past the real end, and the read then reports
    // failure although everything up to there was decoded.
    const bool complete = reader->read(&audio, 0, length, 0, true, true);
    if (!complete && audio.getMagnitude(0, length) <= 0.0f) return false;
    audio.addFrom(0, 0, audio, 1, 0, length);
    audio.applyGain(0, 0, length, 0.5f);
    return true;
}
