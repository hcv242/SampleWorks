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

void palette::setTheme(bool darkTheme)
{
    dark = darkTheme;
    if (! darkTheme)
    {
        chassis = juce::Colour(0xffdcdcdf); panel = juce::Colour(0xffe9e9eb); panelEdge = juce::Colour(0xffcfcfd4);
        rule = juce::Colour(0xffd3d3d8); engraved = juce::Colour(0xff8d8d94); silk = juce::Colour(0xff55555d);
        lcd = juce::Colour(0xffdfdfe3); lcdEdge = juce::Colour(0xffcbcbd1); field = juce::Colour(0xfff7f7f8);
        track = juce::Colour(0xffcdcdd3); shadow = juce::Colour(0xff70707e);
        amber = juce::Colour(0xffd98c99); amberDim = juce::Colour(0xfff1d3d8); loop = juce::Colour(0xff86be8c);
        marker = juce::Colour(0xffe7a56d); lavender = juce::Colour(0xff9d94c6); sky = juce::Colour(0xff86a5bd);
        butter = juce::Colour(0xffe0c36a);
    }
    else
    {
        chassis = juce::Colour(0xff1d1d21); panel = juce::Colour(0xff28282d); panelEdge = juce::Colour(0xff3a3a41);
        rule = juce::Colour(0xff35353c); engraved = juce::Colour(0xff8e8e98); silk = juce::Colour(0xffdedee4);
        lcd = juce::Colour(0xff202024); lcdEdge = juce::Colour(0xff38383f); field = juce::Colour(0xff3a3a42);
        track = juce::Colour(0xff46464e); shadow = juce::Colour(0xff000000);
        amber = juce::Colour(0xffe59ba7); amberDim = juce::Colour(0xff5a4047); loop = juce::Colour(0xff90cd97);
        marker = juce::Colour(0xffedb07c); lavender = juce::Colour(0xffaaa1d6); sky = juce::Colour(0xff93b1c9);
        butter = juce::Colour(0xffe6cc7c);
    }
}

namespace
{
    std::unique_ptr<juce::PropertiesFile> openPreferences()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Sampler";
        o.folderName = "SampleWorks";
        o.filenameSuffix = ".settings";
        o.osxLibrarySubFolder = "Application Support";
        return std::make_unique<juce::PropertiesFile>(o);
    }
}

bool loadDarkThemePreference() { return openPreferences()->getBoolValue("darkTheme", false); }

void saveDarkThemePreference(bool darkTheme)
{
    auto prefs = openPreferences();
    prefs->setValue("darkTheme", darkTheme);
    prefs->saveIfNeeded();
}

SamplerLook::SamplerLook()
{
    static const bool themeLoaded = [] { palette::setTheme(loadDarkThemePreference()); return true; }();
    juce::ignoreUnused(themeLoaded);
    applyTheme();
}

void SamplerLook::applyTheme()
{
    setColour(juce::ResizableWindow::backgroundColourId, chassis);
    setColour(juce::ComboBox::textColourId, silk);
    setColour(juce::ComboBox::arrowColourId, engraved);
    setColour(juce::PopupMenu::textColourId, silk);
    setColour(juce::PopupMenu::highlightedTextColourId, silk);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, amberDim);
    setColour(juce::PopupMenu::backgroundColourId, field);
    setColour(juce::TextButton::textColourOffId, silk);
    setColour(juce::TextButton::textColourOnId, silk);
    setColour(juce::Label::textColourId, silk);
    setColour(juce::Label::textWhenEditingColourId, silk);
    setColour(juce::TextEditor::textColourId, silk);
    setColour(juce::TextEditor::highlightColourId, amberDim);
    setColour(juce::TextEditor::highlightedTextColourId, silk);
    setColour(juce::CaretComponent::caretColourId, silk);
    setColour(juce::Slider::textBoxTextColourId, silk);
    setColour(juce::TooltipWindow::backgroundColourId, field);
    setColour(juce::TooltipWindow::textColourId, silk);
    setColour(juce::TooltipWindow::outlineColourId, panelEdge);
    setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, amber.withAlpha(0.85f));
    setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, amber.withAlpha(0.3f));
    setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, panelEdge);
    setColour(juce::MidiKeyboardComponent::whiteNoteColourId, dark ? juce::Colour(0xffcfcfd6) : field);
    setColour(juce::MidiKeyboardComponent::blackNoteColourId, dark ? juce::Colour(0xff17171a) : juce::Colour(0xff5d5d66));
    setColour(juce::MidiKeyboardComponent::shadowColourId, shadow.withAlpha(0.2f));
    setColour(juce::MidiKeyboardComponent::textLabelColourId, engraved);
}

