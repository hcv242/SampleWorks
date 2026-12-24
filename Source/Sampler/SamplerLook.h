/*
  ==============================================================================

    SamplerLook.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The look: one flat mid-grey panel divided into sections by hairlines, each
    with a title strip; grey knobs with a thin coloured arc for the value, all
    the same size on one grid; inset displays and fields; small switches.

  ==============================================================================
*/

#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

namespace sampler
{

namespace palette
{
    /** The colour schemes: Graphite (a mid grey, muted colours) and Print
        (charcoal, cream type, blue and vermilion, like a printed sleeve). */
    enum class Theme { Graphite, Print };
    inline constexpr int numThemes = 2;
    juce::String themeName(Theme);

    // The current theme's colours (set by setTheme)
    inline juce::Colour chassis, panel, panelEdge, rule, engraved, silk, lcd, lcdEdge, field, track, shadow;
    inline const juce::Colour selection { 0xff4f7dff };   // selected audio: a deeper blue than Print's loop
    inline juce::Colour amber, amberDim, loop, marker, lavender, sky, butter;   // the accents
    inline juce::Colour frame, title, brand, grain;   // section outlines, section titles, the name, the paper's grain (transparent: none)
    inline juce::Colour knob, heavyKnob, whiteKey, blackKey, wave, envelope;
    inline bool dark = false;
    inline Theme theme = Theme::Graphite;

    void setTheme(Theme);
    /** The scheme chosen last (kept for every Sampler on this computer). */
    Theme savedTheme();
    void saveTheme(Theme);
}

class SamplerLook : public juce::LookAndFeel_V4
{
public:
    SamplerLook();
    /** Re-reads the palette (after palette::setTheme). */
    void applyTheme();
    /** Paper grain over an area (Print), nothing for a theme without grain. */
    static void drawGrain(juce::Graphics& g, juce::Rectangle<int> area);
    /** A dark, heavy knob (like a main control). */
    static void setHeavy(juce::Component& c) { c.getProperties().set("heavy", true); }

    static juce::Font labelFont(float height = 10.5f);   // engraved, spaced capitals
    static juce::Font valueFont(float height = 12.0f);   // read-outs (monospaced)

    /** Engraved text: dark shadow under the letters. */
    static void drawEngraved(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                             juce::Justification just, juce::Colour colour = palette::engraved, float height = 10.5f);
    /** A recessed read-out window. */
    static void drawLcd(juce::Graphics& g, juce::Rectangle<float> area);
    /** A section: a rounded panel, its title (with a dot of its colour) at the top left. */
    static void drawSection(juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title,
                            juce::Colour accent = palette::amber);
    /** A raised value field (white pill). */
    static void drawField(juce::Graphics& g, juce::Rectangle<float> area, bool enabled = true);
    /** The colour a component asked for (its "accent" property), else pink. */
    static juce::Colour accentOf(const juce::Component& c);
    static void setAccent(juce::Component& c, juce::Colour colour) { c.getProperties().set("accent", (juce::int64) colour.getARGB()); }

    void drawRotarySlider(juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                          float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;
    void drawComboBox(juce::Graphics&, int width, int height, bool isButtonDown,
                      int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override { return valueFont(12.5f); }
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    void drawPopupMenuBackground(juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem(juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                           bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                           const juce::String& shortcutKeyText, const juce::Drawable* icon, const juce::Colour* textColour) override;
    juce::Font getPopupMenuFont() override { return valueFont(13.0f); }
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void drawToggleButton(juce::Graphics&, juce::ToggleButton&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void fillTextEditorBackground(juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline(juce::Graphics&, int, int, juce::TextEditor&) override {}
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return labelFont(11.0f); }
};

} // namespace sampler
