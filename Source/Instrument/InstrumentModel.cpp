/*
  ==============================================================================

    InstrumentModel.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "InstrumentModel.h"
#include "InstrumentWriters.h"

#include <map>

namespace sampleworks::instrument
{

void Instrument::autoMap(std::vector<Zone>& zones)
{
    if (zones.empty())
        return;

    // Zones without a known root get consecutive keys from C1
    int next = 36;
    for (auto& z : zones)
        if (z.root < 0 || z.root > 127)
            z.root = juce::jmin(127, next++);

    std::stable_sort(zones.begin(), zones.end(), [](const Zone& a, const Zone& b) { return a.root < b.root; });

    // Each root reaches half way to its neighbours; equal roots share the range (a layer)
    std::vector<int> roots;
    for (auto& z : zones)
        if (roots.empty() || roots.back() != z.root)
            roots.push_back(z.root);
    for (auto& z : zones)
    {
        const auto it = std::find(roots.begin(), roots.end(), z.root);
        const auto i = (size_t) std::distance(roots.begin(), it);
        z.keyLow = i == 0 ? 0 : (roots[i - 1] + z.root) / 2 + 1;
        z.keyHigh = i + 1 == roots.size() ? 127 : (z.root + roots[i + 1]) / 2;
        z.velLow = 1;
        z.velHigh = 127;
    }
}

juce::StringArray savableFormats()
{
    return writers::extensions();
}

juce::String formatDescription(const juce::String& format)
{
    return writers::description(format);
}

juce::String formatExtension(const juce::String& format)
{
    return writers::fileExtension(format);
}

juce::Result saveInstrument(const Instrument& instrument, const juce::File& destination, const juce::String& format)
{
    if (instrument.zones.empty())
        return juce::Result::fail("The instrument has no zones.");
    return writers::write(instrument, destination, format);
}

} // namespace sampleworks::instrument