juce::Font SamplerLook::labelFont(float height)
{
    return juce::Font(juce::FontOptions(height, juce::Font::plain)).withExtraKerningFactor(0.04f);
}

juce::Font SamplerLook::valueFont(float height)
{
    return juce::Font(juce::FontOptions(height, juce::Font::plain));
}

juce::Colour SamplerLook::accentOf(const juce::Component& c)
{
    for (auto* comp = &c; comp != nullptr; comp = comp->getParentComponent())
        if (const auto* v = comp->getProperties().getVarPointer("accent"))
            return juce::Colour((juce::uint32) (juce::int64) *v);
    return amber;
}

void SamplerLook::drawEngraved(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                               juce::Justification just, juce::Colour colour, float height)
{
    g.setFont(labelFont(height));
    g.setColour(colour);
    g.drawFittedText(text, area.toNearestInt(), just, 1, 0.75f);
}

void SamplerLook::drawLcd(juce::Graphics& g, juce::Rectangle<float> area)
{
    // An inset: a little darker than the panel, its top edge in shade
    g.setColour(lcd);
    g.fillRoundedRectangle(area, 6.0f);
    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle(area, 6.0f);
    g.reduceClipRegion(clip);
    juce::ColourGradient shade(shadow.withAlpha(0.22f), 0.0f, area.getY(),
                               shadow.withAlpha(0.0f), 0.0f, area.getY() + 6.0f, false);
    g.setGradientFill(shade);
    g.fillRect(area.withHeight(6.0f));
    g.restoreState();
    g.setColour(lcdEdge);
    g.drawRoundedRectangle(area.reduced(0.5f), 6.0f, 1.0f);
}

void SamplerLook::drawField(juce::Graphics& g, juce::Rectangle<float> area, bool enabled)
{
    const float radius = juce::jmin(7.0f, area.getHeight() * 0.5f);
    g.setColour(shadow.withAlpha(0.18f));
    g.fillRoundedRectangle(area.translated(0.0f, 1.0f), radius);
    g.setColour(enabled ? field : field.interpolatedWith(panel, 0.6f));
    g.fillRoundedRectangle(area, radius);
    g.setColour(panelEdge);
    g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
}

void SamplerLook::drawSection(juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title, juce::Colour accent)
{
    // A raised card: a soft shadow under it, a lighter top edge
    for (int i = 3; i >= 1; --i)
    {
        g.setColour(shadow.withAlpha(dark ? 0.16f : 0.06f));
        g.fillRoundedRectangle(area.translated(0.0f, (float) i * 1.5f).expanded((float) i * 0.5f), 7.0f);
    }
    g.setColour(panel);
    g.fillRoundedRectangle(area, 6.0f);
    g.setColour(dark ? juce::Colours::white.withAlpha(0.05f) : juce::Colours::white.withAlpha(0.8f));
    g.drawRoundedRectangle(area.reduced(0.5f), 6.0f, 1.0f);

    if (title.isNotEmpty())
    {
        auto header = area.removeFromTop(28.0f);
        g.setColour(rule);
        g.fillRect(header.getX() + 1.0f, header.getBottom() - 1.0f, header.getWidth() - 2.0f, 1.0f);
        auto line = header.reduced(12.0f, 0.0f);
        const auto dot = line.removeFromLeft(11.0f).withSizeKeepingCentre(11.0f, 11.0f);
        g.setColour(shadow.withAlpha(0.25f));
        g.fillEllipse(dot.translated(0.0f, 0.8f));
        g.setColour(accent);
        g.fillEllipse(dot);
        line.removeFromLeft(9.0f);
        g.setFont(juce::Font(juce::FontOptions(14.5f)).withExtraKerningFactor(0.06f));
        g.setColour(silk);
        g.drawText(title.toUpperCase(), line, juce::Justification::centredLeft, false);
    }
}

