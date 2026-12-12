/*
  ==============================================================================

    LoopEditorDialog.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "LoopEditorDialog.h"
#include "../Utils/NoteNames.h"
#include "ThemeManager.h"
#include "ChannelColours.h"
#include "UIConstants.h"
#include "../DSP/LoopFinder.h"
#include <algorithm>
#include <cmath>

namespace ui = sampleworks::ui;
using int64 = juce::int64;

namespace
{
    const juce::Colour kFlagStart  { 0xff3fae49 };
    const juce::Colour kFlagLoop   { 0xffe8cf3a };
    const juce::Colour kFlagEnd    { 0xffe0603a };
    juce::Colour channelColour(int ch) { return sampleworks::channelColour(ch); }

    juce::String channelName(int ch, int numChannels)
    {
        if (numChannels == 1) return {};
        if (numChannels == 2) return ch == 0 ? "L" : "R";
        return "Ch " + juce::String(ch + 1);
    }

    juce::String withThousands(int64 v)
    {
        juce::String digits(v < 0 ? -v : v), out;
        for (int i = 0; i < digits.length(); ++i)
        {
            if (i > 0 && (digits.length() - i) % 3 == 0)
                out << ",";
            out << digits[i];
        }
        return (v < 0 ? "-" : "") + out;
    }

    constexpr int kInfoHeight = 66;
    constexpr int kRowHeight = 28;
    constexpr int kPad = 10;
    constexpr int kSplitHeight = 8;
    constexpr int kFlagHeight = 15;
}

//==============================================================================
// Information panel
//==============================================================================
class LoopEditorDialog::InfoPanel : public juce::Component
{
public:
    explicit InfoPanel(LoopEditorDialog& o) : owner(o)
    {
        add("Frequency:", [this] { return juce::String(juce::roundToInt(owner.m_info.sampleRate)) + " Hz"; });
        add("Time:", [this] {
                return LoopEdit::formatTime(owner.m_state.sampleEnd - owner.m_state.sampleStart,
                                            owner.m_info.sampleRate); },
            [this] { return owner.m_state.trimsAudio(); });
        add("Size:", [this] {
                const int64 bytes = (owner.m_state.sampleEnd - owner.m_state.sampleStart)
                                    * owner.m_source.getNumChannels()
                                    * std::max(1, owner.m_info.bitDepth / 8);
                return withThousands(bytes) + " bytes"; },
            [this] { return owner.m_state.trimsAudio(); });

        add("Root:", [this] {
                const int n = owner.m_state.rootNote;
                return n < 0 ? juce::String("-") : sampleworks::noteName(n) + " (" + juce::String(n) + ")"; },
            [this] { return owner.m_state.rootNote != owner.m_initial.rootNote; },
            {},
            [this](const juce::String& text)
            {
                const int n = sampleworks::parseNoteName(text);
                if (n >= 0)
                    owner.m_state.rootNote = n;
            });
        add("Tune:", [this] { return owner.m_info.tune.isEmpty() ? juce::String("+0") : owner.m_info.tune; });
        add("Channels:", [this] { return juce::String(owner.m_source.getNumChannels()); });

        add("Loop:", [this] { return owner.m_state.loopOn ? juce::String("ON (1)") : juce::String("OFF"); },
            [this] { return owner.m_state.loopOn != owner.m_initial.loopOn; });
        add("Loop Start:", [this] { return juce::String(owner.m_state.loopStart); },
            [this] { return owner.m_state.loopStart != owner.m_initial.loopStart; },
            [this](int64 v) { LoopEdit::setLoopStart(owner.m_state, v, false); });
        add("Loop End:", [this] { return juce::String(owner.m_state.loopEnd); },
            [this] { return owner.m_state.loopEnd != owner.m_initial.loopEnd; },
            [this](int64 v) { LoopEdit::setLoopEnd(owner.m_state, v, false); });

        add("Loop Length:", [this] { return juce::String(owner.m_state.loopLength()); },
            [this] { return owner.m_state.loopLength() != owner.m_initial.loopLength(); },
            [this](int64 v) { LoopEdit::setLoopLength(owner.m_state, v); });
        add("Sample Start:", [this] { return juce::String(owner.m_state.sampleStart); },
            [this] { return owner.m_state.sampleStart != owner.m_initial.sampleStart; },
            [this](int64 v) { LoopEdit::setSampleStart(owner.m_state, v); });
        add("Sample End:", [this] { return juce::String(owner.m_state.sampleEnd); },
            [this] { return owner.m_state.sampleEnd != owner.m_initial.sampleEnd; },
            [this](int64 v) { LoopEdit::setSampleEnd(owner.m_state, v); });

        add("XFade:", [this] { return juce::String(owner.m_state.crossfade) + " samples"; },
            [this] { return owner.m_state.crossfade != owner.m_initial.crossfade; },
            [this](int64 v) { LoopEdit::setCrossfade(owner.m_state, v); });
        add("Seam:", [this] {
                if (!owner.m_state.loopOn || owner.m_state.loopStart < 4)
                    return juce::String("-");
                return juce::String(owner.m_seamDb, 1) + " dB"; });
        add({}, [] { return juce::String(); });

        refresh();
    }

    void refresh()
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        for (auto& f : fields)
        {
            if (!f->value.isBeingEdited())
                f->value.setText(f->get(), juce::dontSendNotification);
            const bool changed = f->changed && f->changed();
            f->value.setColour(juce::Label::textColourId, changed ? theme.error : theme.text);
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        g.setColour(theme.panelAlternate);
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);
        g.setColour(theme.border);
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 4.0f, 1.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(8, 4);
        const int cols = 5, rows = 3;
        const int colW = r.getWidth() / cols;
        const int rowH = r.getHeight() / rows;
        for (size_t i = 0; i < fields.size(); ++i)
        {
            const int col = static_cast<int>(i) / rows, row = static_cast<int>(i) % rows;
            juce::Rectangle<int> cell(r.getX() + col * colW, r.getY() + row * rowH, colW, rowH);
            fields[i]->name.setBounds(cell.removeFromLeft(juce::jmin(90, cell.getWidth() / 2)));
            fields[i]->value.setBounds(cell.reduced(0, 1));
        }
    }

private:
    struct Field
    {
        juce::Label name, value;
        std::function<juce::String()> get;
        std::function<bool()> changed;
    };

    void add(const juce::String& name, std::function<juce::String()> get,
             std::function<bool()> changed = {}, std::function<void(int64)> set = {},
             std::function<void(const juce::String&)> setText = {})
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        auto f = std::make_unique<Field>();
        f->get = std::move(get);
        f->changed = std::move(changed);
        f->name.setText(name, juce::dontSendNotification);
        f->name.setFont(ui::smallFont());
        f->name.setColour(juce::Label::textColourId, theme.textMuted);
        f->name.setJustificationType(juce::Justification::centredLeft);
        f->value.setFont(ui::smallFont());
        f->value.setJustificationType(juce::Justification::centredLeft);
        if (set)
        {
            // Double-click to type an exact value (in samples).
            f->value.setEditable(false, true, false);
            f->value.setTooltip("Double-click to type a value in samples");
            auto* raw = f.get();
            f->value.onTextChange = [this, raw, set]()
            {
                const auto text = raw->value.getText().retainCharacters("0123456789-");
                if (text.isNotEmpty())
                {
                    set(text.getLargeIntValue());
                    owner.stateChanged();
                }
                refresh();
            };
        }
        else if (setText)
        {
            // Double-click to type (a note name or MIDI number for the root)
            f->value.setEditable(false, true, false);
            f->value.setTooltip("Double-click to type a note (C#3; C3 = 60) or a MIDI number");
            auto* raw = f.get();
            f->value.onTextChange = [this, raw, setText]()
            {
                setText(raw->value.getText());
                owner.stateChanged();
                refresh();
            };
        }
        addAndMakeVisible(f->name);
        addAndMakeVisible(f->value);
        fields.push_back(std::move(f));
    }

    LoopEditorDialog& owner;
    std::vector<std::unique_ptr<Field>> fields;
};

//==============================================================================
// Waveform overview with START / LOOP / END flags
//==============================================================================
class LoopEditorDialog::Overview : public juce::Component,
                                    public juce::SettableTooltipClient
{
public:
    explicit Overview(LoopEditorDialog& o) : owner(o)
    {
        setTooltip("Drag START / END to set the sample start and end, the LOOP flags (or the "
                   "loop's edges) to set the loop; drag inside the loop to move it");
    }

    void paint(juce::Graphics& g) override
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        const auto& s = owner.m_state;
        const int numCh = owner.m_source.getNumChannels();

        g.fillAll(theme.waveformBackground);
        const auto wave = waveArea();
        if (numCh == 0 || s.totalSamples <= 0)
            return;

        // Cut audio (before START / from END) is dimmed.
        g.setColour(juce::Colours::black.withAlpha(0.35f));
        g.fillRect(juce::Rectangle<float>((float) wave.getX(), (float) wave.getY(),
                                          xOf(s.sampleStart) - wave.getX(), (float) wave.getHeight()));
        g.fillRect(juce::Rectangle<float>(xOf(s.sampleEnd), (float) wave.getY(),
                                          wave.getRight() - xOf(s.sampleEnd), (float) wave.getHeight()));

        if (s.loopOn)
        {
            g.setColour(kFlagLoop.withAlpha(0.16f));
            g.fillRect(juce::Rectangle<float>(xOf(s.loopStart), (float) wave.getY(),
                                              juce::jmax(1.0f, xOf(s.loopEnd) - xOf(s.loopStart)),
                                              (float) wave.getHeight()));
            if (s.crossfade > 0)
            {
                g.setColour(theme.accent.withAlpha(0.28f));
                g.fillRect(juce::Rectangle<float>(xOf(s.loopEnd - s.crossfade), (float) wave.getY(),
                                                  juce::jmax(1.0f, xOf(s.loopEnd) - xOf(s.loopEnd - s.crossfade)),
                                                  (float) wave.getHeight()));
            }
        }

        // Waveform: min/max per pixel column, one lane per channel.
        buildCache(wave.getWidth());
        const float laneH = (float) wave.getHeight() / (float) numCh;
        for (int ch = 0; ch < numCh; ++ch)
        {
            const float mid = wave.getY() + laneH * (ch + 0.5f);
            const float half = laneH * 0.5f - 2.0f;
            g.setColour(theme.gridLine.withAlpha(0.5f));
            g.drawHorizontalLine(juce::roundToInt(mid), (float) wave.getX(), (float) wave.getRight());
            g.setColour(channelColour(ch));
            const auto& col = cache[(size_t) ch];
            for (int x = 0; x < (int) col.size(); ++x)
            {
                const float lo = juce::jlimit(-1.0f, 1.0f, col[(size_t) x].first * owner.m_overviewGain);
                const float hi = juce::jlimit(-1.0f, 1.0f, col[(size_t) x].second * owner.m_overviewGain);
                g.drawVerticalLine(wave.getX() + x, mid - hi * half, mid - lo * half + 1.0f);
            }
            if (ch > 0)
            {
                g.setColour(theme.border);
                g.drawHorizontalLine(juce::roundToInt(wave.getY() + laneH * ch), (float) wave.getX(), (float) wave.getRight());
            }
        }

        // Marker lines
        const auto line = [&](int64 pos, juce::Colour c)
        {
            g.setColour(c);
            g.drawVerticalLine(juce::roundToInt(xOf(pos)), 0.0f, (float) getHeight());
        };
        line(s.sampleStart, kFlagStart);
        line(s.sampleEnd, kFlagEnd);
        if (s.loopOn)
        {
            line(s.loopStart, kFlagLoop);
            line(s.loopEnd, kFlagLoop);
        }

        // Flags: START / END on top, LOOP at the bottom.
        drawFlag(g, startFlag(), "START", kFlagStart);
        drawFlag(g, endFlag(), "END", kFlagEnd);
        if (s.loopOn)
        {
            drawFlag(g, loopStartFlag(), "LOOP", kFlagLoop);
            drawFlag(g, loopEndFlag(), "LOOP", kFlagLoop);
        }

        // Playback position
        const int64 play = owner.playbackFilePosition();
        if (play >= 0)
        {
            g.setColour(juce::Colours::white);
            g.drawVerticalLine(juce::roundToInt(xOf(play)), (float) wave.getY(), (float) wave.getBottom());
        }

        g.setColour(theme.border);
        g.drawRect(getLocalBounds());
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const auto t = hitTarget(e.position);
        setMouseCursor(t == Target::LoopBody ? juce::MouseCursor::DraggingHandCursor
                       : t != Target::None   ? juce::MouseCursor::LeftRightResizeCursor
                                             : juce::MouseCursor::NormalCursor);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        dragTarget = hitTarget(e.position);
        dragStartState = owner.m_state;
        dragStartSample = sampleOf(e.position.x);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (dragTarget == Target::None)
            return;
        auto& s = owner.m_state;
        const int64 pos = sampleOf(e.position.x);
        switch (dragTarget)
        {
            case Target::SampleStart: LoopEdit::setSampleStart(s, pos); break;
            case Target::SampleEnd:   LoopEdit::setSampleEnd(s, pos); break;
            case Target::LoopStart:   LoopEdit::setLoopStart(s, pos, owner.m_lengthLock); break;
            case Target::LoopEnd:     LoopEdit::setLoopEnd(s, pos, owner.m_lengthLock); break;
            case Target::LoopBody:
            {
                const int64 delta = pos - dragStartSample;
                s.loopStart = dragStartState.loopStart;
                s.loopEnd = dragStartState.loopEnd;
                LoopEdit::moveLoop(s, delta);
                break;
            }
            case Target::None: break;
        }
        owner.stateChanged();
    }

    void mouseUp(const juce::MouseEvent&) override { dragTarget = Target::None; }

    void resized() override { cacheWidth = -1; }

private:
    enum class Target { None, SampleStart, SampleEnd, LoopStart, LoopEnd, LoopBody };

    juce::Rectangle<int> waveArea() const
    {
        return getLocalBounds().withTrimmedTop(kFlagHeight).withTrimmedBottom(kFlagHeight);
    }

    float xOf(int64 sample) const
    {
        const auto total = (double) juce::jmax<int64>(1, owner.m_state.totalSamples);
        return (float) (sample / total * getWidth());
    }

    int64 sampleOf(float x) const
    {
        const auto total = (double) owner.m_state.totalSamples;
        return (int64) std::llround(juce::jlimit(0.0, 1.0, (double) x / juce::jmax(1, getWidth())) * total);
    }

    juce::Rectangle<float> flagRect(int64 pos, const juce::String& text, bool top, bool leftOfLine) const
    {
        const float w = (float) juce::GlyphArrangement::getStringWidthInt(ui::smallFont(), text) + 10.0f;
        const float x = xOf(pos);
        const float y = top ? 0.0f : (float) (getHeight() - kFlagHeight);
        float left = leftOfLine ? x - w : x;
        left = juce::jlimit(0.0f, juce::jmax(0.0f, getWidth() - w), left);
        return { left, y, w, (float) kFlagHeight };
    }
    juce::Rectangle<float> startFlag() const     { return flagRect(owner.m_state.sampleStart, "START", true, false); }
    juce::Rectangle<float> endFlag() const       { return flagRect(owner.m_state.sampleEnd, "END", true, true); }
    juce::Rectangle<float> loopStartFlag() const { return flagRect(owner.m_state.loopStart, "LOOP", false, false); }
    juce::Rectangle<float> loopEndFlag() const   { return flagRect(owner.m_state.loopEnd, "LOOP", false, true); }

    static void drawFlag(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, juce::Colour c)
    {
        g.setColour(c);
        g.fillRect(r);
        g.setColour(juce::Colours::black);
        g.setFont(ui::smallBoldFont());
        g.drawText(text, r, juce::Justification::centred, false);
    }

    Target hitTarget(juce::Point<float> p) const
    {
        const auto& s = owner.m_state;
        if (s.loopOn)
        {
            if (loopStartFlag().contains(p)) return Target::LoopStart;
            if (loopEndFlag().contains(p))   return Target::LoopEnd;
        }
        if (startFlag().contains(p)) return Target::SampleStart;
        if (endFlag().contains(p))   return Target::SampleEnd;

        const auto near = [&](int64 pos) { return std::abs(p.x - xOf(pos)) <= 5.0f; };
        if (s.loopOn)
        {
            if (near(s.loopEnd))   return Target::LoopEnd;
            if (near(s.loopStart)) return Target::LoopStart;
        }
        if (near(s.sampleStart)) return Target::SampleStart;
        if (near(s.sampleEnd))   return Target::SampleEnd;
        if (s.loopOn && p.x > xOf(s.loopStart) && p.x < xOf(s.loopEnd))
            return Target::LoopBody;
        return Target::None;
    }

    void buildCache(int width)
    {
        if (width == cacheWidth)
            return;
        cacheWidth = width;
        const auto& src = owner.m_source;
        const int64 total = src.getNumSamples();
        cache.assign((size_t) src.getNumChannels(), {});
        if (width <= 0 || total <= 0)
            return;
        for (int ch = 0; ch < src.getNumChannels(); ++ch)
        {
            auto& col = cache[(size_t) ch];
            col.resize((size_t) width);
            const float* d = src.getReadPointer(ch);
            for (int x = 0; x < width; ++x)
            {
                const int64 a = total * x / width;
                const int64 b = juce::jmax(a + 1, total * (x + 1) / width);
                float lo = d[a], hi = d[a];
                for (int64 i = a; i < b && i < total; ++i)
                {
                    lo = juce::jmin(lo, d[i]);
                    hi = juce::jmax(hi, d[i]);
                }
                col[(size_t) x] = { lo, hi };
            }
        }
    }

    LoopEditorDialog& owner;
    Target dragTarget = Target::None;
    LoopEdit::State dragStartState;
    int64 dragStartSample = 0;
    int cacheWidth = -1;
    std::vector<std::vector<std::pair<float, float>>> cache;
};

//==============================================================================
// Split bar between the overview and the seam view
//==============================================================================
class LoopEditorDialog::SplitBar : public juce::Component,
                                    public juce::SettableTooltipClient
{
public:
    explicit SplitBar(LoopEditorDialog& o) : owner(o)
    {
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        setTooltip("Drag to share the height between the waveform and the loop view");
    }

    void paint(juce::Graphics& g) override
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        g.fillAll(theme.panelAlternate);
        g.setColour(theme.textMuted);
        const float cx = getWidth() * 0.5f, cy = getHeight() * 0.5f;
        for (int i = -2; i <= 2; ++i)
            g.fillEllipse(cx + i * 8.0f - 1.5f, cy - 1.5f, 3.0f, 3.0f);
    }

    void mouseDown(const juce::MouseEvent&) override { startSplit = owner.m_split; }

    void mouseDrag(const juce::MouseEvent& e) override;

private:
    LoopEditorDialog& owner;
    float startSplit = 0.45f;
};

//==============================================================================
// Seam view: the audio before the loop end | the loop start
//==============================================================================
class LoopEditorDialog::SeamView : public juce::Component,
                                    public juce::SettableTooltipClient
{
public:
    explicit SeamView(LoopEditorDialog& o) : owner(o)
    {
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        setTooltip("Left of the centre: the end of the loop. Right: the loop start. Drag a side "
                   "to slide that loop point (the wave follows the mouse); the faint traces are "
                   "the audio before the loop start / after the loop end. Wheel: zoom");
    }

    void paint(juce::Graphics& g) override
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        const auto& s = owner.m_state;
        const int numCh = owner.m_source.getNumChannels();
        g.fillAll(theme.waveformBackground.brighter(0.04f));
        if (numCh == 0 || s.loopLength() <= 0)
            return;

        const double pps = LoopEdit::pixelsPerSample(owner.m_zoomStep);
        const float cx = std::floor(getWidth() * 0.5f) + 0.5f;
        const int64 visible = (int64) std::ceil(cx / pps) + 2;   // samples per side
        const float laneH = (float) getHeight() / (float) numCh;

        for (int ch = 0; ch < numCh; ++ch)
        {
            const juce::Rectangle<float> lane(0.0f, laneH * ch, (float) getWidth(), laneH);
            drawLane(g, lane, ch, numCh, pps, cx, visible);
            if (ch > 0)
            {
                g.setColour(theme.border);
                g.drawHorizontalLine(juce::roundToInt(lane.getY()), 0.0f, (float) getWidth());
            }
        }

        // The wrap point.
        g.setColour(theme.text.withAlpha(0.5f));
        g.drawVerticalLine(juce::roundToInt(cx - 0.5f), 0.0f, (float) getHeight());

        if (!s.loopOn)
        {
            g.setColour(theme.textMuted);
            g.setFont(ui::bodyFont());
            g.drawText("Loop off (L or the Loop button turns it on)", getLocalBounds(),
                       juce::Justification::centred);
        }
        g.setColour(theme.border);
        g.drawRect(getLocalBounds());
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        draggingEnd = e.position.x < getWidth() * 0.5f;
        downStart = owner.m_state.loopStart;
        downEnd = owner.m_state.loopEnd;
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        const double pps = LoopEdit::pixelsPerSample(owner.m_zoomStep);
        const int64 delta = (int64) std::llround(e.getDistanceFromDragStartX() / pps);
        auto& s = owner.m_state;
        // The wave follows the mouse: pulling it right moves the point earlier.
        if (draggingEnd)
            LoopEdit::setLoopEnd(s, downEnd - delta, owner.m_lengthLock);
        else
            LoopEdit::setLoopStart(s, downStart - delta, owner.m_lengthLock);
        owner.stateChanged();
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (w.deltaY != 0.0f)
            owner.setZoomStep(owner.m_zoomStep + (w.deltaY > 0.0f ? 1 : -1));
    }

private:
    // Index of the m-th sample heard before the wrap / from the wrap on.
    int64 beforeWrap(int64 m) const
    {
        const auto& s = owner.m_state;
        return s.loopEnd - 1 - (m % s.loopLength());
    }
    int64 afterWrap(int64 m) const
    {
        const auto& s = owner.m_state;
        return s.loopStart + (m % s.loopLength());
    }

    void drawLane(juce::Graphics& g, juce::Rectangle<float> lane, int ch, int numCh,
                  double pps, float cx, int64 visible) const
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        const auto& s = owner.m_state;
        const int64 total = s.totalSamples;

        // Auto vertical scale from what is heard in view.
        float peak = 1.0e-6f;
        for (int64 m = 0; m < visible; ++m)
        {
            peak = juce::jmax(peak, std::abs(owner.heardAt(ch, beforeWrap(m))),
                              std::abs(owner.heardAt(ch, afterWrap(m))));
        }
        const float mid = lane.getCentreY();
        const float scale = (lane.getHeight() * 0.5f - 6.0f) / peak;
        const auto yOf = [&](float v) { return mid - v * scale; };

        // Crossfade zone (end of the loop, left of the wrap).
        if (s.loopOn && s.crossfade > 0)
        {
            const float w = (float) juce::jmin((double) cx, s.crossfade * pps);
            g.setColour(theme.accent.withAlpha(0.14f));
            g.fillRect(juce::Rectangle<float>(cx - w, lane.getY(), w, lane.getHeight()));
        }

        g.setColour(theme.gridLine.withAlpha(0.6f));
        const float dashes[] = { 3.0f, 3.0f };
        g.drawDashedLine({ 0.0f, mid, lane.getRight(), mid }, dashes, 2, 1.0f);

        const auto colour = channelColour(ch);

        // Faint: the audio before the loop start (left) and after the loop end (right).
        std::vector<std::pair<float, float>> ghostLeft, ghostRight;
        for (int64 m = 0; m < visible && s.loopStart - 1 - m >= 0; ++m)
            ghostLeft.push_back({ cx - (float) ((m + 0.5) * pps), owner.sampleAt(ch, s.loopStart - 1 - m) });
        for (int64 m = 0; m < visible && s.loopEnd + m < total; ++m)
            ghostRight.push_back({ cx + (float) ((m + 0.5) * pps), owner.sampleAt(ch, s.loopEnd + m) });
        g.setColour(colour.withAlpha(0.28f));
        drawTrace(g, ghostLeft, yOf, pps, false);
        drawTrace(g, ghostRight, yOf, pps, false);

        // Heard: the end of the loop, then (across the centre) the loop start.
        std::vector<std::pair<float, float>> heard;
        heard.reserve((size_t) (2 * visible));
        for (int64 m = visible - 1; m >= 0; --m)
            heard.push_back({ cx - (float) ((m + 0.5) * pps), owner.heardAt(ch, beforeWrap(m)) });
        for (int64 m = 0; m < visible; ++m)
            heard.push_back({ cx + (float) ((m + 0.5) * pps), owner.heardAt(ch, afterWrap(m)) });
        g.setColour(colour);
        drawTrace(g, heard, yOf, pps, LoopEdit::showsSamplePoints(owner.m_zoomStep));

        // Labels, as ExSC: the channel, the loop start time (right of the
        // wrap) and the loop end time (left of it).
        g.setFont(ui::smallFont());
        auto name = owner.m_info.name;
        if (const auto cn = channelName(ch, numCh); cn.isNotEmpty())
            name << " (" << cn << ")";
        g.setColour(theme.text);
        g.drawText(name, lane.reduced(6.0f, 2.0f).removeFromTop(16.0f), juce::Justification::topLeft, true);
        g.setColour(theme.accent.brighter(0.4f));
        g.drawText("<- " + LoopEdit::formatTime(s.loopStart, owner.m_info.sampleRate),
                   juce::Rectangle<float>(cx + 4.0f, lane.getY() + 2.0f, 140.0f, 16.0f),
                   juce::Justification::centredLeft, false);
        g.drawText(LoopEdit::formatTime(s.loopEnd, owner.m_info.sampleRate) + " ->",
                   juce::Rectangle<float>(cx - 144.0f, lane.getBottom() - 18.0f, 140.0f, 16.0f),
                   juce::Justification::centredRight, false);
    }

    // points: (x, value), in increasing x.
    template <typename YOf>
    static void drawTrace(juce::Graphics& g, const std::vector<std::pair<float, float>>& pts,
                          YOf yOf, double pps, bool dots)
    {
        if (pts.empty())
            return;
        if (pps >= 1.0)
        {
            juce::Path p;
            p.startNewSubPath(pts.front().first, yOf(pts.front().second));
            for (size_t i = 1; i < pts.size(); ++i)
                p.lineTo(pts[i].first, yOf(pts[i].second));
            g.strokePath(p, juce::PathStrokeType(1.3f));
            if (dots)
                for (const auto& pt : pts)
                    g.fillEllipse(pt.first - 2.5f, yOf(pt.second) - 2.5f, 5.0f, 5.0f);
            return;
        }
        // Zoomed out: min / max per pixel column.
        size_t i = 0;
        while (i < pts.size())
        {
            const int col = (int) std::floor(pts[i].first);
            float lo = pts[i].second, hi = lo;
            while (i < pts.size() && (int) std::floor(pts[i].first) == col)
            {
                lo = juce::jmin(lo, pts[i].second);
                hi = juce::jmax(hi, pts[i].second);
                ++i;
            }
            g.drawVerticalLine(col, yOf(hi), yOf(lo) + 1.0f);
        }
    }

    LoopEditorDialog& owner;
    bool draggingEnd = true;
    int64 downStart = 0, downEnd = 0;
};

void LoopEditorDialog::SplitBar::mouseDrag(const juce::MouseEvent& e)
{
    const int total = owner.m_overview->getHeight() + owner.m_seamView->getHeight();
    if (total <= 0)
        return;
    owner.m_split = juce::jlimit(0.15f, 0.8f, startSplit + (float) e.getDistanceFromDragStartY() / (float) total);
    owner.resized();
}

//==============================================================================
// XFade field: drag left / right to set the crossfade
//==============================================================================
class LoopEditorDialog::XFadeField : public juce::Component,
                                    public juce::SettableTooltipClient
{
public:
    explicit XFadeField(LoopEditorDialog& o) : owner(o)
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        setTooltip("Drag left / right to set the loop crossfade (Shift: steps of 100 samples). "
                   "Cmd/Ctrl-click: no crossfade. The end of the loop is mixed with the audio "
                   "leading into the loop start, so the wrap continues naturally");
    }

    void paint(juce::Graphics& g) override
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(theme.waveformBackground);
        g.fillRoundedRectangle(r, 3.0f);
        g.setColour(isMouseOverOrDragging() ? theme.accent : theme.border);
        g.drawRoundedRectangle(r, 3.0f, 1.0f);

        const auto& s = owner.m_state;
        const int pct = s.loopLength() > 0 ? juce::roundToInt(100.0 * s.crossfade / s.loopLength()) : 0;
        g.setColour(s.loopOn ? theme.error.brighter(0.2f) : theme.textMuted);
        g.setFont(ui::boldValueFont());
        g.drawText(juce::String(s.crossfade) + " samples, " + juce::String(pct) + "%",
                   getLocalBounds(), juce::Justification::centred);
    }

    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            LoopEdit::setCrossfade(owner.m_state, 0);
            owner.stateChanged();
            ignoreDrag = true;
            return;
        }
        ignoreDrag = false;
        startValue = owner.m_state.crossfade;
        lastX = e.getPosition().x;
        accumulated = 0;
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (ignoreDrag)
            return;
        // Relative steps, so Shift can be pressed / released mid-drag.
        const int dx = e.getPosition().x - lastX;
        lastX = e.getPosition().x;
        accumulated += (int64) dx * (e.mods.isShiftDown() ? 100 : 1);
        LoopEdit::setCrossfade(owner.m_state, startValue + accumulated);
        if (owner.m_state.crossfade != startValue + accumulated)
        {
            // Clamped: keep the drag anchored to the limit.
            accumulated = owner.m_state.crossfade - startValue;
        }
        owner.stateChanged();
    }

private:
    LoopEditorDialog& owner;
    int64 startValue = 0;
    int64 accumulated = 0;
    int lastX = 0;
    bool ignoreDrag = false;
};

//==============================================================================
// LoopEditorDialog
//==============================================================================
LoopEditorDialog::LoopEditorDialog(juce::AudioBuffer<float> source, const Info& info,
                                   const LoopEdit::State& initialState)
    : m_source(std::move(source)), m_info(info), m_initial(initialState), m_state(initialState)
{
    LoopEdit::normalise(m_initial);
    m_state = m_initial;
    m_playState = m_state;

    m_infoPanel = std::make_unique<InfoPanel>(*this);
    m_overview = std::make_unique<Overview>(*this);
    m_splitBar = std::make_unique<SplitBar>(*this);
    m_seamView = std::make_unique<SeamView>(*this);
    m_xfadeField = std::make_unique<XFadeField>(*this);
    addAndMakeVisible(*m_infoPanel);
    addAndMakeVisible(*m_overview);
    addAndMakeVisible(*m_splitBar);
    addAndMakeVisible(*m_seamView);
    addAndMakeVisible(*m_xfadeField);

    m_xfadeLabel.setText("XFade:", juce::dontSendNotification);
    m_xfadeLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(m_xfadeLabel);

    m_curveCombo.addItem("Linear", 1);
    m_curveCombo.addItem("Equal Power", 2);
    m_curveCombo.addItem("S-Curve", 3);
    m_curveCombo.setTooltip("Crossfade curve. Linear suits loops whose two ends are in phase");
    m_curveCombo.setSelectedId(1 + (int) m_state.curve, juce::dontSendNotification);
    m_curveCombo.onChange = [this]
    {
        m_state.curve = static_cast<LoopRecipe::CrossfadeCurve>(m_curveCombo.getSelectedId() - 1);
        stateChanged();
    };
    addAndMakeVisible(m_curveCombo);

    m_lengthLockButton.setTooltip("Move the loop start and end together (the loop length stays)");
    m_lengthLockButton.onClick = [this] { m_lengthLock = m_lengthLockButton.getToggleState(); };
    addAndMakeVisible(m_lengthLockButton);

    m_loopButton.setTooltip("Turn the sustain loop on or off (L)");
    m_loopButton.onClick = [this]
    {
        m_state.loopOn = m_loopButton.getToggleState();
        stateChanged();
    };
    addAndMakeVisible(m_loopButton);

    m_zoomTitle.setText("Zoom:", juce::dontSendNotification);
    m_zoomTitle.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(m_zoomTitle);
    m_zoomLabel.setTooltip("Loop view zoom (Z / X or the mouse wheel). Click: back to 1:1");
    m_zoomLabel.onClick = [this] { setZoomStep(LoopEdit::defaultZoomStep()); };
    m_zoomOutButton.onClick = [this] { setZoomStep(m_zoomStep - 1); };
    m_zoomInButton.onClick = [this] { setZoomStep(m_zoomStep + 1); };
    addAndMakeVisible(m_zoomLabel);
    addAndMakeVisible(m_zoomOutButton);
    addAndMakeVisible(m_zoomInButton);

    m_playButton.setTooltip("Play the sample as a sampler would: the start, then the loop "
                            "repeating (Space). Keeps playing while you move the points");
    m_playButton.onClick = [this] { togglePlay(); };
    m_autoFindButton.setTooltip("Find the best loop inside the current loop (or the second half "
                                "of the sample when the loop is off). Press again for the next one");
    m_autoFindButton.onClick = [this] { autoFind(); };
    m_cutButton.setTooltip("Set the sample end to the loop end: nothing after the loop is kept");
    m_cutButton.onClick = [this] { LoopEdit::cutToLoopEnd(m_state); stateChanged(); };
    m_resetButton.setTooltip("Back to the loop and sample points the editor opened with");
    m_resetButton.onClick = [this] { reset(); };
    m_exportButton.setTooltip("Save the edited sample, with its loop, as a new WAV file (E)");
    m_exportButton.onClick = [this] { doExport(); };
    m_cancelButton.onClick = [this] { cancel(); };
    m_applyButton.setTooltip("Write the loop (WAV smpl chunk), the crossfade and the sample "
                             "start / end into the file. One undo step");
    m_applyButton.onClick = [this] { doApply(); };

    for (auto* b : { &m_playButton, &m_autoFindButton, &m_cutButton, &m_resetButton,
                     &m_exportButton, &m_cancelButton, &m_applyButton })
        addAndMakeVisible(*b);

    // Keep keyboard focus on the dialog so its shortcuts work after a click.
    for (auto* c : std::initializer_list<juce::Component*> {
             &m_curveCombo, &m_lengthLockButton, &m_loopButton, &m_zoomLabel, &m_zoomOutButton,
             &m_zoomInButton, &m_playButton, &m_autoFindButton, &m_cutButton, &m_resetButton,
             &m_exportButton, &m_cancelButton, &m_applyButton })
        c->setWantsKeyboardFocus(false);
    setWantsKeyboardFocus(true);

    setSize(940, 700);
    stateChanged();
    setZoomStep(m_zoomStep);
    startTimerHz(30);
}

LoopEditorDialog::~LoopEditorDialog()
{
    stopTimer();
    if (m_playing && onStop)
        onStop();
}

void LoopEditorDialog::setState(const LoopEdit::State& s)
{
    m_state = s;
    stateChanged();
}

//==============================================================================
float LoopEditorDialog::sampleAt(int channel, int64 index) const
{
    if (channel < 0 || channel >= m_source.getNumChannels() || index < 0 || index >= m_source.getNumSamples())
        return 0.0f;
    return m_source.getSample(channel, (int) index);
}

float LoopEditorDialog::heardAt(int channel, int64 index) const
{
    const int n = m_fade.getNumSamples();
    if (n > 0 && index >= m_fadeStart && index < m_fadeStart + n && channel < m_fade.getNumChannels())
        return m_fade.getSample(channel, (int) (index - m_fadeStart));
    return sampleAt(channel, index);
}

int64 LoopEditorDialog::playbackFilePosition() const
{
    if (!m_playing || !getEnginePosition)
        return -1;
    const double pos = (getEnginePosition() - m_playOffsetSeconds) * m_info.sampleRate;
    return LoopEdit::previewToFile(m_playState, (int64) std::llround(juce::jmax(0.0, pos)));
}

//==============================================================================
void LoopEditorDialog::stateChanged()
{
    LoopEdit::normalise(m_state);
    m_fade = LoopEdit::renderCrossfade(m_source, m_state);
    m_fadeStart = m_state.loopEnd - m_fade.getNumSamples();
    m_seamDb = LoopEdit::seamErrorDb(m_source, m_state, 64);

    m_loopButton.setToggleState(m_state.loopOn, juce::dontSendNotification);
    m_curveCombo.setSelectedId(1 + (int) m_state.curve, juce::dontSendNotification);
    m_infoPanel->refresh();
    m_overview->repaint();
    m_seamView->repaint();
    m_xfadeField->repaint();
    updateButtons();
    // A running audition follows in timerCallback (throttled).
}

void LoopEditorDialog::updateButtons()
{
    m_playButton.setButtonText(m_playing ? "Stop" : "Play");
    m_playButton.setColour(juce::TextButton::buttonColourId,
                           m_playing ? juce::Colour(ui::kButtonPreviewActive)
                                     : getLookAndFeel().findColour(juce::TextButton::buttonColourId));
    m_applyButton.setEnabled(m_state != m_initial);
    m_resetButton.setEnabled(m_state != m_initial);
    m_cutButton.setEnabled(m_state.loopOn && m_state.sampleEnd != m_state.loopEnd);
    m_xfadeField->setEnabled(m_state.loopOn);
    m_curveCombo.setEnabled(m_state.loopOn);
}

void LoopEditorDialog::setZoomStep(int step)
{
    m_zoomStep = juce::jlimit(0, LoopEdit::numZoomSteps() - 1, step);
    m_zoomLabel.setButtonText(LoopEdit::zoomLabel(m_zoomStep));
    m_zoomOutButton.setEnabled(m_zoomStep > 0);
    m_zoomInButton.setEnabled(m_zoomStep < LoopEdit::numZoomSteps() - 1);
    m_seamView->repaint();
}

void LoopEditorDialog::reset()
{
    m_state = m_initial;
    m_candidates.clear();
    stateChanged();
}

//==============================================================================
// Audition

void LoopEditorDialog::togglePlay()
{
    if (m_playing)
        stopPlaying();
    else
        startPlaying(0.0);
}

void LoopEditorDialog::startPlaying(double startAtSamples)
{
    if (!onPlay)
        return;
    const double sr = m_info.sampleRate;
    auto preview = LoopEdit::renderPreview(m_source, m_state, (int64) (30.0 * sr), (int64) (90.0 * sr));
    if (preview.buffer.getNumSamples() == 0)
        return;

    m_previewBuffer = std::move(preview.buffer);
    m_playState = m_state;
    m_playOffsetSeconds = (double) m_state.sampleStart / sr;
    onPlay(m_previewBuffer, sr, m_playOffsetSeconds, startAtSamples / sr);
    m_playing = true;
    m_lastRestartMs = juce::Time::getMillisecondCounter();
    updateButtons();
}

void LoopEditorDialog::stopPlaying()
{
    if (!m_playing)
        return;
    m_playing = false;
    if (onStop)
        onStop();
    updateButtons();
    m_overview->repaint();
}

void LoopEditorDialog::restartAtSamePoint()
{
    // Carry on from the same point of the sound with the new loop, so moving
    // the points while listening does not start the note over.
    const double pos = getEnginePosition
                           ? (getEnginePosition() - m_playOffsetSeconds) * m_info.sampleRate : 0.0;
    const int64 previewPos = (int64) std::llround(juce::jmax(0.0, pos));
    const int64 filePos = LoopEdit::previewToFile(m_playState, previewPos);
    const bool looping = LoopEdit::previewIsLooping(m_playState, previewPos);
    startPlaying((double) LoopEdit::previewPositionFor(m_state, filePos, looping));
}

void LoopEditorDialog::timerCallback()
{
    if (!m_playing)
        return;

    if (isEnginePlaying && !isEnginePlaying())
    {
        // Stopped elsewhere (Space in the main window, the transport...).
        stopPlaying();
        return;
    }

    if (m_state != m_playState
        && juce::Time::getMillisecondCounter() - m_lastRestartMs >= 80)
        restartAtSamePoint();

    m_overview->repaint();
}

//==============================================================================
void LoopEditorDialog::autoFind()
{
    const double sr = m_info.sampleRate;
    const bool cycling = !m_candidates.empty() && m_candidateIndex >= 0
                         && m_candidateIndex < (int) m_candidates.size()
                         && m_state.loopOn
                         && m_state.loopStart == m_candidates[(size_t) m_candidateIndex].startSample
                         && m_state.loopEnd == m_candidates[(size_t) m_candidateIndex].endSample
                         && m_state.sampleStart == m_candidatesFor.sampleStart
                         && m_state.sampleEnd == m_candidatesFor.sampleEnd;

    if (cycling)
    {
        m_candidateIndex = (m_candidateIndex + 1) % (int) m_candidates.size();
    }
    else
    {
        // Search around the current loop (one loop length either side) for a
        // loop of a similar length -- half to three times it -- or, with the
        // loop off, the second half of the kept audio (past the attack, where
        // a sustain loop belongs). Searching only inside a short loop (a few
        // cycles) left nothing to choose from.
        LoopRecipe recipe;
        recipe.autoFindEnabled = true;
        int64 from = m_state.sampleStart + (m_state.sampleEnd - m_state.sampleStart) / 2;
        int64 to = m_state.sampleEnd;
        if (m_state.loopOn)
        {
            const int64 len = m_state.loopLength();
            from = juce::jmax(m_state.sampleStart, m_state.loopStart - len);
            to = juce::jmin(m_state.sampleEnd, m_state.loopEnd + len);
            recipe.autoFindMinLengthPercent = (float) juce::jlimit(
                1.0, 99.0, 100.0 * 0.5 * (double) len / (double) juce::jmax<int64>(1, to - from));
        }
        juce::MouseCursor::showWaitCursor();
        m_candidates = LoopFinder::findCandidates(m_source, sr, from, to, recipe);
        juce::MouseCursor::hideWaitCursor();
        m_candidatesFor = m_state;
        m_candidateIndex = 0;
        if (m_candidates.empty())
        {
            m_autoFindButton.setButtonText("Auto Find (none)");
            return;
        }
    }

    const auto& c = m_candidates[(size_t) m_candidateIndex];
    m_state.loopOn = true;
    m_state.loopStart = c.startSample;
    m_state.loopEnd = c.endSample;
    // A seamless match needs no crossfade; otherwise make sure there is one.
    if (c.seamErrorDb <= LoopRecipe().seamlessThresholdDb)
        m_state.crossfade = 0;
    else if (m_state.crossfade == 0)
        m_state.crossfade = (int64) (0.01 * sr);
    stateChanged();
    m_autoFindButton.setButtonText("Auto Find (" + juce::String(m_candidateIndex + 1) + "/"
                                   + juce::String((int) m_candidates.size()) + ")");
}

//==============================================================================
void LoopEditorDialog::doExport()
{
    if (!onExport)
        return;
    const auto edited = LoopEdit::renderEdited(m_source, m_state);
    if (edited.getNumSamples() > 0)
        onExport(edited, m_state);
}

void LoopEditorDialog::cancel()
{
    stopPlaying();
    if (onClose)
        onClose();
}

void LoopEditorDialog::doApply()
{
    stopPlaying();
    if (m_state != m_initial && onApply)
        onApply(m_state, LoopEdit::renderCrossfade(m_source, m_state));
    if (onClose)
        onClose();
}

//==============================================================================
bool LoopEditorDialog::keyPressed(const juce::KeyPress& key)
{
    const auto c = key.getTextCharacter();
    const int code = key.getKeyCode();
    const auto mods = key.getModifiers();

    if (code == juce::KeyPress::escapeKey)                 { cancel(); return true; }
    if (code == juce::KeyPress::spaceKey)                  { togglePlay(); return true; }
    if (c == '[' || c == ']')
    {
        // Root note down / up a semitone (none yet: from C3)
        const int root = m_state.rootNote < 0 ? 60 : m_state.rootNote + (c == ']' ? 1 : -1);
        m_state.rootNote = juce::jlimit(0, 127, root);
        stateChanged();
        return true;
    }
    if (code == juce::KeyPress::returnKey)                 { stopPlaying(); startPlaying(0.0); return true; }
    if (c == '0')                                          { stopPlaying(); return true; }
    if (c == 'z' || c == 'Z')                              { setZoomStep(m_zoomStep + 1); return true; }
    if (c == 'x' || c == 'X')                              { setZoomStep(m_zoomStep - 1); return true; }
    if (c == '+' || c == '=')
    {
        m_overviewGain = juce::jmin(32.0f, m_overviewGain * 1.5f);
        m_overview->repaint();
        return true;
    }
    if (c == '-' || c == '_')
    {
        m_overviewGain = juce::jmax(1.0f, m_overviewGain / 1.5f);
        m_overview->repaint();
        return true;
    }
    if ((c == 'l' || c == 'L') && !mods.isCommandDown())
    {
        m_state.loopOn = !m_state.loopOn;
        stateChanged();
        return true;
    }
    if ((c == 'e' || c == 'E') && !mods.isCommandDown())   { doExport(); return true; }

    if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
    {
        const int64 step = (mods.isShiftDown() ? 100 : 1) * (code == juce::KeyPress::leftKey ? -1 : 1);
        if (mods.isCommandDown() || mods.isCtrlDown())
            LoopEdit::setLoopStart(m_state, m_state.loopStart + step, m_lengthLock);
        else
            LoopEdit::setLoopEnd(m_state, m_state.loopEnd + step, m_lengthLock);
        stateChanged();
        return true;
    }
    return false;
}

//==============================================================================
void LoopEditorDialog::paint(juce::Graphics& g)
{
    g.fillAll(sampleworks::ThemeManager::getInstance().getCurrent().panel);
}

void LoopEditorDialog::resized()
{
    auto r = getLocalBounds().reduced(kPad);

    m_infoPanel->setBounds(r.removeFromTop(kInfoHeight));
    r.removeFromTop(8);

    // Bottom: buttons, then the loop controls above them.
    auto buttons = r.removeFromBottom(kRowHeight);
    r.removeFromBottom(6);
    auto controls = r.removeFromBottom(kRowHeight);
    r.removeFromBottom(8);

    // Views
    const int viewsH = r.getHeight() - kSplitHeight;
    const int overviewH = juce::roundToInt(viewsH * m_split);
    m_overview->setBounds(r.removeFromTop(overviewH));
    m_splitBar->setBounds(r.removeFromTop(kSplitHeight));
    m_seamView->setBounds(r);

    // Loop controls: XFade [field] curve  Length Lock  Loop  ...  Zoom: < 1:1 >
    m_xfadeLabel.setBounds(controls.removeFromLeft(50));
    controls.removeFromLeft(4);
    m_xfadeField->setBounds(controls.removeFromLeft(180));
    controls.removeFromLeft(8);
    m_curveCombo.setBounds(controls.removeFromLeft(120));
    controls.removeFromLeft(14);
    m_lengthLockButton.setBounds(controls.removeFromLeft(110));
    m_loopButton.setBounds(controls.removeFromLeft(70));
    m_zoomInButton.setBounds(controls.removeFromRight(28));
    m_zoomLabel.setBounds(controls.removeFromRight(64).reduced(3, 0));
    m_zoomOutButton.setBounds(controls.removeFromRight(28));
    m_zoomTitle.setBounds(controls.removeFromRight(50));

    // Buttons
    m_playButton.setBounds(buttons.removeFromLeft(84));
    buttons.removeFromLeft(8);
    m_autoFindButton.setBounds(buttons.removeFromLeft(130));
    buttons.removeFromLeft(8);
    m_cutButton.setBounds(buttons.removeFromLeft(130));
    m_applyButton.setBounds(buttons.removeFromRight(90));
    buttons.removeFromRight(8);
    m_cancelButton.setBounds(buttons.removeFromRight(90));
    buttons.removeFromRight(20);
    m_exportButton.setBounds(buttons.removeFromRight(96));
    buttons.removeFromRight(8);
    m_resetButton.setBounds(buttons.removeFromRight(84));
}
