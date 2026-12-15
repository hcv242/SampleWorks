/*
  ==============================================================================

    SamplerLook.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The look of a rack instrument: a warm charcoal chassis with engraved
    section labels, machined knob caps on a tick scale, and recessed amber
    phosphor read-outs for values and the waveform.

  ==============================================================================
*/

#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

namespace sampler
{

namespace palette
{
    const juce::Colour chassis   { 0xff1b1a17 };
    const juce::Colour panel     { 0xff23221e };
    const juce::Colour rule      { 0xff3b3933 };
    const juce::Colour engraved  { 0xff9c968a };   // labels
    const juce::Colour silk      { 0xffe9e2d2 };   // bright labels
    const juce::Colour lcd       { 0xff0f0d09 };
    const juce::Colour lcdEdge   { 0xff050403 };
    const juce::Colour amber     { 0xffffb341 };   // phosphor: values, waveform, active
    const juce::Colour amberDim  { 0xff7a5520 };
    const juce::Colour loop      { 0xff58c4b4 };   // loop region and points
    const juce::Colour marker    { 0xffe8573f };   // sample start / end
}

class SamplerLook : public juce::LookAndFeel_V4
{
public:
    SamplerLook();

    static juce::Font labelFont(float height = 10.5f);   // engraved, spaced capitals
    static juce::Font valueFont(float height = 12.0f);   // read-outs (monospaced)

    /** Engraved text: dark shadow under the letters. */
    static void drawEngraved(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                             juce::Justification just, juce::Colour colour = palette::engraved, float height = 10.5f);
    /** A recessed read-out window. */
    static void drawLcd(juce::Graphics& g, juce::Rectangle<float> area);
    /** A section: its title engraved on a rule across the top. */
    static void drawSection(juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title);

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
