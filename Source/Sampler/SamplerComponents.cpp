/*
  ==============================================================================

    SamplerComponents.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerComponents.h"
#include "../Utils/NoteNames.h"

namespace sampler
{

using namespace palette;

namespace
{
    // Typing a value: the plugin window never takes the keyboard (so the host's
    // computer MIDI keyboard keeps working over it), so the text field is a small
    // window of its own, over the value, that takes the keys while it is open
    std::unique_ptr<juce::TextEditor> makeInlineEditor(juce::Component& parent, juce::Rectangle<int> area, const juce::String& text)
    {
        const float scale = juce::Component::getApproximateScaleFactorForComponent(&parent);
        auto editor = std::make_unique<juce::TextEditor>();
        editor->setLookAndFeel(&parent.getLookAndFeel());
        editor->setFont(SamplerLook::valueFont(12.0f * scale));
        editor->setJustification(juce::Justification::centred);
        editor->setText(text, false);
        editor->selectAll();
        editor->setBounds(parent.localAreaToGlobal(area));
        editor->setAlwaysOnTop(true);
        editor->addToDesktop(juce::ComponentPeer::windowIsTemporary);
        editor->setVisible(true);
        editor->grabKeyboardFocus();
        return editor;
    }
}

//==============================================================================
// ParamKnob

ParamKnob::ParamKnob(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label, bool bipolar)
    : m_param(state.getParameter(paramId)), m_label(label)
{
    m_slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    m_slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    m_slider.setRotaryParameters(juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    m_slider.getProperties().set("bipolar", bipolar);
    m_slider.setMouseDragSensitivity(220);
    m_slider.setVelocityBasedMode(false);
    addAndMakeVisible(m_slider);
    m_attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, paramId, m_slider);
    if (m_param != nullptr)
        m_slider.setDoubleClickReturnValue(true, m_param->convertFrom0to1(m_param->getDefaultValue()));
    m_slider.addListener(this);
    setTitle(label);
}

ParamKnob::~ParamKnob() { m_slider.removeListener(this); }

void ParamKnob::resized()
{
    // The same block whatever the bounds: the dial, its name, its value (centred)
    const int blockH = dial + 1 + 14 + 13;
    auto r = getLocalBounds().withSizeKeepingCentre(getWidth(), blockH);
    m_slider.setBounds(r.removeFromTop(dial).withSizeKeepingCentre(dial, dial));
    r.removeFromTop(1);
    m_labelArea = r.removeFromTop(14);
    m_valueArea = r.removeFromTop(13);
}

void ParamKnob::paint(juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    juce::ignoreUnused(r);
    g.setColour(isEnabled() ? silk : engraved.withAlpha(0.5f));
    g.setFont(SamplerLook::valueFont(12.0f));
    g.drawFittedText(m_label, m_labelArea, juce::Justification::centred, 1, 0.7f);
    const auto window = m_valueArea.toFloat().reduced(1.0f, 0.0f);
    if (m_param != nullptr && m_editor == nullptr)
    {
        g.setColour(isEnabled() ? engraved : engraved.withAlpha(0.45f));
        g.setFont(SamplerLook::valueFont(10.5f));
        g.drawFittedText(m_param->getCurrentValueAsText(), window.toNearestInt(), juce::Justification::centred, 1, 0.7f);
    }
}

void ParamKnob::setModulatedValue(float value)
{
    const auto& range = m_param->getNormalisableRange();
    const float along = std::isnan(value) ? -1.0f : range.convertTo0to1(juce::jlimit(range.start, range.end, value));
    if (std::abs(along - m_modulated) < 0.001f)
        return;
    m_modulated = along;
    repaint(m_slider.getBounds());
}

void ParamKnob::paintOverChildren(juce::Graphics& g)
{
    if (m_modulated < 0.0f || ! isEnabled())
        return;
    const auto rotary = m_slider.getRotaryParameters();
    auto angle = [&rotary](float along) { return rotary.startAngleRadians + along * (rotary.endAngleRadians - rotary.startAngleRadians); };
    const auto centre = m_slider.getBounds().toFloat().getCentre();
    const float radius = (float) dial * 0.5f - 3.5f;   // just inside the cap's rim
    const float to = angle(m_modulated);
    juce::Path arc;
    arc.addCentredArc(centre.x, centre.y, radius, radius, 0.0f, angle(m_param->getValue()), to, true);
    g.setColour(amber);
    g.strokePath(arc, juce::PathStrokeType(3.0f));
    g.fillEllipse(juce::Rectangle<float>(6.5f, 6.5f).withCentre(centre.getPointOnCircumference(radius, to)));
}

void ParamKnob::mouseDown(const juce::MouseEvent& e)
{
    if (m_valueArea.contains(e.getPosition()))
        showEditor();
}

void ParamKnob::showEditor()
{
    if (m_param == nullptr)
        return;
    m_editor = makeInlineEditor(*this, m_valueArea.reduced(2, 0), m_param->getCurrentValueAsText());
    auto finish = [this](bool apply)
    {
        if (m_editor == nullptr)
            return;
        if (apply)
        {
            const auto value = m_param->getValueForText(m_editor->getText());
            m_param->beginChangeGesture();
            m_param->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, value));
            m_param->endChangeGesture();
        }
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ParamKnob>(this)]
        {
            if (safe != nullptr) { safe->m_editor.reset(); safe->repaint(); }
        });
    };
    m_editor->onReturnKey = [finish] { finish(true); };
    m_editor->onEscapeKey = [finish] { finish(false); };
    m_editor->onFocusLost = [finish] { finish(true); };
}

//==============================================================================
// ParamChoice

ParamChoice::ParamChoice(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label,
                         const std::vector<ChoiceGroup>& groups)
    : m_label(label)
{
    int itemId = 1;
    for (const auto& group : groups)
    {
        juce::PopupMenu sub;
        auto& menu = group.name.isEmpty() ? *m_box.getRootMenu() : sub;
        for (const auto& choice : group.choices)
            menu.addItem(itemId++, choice);
        if (group.name.isNotEmpty())
            m_box.getRootMenu()->addSubMenu(group.name, sub);
    }
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(state.getParameter(paramId)); choice != nullptr && groups.empty())
        m_box.addItemList(choice->choices, 1);
    addAndMakeVisible(m_box);
    m_attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(state, paramId, m_box);
    setTitle(label);
}

void ParamChoice::paint(juce::Graphics& g)
{
    if (m_label.isNotEmpty())
        SamplerLook::drawEngraved(g, m_label, getLocalBounds().toFloat().removeFromTop(14.0f).withTrimmedLeft(2.0f), juce::Justification::centredLeft, engraved, 11.0f);
}

void ParamChoice::resized()
{
    auto r = getLocalBounds();
    if (m_label.isNotEmpty())
        r.removeFromTop(14);
    m_box.setBounds(r.removeFromTop(24));
}

//==============================================================================
// ParamToggle

ParamToggle::ParamToggle(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label)
    : juce::ToggleButton(label)
{
    m_attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state, paramId, *this);
}

//==============================================================================
// ValueField

ValueField::ValueField(const juce::String& label) : m_label(label)
{
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    setTitle(label);
}

void ValueField::paint(juce::Graphics& g)
{
    // One pill: the name at the left, the value at the right
    auto r = getLocalBounds().toFloat().reduced(0.5f);
    SamplerLook::drawField(g, r, isEnabled());
    r.reduce(8.0f, 0.0f);
    g.setFont(SamplerLook::valueFont(11.0f));
    g.setColour(isEnabled() ? engraved : engraved.withAlpha(0.45f));
    g.drawText(m_label, r, juce::Justification::centredLeft, false);
    if (m_editor == nullptr && getText)
    {
        const float labelW = juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), m_label) + 6.0f;
        g.setColour(isEnabled() ? silk : engraved.withAlpha(0.5f));
        g.setFont(SamplerLook::valueFont(12.0f));
        g.drawFittedText(getText(), r.withTrimmedLeft(labelW).toNearestInt(), juce::Justification::centredRight, 1, 0.7f);
    }
}

void ValueField::mouseDown(const juce::MouseEvent&)
{
    m_dragSteps = 0;
    m_dragged = false;
}

void ValueField::mouseDrag(const juce::MouseEvent& e)
{
    if (! isEnabled() || onDrag == nullptr)
        return;
    const int steps = -e.getDistanceFromDragStartY() / 6;
    if (steps != m_dragSteps)
    {
        onDrag(steps - m_dragSteps, e.mods.isShiftDown());
        m_dragSteps = steps;
        m_dragged = true;
        repaint();
    }
}

void ValueField::mouseUp(const juce::MouseEvent&)
{
    if (! m_dragged && onClick && isEnabled())
    {
        onClick();
        repaint();
    }
}

void ValueField::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (onDrag && isEnabled() && w.deltaY != 0.0f)
    {
        onDrag(w.deltaY > 0 ? 1 : -1, e.mods.isShiftDown());
        repaint();
    }
}

void ValueField::mouseDoubleClick(const juce::MouseEvent&)
{
    if (! isEnabled() || onTyped == nullptr || ! getText)
        return;
    m_editor = makeInlineEditor(*this, getLocalBounds().withTrimmedLeft(getWidth() / 2), getText());
    auto finish = [this](bool apply)
    {
        if (m_editor == nullptr)
            return;
        if (apply)
            onTyped(m_editor->getText());
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ValueField>(this)]
        {
            if (safe != nullptr) { safe->m_editor.reset(); safe->repaint(); }
        });
    };
    m_editor->onReturnKey = [finish] { finish(true); };
    m_editor->onEscapeKey = [finish] { finish(false); };
    m_editor->onFocusLost = [finish] { finish(true); };
}

//==============================================================================
// ParamField

ParamField::ParamField(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label)
    : ValueField(label), m_param(state.getParameter(paramId))
{
    jassert(m_param != nullptr);
    m_attachment = std::make_unique<juce::ParameterAttachment>(*m_param, [this](float) { refresh(); });
    getText = [this] { return m_param->getCurrentValueAsText(); };
    onDrag = [this](int steps, bool)
    {
        const auto& range = m_param->getNormalisableRange();
        const float step = range.interval > 0.0f ? range.interval : (range.end - range.start) / 100.0f;
        const float v = range.snapToLegalValue(juce::jlimit(range.start, range.end, value() + (float) steps * step));
        if (m_gesture)
            m_attachment->setValueAsPartOfGesture(v);
        else
            m_attachment->setValueAsCompleteGesture(v);
    };
    onTyped = [this](const juce::String& text)
    {
        m_attachment->setValueAsCompleteGesture(m_param->convertFrom0to1(juce::jlimit(0.0f, 1.0f, m_param->getValueForText(text))));
    };
    m_attachment->sendInitialUpdate();
}

void ParamField::mouseDown(const juce::MouseEvent& e)
{
    ValueField::mouseDown(e);
    if (! isEnabled())
        return;
    if (e.mods.isAltDown())
    {
        m_attachment->setValueAsCompleteGesture(m_param->convertFrom0to1(m_param->getDefaultValue()));
        return;
    }
    m_attachment->beginGesture();
    m_gesture = true;
}

void ParamField::mouseUp(const juce::MouseEvent& e)
{
    ValueField::mouseUp(e);
    if (m_gesture)
        m_attachment->endGesture();
    m_gesture = false;
}

//==============================================================================
// WaveView

WaveView::WaveView()
{
    startTimerHz(30);
}

void WaveView::setZone(const Zone* zone, int zoneIndex)
{
    const auto sample = zone != nullptr ? zone->sample : nullptr;
    const bool newSample = sample != m_sample;
    const int waveFrame = zone != nullptr && zone->isWavetable() ? zone->wavetableFrame : 0;
    if (newSample || zoneIndex != m_zoneIndex || waveFrame != m_waveFrame)
    {
        m_selection = {};
        m_hoverCycle = -1;
    }
    m_sample = sample;
    m_zoneIndex = zoneIndex;
    m_loop = zone != nullptr ? zone->loop : LoopEdit::State {};
    m_crossfade = zone != nullptr ? zone->crossfade : nullptr;
    m_waveFrame = waveFrame;
    m_waveFrames = waveFrame > 0 ? zone->wavetable->numFrames : 0;
    if (newSample)
    {
        m_viewStart = 0.0;
        m_viewLength = juce::jmax(1.0, (double) (m_sample ? m_sample->audio.getNumSamples() : 1));
        m_peaks.clear();
        if (onViewChanged)
            onViewChanged();
    }
    repaint();
}

void WaveView::setSelection(Range range)
{
    range = range.getIntersectionWith({ 0, m_loop.totalSamples });
    if (range != m_selection)
    {
        m_selection = range;
        repaint();
    }
}

juce::Range<int> WaveView::selectedCycles() const
{
    return m_waveFrame > 0 ? juce::Range<int>((int) (m_selection.getStart() / m_waveFrame), (int) (m_selection.getEnd() / m_waveFrame))
                           : juce::Range<int>();
}

void WaveView::setSelectedCycles(juce::Range<int> cycles)
{
    cycles = cycles.getIntersectionWith({ 0, m_waveFrames });
    m_cycleAnchor = cycles.getStart();
    setSelection({ (juce::int64) cycles.getStart() * m_waveFrame, (juce::int64) cycles.getEnd() * m_waveFrame });
}

int WaveView::cycleAt(float x) const
{
    return m_waveFrame > 0 ? juce::jlimit(0, m_waveFrames - 1, (int) std::floor(xToFrame(x) / m_waveFrame)) : -1;
}

void WaveView::selectCyclesTo(int cycle)
{
    const int anchor = m_cycleAnchor;
    setSelectedCycles({ juce::jmin(anchor, cycle), juce::jmax(anchor, cycle) + 1 });
    m_cycleAnchor = anchor;
}

void WaveView::setView(juce::Range<double> frames)
{
    const double total = juce::jmax(1.0, (double) m_loop.totalSamples);
    m_viewLength = juce::jlimit(juce::jmin(32.0, total), total, frames.getLength());
    m_viewStart = juce::jlimit(0.0, total - m_viewLength, frames.getStart());
    m_peaks.clear();
    repaint();
    if (onViewChanged)
        onViewChanged();
}

void WaveView::zoomAt(double factor, float anchorX)
{
    if (m_sample == nullptr || factor <= 0.0)
        return;
    if (m_seam)
    {
        m_seamFramesPerPixel = juce::jlimit(0.05, 64.0, m_seamFramesPerPixel / factor);
        repaint();
        return;
    }
    // The frame under the pointer stays under it
    const double total = juce::jmax(1.0, (double) m_loop.totalSamples), anchor = xToFrame(anchorX);
    const double length = juce::jlimit(juce::jmin(32.0, total), total, m_viewLength / factor);
    const double start = anchor - (anchor - m_viewStart) * length / m_viewLength;
    setView({ start, start + length });
}

void WaveView::resetZoom()
{
    if (m_seam)
    {
        m_seamFramesPerPixel = 1.0;
        repaint();
    }
    else
        showAll();
}

void WaveView::paintSeam(juce::Graphics& g)
{
    const auto a = waveArea();
    const float mid = a.getCentreX();
    g.setColour(rule);
    g.drawHorizontalLine((int) a.getCentreY(), a.getX(), a.getRight());
    if (! m_loop.loopOn)
    {
        g.setColour(engraved);
        g.setFont(SamplerLook::valueFont(13.0f));
        g.drawText("NO LOOP: DOUBLE-CLICK THE WAVEFORM OR SET LOOP ON", a, juce::Justification::centred);
        return;
    }
    // Left of the centre: the loop's last frames as played (the crossfade in);
    // right: the loop start onwards. A good seam continues smoothly across.
    const auto& audio = m_sample->audio;
    auto frameAt = [&](int ch, juce::int64 i) -> float
    {
        if (m_crossfade != nullptr)
        {
            const juce::int64 n = m_crossfade->getNumSamples();
            if (i >= m_loop.loopEnd - n && i < m_loop.loopEnd)
                return m_crossfade->getSample(juce::jmin(ch, m_crossfade->getNumChannels() - 1), (int) (i - (m_loop.loopEnd - n)));
        }
        return i >= 0 && i < audio.getNumSamples() ? audio.getSample(ch, (int) i) : 0.0f;
    };
    auto valueAt = [&](double offset) -> float   // offset from the seam, in frames
    {
        const auto i = (juce::int64) std::floor(offset);
        const juce::int64 frame = i < 0 ? m_loop.loopEnd + i : m_loop.loopStart + i;
        float v = 0.0f;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            v += frameAt(ch, frame);
        return v / (float) audio.getNumChannels();
    };
    const float half = a.getHeight() * 0.45f;
    juce::Path wave;
    for (int x = 0; x < (int) a.getWidth(); ++x)
    {
        const double offset = ((double) x - (double) (mid - a.getX())) * m_seamFramesPerPixel;
        const float y = a.getCentreY() - valueAt(offset) * half;
        if (x == 0) wave.startNewSubPath(a.getX(), y); else wave.lineTo(a.getX() + (float) x, y);
    }
    g.setColour(loop);
    g.fillRect(mid - 1.0f, a.getY(), 2.0f, a.getHeight());
    g.setColour(amber.darker(0.25f));
    g.strokePath(wave, juce::PathStrokeType(1.6f));
    if (m_seamFramesPerPixel < 0.25)
        for (int x = 0; x < (int) a.getWidth(); ++x)
        {
            const double offset = ((double) x - (double) (mid - a.getX())) * m_seamFramesPerPixel;
            if (std::abs(offset - std::round(offset)) < m_seamFramesPerPixel * 0.5)
                g.fillEllipse(a.getX() + (float) x - 1.5f, a.getCentreY() - valueAt(offset) * half - 1.5f, 3.0f, 3.0f);
        }
    g.setFont(SamplerLook::labelFont(9.5f));
    g.setColour(silk.withAlpha(0.8f));
    const float error = LoopEdit::seamErrorDb(audio, m_loop, 64);
    g.drawText("SEAM  LOOP END | LOOP START    ERROR " + juce::String(error, 1) + " dB"
               + (error <= -30.0f ? "  (SEAMLESS)" : "") + "    " + juce::String(1.0 / m_seamFramesPerPixel, 1) + " PX/FRAME",
               a.reduced(6.0f, 3.0f), juce::Justification::topLeft, true);
}

juce::Rectangle<float> WaveView::waveArea() const
{
    return getLocalBounds().toFloat().withTrimmedTop(kStrip).withTrimmedBottom(kScrollBar).reduced(1.0f, 1.0f);
}

juce::Rectangle<float> WaveView::scrollTrack() const
{
    return getLocalBounds().toFloat().removeFromBottom(kScrollBar - 4.0f).reduced(1.0f, 0.0f);
}

juce::Rectangle<float> WaveView::scrollThumb() const
{
    const auto bar = scrollTrack();
    const double total = juce::jmax(1.0, (double) m_loop.totalSamples), hidden = total - m_viewLength;
    const float width = juce::jmax(24.0f, bar.getWidth() * (float) (m_viewLength / total));   // deep zooms: still wide enough to hold
    return bar.withWidth(width).translated(hidden > 0.0 ? (bar.getWidth() - width) * (float) (m_viewStart / hidden) : 0.0f, 0.0f);
}

float WaveView::frameToX(double frame) const
{
    const auto a = waveArea();
    return a.getX() + (float) ((frame - m_viewStart) / m_viewLength) * a.getWidth();
}

double WaveView::xToFrame(float x) const
{
    const auto a = waveArea();
    return m_viewStart + (double) ((x - a.getX()) / a.getWidth()) * m_viewLength;
}

void WaveView::buildPeaks()
{
    m_peaks.clear();
    if (m_sample == nullptr)
        return;
    const auto a = waveArea();
    const int columns = juce::jmax(1, (int) a.getWidth());
    const auto& audio = m_sample->audio;
    const int total = audio.getNumSamples();
    m_peaks.resize((size_t) columns, { 0.0f, 0.0f });
    for (int c = 0; c < columns; ++c)
    {
        const int from = juce::jlimit(0, total, (int) std::floor(m_viewStart + m_viewLength * c / columns));
        const int to = juce::jlimit(from, total, (int) std::ceil(m_viewStart + m_viewLength * (c + 1) / columns));
        float lo = 0.0f, hi = 0.0f;
        const int stride = juce::jmax(1, (to - from) / 256);   // long columns: sampled
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        {
            const float* d = audio.getReadPointer(ch);
            for (int i = from; i < juce::jmax(to, from + 1) && i < total; i += stride)
            {
                lo = juce::jmin(lo, d[i]);
                hi = juce::jmax(hi, d[i]);
            }
        }
        m_peaks[(size_t) c] = { lo, hi };
    }
}

void WaveView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto a = waveArea();
    SamplerLook::drawLcd(g, a.expanded(1.0f));

    if (m_sample == nullptr)
    {
        g.setColour(engraved);
        g.setFont(SamplerLook::labelFont(11.0f));
        g.drawText("DROP AN INSTRUMENT OR SAMPLES HERE, OR PRESS LOAD", a, juce::Justification::centred);
        return;
    }
    if (m_seam)
    {
        paintSeam(g);
        return;
    }
    if ((int) m_peaks.size() != juce::jmax(1, (int) a.getWidth()))
        buildPeaks();

    // Zoomed in: the scroll bar, showing the part in view
    if (isZoomed())
    {
        g.setColour(track);
        g.fillRoundedRectangle(scrollTrack(), 2.5f);
        g.setColour(m_hover == Handle::Scroll || m_drag == Handle::Scroll ? silk : engraved);
        g.fillRoundedRectangle(scrollThumb(), 2.5f);
    }

    // Graticule
    g.setColour(rule);
    for (int i = 1; i < 8; ++i)
        g.drawVerticalLine((int) (a.getX() + a.getWidth() * (float) i / 8.0f), a.getY(), a.getBottom());
    g.drawHorizontalLine((int) a.getCentreY(), a.getX(), a.getRight());

    // Loop region and its crossfade
    const bool wavetable = m_waveFrame > 0;   // no start, end or loop: it plays its frames
    if (m_loop.loopOn && ! wavetable)
    {
        const float lx = frameToX((double) m_loop.loopStart), rx = frameToX((double) m_loop.loopEnd);
        g.setColour(loop.withAlpha(0.18f));
        g.fillRect(juce::Rectangle<float>(lx, a.getY(), rx - lx, a.getHeight()).getIntersection(a));
        if (m_loop.crossfade > 0)
        {
            const float cx = frameToX((double) (m_loop.loopEnd - m_loop.crossfade));
            juce::Path ramp;
            ramp.startNewSubPath(cx, a.getBottom());
            ramp.lineTo(rx, a.getY());
            ramp.lineTo(rx, a.getBottom());
            ramp.closeSubPath();
            g.setColour(loop.withAlpha(0.22f));
            g.fillPath(ramp);
        }
    }

    // The waveform: a filled shape (pink to lavender), its outline darker
    const float mid = a.getCentreY(), half = a.getHeight() * 0.46f;
    const float sx = frameToX(wavetable ? 0.0 : (double) m_loop.sampleStart);
    const float ex = frameToX(wavetable ? (double) m_waveFrames * m_waveFrame : (double) m_loop.sampleEnd);
    {
        juce::Path shape;
        const auto n = m_peaks.size();
        for (size_t c = 0; c < n; ++c)
        {
            const float x = a.getX() + (float) c + 0.5f, y = mid - m_peaks[c].second * half - 0.5f;
            if (c == 0) shape.startNewSubPath(x, y); else shape.lineTo(x, y);
        }
        for (size_t c = n; c-- > 0;)
            shape.lineTo(a.getX() + (float) c + 0.5f, mid - m_peaks[c].first * half + 0.5f);
        shape.closeSubPath();
        g.setColour(palette::wave);   // flat, no gradient
        g.fillPath(shape);
        g.setColour(palette::wave.darker(0.2f).withAlpha(0.7f));
        g.strokePath(shape, juce::PathStrokeType(0.8f));
    }

    // Outside start..end (a wavetable: past its last frame): veiled
    g.setColour(lcd.withAlpha(0.72f));
    if (sx > a.getX()) g.fillRect(juce::Rectangle<float>(a.getX(), a.getY(), sx - a.getX(), a.getHeight()));
    if (ex < a.getRight()) g.fillRect(juce::Rectangle<float>(ex, a.getY(), a.getRight() - ex, a.getHeight()));

    // A wavetable: its frames marked, the one under the mouse lit
    if (wavetable)
    {
        if (frameToX((double) m_waveFrame) - frameToX(0.0) >= 4.0f)
        {
            g.setColour(rule);
            for (int f = 1; f < m_waveFrames; ++f)
            {
                const float x = frameToX((double) f * m_waveFrame);
                if (x > a.getX() && x < a.getRight())
                    g.drawVerticalLine((int) x, a.getY(), a.getBottom());
            }
        }
        if (m_hoverCycle >= 0)
        {
            const float x0 = frameToX((double) m_hoverCycle * m_waveFrame), x1 = frameToX((double) (m_hoverCycle + 1) * m_waveFrame);
            g.setColour(silk.withAlpha(0.1f));
            g.fillRect(juce::Rectangle<float>(x0, a.getY(), juce::jmax(1.0f, x1 - x0), a.getHeight()).getIntersection(a));
        }
    }

    // The selection, over the waveform
    if (! m_selection.isEmpty())
    {
        const float x0 = frameToX((double) m_selection.getStart()), x1 = frameToX((double) m_selection.getEnd());
        g.setColour(amber.withAlpha(0.28f));
        g.fillRect(juce::Rectangle<float>(x0, a.getY(), juce::jmax(1.0f, x1 - x0), a.getHeight()).getIntersection(a));
        g.setColour(amber);
        for (float x : { x0, x1 })
            if (x >= a.getX() && x <= a.getRight())
                g.fillRect(x - 0.5f, a.getY(), 1.0f, a.getHeight());
    }

    // The bar that moves the loop, between its flags
    if (m_loop.loopOn && ! wavetable)
    {
        const float x0 = juce::jmax(a.getX(), frameToX((double) m_loop.loopStart)), x1 = juce::jmin(a.getRight(), frameToX((double) m_loop.loopEnd));
        if (x1 > x0)
        {
            g.setColour(loop.withAlpha(m_hover == Handle::LoopBody || m_drag == Handle::LoopBody ? 0.9f : 0.5f));
            g.fillRect(x0, bounds.getY() + 4.0f, x1 - x0, 6.0f);
        }
    }

    // Markers, flagged above the waveform
    auto drawMarker = [&](double frame, juce::Colour colour, const juce::String& flag, bool hot)
    {
        const float x = frameToX(frame);
        if (x < a.getX() - 1.0f || x > a.getRight() + 1.0f)
            return;
        g.setColour(colour.withAlpha(hot ? 1.0f : 0.85f));
        g.fillRect(x - (hot ? 1.0f : 0.5f), a.getY(), hot ? 2.0f : 1.0f, a.getHeight());
        const auto tag = juce::Rectangle<float>(juce::jlimit(bounds.getX(), bounds.getRight() - 18.0f, x - 9.0f), bounds.getY(), 18.0f, 14.0f);
        g.fillRoundedRectangle(tag, 4.0f);
        g.setColour(juce::Colours::white);
        g.setFont(SamplerLook::labelFont(9.5f));
        g.drawText(flag, tag, juce::Justification::centred);
    };
    if (! wavetable)
    {
        drawMarker((double) m_loop.sampleStart, palette::marker, "S", m_hover == Handle::Start || m_drag == Handle::Start);
        drawMarker((double) m_loop.sampleEnd, palette::marker, "E", m_hover == Handle::End || m_drag == Handle::End);
    }
    if (m_loop.loopOn && ! wavetable)
    {
        drawMarker((double) m_loop.loopStart, loop, "L", m_hover == Handle::LoopStart || m_drag == Handle::LoopStart);
        drawMarker((double) m_loop.loopEnd, loop, "R", m_hover == Handle::LoopEnd || m_drag == Handle::LoopEnd);
        // The crossfade handle
        const float cx = frameToX((double) (m_loop.loopEnd - m_loop.crossfade));
        const bool hot = m_hover == Handle::Crossfade || m_drag == Handle::Crossfade;
        juce::Path diamond;
        diamond.addTriangle(cx - 5.0f, a.getBottom() - 6.0f, cx, a.getBottom() - 11.0f, cx + 5.0f, a.getBottom() - 6.0f);
        diamond.addTriangle(cx - 5.0f, a.getBottom() - 6.0f, cx, a.getBottom() - 1.0f, cx + 5.0f, a.getBottom() - 6.0f);
        g.setColour(hot ? silk : loop.darker(0.15f));
        g.fillPath(diamond);
    }

    // The wavetable frame Position plays: flagged with its number above the waveform
    if (wavetable)
    {
        const int current = juce::roundToInt(juce::jlimit(0.0f, 1.0f, m_wavePosition) * (float) (m_waveFrames - 1));
        const float x0 = frameToX((double) current * m_waveFrame), x1 = frameToX((double) (current + 1) * m_waveFrame);
        if (x1 > a.getX() && x0 < a.getRight())
        {
            const float left = juce::jmax(a.getX(), x0), right = juce::jmin(a.getRight(), x1);
            g.setColour(palette::marker);
            g.fillRect(left, a.getY(), juce::jmax(2.0f, right - left), 2.0f);
            const auto tag = juce::Rectangle<float>(26.0f, 14.0f).withPosition(
                juce::jlimit(bounds.getX(), bounds.getRight() - 26.0f, (left + right) * 0.5f - 13.0f), bounds.getY());
            g.fillRoundedRectangle(tag, 4.0f);
            g.setColour(juce::Colours::white);
            g.setFont(SamplerLook::labelFont(9.5f));
            g.drawText(juce::String(current + 1), tag, juce::Justification::centred);
        }
    }

    // Playheads
    g.setColour(silk.withAlpha(0.8f));
    for (auto& [zone, position] : m_playheads)
        if (zone == m_zoneIndex && ! wavetable)
            g.fillRect(frameToX((double) position) - 0.5f, a.getY(), 1.0f, a.getHeight());

    // Read-outs: the sample and the loop
    g.setFont(SamplerLook::valueFont(11.0f));
    g.setColour(silk.withAlpha(0.75f));
    const double sr = m_sample->sampleRate;
    juce::String info = m_sample->name + "  " + juce::String(sr / 1000.0, 1) + " kHz  "
                      + LoopEdit::formatTime(m_loop.sampleEnd - m_loop.sampleStart, sr);
    if (m_waveFrame > 0)
        info << (m_waveFrames == 1 ? juce::String("   SINGLE CYCLE ") : "   WAVETABLE " + juce::String(m_waveFrames) + " x ") << m_waveFrame;
    else if (m_loop.loopOn)
        info << "   LOOP " << LoopEdit::formatTime(m_loop.loopLength(), sr)
             << (m_loop.crossfade > 0 ? "  XF " + LoopEdit::formatTime(m_loop.crossfade, sr) : juce::String());
    if (const auto cycles = selectedCycles(); ! cycles.isEmpty())
        info << (cycles.getLength() == 1 ? "   FRAME " + juce::String(cycles.getEnd())
                                         : "   FRAMES " + juce::String(cycles.getStart() + 1) + "-" + juce::String(cycles.getEnd())) << " SELECTED";
    else if (! m_selection.isEmpty())
        info << "   SELECTION " << LoopEdit::formatTime(m_selection.getLength(), sr);
    g.drawText(info, a.reduced(8.0f, 4.0f), juce::Justification::topLeft, true);
}

WaveView::Handle WaveView::handleAt(juce::Point<float> p) const
{
    if (m_sample == nullptr || m_seam)
        return Handle::None;
    const auto a = waveArea();
    if (p.y > a.getBottom() + 1.0f)
        return isZoomed() ? Handle::Scroll : Handle::None;
    if (m_waveFrame > 0)
        return Handle::Select;
    auto near = [&](double frame) { return std::abs(frameToX(frame) - p.x) <= 6.0f; };
    if (m_loop.loopOn)
    {
        const float cx = frameToX((double) (m_loop.loopEnd - m_loop.crossfade));
        if (p.y > a.getBottom() - 14.0f && std::abs(cx - p.x) <= 7.0f)
            return Handle::Crossfade;
        if (near((double) m_loop.loopStart)) return Handle::LoopStart;
        if (near((double) m_loop.loopEnd)) return Handle::LoopEnd;
    }
    if (near((double) m_loop.sampleStart)) return Handle::Start;
    if (near((double) m_loop.sampleEnd)) return Handle::End;
    if (p.y < a.getY())
        return m_loop.loopOn && p.x > frameToX((double) m_loop.loopStart) && p.x < frameToX((double) m_loop.loopEnd) ? Handle::LoopBody : Handle::None;
    if (! m_selection.isEmpty())
    {
        if (near((double) m_selection.getStart())) return Handle::SelectionStart;
        if (near((double) m_selection.getEnd())) return Handle::SelectionEnd;
    }
    return Handle::Select;
}

void WaveView::mouseExit(const juce::MouseEvent&)
{
    if (m_hoverCycle >= 0)
    {
        m_hoverCycle = -1;
        repaint();
    }
}

void WaveView::mouseMove(const juce::MouseEvent& e)
{
    const auto h = handleAt(e.position);
    if (const int cycle = h == Handle::Select ? cycleAt(e.position.x) : -1; cycle != m_hoverCycle)
    {
        m_hoverCycle = cycle;
        repaint();
    }
    if (h != m_hover)
    {
        m_hover = h;
        setMouseCursor(h == Handle::None || h == Handle::Scroll ? juce::MouseCursor::NormalCursor
                       : h == Handle::Select ? (m_waveFrame > 0 ? juce::MouseCursor::NormalCursor : juce::MouseCursor::IBeamCursor)
                       : h == Handle::LoopBody ? juce::MouseCursor::DraggingHandCursor
                                               : juce::MouseCursor::LeftRightResizeCursor);
        repaint();
    }
}

void WaveView::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        // A wavetable's frame outside the selection: selected first, so the menu is about it
        if (const int cycle = cycleAt(e.position.x); cycle >= 0 && ! m_seam && ! selectedCycles().contains(cycle))
            setSelectedCycles({ cycle, cycle + 1 });
        if (m_sample != nullptr && ! m_seam && onContextMenu)
            onContextMenu(juce::jlimit<juce::int64>(0, m_loop.totalSamples, (juce::int64) std::llround(xToFrame(e.position.x))));
        return;
    }
    m_drag = handleAt(e.position);
    if (m_drag == Handle::Scroll)
    {
        // On the thumb: held where it was clicked; beside it: it jumps there
        const auto thumb = scrollThumb();
        const bool held = e.position.x >= thumb.getX() && e.position.x <= thumb.getRight();
        m_scrollGrab = held ? e.position.x - thumb.getX() : thumb.getWidth() * 0.5f;
        mouseDrag(e);
        return;
    }
    if (m_drag == Handle::Select && m_waveFrame > 0)
    {
        // Click: that frame (the only one selected already: none); shift-click: up to it
        const int cycle = cycleAt(e.position.x);
        if (e.mods.isShiftDown() && ! m_selection.isEmpty())
            selectCyclesTo(cycle);
        else if (selectedCycles() == juce::Range<int>(cycle, cycle + 1) && e.getNumberOfClicks() == 1)
        {
            setSelectedCycles({});
            m_cycleAnchor = cycle;   // dragging on from it still selects
        }
        else
            setSelectedCycles({ cycle, cycle + 1 });
        return;
    }
    m_dragOrigin = juce::jlimit<juce::int64>(0, m_loop.totalSamples, (juce::int64) std::llround(xToFrame(e.position.x)));
    if (m_drag == Handle::Select)
        setSelection({});   // a click on its own deselects
    else if (m_drag == Handle::SelectionStart)
        m_dragOrigin = m_selection.getEnd();
    else if (m_drag == Handle::SelectionEnd)
        m_dragOrigin = m_selection.getStart();
    m_dragStartLoop = m_loop;
}

void WaveView::mouseDrag(const juce::MouseEvent& e)
{
    if (m_drag == Handle::None || m_sample == nullptr)
        return;
    if (m_drag == Handle::Scroll)
    {
        const auto bar = scrollTrack();
        const double room = bar.getWidth() - scrollThumb().getWidth();
        if (room > 0.0)
        {
            const double start = (double) (e.position.x - m_scrollGrab - bar.getX()) / room * ((double) m_loop.totalSamples - m_viewLength);
            setView({ start, start + m_viewLength });
        }
        return;
    }
    if (m_drag == Handle::Select && m_waveFrame > 0)
    {
        if (e.mouseWasDraggedSinceMouseDown())
            selectCyclesTo(cycleAt(e.position.x));
        return;
    }
    const auto frame = juce::jlimit<juce::int64>(0, m_loop.totalSamples, (juce::int64) std::llround(xToFrame(e.position.x)));
    if (m_drag == Handle::Select || m_drag == Handle::SelectionStart || m_drag == Handle::SelectionEnd)
    {
        if (e.mouseWasDraggedSinceMouseDown())
            setSelection(Range::between(m_dragOrigin, frame));
        return;
    }
    auto s = m_dragStartLoop;
    switch (m_drag)
    {
        case Handle::Start:     LoopEdit::setSampleStart(s, frame); break;
        case Handle::End:       LoopEdit::setSampleEnd(s, frame); break;
        case Handle::LoopStart: LoopEdit::setLoopStart(s, frame, m_lengthLock != e.mods.isShiftDown()); break;
        case Handle::LoopEnd:   LoopEdit::setLoopEnd(s, frame, m_lengthLock != e.mods.isShiftDown()); break;
        case Handle::LoopBody:  LoopEdit::moveLoop(s, frame - m_dragOrigin); break;
        case Handle::Crossfade: LoopEdit::setCrossfade(s, s.loopEnd - frame); break;
        default: break;
    }
    if (s != m_loop)
    {
        m_loop = s;
        repaint();
        if (onLoopChanged)
            onLoopChanged(m_loop);
    }
}

void WaveView::mouseUp(const juce::MouseEvent&) { m_drag = Handle::None; repaint(); }

void WaveView::mouseDoubleClick(const juce::MouseEvent& e)
{
    // On the scroll bar: the whole sample
    if (e.position.y > waveArea().getBottom() + 1.0f && ! m_seam)
    {
        showAll();
        return;
    }
    // Double-click: loop on (over the sample's start..end) or off; a wavetable's frame: played
    const auto h = handleAt(e.position);
    if (m_waveFrame > 0)
    {
        if (h == Handle::Select && ! e.mods.isPopupMenu() && onCyclePlay)
            onCyclePlay(cycleAt(e.position.x));
        return;
    }
    if (m_sample == nullptr || e.mods.isPopupMenu() || (h != Handle::None && h != Handle::LoopBody && h != Handle::Select))
        return;
    auto s = m_loop;
    s.loopOn = ! s.loopOn;
    if (s.loopOn && s.loopLength() < LoopEdit::kMinLoopLength)
    {
        s.loopStart = s.sampleStart;
        s.loopEnd = s.sampleEnd;
    }
    LoopEdit::normalise(s);
    m_loop = s;
    repaint();
    if (onLoopChanged)
        onLoopChanged(m_loop);
}

void WaveView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const bool sideways = std::abs(w.deltaX) > std::abs(w.deltaY);
    if (! sideways && ! e.mods.isShiftDown())
        zoomAt(std::exp(w.deltaY * 2.0f), e.position.x);
    else if (! m_seam)
    {
        // JUCE's trackpad deltas are pixels / 512: the waveform follows the fingers
        const double start = m_viewStart - (sideways ? w.deltaX : w.deltaY) * 512.0 * m_viewLength / waveArea().getWidth();
        setView({ start, start + m_viewLength });
    }
}

void WaveView::timerCallback()
{
    if (! getPlayheads)
        return;
    auto heads = getPlayheads();
    if (heads != m_playheads)
    {
        m_playheads = std::move(heads);
        repaint();
    }
}

//==============================================================================
// ZoomKeyboard

ZoomKeyboard::ZoomKeyboard(juce::MidiKeyboardState& state) : m_keys(state, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    m_keys.setAvailableRange(0, 127);
    m_keys.setScrollButtonsVisible(false);
    m_keys.setOctaveForMiddleC(3);   // C3 = 60, as SampleWorks names notes
    m_keys.setKeyPressBaseOctave(4);
    addAndMakeVisible(m_keys);
}

float ZoomKeyboard::keyLeft(int key) const
{
    const float x = (float) m_keys.getX();
    if (key > 0 && juce::MidiMessage::isMidiNoteBlack(key - 1))
        return x + m_keys.getKeyStartPosition(key - 1) + m_keys.getKeyWidth() * m_keys.getBlackNoteWidthProportion();
    return x + m_keys.getKeyStartPosition(key);
}

void ZoomKeyboard::zoom(float factor, float anchorX)
{
    // The key under the pointer stays under it
    const float zoomed = juce::jlimit(1.0f, 8.0f, m_zoom * factor);
    m_start = (m_start + anchorX) * zoomed / m_zoom - anchorX;
    m_zoom = zoomed;
    updateView();
}

void ZoomKeyboard::wheel(const juce::MouseWheelDetails& w, bool shiftDown, float anchorX)
{
    const bool sideways = std::abs(w.deltaX) > std::abs(w.deltaY);
    if (sideways || shiftDown)
    {
        m_start -= (sideways ? w.deltaX : w.deltaY) * 512.0f;   // JUCE's trackpad deltas are pixels / 512: the keys follow the fingers
        updateView();
    }
    else
        zoom(std::exp(w.deltaY * 2.0f), anchorX);
}

void ZoomKeyboard::updateView()
{
    if (getWidth() <= 0)
        return;
    const float total = (float) getWidth() * m_zoom;
    m_start = juce::jlimit(0.0f, total - (float) getWidth(), m_start);
    m_keys.setKeyWidth(total / 75.0f);   // 75 white keys in 0..127
    m_keys.setBounds(-juce::roundToInt(m_start), 0, juce::roundToInt(total), getHeight());
    if (onViewChanged)
        onViewChanged();
}

//==============================================================================
// ZoneMap

ZoneMap::ZoneMap(ZoomKeyboard& keyboard) : m_keyboard(keyboard)
{
    setTooltip("Click a zone to select it, drag to move, drag its edges to resize. Stacked zones: click again to reach the one under it. Right-click for zone commands. Pinch or scroll to zoom, swipe sideways to move along the keys.");
}

void ZoneMap::setProgram(std::shared_ptr<const Program> program, int selected)
{
    if (std::find(m_stack.begin(), m_stack.end(), selected) == m_stack.end())
        m_stack.clear();   // selected elsewhere: the badge no longer applies
    m_program = std::move(program);
    m_selected = selected;
    repaint();
}

std::vector<int> ZoneMap::zonesAt(juce::Point<float> p) const
{
    std::vector<int> zones;
    if (m_program == nullptr)
        return zones;
    for (int i = 0; i < (int) m_program->zones.size(); ++i)
        if (zoneRect(m_program->zones[(size_t) i]).contains(p))
            zones.push_back(i);
    auto area = [this](int i) { const auto r = zoneRect(m_program->zones[(size_t) i]); return r.getWidth() * r.getHeight(); };
    std::stable_sort(zones.begin(), zones.end(), [&](int a, int b) { return area(a) < area(b); });
    return zones;
}

void ZoneMap::select(int zone)
{
    if (zone == m_selected)
        return;
    m_selected = zone;
    if (onSelect)
        onSelect(zone);
    repaint();
}

float ZoneMap::keyLeft(int key) const
{
    return m_keyboard.keyLeft(key) + (float) (m_keyboard.getX() - getX());
}

float ZoneMap::keyRight(int key) const
{
    return m_keyboard.keyRight(key) + (float) (m_keyboard.getX() - getX());
}

int ZoneMap::keyAt(float x) const
{
    int key = 0;
    while (key < 127 && x >= keyRight(key))
        ++key;
    return key;
}

int ZoneMap::velocityAt(float y) const
{
    const auto r = getLocalBounds().toFloat().reduced(0.0f, 2.0f);
    return juce::jlimit(1, 127, 127 - (int) std::floor((y - r.getY()) / r.getHeight() * 127.0f));
}

juce::Rectangle<float> ZoneMap::zoneRect(const Zone& z) const
{
    const auto r = getLocalBounds().toFloat().reduced(0.0f, 2.0f);
    const float top = r.getY() + r.getHeight() * (127.0f - (float) z.velHigh) / 127.0f;
    const float bottom = r.getY() + r.getHeight() * (128.0f - (float) z.velLow) / 127.0f;
    return { keyLeft(z.keyLow), top, keyRight(z.keyHigh) - keyLeft(z.keyLow), bottom - top };
}

void ZoneMap::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    SamplerLook::drawLcd(g, bounds);

    // Octave lines at each C, named
    g.setFont(SamplerLook::valueFont(9.0f));
    for (int key = 0; key < 128; key += 12)
    {
        const float x = keyLeft(key);
        g.setColour(rule);
        g.drawVerticalLine((int) x, bounds.getY() + 2.0f, bounds.getBottom() - 2.0f);
        g.setColour(engraved.withAlpha(0.8f));
        g.drawText(sampleworks::noteName(key), juce::Rectangle<float>(x + 2.0f, bounds.getBottom() - 12.0f, 30.0f, 10.0f), juce::Justification::left);
    }

    // Velocity guides: 32, 64, 96 (the map is velocity from 1 at the bottom to 127 at the top)
    for (int vel : { 32, 64, 96 })
    {
        const float y = bounds.getY() + bounds.getHeight() * (127.0f - (float) vel) / 127.0f;
        g.setColour(rule.withAlpha(0.7f));
        g.drawHorizontalLine((int) y, bounds.getX() + 2.0f, bounds.getRight() - 2.0f);
        g.setColour(engraved.withAlpha(0.7f));
        g.drawText("v" + juce::String(vel), juce::Rectangle<float>(bounds.getRight() - 32.0f, y - 11.0f, 28.0f, 10.0f), juce::Justification::right);
    }

    if (m_program != nullptr)
    {
        std::vector<int> sounding;
        if (getSoundingZones)
            sounding = getSoundingZones();
        for (int pass = 0; pass < 2; ++pass)   // the selected zone on top
            for (int i = 0; i < (int) m_program->zones.size(); ++i)
            {
                if ((i == m_selected) != (pass == 1))
                    continue;
                const auto& z = m_program->zones[(size_t) i];
                const auto r = zoneRect(z).reduced(0.5f, 0.5f);
                const bool selected = i == m_selected;
                const bool playing = std::find(sounding.begin(), sounding.end(), i) != sounding.end();
                const auto colour = selected ? amber : loop;
                g.setColour(colour.withAlpha(playing ? 0.6f : selected ? 0.3f : 0.16f));
                g.fillRoundedRectangle(r, 3.0f);
                g.setColour(colour.darker(selected ? 0.15f : 0.0f).withAlpha(selected ? 1.0f : 0.7f));
                g.drawRoundedRectangle(r, 3.0f, selected ? 1.5f : 1.0f);
                // The root key
                if (z.root >= z.keyLow && z.root <= z.keyHigh)
                {
                    const float x = (keyLeft(z.root) + keyRight(z.root)) * 0.5f;
                    g.fillEllipse(x - 2.0f, r.getBottom() - 6.0f, 4.0f, 4.0f);
                }
                const auto label = r.getIntersection(bounds).reduced(4.0f, 2.0f);   // the part in view
                if (selected && label.getWidth() > 32.0f)
                {
                    g.setColour(silk);
                    g.setFont(SamplerLook::valueFont(10.0f));
                    g.drawText(z.name, label, juce::Justification::topLeft, true);
                }
                // Stacked zones: which of the zones under the last click this is
                const auto at = std::find(m_stack.begin(), m_stack.end(), i);
                if (selected && m_stack.size() > 1 && at != m_stack.end())
                {
                    g.setColour(amber);
                    g.setFont(SamplerLook::valueFont(10.0f));
                    g.drawText(juce::String((int) (at - m_stack.begin()) + 1) + "/" + juce::String((int) m_stack.size()),
                               label, juce::Justification::topRight, false);
                }
            }
    }
    if (m_dropHover)
    {
        g.setColour(amber);
        g.drawRoundedRectangle(bounds.reduced(1.0f), 6.0f, 2.0f);
    }
}

ZoneMap::Edge ZoneMap::edgeAt(const Zone& z, juce::Point<float> p) const
{
    const auto r = zoneRect(z);
    if (! r.expanded(4.0f).contains(p))
        return Edge::None;
    if (std::abs(p.x - r.getX()) <= 4.0f) return Edge::Left;
    if (std::abs(p.x - r.getRight()) <= 4.0f) return Edge::Right;
    if (std::abs(p.y - r.getY()) <= 3.0f) return Edge::Top;
    if (std::abs(p.y - r.getBottom()) <= 3.0f) return Edge::Bottom;
    return r.contains(p) ? Edge::Body : Edge::None;
}

void ZoneMap::mouseMove(const juce::MouseEvent& e)
{
    Edge edge = Edge::None;
    if (m_program != nullptr && m_selected >= 0 && m_selected < (int) m_program->zones.size())
        edge = edgeAt(m_program->zones[(size_t) m_selected], e.position);
    setMouseCursor(edge == Edge::Left || edge == Edge::Right ? juce::MouseCursor::LeftRightResizeCursor
                   : edge == Edge::Top || edge == Edge::Bottom ? juce::MouseCursor::UpDownResizeCursor
                   : edge == Edge::Body ? juce::MouseCursor::DraggingHandCursor
                                        : juce::MouseCursor::NormalCursor);
}

void ZoneMap::mouseDown(const juce::MouseEvent& e)
{
    m_edge = Edge::None;
    m_cycleOnUp = false;
    if (m_program == nullptr)
        return;
    const auto stacked = zonesAt(e.position);
    const bool onSelected = std::find(stacked.begin(), stacked.end(), m_selected) != stacked.end();

    if (e.mods.isPopupMenu())
    {
        // The selected zone if it is under the mouse, else the smallest there
        const int zone = onSelected ? m_selected : stacked.empty() ? -1 : stacked.front();
        if (zone >= 0)
        {
            m_stack = stacked;
            select(zone);
            repaint();
        }
        if (onZoneMenu)
            onZoneMenu(zone, stacked, keyAt(e.position.x), velocityAt(e.position.y));
        return;
    }

    // The selected zone's edges first, then the smallest zone under the mouse
    if (m_selected >= 0 && m_selected < (int) m_program->zones.size())
        m_edge = edgeAt(m_program->zones[(size_t) m_selected], e.position);
    if (m_edge == Edge::Body && onSelected && stacked.size() > 1)
        m_cycleOnUp = true;   // a click (no drag) goes to the next zone under it
    if (m_edge == Edge::None)
    {
        if (stacked.empty())
            return;
        select(stacked.front());
        m_edge = Edge::Body;
    }
    if (! stacked.empty())
        m_stack = stacked;
    m_dragZone = m_program->zones[(size_t) m_selected];
    m_dragKey = keyAt(e.position.x);
    m_dragVel = velocityAt(e.position.y);
    repaint();
}

void ZoneMap::mouseDrag(const juce::MouseEvent& e)
{
    if (m_edge == Edge::None || m_program == nullptr || m_selected < 0)
        return;
    auto z = m_dragZone;
    const int key = keyAt(e.position.x), vel = velocityAt(e.position.y);
    switch (m_edge)
    {
        case Edge::Left:   z.keyLow = juce::jlimit(0, z.keyHigh, key); break;
        case Edge::Right:  z.keyHigh = juce::jlimit(z.keyLow, 127, key); break;
        case Edge::Top:    z.velHigh = juce::jlimit(z.velLow, 127, vel); break;
        case Edge::Bottom: z.velLow = juce::jlimit(1, z.velHigh, vel); break;
        case Edge::Body:
        {
            // Moves the keys (and the root with them)
            const int delta = juce::jlimit(-z.keyLow, 127 - z.keyHigh, key - m_dragKey);
            z.keyLow += delta;
            z.keyHigh += delta;
            z.root = juce::jlimit(0, 127, z.root + delta);
            break;
        }
        default: break;
    }
    const auto& current = m_program->zones[(size_t) m_selected];
    if (z.keyLow != current.keyLow || z.keyHigh != current.keyHigh || z.velLow != current.velLow
        || z.velHigh != current.velHigh || z.root != current.root)
        if (onZoneChanged)
            onZoneChanged(m_selected, z);
}

void ZoneMap::mouseUp(const juce::MouseEvent& e)
{
    m_edge = Edge::None;
    if (! m_cycleOnUp || e.mouseWasDraggedSinceMouseDown())
        return;
    m_cycleOnUp = false;
    m_stack = zonesAt(e.position);
    const auto at = std::find(m_stack.begin(), m_stack.end(), m_selected);
    if (m_stack.size() > 1 && at != m_stack.end())
        select(m_stack[(size_t) ((at - m_stack.begin() + 1) % (int) m_stack.size())]);
}

void ZoneMap::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    m_keyboard.wheel(w, e.mods.isShiftDown(), e.position.x + (float) (getX() - m_keyboard.getX()));
}

void ZoneMap::mouseMagnify(const juce::MouseEvent& e, float scaleFactor)
{
    m_keyboard.zoom(scaleFactor, e.position.x + (float) (getX() - m_keyboard.getX()));
}

bool ZoneMap::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (auto& f : files)
        if (canLoad(juce::File(f)))
            return true;
    return false;
}

void ZoneMap::filesDropped(const juce::StringArray& files, int x, int)
{
    m_dropHover = false;
    repaint();
    if (onFilesDropped)
        onFilesDropped(files, keyAt((float) x));
}

//==============================================================================
// EnvelopeView

EnvelopeView::EnvelopeView(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
    : m_attack(state.getRawParameterValue(prefix + "Attack")), m_decay(state.getRawParameterValue(prefix + "Decay")),
      m_sustain(state.getRawParameterValue(prefix + "Sustain")), m_release(state.getRawParameterValue(prefix + "Release"))
{
    m_curves = { state.getParameter(prefix + "AttackCurve"), state.getParameter(prefix + "DecayCurve"), state.getParameter(prefix + "ReleaseCurve") };
    timerCallback();
    startTimerHz(15);
}

float EnvelopeView::curve(int segment) const
{
    auto* p = m_curves[(size_t) segment];
    return p != nullptr ? p->convertFrom0to1(p->getValue()) : 0.0f;
}

void EnvelopeView::timerCallback()
{
    const float now[7] = { m_attack->load(), m_decay->load(), m_sustain->load(), m_release->load(), curve(0), curve(1), curve(2) };
    if (std::memcmp(now, m_last, sizeof(now)) != 0)
    {
        std::memcpy(m_last, now, sizeof(now));
        repaint();
    }
}

EnvelopeView::Layout EnvelopeView::layout() const
{
    Layout l;
    // The whole box (inside its edge); a wide one keeps a line under it for the curves' names
    l.area = getLocalBounds().toFloat().reduced(3.0f);
    if (getWidth() >= 240)
        l.area = l.area.withTrimmedBottom(12.0f);
    // Segment widths grow with the square root of their times (readable from 1 ms to 20 s)
    auto width = [](float seconds) { return std::sqrt(juce::jmax(0.0f, seconds)) + 0.04f; };
    const float a = width(m_last[0]), d = width(m_last[1]), hold = 0.6f, rel = width(m_last[3]);
    const float scale = l.area.getWidth() / (a + d + hold + rel);
    l.x0 = l.area.getX();
    l.x1 = l.x0 + a * scale;
    l.x2 = l.x1 + d * scale;
    l.x3 = l.x2 + hold * scale;
    l.x4 = l.area.getRight();
    return l;
}

int EnvelopeView::segmentAt(float x) const
{
    const auto l = layout();
    if (x < l.x1) return 0;
    if (x < l.x2) return 1;
    if (x >= l.x3) return 2;
    return -1;   // sustain
}

void EnvelopeView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    SamplerLook::drawLcd(g, bounds);
    const auto l = layout();
    const auto& r = l.area;
    const float s = m_last[2];
    const auto accent = SamplerLook::accentOf(*this);
    auto y = [&](float level) { return r.getBottom() - level * r.getHeight(); };

    // Highlight of the segment under the mouse
    const int hot = m_dragging >= 0 ? m_dragging : m_hover;
    if (hot >= 0)
    {
        const float from = hot == 0 ? l.x0 : hot == 1 ? l.x1 : l.x3;
        const float to = hot == 0 ? l.x1 : hot == 1 ? l.x2 : l.x4;
        g.setColour(field.withAlpha(0.5f));
        g.fillRect(juce::Rectangle<float>(from, bounds.getY() + 2.0f, to - from, bounds.getHeight() - 4.0f));
    }

    juce::Path p;
    p.startNewSubPath(l.x0, y(0.0f));
    const int steps = 32;
    for (int i = 1; i <= steps; ++i)
    {
        const float t = (float) i / steps;
        p.lineTo(l.x0 + (l.x1 - l.x0) * t, y(envelopeCurve(t, m_last[4], true)));
    }
    for (int i = 1; i <= steps; ++i)
    {
        const float t = (float) i / steps;
        p.lineTo(l.x1 + (l.x2 - l.x1) * t, y(1.0f - (1.0f - s) * envelopeCurve(t, m_last[5], false)));
    }
    p.lineTo(l.x3, y(s));
    for (int i = 1; i <= steps; ++i)
    {
        const float t = (float) i / steps;
        p.lineTo(l.x3 + (l.x4 - l.x3) * t, y(s * (1.0f - envelopeCurve(t, m_last[6], false))));
    }
    juce::Path fill(p);
    fill.lineTo(l.x4, y(0.0f));
    fill.closeSubPath();
    g.setColour(accent.withAlpha(0.3f));   // one flat fill, no gradient
    g.fillPath(fill);
    g.setColour(accent.darker(0.2f));
    g.strokePath(p, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(rule);
    for (float x : { l.x1, l.x2, l.x3 })
        g.drawVerticalLine((int) x, r.getY(), r.getBottom());

    // The curves, named under the graph (the one being shaped lit)
    g.setFont(SamplerLook::labelFont(8.5f));
    const char* names[] = { "ATK ", "DEC ", "REL " };
    auto line = bounds.reduced(8.0f, 3.0f).removeFromBottom(12.0f);
    if (bounds.getWidth() < 240.0f)
    {
        // Small: only the curve being shaped, while it is
        if (hot >= 0 && hot < 3)
        {
            g.setColour(silk);
            g.drawText(names[hot] + curveText(m_last[4 + hot]).toUpperCase(), line, juce::Justification::centred, false);
        }
        return;
    }
    const float w = line.getWidth() / 3.0f;
    for (int c = 0; c < 3; ++c)
    {
        g.setColour(c == hot ? silk : engraved);
        g.drawText(names[c] + curveText(m_last[4 + c]).toUpperCase(), line.removeFromLeft(w), juce::Justification::centredLeft, false);
    }
}

void EnvelopeView::mouseMove(const juce::MouseEvent& e)
{
    const int segment = segmentAt(e.position.x);
    setMouseCursor(segment >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    if (segment != m_hover)
    {
        m_hover = segment;
        repaint();
    }
}

void EnvelopeView::mouseExit(const juce::MouseEvent&)
{
    m_hover = -1;
    repaint();
}

void EnvelopeView::mouseDown(const juce::MouseEvent& e)
{
    m_dragging = segmentAt(e.position.x);
    if (m_dragging >= 0 && m_curves[(size_t) m_dragging] != nullptr)
    {
        m_dragStartCurve = curve(m_dragging);
        m_curves[(size_t) m_dragging]->beginChangeGesture();
    }
}

void EnvelopeView::mouseDrag(const juce::MouseEvent& e)
{
    if (m_dragging < 0 || m_curves[(size_t) m_dragging] == nullptr)
        return;
    // Up bends the segment up (towards logarithmic), down towards exponential
    auto* p = m_curves[(size_t) m_dragging];
    const float value = juce::jlimit(-1.0f, 1.0f, m_dragStartCurve + (float) e.getDistanceFromDragStartY() / (e.mods.isShiftDown() ? 400.0f : 100.0f));
    p->setValueNotifyingHost(p->convertTo0to1(value));
    timerCallback();
}

void EnvelopeView::mouseUp(const juce::MouseEvent&)
{
    if (m_dragging >= 0 && m_curves[(size_t) m_dragging] != nullptr)
        m_curves[(size_t) m_dragging]->endChangeGesture();
    m_dragging = -1;
    repaint();
}

void EnvelopeView::mouseDoubleClick(const juce::MouseEvent& e)
{
    const int segment = segmentAt(e.position.x);
    if (segment < 0 || m_curves[(size_t) segment] == nullptr)
        return;
    auto* p = m_curves[(size_t) segment];
    p->beginChangeGesture();
    p->setValueNotifyingHost(p->getDefaultValue());
    p->endChangeGesture();
    timerCallback();
}

//==============================================================================
// LfoView

LfoView::LfoView(juce::AudioProcessorValueTreeState& state, int index, std::function<float()> value)
    : m_shape(state.getRawParameterValue(id::lfo(index, "Shape"))), m_phase(state.getRawParameterValue(id::lfo(index, "Phase"))),
      m_value(std::move(value))
{
    startTimerHz(30);
}

void LfoView::timerCallback()
{
    m_current = m_value ? m_value() : 0.0f;
    repaint();
}

void LfoView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    SamplerLook::drawLcd(g, bounds);
    auto r = bounds.reduced(8.0f, 8.0f);
    const auto meter = r.removeFromRight(5.0f);
    r.removeFromRight(8.0f);
    const auto shape = (LfoShape) (int) m_shape->load();
    const float phase = m_phase->load() / 360.0f;

    // One cycle of the wave (random shapes: a fixed pattern)
    static const float pattern[] = { 0.2f, 0.85f, 0.45f, 0.65f, 0.1f, 0.95f, 0.35f, 0.7f };
    juce::Path p;
    const int points = 160;
    for (int i = 0; i <= points; ++i)
    {
        const float t = (float) i / points + phase;
        const float cyclePos = t - std::floor(t);
        const int cycle = (int) std::floor(t * 4.0f) & 7;
        float v = 0.0f;
        switch (shape)
        {
            case LfoShape::Sine:     v = 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * cyclePos); break;
            case LfoShape::Triangle: v = cyclePos < 0.5f ? cyclePos * 2.0f : 2.0f - cyclePos * 2.0f; break;
            case LfoShape::SawUp:    v = cyclePos; break;
            case LfoShape::SawDown:  v = 1.0f - cyclePos; break;
            case LfoShape::Square:   v = cyclePos < 0.5f ? 1.0f : 0.0f; break;
            case LfoShape::SampleHold: v = pattern[cycle]; break;
            case LfoShape::SmoothRandom:
            {
                const float u = t * 4.0f - std::floor(t * 4.0f);
                const float from = pattern[cycle], to = pattern[(cycle + 1) & 7];
                v = from + (to - from) * (0.5f - 0.5f * std::cos(juce::MathConstants<float>::pi * u));
                break;
            }
            default: break;
        }
        const float x = r.getX() + r.getWidth() * (float) i / points;
        const float y = r.getBottom() - v * r.getHeight();
        if (i == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
    }
    const auto accent = SamplerLook::accentOf(*this);
    juce::Path fill(p);
    fill.lineTo(r.getRight(), r.getBottom());
    fill.lineTo(r.getX(), r.getBottom());
    fill.closeSubPath();
    g.setColour(accent.withAlpha(0.3f));   // one flat fill, no gradient
    g.fillPath(fill);
    g.setColour(accent.darker(0.2f));
    g.strokePath(p, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // The live value
    g.setColour(track);
    g.fillRoundedRectangle(meter, 2.5f);
    const float h = meter.getHeight() * juce::jlimit(0.0f, 1.0f, m_current);
    g.setColour(accent);
    g.fillRoundedRectangle(meter.withTop(meter.getBottom() - h), 2.5f);
}

//==============================================================================
// FmView

FmView::FmView(juce::AudioProcessorValueTreeState& state)
    : m_amount(state.getRawParameterValue(id::fmAmount)), m_ratio(state.getRawParameterValue(id::fmRatio)),
      m_feedback(state.getRawParameterValue(id::fmFeedback))
{
    startTimerHz(15);
}

void FmView::timerCallback()
{
    const std::array<float, 3> now { m_amount->load(), m_ratio->load(), m_feedback->load() };
    if (now != m_last)
    {
        m_last = now;
        repaint();
    }
}

void FmView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    SamplerLook::drawLcd(g, bounds);
    const auto r = bounds.reduced(8.0f, 8.0f);
    const float index = 8.0f * m_amount->load(), ratio = m_ratio->load(), beta = 1.5f * m_feedback->load();
    // Two cycles of the carrier, so the modulator's pattern reads
    juce::Path p;
    float last = 0.0f;
    const int points = 320;
    for (int i = 0; i <= points; ++i)
    {
        const float t = 2.0f * (float) i / points;
        const float m = std::sin(juce::MathConstants<float>::twoPi * ratio * t + beta * last);
        last = m;
        const float v = std::sin(juce::MathConstants<float>::twoPi * t + index * m);
        const float x = r.getX() + r.getWidth() * (float) i / points;
        const float y = r.getCentreY() - v * r.getHeight() * 0.5f;
        if (i == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
    }
    const auto accent = SamplerLook::accentOf(*this);
    g.setColour(rule);
    g.drawHorizontalLine((int) r.getCentreY(), r.getX(), r.getRight());
    g.setColour(accent.darker(0.2f));
    g.strokePath(p, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

//==============================================================================
// LevelMeter

LevelMeter::LevelMeter(std::array<std::atomic<float>, 2>& peaks) : m_peaks(peaks)
{
    startTimerHz(30);
}

void LevelMeter::timerCallback()
{
    for (size_t ch = 0; ch < 2; ++ch)
    {
        const float peak = m_peaks[ch].exchange(0.0f);
        m_level[ch] = juce::jmax(peak, m_level[ch] * 0.86f);   // falls ~20 dB a second
        m_held[ch] = juce::jmax(m_held[ch], peak);
    }
    repaint();
}

void LevelMeter::paint(juce::Graphics& g)
{
    // Two horizontal bars (L over R), -60..+6 dB, the held peak in dB at the right
    auto r = getLocalBounds().toFloat();
    const float floorDb = -60.0f;
    auto names = r.removeFromLeft(14.0f);
    auto readouts = r.removeFromRight(58.0f);
    r.removeFromRight(6.0f);
    auto toX = [&](float gain)
    {
        const float db = juce::jlimit(floorDb, 6.0f, juce::Decibels::gainToDecibels(gain, floorDb));
        return r.getX() + r.getWidth() * (db - floorDb) / (6.0f - floorDb);
    };
    const float rowH = 9.0f, spacing = 8.0f;
    const float top = r.getCentreY() - rowH - spacing * 0.5f;
    for (size_t ch = 0; ch < 2; ++ch)
    {
        const auto bar = juce::Rectangle<float>(r.getX(), top + (float) ch * (rowH + spacing), r.getWidth(), rowH);
        g.setColour(lcd);
        g.fillRoundedRectangle(bar, 2.0f);
        const float x = toX(m_level[ch]);
        const float zeroX = toX(1.0f);
        g.setColour(sky);
        g.fillRoundedRectangle(bar.withRight(juce::jmin(x, zeroX)), 2.0f);
        if (x > zeroX)
        {
            g.setColour(marker);
            g.fillRect(bar.withLeft(zeroX).withRight(x));
        }
        if (m_held[ch] > 0.0f)
        {
            g.setColour(m_held[ch] > 1.0f ? marker : silk);
            g.fillRect(juce::Rectangle<float>(toX(m_held[ch]) - 1.0f, bar.getY(), 2.0f, rowH));
        }
        g.setFont(SamplerLook::valueFont(10.5f));
        g.setColour(engraved);
        g.drawText(ch == 0 ? "L" : "R", names.withY(bar.getY() - 2.0f).withHeight(rowH + 4.0f), juce::Justification::centredLeft, false);
        g.setColour(silk);
        const float db = juce::Decibels::gainToDecibels(m_held[ch], -100.0f);
        g.drawText(m_held[ch] <= 0.0f ? juce::String("-inf") : juce::String(db, 1) + " dB",
                   readouts.withY(bar.getY() - 3.0f).withHeight(rowH + 6.0f), juce::Justification::centredRight, false);
    }
    // The scale under the bars
    g.setFont(SamplerLook::valueFont(9.0f));
    g.setColour(engraved.withAlpha(0.8f));
    const float scaleY = top + 2.0f * rowH + spacing + 3.0f;
    for (float db : { -48.0f, -24.0f, -12.0f, -6.0f, 0.0f })
        g.drawText(juce::String((int) db), juce::Rectangle<float>(toX(juce::Decibels::decibelsToGain(db)) - 14.0f, scaleY, 28.0f, 11.0f),
                   juce::Justification::centred, false);
}

} // namespace sampler
