/*
  ==============================================================================

    BundledTemplates.h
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

/** The folder of the built-in templates of a kind ("Keymaps" or "Toolbars"):
    in the app bundle (macOS) or beside the executable, else a copy of the
    templates built into the app, written to the user's application data
    folder (so the default shortcuts and toolbars always exist). */
juce::File getBundledTemplatesFolder(const juce::String& kind);

} // namespace sampleworks
