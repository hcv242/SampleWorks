/*
  ==============================================================================

    InstrumentModel.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <vector>

namespace sampleworks::instrument
{

/** One zone of a multi-sample: a sample mapped to a key and velocity range. */
struct Zone
{
    juce::File sample;          // WAV file of the zone
    juce::String name;
    int keyLow = 0, keyHigh = 127;
    int velLow = 1, velHigh = 127;
    int root = 60;              // the key at which the sample plays at its recorded pitch
    int tuneCents = 0;          // fine tuning applied on playback (-99..99)
    double volumeDb = 0.0;
    double pan = 0.0;           // -1 left .. 1 right
    int roundRobin = 0;         // 0 = always plays, 1..n = position in the round-robin cycle
    juce::String group;
    int loopStart = -1;         // -1 = no loop
    int loopEnd = -1;           // last sample of the loop (inclusive)
    int loopType = 0;           // 0 forward, 1 alternating
    bool hasLoop() const { return loopStart >= 0 && loopEnd > loopStart; }
};

struct Instrument
{
    juce::String name;
    std::vector<Zone> zones;

    /** Length of the round-robin cycle (the highest position used). */
    int roundRobinLength() const
    {
        int n = 0;
        for (auto& z : zones) n = std::max(n, z.roundRobin);
        return n;
    }

    /** Spreads zones which only know their root: each covers the keys up to
        half way to the next root (velocity 1..127). Zones are sorted by root. */
    static void autoMap(std::vector<Zone>& zones);
};

/** Formats an instrument can be saved in (file extension without dot). */
juce::StringArray savableFormats();
juce::String formatDescription(const juce::String& format);
/** The file extension (no dot) a format is saved with. */
juce::String formatExtension(const juce::String& format);

/** Saves `instrument` as `destination` (the format follows its extension).
    Samples are written next to it in "<name> samples" where the format keeps
    them outside the file. */
juce::Result saveInstrument(const Instrument& instrument, const juce::File& destination,
                            const juce::String& format = {});

} // namespace sampleworks::instrument
