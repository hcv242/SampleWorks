/*
  ==============================================================================

    InstrumentReadersMore.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Helpers shared by the readers of formats whose zones point at sample
    files (or at parts of them): the zones are collected as Regions, then
    emitRegions loads each distinct sample part once and hands it over with
    the zones which play it.

  ==============================================================================
*/

#pragma once

#include "InstrumentReaders.h"
#include <memory>
#include <vector>

namespace sampleworks::instruments::more
{

struct Region
{
    juce::File file;                                // the sample file, or
    std::shared_ptr<juce::MemoryBlock> data;        // its bytes (from an archive)
    juce::String dataKey;                           // identifies `data` (entry name)
    std::shared_ptr<ExtractedSample> audio;         // or the decoded audio itself (key: dataKey)
    juce::String name;                              // sample name (default: the file's)

    juce::int64 start = 0, end = -1;                // part of the sample played (end exclusive; -1: to the end)
    juce::int64 cutFromEnd = 0;                     // ...when to the end: less this much
    bool reverse = false;                           // that part played backwards
    int loopStart = -1, loopEnd = -1;               // in the file, end inclusive; -1: none given
    int loopType = 0;                               // 0 forward, 1 alternating
    int loopCrossfade = 0;                          // its length in samples
    bool loopFromFile = true;                       // no loop given: use the file's own
    bool tuneFromFile = false;                      // add the tuning of the file's smpl pitch

    ZoneMapping zone;                               // root -1: the file's; tuneCents: total playback tuning
};

juce::Result emitRegions(std::vector<Region>& regions, const SampleSink& sink, const ProgressCallback& progress,
                         const juce::String& formatName);

/** `path` relative to `folder` (or absolute); if missing, a file of that name
    below the folder `levelsUp` levels up. */
juce::File findSampleFile(const juce::File& folder, const juce::String& path, int levelsUp);

std::unique_ptr<juce::XmlElement> parseXml(const juce::String& text);

/** "-3dB", or a linear amplitude (1 = 0 dB), in dB. */
double volumeToDb(const juce::String& text);

} // namespace sampleworks::instruments::more
