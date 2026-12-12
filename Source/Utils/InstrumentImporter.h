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
#include "../Instrument/InstrumentModel.h"

namespace sampleworks
{

/**
 * Opens sampler instruments -- GigaStudio .gig, DLS, SoundFont .sf2, SFZ and
 * Akai S1000/S3000 disk images (.iso/.img) -- with the native readers in
 * InstrumentReaders: every sample is written as a WAV file (root note, tuning
 * and loop in the smpl chunk) into a temporary folder (the instrument
 * cache), and SampleWorks opens those. The cache is cleared when SampleWorks
 * quits (and when it starts, after a crash): an edited sample is kept with
 * Save As, an instrument with the Instrument Editor's Save As.
 */
class InstrumentImporter
{
public:
    /** Extensions (no dots) of the instrument formats this can open. */
    static juce::StringArray getExtensions();

    static bool isInstrumentFile(const juce::File& file);

    /** Extracts the samples of `instrument` (asynchronously, with a progress
        window) and calls `done` on the message thread with the WAV files and
        the instrument's zone mapping (formats whose mapping is not read are
        spread by root note). Shows its own messages on failure. */
    static void import(const juce::File& instrument,
                       std::function<void(const juce::Array<juce::File>&, const instrument::Instrument&)> done);

    /** The temporary folder the samples are extracted into. */
    static juce::File getCacheFolder();

    /** True for a file in the cache (saving it in place would be lost on quit). */
    static bool isInCache(const juce::File& file);

    /** Deletes the cache (on quit, and on start after a crash). */
    static void clearCache();
};

} // namespace sampleworks
