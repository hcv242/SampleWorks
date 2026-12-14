/*
  ==============================================================================

    TempoInfo.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_core/juce_core.h>

namespace sampleworks
{

/** The tempo of an audio file, if it says one. */
struct TempoInfo
{
    double bpm = 0.0;          // 0 when unknown
    int beatsPerBar = 4;
    juce::String source;       // where it came from, e.g. "ACID chunk", "file name"

    bool isValid() const { return bpm > 0.0; }
};

/** Looks for the tempo of an audio file: in its metadata (a WAV's ACID chunk
    or iXML, an AIFF's Apple Loops basc chunk, an MP3's ID3 TBPM, a FLAC's or
    Ogg's BPM comment), else in its name ("120bpm", "Loop_120_Am"). The
    length in seconds turns a beat count into a tempo where only that is
    stored. */
TempoInfo readTempoInfo(const juce::File& file, double lengthSeconds);

/** The tempo in a file name: "128bpm", "128 BPM", or a lone number from 60
    to 200 between separators ("AHV_120_A#m_Vocal"). 0 when none. */
double tempoFromFileName(const juce::String& name);

} // namespace sampleworks
