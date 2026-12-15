/*
  ==============================================================================

    SamplerLook.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerLook.h"

namespace sampler
{

using namespace palette;

SamplerLook::SamplerLook()
{
    setColour(juce::ResizableWindow::backgroundColourId, chassis);
    setColour(juce::ComboBox::textColourId, amber);
    setColour(juce::ComboBox::arrowColourId, amber);
    setColour(juce::PopupMenu::textColourId, silk);
    setColour(juce::PopupMenu::highlightedTextColourId, lcd);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, amber);
    setColour(juce::PopupMenu::backgroundColourId, lcd);
    setColour(juce::TextButton::textColourOffId, engraved);
    setColour(juce::TextButton::textColourOnId, amber);
    setColour(juce::Label::textColourId, amber);
    setColour(juce::Label::textWhenEditingColourId, amber);
    setColour(juce::TextEditor::textColourId, amber);
    setColour(juce::TextEditor::highlightColourId, amberDim);
    setColour(juce::TextEditor::highlightedTextColourId, silk);
    setColour(juce::CaretComponent::caretColourId, amber);
    setColour(juce::Slider::textBoxTextColourId, amber);
    setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, amber.withAlpha(0.8f));
    setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, amber.withAlpha(0.25f));
    setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour(0xff8f897b));
    setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xffe4dccb));
    setColour(juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour(0xff151412));
    setColour(juce::MidiKeyboardComponent::shadowColourId, juce::Colours::black.withAlpha(0.35f));
    setColour(juce::MidiKeyboardComponent::textLabelColourId, juce::Colour(0xff6d675c));
}

juce::Font SamplerLook::labelFont(float height)
{
    return juce::Font(juce::FontOptions(height, juce::Font::bold)).withExtraKerningFactor(0.12f);
}

juce::Font SamplerLook::valueFont(float height)
{
    return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), height, juce::Font::plain));
}

void SamplerLook::drawEngraved(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                               juce::Justification just, juce::Colour colour, float height)
{
    g.setFont(labelFont(height));
    g.setColour(juce::Colours::black.withAlpha(0.6f));
    g.drawFittedText(text.toUpperCase(), area.translated(0.0f, 1.0f).toNearestInt(), just, 1, 0.75f);
    g.setColour(colour);
    g.drawFittedText(text.toUpperCase(), area.toNearestInt(), just, 1, 0.75f);
}

void SamplerLook::drawLcd(juce::Graphics& g, juce::Rectangle<float> area)
{
    g.setColour(lcdEdge);
    g.fillRoundedRectangle(area, 2.0f);
    g.setColour(lcd);
    g.fillRoundedRectangle(area.reduced(1.0f), 1.5f);
    // Inner shadow along the top edge, a faint lip along the bottom
    g.setColour(juce::Colours::black.withAlpha(0.5f));
    g.drawHorizontalLine((int) area.getY() + 1, area.getX() + 1.0f, area.getRight() - 1.0f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawHorizontalLine((int) area.getBottom(), area.getX() + 1.0f, area.getRight() - 1.0f);
}

void SamplerLook::drawSection(juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title)
{
    // Panel face with a machined edge
    g.setColour(panel);
    g.fillRect(area);
    g.setColour(juce::Colours::white.withAlpha(0.05f));
    g.drawHorizontalLine((int) area.getY(), area.getX(), area.getRight());
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.drawHorizontalLine((int) area.getBottom() - 1, area.getX(), area.getRight());

    if (title.isNotEmpty())
    {
        const auto font = labelFont(10.5f);
        const float textWidth = juce::GlyphArrangement::getStringWidth(font, title.toUpperCase()) + 4.0f;
        const auto line = area.removeFromTop(18.0f).reduced(8.0f, 0.0f);
        drawEngraved(g, title, line.withWidth(textWidth), juce::Justification::centredLeft, silk.withAlpha(0.85f));
        g.setColour(rule);
        g.fillRect(juce::Rectangle<float>(line.getX() + textWidth + 6.0f, line.getCentreY(), line.getWidth() - textWidth - 6.0f, 1.0f));
    }
}

void SamplerLook::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float pos,
                                   float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float>((float) x, (float) y, (float) width, (float) height).reduced(2.0f);
    const float size = juce::jmin(bounds.getWidth(), bounds.getHeight());
    const auto centre = bounds.getCentre();
    const float outer = size * 0.5f;
    const float capRadius = outer * 0.62f;
    const bool bipolar = slider.getProperties().getWithDefault("bipolar", false);

    // The scale: ticks round the cap, the value as a lit arc
    for (int i = 0; i <= 10; ++i)
    {
        const float a = startAngle + (endAngle - startAngle) * (float) i / 10.0f;
        const float inner = outer * (i % 5 == 0 ? 0.76f : 0.80f);
        g.setColour(i % 5 == 0 ? engraved.withAlpha(0.8f) : rule.brighter(0.2f));
        g.drawLine(centre.x + inner * std::sin(a), centre.y - inner * std::cos(a),
                   centre.x + outer * 0.9f * std::sin(a), centre.y - outer * 0.9f * std::cos(a), 1.0f);
    }
    const float valueAngle = startAngle + pos * (endAngle - startAngle);
    const float fromAngle = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    juce::Path arc;
    arc.addCentredArc(centre.x, centre.y, outer * 0.97f, outer * 0.97f, 0.0f,
                      juce::jmin(fromAngle, valueAngle), juce::jmax(fromAngle, valueAngle), true);
    const bool enabled = slider.isEnabled();
    g.setColour((enabled ? amber : engraved).withAlpha(enabled ? 0.95f : 0.4f));
    g.strokePath(arc, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));

    // The cap: shadow, knurled skirt, machined top
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillEllipse(juce::Rectangle<float>(capRadius * 2.0f + 3.0f, capRadius * 2.0f + 3.0f).withCentre(centre.translated(0.0f, 1.5f)));
    g.setColour(juce::Colour(0xff2b2925));
    g.fillEllipse(juce::Rectangle<float>(capRadius * 2.0f, capRadius * 2.0f).withCentre(centre));
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    for (int i = 0; i < 36; ++i)
    {
        const float a = juce::MathConstants<float>::twoPi * (float) i / 36.0f;
        g.drawLine(centre.x + capRadius * 0.86f * std::sin(a), centre.y - capRadius * 0.86f * std::cos(a),
                   centre.x + capRadius * std::sin(a), centre.y - capRadius * std::cos(a), 0.8f);
    }
    const float topRadius = capRadius * 0.8f;
    juce::ColourGradient top(juce::Colour(0xff5b5850), centre.x - topRadius * 0.6f, centre.y - topRadius,
                             juce::Colour(0xff2f2d29), centre.x + topRadius * 0.6f, centre.y + topRadius, false);
    g.setGradientFill(top);
    g.fillEllipse(juce::Rectangle<float>(topRadius * 2.0f, topRadius * 2.0f).withCentre(centre));
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.drawEllipse(juce::Rectangle<float>(topRadius * 2.0f, topRadius * 2.0f).withCentre(centre), 0.8f);

    // The pointer: an inlaid line
    g.setColour(enabled ? silk : engraved);
    g.drawLine(centre.x + topRadius * 0.25f * std::sin(valueAngle), centre.y - topRadius * 0.25f * std::cos(valueAngle),
               centre.x + capRadius * 0.95f * std::sin(valueAngle), centre.y - capRadius * 0.95f * std::cos(valueAngle), 2.0f);
}

void SamplerLook::drawComboBox(juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto area = juce::Rectangle<float>(0.0f, 0.0f, (float) width, (float) height);
    drawLcd(g, area);
    // Up/down chevrons at the right, like a stepped selector
    const float cx = (float) width - 10.0f, cy = (float) height * 0.5f;
    juce::Path chevrons;
    chevrons.addTriangle(cx - 3.5f, cy - 1.5f, cx + 3.5f, cy - 1.5f, cx, cy - 5.5f);
    chevrons.addTriangle(cx - 3.5f, cy + 1.5f, cx + 3.5f, cy + 1.5f, cx, cy + 5.5f);
    g.setColour((box.isEnabled() ? amber : engraved).withAlpha(0.7f));
    g.fillPath(chevrons);
}

void SamplerLook::positionComboBoxText(juce::ComboBox& box, juce::Label& label)
{
    label.setBounds(4, 0, box.getWidth() - 20, box.getHeight());
    label.setFont(valueFont(12.5f));
    label.setJustificationType(juce::Justification::centredLeft);
}

void SamplerLook::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    g.fillAll(lcd);
    g.setColour(amberDim);
    g.drawRect(0, 0, width, height);
}

void SamplerLook::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                    bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                                    const juce::String&, const juce::Drawable*, const juce::Colour*)
{
    if (isSeparator)
    {
        g.setColour(rule);
        g.fillRect(area.reduced(6, 0).withHeight(1).withY(area.getCentreY()));
        return;
    }
    auto r = area.reduced(1, 0);
    if (isHighlighted && isActive)
    {
        g.setColour(amber);
        g.fillRect(r);
    }
    g.setColour(isHighlighted && isActive ? lcd : isTicked ? amber : isActive ? silk : engraved.withAlpha(0.5f));
    g.setFont(valueFont(13.0f));
    g.drawText((isTicked ? juce::String::fromUTF8("\xe2\x96\xb8 ") : juce::String("  ")) + text,
               r.reduced(8, 0), juce::Justification::centredLeft, true);
    if (hasSubMenu)
        g.drawText(juce::String::fromUTF8("\xe2\x96\xb8"), r.reduced(8, 0), juce::Justification::centredRight, false);
}

void SamplerLook::drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour&,
                                       bool highlighted, bool down)
{
    // A rectangular push key with an LED strip when it is on
    auto r = button.getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(juce::Colours::black.withAlpha(0.6f));
    g.fillRoundedRectangle(r.translated(0.0f, 1.0f), 2.0f);
    juce::ColourGradient face(juce::Colour(down ? 0xff2a2824 : 0xff3a3832), r.getX(), r.getY(),
                              juce::Colour(down ? 0xff2f2d29 : 0xff292824), r.getX(), r.getBottom(), false);
    g.setGradientFill(face);
    g.fillRoundedRectangle(r, 2.0f);
    g.setColour(juce::Colours::white.withAlpha(highlighted ? 0.12f : 0.06f));
    g.drawRoundedRectangle(r, 2.0f, 0.8f);
    if (button.getToggleState())
    {
        g.setColour(amber);
        g.fillRect(r.getX() + 4.0f, r.getBottom() - 3.5f, r.getWidth() - 8.0f, 1.5f);
    }
}

void SamplerLook::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    auto r = button.getLocalBounds().toFloat();
    if (button.getToggleState())
        r.removeFromBottom(2.0f);
    drawEngraved(g, button.getButtonText(), r, juce::Justification::centred,
                 button.getToggleState() ? amber : button.isEnabled() ? silk.withAlpha(0.8f) : engraved.withAlpha(0.5f), 10.5f);
}

void SamplerLook::drawToggleButton(juce::Graphics& g, juce::ToggleButton& button, bool highlighted, bool)
{
    // An LED and its engraved label
    auto r = button.getLocalBounds().toFloat();
    const auto led = r.removeFromLeft(14.0f).withSizeKeepingCentre(8.0f, 8.0f);
    g.setColour(juce::Colours::black);
    g.fillEllipse(led.expanded(1.5f));
    if (button.getToggleState() && button.isEnabled())
    {
        g.setColour(amber.withAlpha(0.25f));
        g.fillEllipse(led.expanded(4.0f));
        g.setColour(amber);
    }
    else
        g.setColour(button.getToggleState() ? amberDim : juce::Colour(0xff3d2c14));
    g.fillEllipse(led);
    drawEngraved(g, button.getButtonText(), r.withTrimmedLeft(4.0f), juce::Justification::centredLeft,
                 ! button.isEnabled() ? engraved.withAlpha(0.4f) : highlighted ? silk : engraved, 10.0f);
}

void SamplerLook::fillTextEditorBackground(juce::Graphics& g, int width, int height, juce::TextEditor&)
{
    drawLcd(g, juce::Rectangle<float>(0.0f, 0.0f, (float) width, (float) height));
}

} // namespace sampler
