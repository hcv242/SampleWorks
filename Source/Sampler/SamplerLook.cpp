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

juce::String palette::themeName(Theme t)
{
    return t == Theme::Print ? "Print" : "Graphite";
}

void palette::setTheme(Theme t)
{
    theme = t;
    dark = true;
    if (t == Theme::Print)
    {
        // Charcoal paper, cream type and lines, a clear blue and a vermilion
        chassis = juce::Colour(0xff232322); panel = juce::Colour(0xff2c2c2a); panelEdge = juce::Colour(0xff1a1a19);
        rule = juce::Colour(0xff3a3a37); engraved = juce::Colour(0xffa29e94); silk = juce::Colour(0xffece8de);
        lcd = juce::Colour(0xff222221); lcdEdge = juce::Colour(0xff181817); field = juce::Colour(0xff252524);
        track = juce::Colour(0xff1e1e1d); shadow = juce::Colour(0xff0c0c0b);
        amber = juce::Colour(0xffd9573b); amberDim = juce::Colour(0xff5c2d23); loop = juce::Colour(0xff5c9fd3);
        marker = juce::Colour(0xffe07b58); lavender = juce::Colour(0xffe2dccd); sky = juce::Colour(0xff8db8d9);
        butter = juce::Colour(0xffe3c46c);
        frame = juce::Colour(0xffd9d4c8).withAlpha(0.22f); title = loop; brand = loop;
        grain = juce::Colour(0xffece8de).withAlpha(0.035f);
        knob = juce::Colour(0xff353533); heavyKnob = juce::Colour(0xff454542);
        whiteKey = juce::Colour(0xffe4dfd3); blackKey = juce::Colour(0xff141413);
        return;
    }
    // Graphite: a mid grey (neither white nor black), muted colours
    chassis = juce::Colour(0xff3b3e44); panel = juce::Colour(0xff484b52); panelEdge = juce::Colour(0xff35383d);
    rule = juce::Colour(0xff50545b); engraved = juce::Colour(0xffa6aab2); silk = juce::Colour(0xffe9e9eb);
    lcd = juce::Colour(0xff33363b); lcdEdge = juce::Colour(0xff2b2d32); field = juce::Colour(0xff3c3f45);
    track = juce::Colour(0xff35373c); shadow = juce::Colour(0xff1b1c1f);
    amber = juce::Colour(0xffe2ad5e); amberDim = juce::Colour(0xff655642); loop = juce::Colour(0xff62b7a5);
    marker = juce::Colour(0xffdd876b); lavender = juce::Colour(0xff8eaadc); sky = juce::Colour(0xff9fb4c9);
    butter = juce::Colour(0xffd6c172);
    frame = panelEdge; title = engraved; brand = silk; grain = juce::Colours::transparentBlack;
    knob = juce::Colour(0xff3c3e45).interpolatedWith(juce::Colour(0xff2f3136), 0.5f);
    heavyKnob = juce::Colour(0xff55555e).interpolatedWith(juce::Colour(0xff2c2c32), 0.5f);
    whiteKey = juce::Colour(0xffcfcfd6); blackKey = juce::Colour(0xff17171a);
}

namespace
{
    std::unique_ptr<juce::PropertiesFile> openSettings()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Sampler";
        o.folderName = "SampleWorks";
        o.filenameSuffix = "settings";
        o.osxLibrarySubFolder = "Application Support";
        return std::make_unique<juce::PropertiesFile>(o);
    }
}

palette::Theme palette::savedTheme()
{
    return openSettings()->getValue("theme") == "Print" ? Theme::Print : Theme::Graphite;
}

void palette::saveTheme(Theme t)
{
    auto settings = openSettings();
    settings->setValue("theme", themeName(t));
    settings->saveIfNeeded();
}

SamplerLook::SamplerLook()
{
    static const bool themeLoaded = [] { palette::setTheme(palette::savedTheme()); return true; }();
    juce::ignoreUnused(themeLoaded);
    applyTheme();
}

