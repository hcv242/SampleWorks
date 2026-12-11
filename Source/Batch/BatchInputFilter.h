/*
  ==============================================================================

    BatchInputFilter.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2026 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_core/juce_core.h>
#include "../Audio/AudioFileManager.h"

namespace sampleworks
{

/**
 * Wildcard filter for batch-processor input files: everything SampleWorks can
 * open, per AudioFileManager (the single source of truth -- includes AIFF
 * everywhere and *.m4a on macOS).
 */
inline juce::String batchInputWildcard()
{
    // Single audio files only: sampler instruments (.gig, .nki, ...) are
    // unpacked into many samples, which the batch processor does not do.
    return "*." + AudioFileManager::getAudioExtensions().joinIntoString(";*.");
}

/** True if the file's extension is accepted as batch-processor input. */
inline bool isBatchInputFile(const juce::File& file)
{
    return file.hasFileExtension(AudioFileManager::getAudioExtensions().joinIntoString(";"));
}

} // namespace sampleworks
