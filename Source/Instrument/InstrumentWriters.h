/*
  ==============================================================================

    InstrumentWriters.h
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

namespace sampleworks::instrument::writers
{

/** The formats an instrument can be written in (extensions, no dot). */
juce::StringArray extensions();
juce::String description(const juce::String& extension);

/** Writes the instrument in the format of `destination`'s extension. */
juce::Result write(const Instrument& instrument, const juce::File& destination);

juce::Result writeSfz(const Instrument& instrument, const juce::File& destination);
juce::Result writeBitwig(const Instrument& instrument, const juce::File& destination);
juce::Result writeSf2(const Instrument& instrument, const juce::File& destination);
juce::Result writeDls(const Instrument& instrument, const juce::File& destination);
juce::Result writeAkp(const Instrument& instrument, const juce::File& destination);
juce::Result writeAbleton(const Instrument& instrument, const juce::File& destination);

/** A name usable as a file name everywhere. */
juce::String safeName(const juce::String& name);

} // namespace sampleworks::instrument::writers
