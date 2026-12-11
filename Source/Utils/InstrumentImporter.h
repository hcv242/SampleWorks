/*
  ==============================================================================

    InstrumentImporter.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace sampleworks
{

/**
 * Opens sampler instruments -- GigaStudio .gig, DLS, SoundFont .sf2, SFZ and
 * Akai S1000/S3000 disk images (.iso/.img) -- with the native readers in
 * InstrumentReaders: every sample is written as a WAV file (root note, tuning
 * and loop in the smpl chunk) into "<instrument> samples" next to the file,
 * and SampleWorks opens those.
 */
class InstrumentImporter
{
public:
    /** Extensions (no dots) of the instrument formats this can open. */
    static juce::StringArray getExtensions();

    static bool isInstrumentFile(const juce::File& file);

    /** Extracts the samples of `instrument` (asynchronously, with a progress
        window) and calls `openSamples` on the message thread with the WAV
        files to open. Shows its own messages on failure. */
    static void import(const juce::File& instrument,
                       std::function<void(const juce::Array<juce::File>&)> openSamples);

    /** At most this many extracted samples are opened at once; the rest stay
        in the output folder, which is then shown. */
    static constexpr int kMaxSamplesToOpen = 32;
};

} // namespace sampleworks
