/*
  ==============================================================================

    SamplerExport.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include "SamplerModel.h"

namespace sampler
{

/** The formats a program can be exported to (SampleWorks' instrument writers),
    with their descriptions and file extensions. */
juce::StringArray exportFormats();
juce::String exportFormatDescription(const juce::String& format);
juce::String exportFormatExtension(const juce::String& format);

/** Writes the program in @p format: each zone's sample as it plays (from its
    start to its end, the loop crossfade written in, the loop points in the
    file), with its keys, velocities, root, tuning, level, pan, round robin and
    loop. Samples go where the format keeps them (next to the file, or inside). */
juce::Result exportProgram(const Program& program, const juce::File& destination, const juce::String& format);

} // namespace sampler