void SamplerLook::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float pos,
                                   float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float>((float) x, (float) y, (float) width, (float) height).reduced(2.0f);
    const float size = juce::jmin(bounds.getWidth(), bounds.getHeight());
    const auto centre = bounds.getCentre();
    const float ring = size * 0.5f - 2.0f;
    const bool bipolar = slider.getProperties().getWithDefault("bipolar", false);
    const bool heavy = slider.getParentComponent() != nullptr && (bool) slider.getParentComponent()->getProperties().getWithDefault("heavy", false);
    const bool enabled = slider.isEnabled();
    const auto accent = heavy ? silk : accentOf(slider);

    // A thin groove round the knob; the value as an arc of colour in it
    juce::Path groove;
    groove.addCentredArc(centre.x, centre.y, ring, ring, 0.0f, startAngle, endAngle, true);
    g.setColour(track.withAlpha(0.8f));
    g.strokePath(groove, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    const float valueAngle = startAngle + pos * (endAngle - startAngle);
    const float fromAngle = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    if (std::abs(valueAngle - fromAngle) > 0.01f)
    {
        juce::Path arc;
        arc.addCentredArc(centre.x, centre.y, ring, ring, 0.0f,
                          juce::jmin(fromAngle, valueAngle), juce::jmax(fromAngle, valueAngle), true);
        g.setColour(enabled ? accent : accent.withSaturation(0.1f).withAlpha(0.5f));
        g.strokePath(arc, juce::PathStrokeType(2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // The cap: raised, with a soft shadow below it and light from above
    const float cap = ring * 0.8f;
    const auto capArea = juce::Rectangle<float>(cap * 2.0f, cap * 2.0f).withCentre(centre);
    for (int i = 4; i >= 1; --i)
    {
        g.setColour(shadow.withAlpha(dark ? 0.14f : 0.05f));
        g.fillEllipse(capArea.translated(0.0f, (float) i * 1.2f).expanded((float) i * 0.6f));
    }
    juce::Colour top, bottom;
    if (heavy)
    {
        top = dark ? juce::Colour(0xff55555e) : juce::Colour(0xff5b565a);
        bottom = dark ? juce::Colour(0xff2c2c32) : juce::Colour(0xff3e3a3e);
    }
    else
    {
        top = dark ? juce::Colour(0xff55555e) : juce::Colours::white;
        bottom = dark ? juce::Colour(0xff393940) : juce::Colour(0xffe6e6ea);
    }
    if (! enabled)
    {
        top = top.interpolatedWith(panel, 0.5f);
        bottom = bottom.interpolatedWith(panel, 0.5f);
    }
    g.setGradientFill(juce::ColourGradient(top, centre.x, capArea.getY(), bottom, centre.x, capArea.getBottom(), false));
    g.fillEllipse(capArea);
    g.setColour(heavy || dark ? juce::Colours::white.withAlpha(0.08f) : juce::Colours::white);
    g.drawEllipse(capArea.reduced(0.7f), 1.0f);

    // The pointer: a line from near the centre to the edge
    const auto pointerColour = heavy ? juce::Colours::white.withAlpha(0.9f) : enabled ? silk : engraved.withAlpha(0.5f);
    g.setColour(pointerColour);
    const float s = std::sin(valueAngle), c = std::cos(valueAngle);
    g.drawLine(centre.x + cap * 0.25f * s, centre.y - cap * 0.25f * c, centre.x + cap * 0.8f * s, centre.y - cap * 0.8f * c,
               juce::jmax(1.6f, size * 0.035f));
}

void SamplerLook::drawComboBox(juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto area = juce::Rectangle<float>(0.0f, 0.0f, (float) width, (float) height);
    drawField(g, area.reduced(0.5f), box.isEnabled());
    // A chevron at the right
    const float cx = (float) width - 12.0f, cy = (float) height * 0.5f;
    juce::Path chevron;
    chevron.startNewSubPath(cx - 3.5f, cy - 1.5f);
    chevron.lineTo(cx, cy + 2.0f);
    chevron.lineTo(cx + 3.5f, cy - 1.5f);
    g.setColour(box.isEnabled() ? accentOf(box) : engraved.withAlpha(0.5f));
    g.strokePath(chevron, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void SamplerLook::positionComboBoxText(juce::ComboBox& box, juce::Label& label)
{
    label.setBounds(6, 0, box.getWidth() - 24, box.getHeight());
    label.setFont(valueFont(12.5f));
    label.setJustificationType(juce::Justification::centredLeft);
}

void SamplerLook::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    g.fillAll(field);
    g.setColour(panelEdge);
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
    auto r = area.reduced(3, 1).toFloat();
    if (isHighlighted && isActive)
    {
        g.setColour(amberDim);
        g.fillRoundedRectangle(r, 5.0f);
    }
    if (isTicked)
    {
        g.setColour(amber);
        g.fillEllipse(r.getX() + 6.0f, r.getCentreY() - 3.0f, 6.0f, 6.0f);
    }
    g.setColour(isActive ? silk : engraved.withAlpha(0.6f));
    g.setFont(valueFont(13.0f));
    g.drawText(text, r.reduced(18.0f, 0.0f), juce::Justification::centredLeft, true);
    if (hasSubMenu)
        g.drawText(juce::String::fromUTF8("\xe2\x80\xba"), r.reduced(8.0f, 0.0f), juce::Justification::centredRight, false);
}

void SamplerLook::drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour&,
                                       bool highlighted, bool down)
{
    // A pill: white, or filled with its colour when on
    auto r = button.getLocalBounds().toFloat().reduced(0.5f);
    const float radius = r.getHeight() * 0.5f;
    const auto accent = accentOf(button);
    if (button.getToggleState())
    {
        g.setColour(accent.withAlpha(down ? 0.8f : 1.0f));
        g.fillRoundedRectangle(r, radius);
        return;
    }
    if (! down)
    {
        g.setColour(shadow.withAlpha(0.18f));
        g.fillRoundedRectangle(r.translated(0.0f, 1.0f), radius);
    }
    g.setColour(down ? track : highlighted ? field.interpolatedWith(accent, 0.12f) : field);
    g.fillRoundedRectangle(r, radius);
    g.setColour(highlighted ? accent.withAlpha(0.6f) : panelEdge);
    g.drawRoundedRectangle(r.reduced(0.5f), radius, 1.0f);
}

void SamplerLook::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont(valueFont(12.0f));
    g.setColour(! button.isEnabled() ? engraved.withAlpha(0.5f) : button.getToggleState() && ! palette::dark ? juce::Colours::white : silk);
    g.drawFittedText(button.getButtonText(), button.getLocalBounds().reduced(6, 0), juce::Justification::centred, 1, 0.8f);
}

void SamplerLook::drawToggleButton(juce::Graphics& g, juce::ToggleButton& button, bool highlighted, bool)
{
    // A slide switch, its name beside it
    auto r = button.getLocalBounds().toFloat();
    const auto accent = accentOf(button);
    const bool on = button.getToggleState();
    const bool enabled = button.isEnabled();
    const auto sw = r.removeFromLeft(30.0f).withSizeKeepingCentre(28.0f, 15.0f);
    g.setColour(on ? (enabled ? accent : accent.withSaturation(0.15f).withAlpha(0.5f)) : track);
    g.fillRoundedRectangle(sw, 7.5f);
    g.setColour(shadow.withAlpha(0.15f));
    g.drawRoundedRectangle(sw.reduced(0.5f), 7.5f, 1.0f);
    const auto knob = juce::Rectangle<float>(11.0f, 11.0f).withCentre({ on ? sw.getRight() - 7.5f : sw.getX() + 7.5f, sw.getCentreY() });
    g.setColour(shadow.withAlpha(0.3f));
    g.fillEllipse(knob.translated(0.0f, 0.8f));
    g.setColour(dark ? juce::Colour(0xffe4e4ea) : juce::Colours::white);
    g.fillEllipse(knob);
    r.removeFromLeft(5.0f);
    g.setFont(valueFont(11.5f));
    g.setColour(! enabled ? engraved.withAlpha(0.5f) : highlighted || on ? silk : engraved);
    g.drawFittedText(button.getButtonText(), r.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
}

void SamplerLook::fillTextEditorBackground(juce::Graphics& g, int width, int height, juce::TextEditor&)
{
    drawField(g, juce::Rectangle<float>(0.0f, 0.0f, (float) width, (float) height));
}

} // namespace sampler
