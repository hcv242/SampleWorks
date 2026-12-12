/*
  ==============================================================================

    InstrumentWritersMore.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include "InstrumentModel.h"
#include <map>

/** Helpers shared by the writers of InstrumentWritersMore*.cpp. */
namespace sampleworks::instrument::writers::more
{

bool loadAudio(const juce::File& file, juce::AudioBuffer<float>& audio, double& sampleRate);
juce::AudioBuffer<float> resample(const juce::AudioBuffer<float>& audio, double fromRate, double toRate);

/** The first zone which plays each sample file (by full path). */
std::map<juce::String, const Zone*> firstZoneOfSample(const Instrument& instrument);

/** `source` as a WAV with the zone's root note, tuning (as the pitch
    fraction) and loop in its smpl chunk. */
juce::Result writeWavWithZone(const juce::File& source, const Zone& zone, const juce::File& destination);

juce::String xmlText(const juce::XmlElement& root, bool standalone);

/** The audio as FLAC (16 or 24 bit). */
bool encodeFlac(const juce::AudioBuffer<float>& audio, double sampleRate, int bits, juce::MemoryBlock& out);

} // namespace sampleworks::instrument::writers::more
