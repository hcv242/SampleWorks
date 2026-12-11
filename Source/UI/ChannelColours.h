/*
  ==============================================================================

    ChannelColours.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The waveform colour of each channel, shared by the main editor and the
    Loop Editor: blue for left / mono, red for right, then green and amber.

  ==============================================================================
*/

#pragma once

#include <juce_graphics/juce_graphics.h>

namespace sampleworks
{
    inline juce::Colour channelColour(int channel)
    {
        static const juce::Colour colours[] { juce::Colour(0xff5b8fe0),    // L / mono: blue
                                              juce::Colour(0xffe05a5a),    // R: red
                                              juce::Colour(0xff5ec27a),    // green
                                              juce::Colour(0xffd8a24a) };  // amber
        return colours[(channel < 0 ? 0 : channel) % 4];
    }
}
