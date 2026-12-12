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
#include <map>
#include <vector>

namespace sampleworks::instrument::writers
{

/** The formats an instrument can be written in: identifiers, which are the
    extension (no dot) except for formats which share one (deluge, blackbox). */
juce::StringArray extensions();
juce::String description(const juce::String& format);
juce::String fileExtension(const juce::String& format);

/** Writes the instrument in `format` (empty: by `destination`'s extension). */
juce::Result write(const Instrument& instrument, const juce::File& destination, const juce::String& format = {});

juce::Result writeSfz(const Instrument& instrument, const juce::File& destination);
juce::Result writeBitwig(const Instrument& instrument, const juce::File& destination);
juce::Result writeSf2(const Instrument& instrument, const juce::File& destination);
juce::Result writeDls(const Instrument& instrument, const juce::File& destination);
juce::Result writeAkp(const Instrument& instrument, const juce::File& destination);
juce::Result writeAbleton(const Instrument& instrument, const juce::File& destination);

/** A name usable as a file name everywhere. */
juce::String safeName(const juce::String& name);

// Writers of InstrumentWritersMore.cpp
juce::Result writeDecentSampler(const Instrument& instrument, const juce::File& destination);
juce::Result writeTalSampler(const Instrument& instrument, const juce::File& destination);
juce::Result writeBlackbox(const Instrument& instrument, const juce::File& destination);
juce::Result writeDeluge(const Instrument& instrument, const juce::File& destination);
juce::Result writeBliss(const Instrument& instrument, const juce::File& destination);
juce::Result writeRenoise(const Instrument& instrument, const juce::File& destination);
juce::Result writeDirectWave(const Instrument& instrument, const juce::File& destination);
juce::Result writeDirectWaveBank(const Instrument& instrument, const juce::File& destination);
juce::Result writeOmnisphere(const Instrument& instrument, const juce::File& destination);
juce::Result writeNnxt(const Instrument& instrument, const juce::File& destination);
juce::Result writePolyend(const Instrument& instrument, const juce::File& destination);
juce::Result writeSp404(const Instrument& instrument, const juce::File& destination);
juce::Result writeMc707(const Instrument& instrument, const juce::File& destination);
juce::Result writeZenCore(const Instrument& instrument, const juce::File& destination);

namespace detail
{
    /** The distinct sample files of the zones, each with a unique file name. */
    struct SampleSet
    {
        std::vector<juce::File> files;
        std::vector<juce::String> names;   // unique file names (with extension)
        std::map<juce::String, size_t> indexOf;

        explicit SampleSet(const Instrument& instrument);
        const juce::String& nameOf(const Zone& z) const { return names[indexOf.at(z.sample.getFullPathName())]; }
    };

    juce::Result copySamples(const SampleSet& set, const juce::File& folder);
    juce::int64 lengthOf(const juce::File& f);
}

} // namespace sampleworks::instrument::writers