void SamplerLook::drawGrain(juce::Graphics& g, juce::Rectangle<int> area)
{
    if (grain.isTransparent())
        return;
    // A tile of fixed noise (a few pale specks), repeated
    static const juce::Image tile = []
    {
        juce::Image im(juce::Image::ARGB, 160, 160, true);
        juce::Random random(0x5eed);
        for (int y = 0; y < im.getHeight(); ++y)
            for (int x = 0; x < im.getWidth(); ++x)
            {
                const float n = random.nextFloat();
                if (n > 0.55f)
                    im.setPixelAt(x, y, juce::Colours::white.withAlpha((n - 0.55f) / 0.45f));
            }
        return im;
    }();
    g.saveState();
    g.reduceClipRegion(area);
    g.setTiledImageFill(tile, 0, 0, grain.getFloatAlpha());
    g.fillRect(area);
    g.restoreState();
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
    setColour(juce::MidiKeyboardComponent::whiteNoteColourId, whiteKey);
    setColour(juce::MidiKeyboardComponent::blackNoteColourId, blackKey);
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
    const float radius = 3.0f;
    g.setColour(enabled ? field : field.interpolatedWith(panel, 0.6f));
    g.fillRoundedRectangle(area, radius);
    g.setColour(panelEdge);
    g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
}

void SamplerLook::drawSection(juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title, juce::Colour)
{
    // Flat: the panel, a slightly darker title strip, hairlines where sections meet
    g.setColour(panel);
    g.fillRect(area);
    if (title.isNotEmpty())
    {
        auto header = area.withHeight(22.0f);
        g.setColour(panel.darker(0.12f));
        g.fillRect(header);
        g.setColour(panelEdge);
        g.fillRect(header.withY(header.getBottom() - 1.0f).withHeight(1.0f));
        g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)).withExtraKerningFactor(0.1f));
        g.setColour(palette::title);
        g.drawText(title.toUpperCase(), header.reduced(10.0f, 0.0f), juce::Justification::centredLeft, false);
    }
    g.setColour(frame);
    g.drawRect(area, 1.0f);
}

void SamplerLook::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float pos,
                                   float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float>((float) x, (float) y, (float) width, (float) height).reduced(1.0f);
    const float size = juce::jmin(bounds.getWidth(), bounds.getHeight());
    const auto centre = bounds.getCentre();
    const bool heavy = slider.getParentComponent() != nullptr && (bool) slider.getParentComponent()->getProperties().getWithDefault("heavy", false);
    const bool enabled = slider.isEnabled();
    const float valueAngle = startAngle + pos * (endAngle - startAngle);

    // The cap: flat, no shadow
    const float cap = size * 0.5f;   // the whole dial (no ring around it): the cap and its pointer show the value
    const auto capArea = juce::Rectangle<float>(cap * 2.0f, cap * 2.0f).withCentre(centre);
    juce::Colour top, bottom;
    top = bottom = heavy ? heavyKnob : knob;   // a bit darker than the panel (the heavy ones lighter)
    if (! enabled)
    {
        top = top.interpolatedWith(panel, 0.5f);
        bottom = bottom.interpolatedWith(panel, 0.5f);
    }
    g.setColour(top.interpolatedWith(bottom, 0.5f));   // one flat colour, no gradient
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
    const float radius = 3.0f;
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
    g.setColour(down ? track : highlighted ? panel.brighter(0.12f) : panel.brighter(0.06f));
    g.fillRoundedRectangle(r, radius);
    g.setColour(highlighted ? accent.withAlpha(0.6f) : panelEdge);
    g.drawRoundedRectangle(r.reduced(0.5f), radius, 1.0f);
}

void SamplerLook::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont(valueFont(12.0f));
    g.setColour(! button.isEnabled() ? engraved.withAlpha(0.5f) : button.getToggleState() ? juce::Colour(0xff26282c) : silk);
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
