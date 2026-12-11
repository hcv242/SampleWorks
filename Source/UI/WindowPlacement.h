/*
  ==============================================================================

    WindowPlacement.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace sampleworks
{

/** Centres a top-level window on the screen it is on (the main one if none),
    shrunk to fit that screen's usable area if it is bigger. */
inline void centreOnScreen(juce::Component& window)
{
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* display = displays.getDisplayForRect(window.getScreenBounds());
    if (display == nullptr)
        display = displays.getPrimaryDisplay();
    if (display == nullptr)
        return;
    const auto area = display->userArea.reduced(8);
    const int w = juce::jmin(window.getWidth(), area.getWidth());
    const int h = juce::jmin(window.getHeight(), area.getHeight());
    window.setBounds(area.getCentreX() - w / 2, area.getCentreY() - h / 2, w, h);
}

/** Centres the top-level window holding `content` (after its size changed). */
inline void centreParentWindowOnScreen(juce::Component& content)
{
    if (auto* top = content.getTopLevelComponent(); top != nullptr && top != &content && top->isOnDesktop())
        centreOnScreen(*top);
}

} // namespace sampleworks
