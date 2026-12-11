/*
  ==============================================================================

    ToolbarIconButton.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The one look of every toolbar button (transport, fades, zoom, file,
    edit...): a minimal rounded button with a quiet fill and the theme's
    border, its icon at one size.

  ==============================================================================
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "ThemeManager.h"

namespace sampleworks
{
    /** The icon area inside a toolbar button (JUCE's DrawableButton would
        shrink the icon to half the button whenever it draws a background). */
    inline juce::Rectangle<float> toolbarIconBounds(juce::Rectangle<int> buttonBounds)
    {
        return buttonBounds.toFloat().reduced(4.0f, 5.0f);
    }

    /** The background every toolbar button draws (same as the look-and-feel's
        button background, so transport and command buttons match). */
    inline void drawToolbarButtonBackground(juce::Graphics& g, juce::Rectangle<float> bounds,
                                            bool highlighted, bool down, bool on = false)
    {
        const auto& theme = ThemeManager::getInstance().getCurrent();
        auto base = on ? theme.selection : theme.panelAlternate;
        const bool light = base.getPerceivedBrightness() > 0.5f;
        if (down)
            base = light ? base.darker(0.18f) : base.brighter(0.30f);
        else if (highlighted)
            base = light ? base.darker(0.08f) : base.brighter(0.18f);

        bounds = bounds.reduced(0.5f);
        g.setColour(base);
        g.fillRoundedRectangle(bounds, 4.0f);
        g.setColour(theme.border);
        g.drawRoundedRectangle(bounds, 4.0f, 1.0f);
    }
}

/** A toolbar icon button: the icon at the shared toolbar size. */
class ToolbarIconButton : public juce::DrawableButton
{
public:
    using juce::DrawableButton::DrawableButton;
    juce::Rectangle<float> getImageBounds() const override
    {
        return sampleworks::toolbarIconBounds(getLocalBounds());
    }
};
