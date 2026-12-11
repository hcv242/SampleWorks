/*
  ==============================================================================

    PluginUIScale.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "../Utils/Settings.h"

namespace sampleworks
{
    /** Remembered GUI size (1.0 = the plugin's own size) for one plugin. */
    inline juce::String pluginUIScaleKey(const juce::PluginDescription& d)
    {
        return "plugins.uiScale." + d.createIdentifierString();
    }

    /** Analog Obsession GUIs draw at half the size of their window here, so
        they default to 200%; every other plugin defaults to 100%. */
    inline float defaultPluginUIScale(const juce::PluginDescription& d)
    {
        // The maker is written "AnalogObsession", "Analog Obsession", ...
        const auto maker = d.manufacturerName.removeCharacters(" _-.").toLowerCase();
        return maker.contains("analogobsession") ? 2.0f : 1.0f;
    }

    inline float pluginUIScale(const juce::PluginDescription& d)
    {
        const double s = static_cast<double>(Settings::getInstance().getSetting(
            pluginUIScaleKey(d), static_cast<double>(defaultPluginUIScale(d))));
        return juce::jlimit(0.5f, 3.0f, static_cast<float>(s));
    }

    inline void setPluginUIScale(const juce::PluginDescription& d, float scale)
    {
        Settings::getInstance().setSetting(pluginUIScaleKey(d), static_cast<double>(scale));
    }
}
