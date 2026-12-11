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
 * Opens sampler instruments and monoliths -- GigaStudio .gig, Kontakt
 * .nki/.nkm, SoundFont .sf2, DLS, EXS24, SFZ, Akai/E-mu/Roland/Ensoniq/Casio
 * disk images and many more -- by running ConvertWithMoss
 * (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0, by Jürgen Moßgraber)
 * as a separate program: it writes every sample of the instrument as a WAV
 * file (with its loop in the smpl chunk) and SampleWorks opens those.
 *
 * ConvertWithMoss is a Java application, so it is not built into SampleWorks;
 * the user installs it once and SampleWorks finds it (or asks where it is).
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

    /** ConvertWithMoss source-format names (its -s option) for an extension;
        more than one when the extension is shared (e.g. disk images). Each
        entry is { cliName, displayName }. Exposed for tests. */
    static juce::Array<std::pair<juce::String, juce::String>> sourceFormatsFor(const juce::String& extension);
};

} // namespace sampleworks
