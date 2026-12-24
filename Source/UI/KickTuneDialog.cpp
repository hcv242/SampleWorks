/*
  ==============================================================================

    KickTuneDialog.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    See KickTuneDialog.h.

  ==============================================================================
*/

#include "KickTuneDialog.h"
#include "../Audio/AudioEngine.h"
#include "../Utils/NoteNames.h"
#include "ThemeManager.h"
#include "UIConstants.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>

using juce::jlimit;
using juce::jmax;
using juce::jmin;
using KickTune::ControlPoint;
using KickTune::PitchFrame;
namespace ui = sampleworks::ui;

//==============================================================================
// The pitch editor: spectrogram, pitch track, envelope points and waveform
//==============================================================================

class KickTuneDialog::PitchEditor : public juce::Component
{
public:
    PitchEditor(const juce::AudioBuffer<float>& a, double rate, const std::vector<PitchFrame>& f)
        : audio(a), frames(f), duration(jmax(0.001, a.getNumSamples() / rate))
    {
        setTitle("Pitch envelope");
        // Points roughly every 35 ms where there is a pitch, all at zero.
        double next = 0.0;
        for (const auto& frame : frames)
            if (frame.hz > 0.0 && frame.confidence >= kShown && frame.time >= next)
            {
                points.push_back({ frame.time, 0.0 });
                next = frame.time + 0.035;
            }
        buildSpectrogram(rate);
        fitRange();
    }

    std::function<void()> changed;
    std::vector<ControlPoint> points;
    bool drawMode = false, showSpectrogram = true;

    void setGlobalCents(double cents)
    {
        globalCents = cents;
        fitRange();
        repaint();
    }

    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }
    bool hasSelectedPoint() const { return selected >= 0 && selected < static_cast<int>(points.size()); }
    bool hasRange() const { return rangeEnd - rangeStart >= 0.005; }

    void addPointAt(double time)
    {
        if (pitchAt(time) <= 0.0)
            return;
        pushUndo();
        const auto it = points.insert(lowerBound(time), { time, KickTune::correctionAt(points, time) });
        selected = static_cast<int>(std::distance(points.begin(), it));
        edited();
    }

    void addPointAtCentre() { addPointAt(duration * 0.5); }

    void deleteSelectedPoint()
    {
        if (! hasSelectedPoint())
            return;
        pushUndo();
        points.erase(points.begin() + selected);
        selected = -1;
        edited();
    }

    void smooth()
    {
        if (points.size() < 3)
            return;
        pushUndo();
        const auto before = points;
        for (size_t i = 1; i + 1 < points.size(); ++i)
            points[i].cents = 0.25 * before[i - 1].cents + 0.5 * before[i].cents + 0.25 * before[i + 1].cents;
        edited();
    }

    // One correction for the whole range: the one at its middle.
    void flattenRange()
    {
        if (! hasRange() || points.empty())
            return;
        pushUndo();
        const double cents = KickTune::correctionAt(points, (rangeStart + rangeEnd) * 0.5);
        points.erase(lowerBound(rangeStart), std::upper_bound(points.begin(), points.end(), rangeEnd,
                     [](double t, const ControlPoint& p) { return t < p.time; }));
        const auto at = points.insert(lowerBound(rangeStart), { rangeStart, cents });
        points.insert(at + 1, { rangeEnd, cents });
        selected = -1;
        edited();
    }

    void undo() { swapState(undoStack, redoStack); }
    void redo() { swapState(redoStack, undoStack); }

    //==========================================================================
    void paint(juce::Graphics& g) override
    {
        const auto pitch = pitchArea();
        const auto wave = waveArea();
        g.fillAll(juce::Colour(0xff171a20));

        if (showSpectrogram && spectrogram.isValid())
        {
            // The image spans kLowest..kHighest; show the visible notes of it.
            const auto rowOf = [this](double midi)
                { return juce::roundToInt((kHighest - midi) / (kHighest - kLowest) * spectrogram.getHeight()); };
            const int top = rowOf(highest), bottom = rowOf(lowest);
            g.setOpacity(0.78f);
            g.drawImage(spectrogram, juce::roundToInt(pitch.getX()), juce::roundToInt(pitch.getY()),
                        juce::roundToInt(pitch.getWidth()), juce::roundToInt(pitch.getHeight()),
                        0, top, spectrogram.getWidth(), jmax(1, bottom - top));
            g.setOpacity(1.0f);
        }

        // Note lines, with names where they fit.
        g.setFont(ui::smallFont());
        const float noteHeight = pitch.getHeight() / static_cast<float>(highest - lowest);
        for (int midi = static_cast<int>(std::ceil(lowest)); midi <= static_cast<int>(highest); ++midi)
        {
            const bool isC = midi % 12 == 0;
            const float y = midiToY(midi);
            g.setColour(juce::Colour(0xff8893a3).withAlpha(isC ? 0.45f : 0.16f));
            g.drawHorizontalLine(juce::roundToInt(y), pitch.getX(), pitch.getRight());
            if (isC || noteHeight >= 13.0f)
            {
                g.setColour(juce::Colour(isC ? 0xffb5bdc9 : 0xff7d8797));
                g.drawText(sampleworks::noteName(midi), 4, juce::roundToInt(y) - 7, 34, 14,
                           juce::Justification::centredLeft);
            }
        }

        paintWaveform(g, wave);

        g.setColour(juce::Colour(0xff8893a3));
        for (int i = 0; i <= 8; ++i)
        {
            const double t = duration * i / 8.0;
            const float x = timeToX(t);
            g.drawText(juce::String(juce::roundToInt(t * 1000.0)) + (i == 8 ? " ms" : ""),
                       juce::roundToInt(x) - (i == 8 ? 50 : i == 0 ? 0 : 25), getHeight() - 15, 50, 14,
                       i == 0 ? juce::Justification::centredLeft
                              : i == 8 ? juce::Justification::centredRight : juce::Justification::centred);
        }

        if (hasRange())
        {
            g.setColour(juce::Colour(0x4455a9c7));
            g.fillRect(juce::Rectangle<float>(timeToX(rangeStart), pitch.getY(),
                                              timeToX(rangeEnd) - timeToX(rangeStart), pitch.getHeight()));
        }

        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(pitch.getSmallestIntegerContainer());
        if (points.empty())
        {
            g.setColour(juce::Colour(0xffd5a85c));
            g.drawText("No pitch found. Global Tune still works.", pitch, juce::Justification::centred);
        }

        // The track as it will sound; amber where the analysis is unsure.
        for (size_t i = 1; i < frames.size(); ++i)
        {
            const auto& a = frames[i - 1];
            const auto& b = frames[i];
            if (a.hz <= 0.0 || b.hz <= 0.0 || jmin(a.confidence, b.confidence) < kShown)
                continue;
            const double ma = tunedMidi(a.time, a.hz), mb = tunedMidi(b.time, b.hz);
            if (std::abs(ma - mb) > 7.0)
                continue;
            g.setColour(juce::Colour(b.confidence > 0.6f ? 0xff55d6be : 0xffd5a85c));
            g.drawLine(timeToX(a.time), midiToY(ma), timeToX(b.time), midiToY(mb), 2.5f);
        }
        for (int i = 0; i < static_cast<int>(points.size()); ++i)
        {
            const auto position = pointPosition(points[static_cast<size_t>(i)]);
            const float size = i == selected ? 11.0f : 8.0f;
            const auto dot = juce::Rectangle<float>(size, size).withCentre(position);
            g.setColour(i == selected ? juce::Colours::white : juce::Colour(0xff55d6be));
            g.fillEllipse(dot);
            g.setColour(juce::Colour(0xff171a20));
            g.drawEllipse(dot, 1.0f);
        }
    }

    //==========================================================================
    void mouseDown(const juce::MouseEvent& e) override
    {
        const double time = xToTime(e.position.x);
        dragging = Drag::none;
        if (e.mods.isShiftDown())
        {
            rangeStart = rangeEnd = rangeAnchor = time;
            selected = -1;
            dragging = Drag::range;
        }
        else if (drawMode)
        {
            pushUndo();
            lastDrawTime = time;
            dragging = Drag::draw;
            drawAt(e.position);
        }
        else
        {
            rangeStart = rangeEnd = 0.0;
            selected = nearestPoint(e.position, 24.0f);
            if (selected >= 0)
                dragging = Drag::point;
        }
        notifySelection();
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (dragging == Drag::range)
        {
            const double time = xToTime(e.position.x);
            rangeStart = jmin(rangeAnchor, time);
            rangeEnd = jmax(rangeAnchor, time);
            notifySelection();
        }
        else if (dragging == Drag::draw)
        {
            drawAt(e.position);
        }
        else if ((dragging == Drag::point || dragging == Drag::pointMoved) && hasSelectedPoint())
        {
            if (dragging == Drag::point)
            {
                if (e.getDistanceFromDragStart() < 2)
                    return;
                pushUndo();   // only once it really moves
                dragging = Drag::pointMoved;
            }
            auto& p = points[static_cast<size_t>(selected)];
            p.cents = centsForY(p.time, e.position.y);
            edited();
        }
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (! drawMode && nearestPoint(e.position, 12.0f) < 0)
            addPointAt(xToTime(e.position.x));
    }

private:
    static constexpr float kShown = 0.12f;             // confidence of a frame worth showing
    static constexpr double kLowest = 12.0, kHighest = 100.0;   // the spectrogram's notes

    enum class Drag { none, range, draw, point, pointMoved };

    const juce::AudioBuffer<float>& audio;
    const std::vector<PitchFrame>& frames;
    double duration;
    double lowest = 24.0, highest = 60.0;   // the notes in view
    double globalCents = 0.0;
    juce::Image spectrogram;
    std::vector<std::vector<ControlPoint>> undoStack, redoStack;
    int selected = -1;
    Drag dragging = Drag::none;
    double rangeStart = 0.0, rangeEnd = 0.0, rangeAnchor = 0.0, lastDrawTime = 0.0;

    void edited()
    {
        repaint();
        if (changed)
            changed();
    }

    void notifySelection() { edited(); }

    void pushUndo()
    {
        undoStack.push_back(points);
        if (undoStack.size() > 80)
            undoStack.erase(undoStack.begin());
        redoStack.clear();
    }

    void swapState(std::vector<std::vector<ControlPoint>>& from, std::vector<std::vector<ControlPoint>>& to)
    {
        if (from.empty())
            return;
        to.push_back(points);
        points = std::move(from.back());
        from.pop_back();
        selected = -1;
        edited();
    }

    std::vector<ControlPoint>::iterator lowerBound(double time)
    {
        return std::lower_bound(points.begin(), points.end(), time,
                                [](const ControlPoint& p, double t) { return p.time < t; });
    }

    // The detected pitch at a time, from the nearest frames that have one.
    double pitchAt(double time) const
    {
        const PitchFrame *before = nullptr, *after = nullptr;
        for (const auto& f : frames)
        {
            if (f.hz <= 0.0 || f.confidence < kShown)
                continue;
            if (f.time <= time)
                before = &f;
            else
            {
                after = &f;
                break;
            }
        }
        if (before == nullptr || after == nullptr)
            return before != nullptr ? before->hz : after != nullptr ? after->hz : 0.0;
        const double u = (time - before->time) / (after->time - before->time);
        return std::exp(juce::jmap(u, std::log(before->hz), std::log(after->hz)));
    }

    double tunedMidi(double time, double hz) const
    {
        return KickTune::hzToMidi(hz) + (KickTune::correctionAt(points, time) + globalCents) / 100.0;
    }

    juce::Point<float> pointPosition(const ControlPoint& p) const
    {
        return { timeToX(p.time), midiToY(KickTune::hzToMidi(pitchAt(p.time)) + (p.cents + globalCents) / 100.0) };
    }

    double centsForY(double time, float y) const
    {
        return jlimit(-KickTune::kMaxCents, KickTune::kMaxCents,
                      (yToMidi(y) - KickTune::hzToMidi(pitchAt(time))) * 100.0 - globalCents);
    }

    int nearestPoint(juce::Point<float> position, float maxDistance) const
    {
        int result = -1;
        for (int i = 0; i < static_cast<int>(points.size()); ++i)
        {
            const float d = pointPosition(points[static_cast<size_t>(i)]).getDistanceFrom(position);
            if (d < maxDistance)
            {
                maxDistance = d;
                result = i;
            }
        }
        return result;
    }

    // Drawing replaces the points it passes over, so the envelope follows the
    // pointer; a new one is left about every 12 ms.
    void drawAt(juce::Point<float> position)
    {
        const double time = xToTime(position.x);
        if (pitchAt(time) <= 0.0)
            return;
        const ControlPoint drawn { time, centsForY(time, position.y) };
        const double from = jmin(lastDrawTime, time), to = jmax(lastDrawTime, time);
        points.erase(std::remove_if(points.begin(), points.end(), [&](const ControlPoint& p)
                         { return (p.time > from && p.time < to) || std::abs(p.time - time) < 0.006; }),
                     points.end());
        points.insert(lowerBound(time), drawn);
        if (std::abs(time - lastDrawTime) >= 0.012)
            lastDrawTime = time;
        selected = -1;
        edited();
    }

    // Shows the whole track with some room to drag, two octaves at least.
    void fitRange()
    {
        double low = 1.0e9, high = -1.0e9;
        for (const auto& f : frames)
            if (f.hz > 0.0 && f.confidence > KickTune::kReliable)
            {
                const double midi = tunedMidi(f.time, f.hz);
                low = jmin(low, midi);
                high = jmax(high, midi);
            }
        if (low > high)
        {
            low = 30.0;
            high = 54.0;
        }
        const double spare = jmax(6.0, (24.0 - (high - low)) * 0.5);
        lowest = jlimit(kLowest, kHighest - 24.0, low - spare);
        highest = jlimit(lowest + 24.0, kHighest, high + spare);
    }

    void buildSpectrogram(double rate)
    {
        // About 90 ms per column, zero-padded so low notes are not blocky.
        const int window = jmax(64, static_cast<int>(rate * 0.09));
        int order = 8;
        while ((1 << order) < window * 2)
            ++order;
        const int size = 1 << order;
        juce::dsp::FFT fft(order);
        std::vector<float> work;
        const int columns = 400;
        const int rows = 352;
        juce::Image image(juce::Image::RGB, columns, rows, true);
        juce::Image::BitmapData pixels(image, juce::Image::BitmapData::writeOnly);
        const int channels = audio.getNumChannels(), length = audio.getNumSamples();

        std::vector<float> levels(static_cast<size_t>(columns * rows));
        float loudest = -200.0f;
        for (int x = 0; x < columns; ++x)
        {
            const int start = static_cast<int>(static_cast<double>(x) / (columns - 1) * (length - 1)) - window / 2;
            work.assign(static_cast<size_t>(size) * 2, 0.0f);
            for (int i = jmax(0, -start); i < window && start + i < length; ++i)
            {
                float s = 0.0f;
                for (int ch = 0; ch < channels; ++ch)
                    s += audio.getSample(ch, start + i);
                work[static_cast<size_t>(i)] = s * static_cast<float>(
                    0.5 - 0.5 * std::cos(juce::MathConstants<double>::twoPi * i / (window - 1)));
            }
            fft.performFrequencyOnlyForwardTransform(work.data());
            for (int y = 0; y < rows; ++y)
            {
                const double midi = juce::jmap((y + 0.5) / rows, kHighest, kLowest);
                const double bin = jmin(size * 0.5 - 2.0, KickTune::midiToHz(midi) * size / rate);
                const auto k = static_cast<size_t>(bin);
                const float frac = static_cast<float>(bin - static_cast<double>(k));
                const float db = juce::Decibels::gainToDecibels(work[k] + frac * (work[k + 1] - work[k]), -200.0f);
                levels[static_cast<size_t>(y * columns + x)] = db;
                loudest = jmax(loudest, db);
            }
        }
        for (int y = 0; y < rows; ++y)
            for (int x = 0; x < columns; ++x)
            {
                const float level = jlimit(0.0f, 1.0f, (levels[static_cast<size_t>(y * columns + x)] - loudest) / 60.0f + 1.0f);
                pixels.setPixelColour(x, y, juce::Colour::fromHSV(0.53f - 0.43f * level, 0.72f, 0.08f + 0.75f * level, 1.0f));
            }
        spectrogram = image;
    }

    void paintWaveform(juce::Graphics& g, juce::Rectangle<float> area) const
    {
        g.setColour(juce::Colour(0xff222a34));
        g.fillRect(area);
        g.setColour(juce::Colour(0xff55a9c7));
        const int samples = audio.getNumSamples(), width = static_cast<int>(area.getWidth());
        for (int px = 0; px < width; ++px)
        {
            const int first = static_cast<int>(static_cast<juce::int64>(px) * samples / width);
            const int last = jmax(first + 1, static_cast<int>(static_cast<juce::int64>(px + 1) * samples / width));
            if (last > samples)
                break;
            const auto range = audio.getNumChannels() > 0
                ? juce::FloatVectorOperations::findMinAndMax(audio.getReadPointer(0, first), last - first)
                : juce::Range<float>();
            const float half = area.getHeight() * 0.48f;
            const float top = area.getCentreY() - half * jlimit(-1.0f, 1.0f, range.getEnd());
            const float bottom = area.getCentreY() - half * jlimit(-1.0f, 1.0f, range.getStart());
            g.drawVerticalLine(juce::roundToInt(area.getX()) + px, top, jmax(top + 1.0f, bottom));
        }
    }

    juce::Rectangle<float> pitchArea() const
    {
        return getLocalBounds().toFloat().withTrimmedLeft(42.0f).withTrimmedRight(12.0f)
                                .withTrimmedTop(6.0f).withTrimmedBottom(waveHeight() + 24.0f);
    }
    juce::Rectangle<float> waveArea() const
    {
        auto area = pitchArea();
        return area.withY(area.getBottom() + 6.0f).withHeight(waveHeight());
    }
    float waveHeight() const { return static_cast<float>(getHeight()) * 0.18f; }

    float timeToX(double t) const
    {
        const auto area = pitchArea();
        return area.getX() + static_cast<float>(t / duration) * area.getWidth();
    }
    double xToTime(float x) const
    {
        const auto area = pitchArea();
        return jlimit(0.0, duration, static_cast<double>((x - area.getX()) / area.getWidth()) * duration);
    }
    float midiToY(double midi) const
    {
        const auto area = pitchArea();
        return area.getBottom() - static_cast<float>((midi - lowest) / (highest - lowest)) * area.getHeight();
    }
    double yToMidi(float y) const
    {
        const auto area = pitchArea();
        return lowest + static_cast<double>((area.getBottom() - y) / area.getHeight()) * (highest - lowest);
    }
};

//==============================================================================
// The window
//==============================================================================

KickTuneDialog::KickTuneDialog(const juce::AudioBuffer<float>& audio, double sampleRate,
                               double fileStartSeconds, AudioEngine* audioEngine,
                               juce::Component* documentLifeline)
    : m_sampleRate(sampleRate)
    , m_fileStartSeconds(fileStartSeconds)
    , m_audioEngine(audioEngine)
    , m_documentLifeline(documentLifeline)
{
    setTitle("Kick Tune");
    m_audio.makeCopyOf(audio);
    m_frames = KickTune::analyse(m_audio, m_sampleRate);
    m_transientEnd = KickTune::findTransientEnd(m_audio, m_sampleRate);

    m_editor = std::make_unique<PitchEditor>(m_audio, m_sampleRate, m_frames);
    m_editor->changed = [this] { edited(); };
    addAndMakeVisible(*m_editor);

    m_addPoint.onClick    = [this] { m_editor->addPointAtCentre(); };
    m_deletePoint.onClick = [this] { m_editor->deleteSelectedPoint(); };
    m_smooth.onClick      = [this] { m_editor->smooth(); };
    m_undo.onClick        = [this] { m_editor->undo(); };
    m_redo.onClick        = [this] { m_editor->redo(); };
    m_flatten.onClick     = [this] { m_editor->flattenRange(); };
    m_addPoint.setTooltip("Add a point in the middle (or double-click where you want it)");
    m_flatten.setTooltip("Shift-drag to select a range, then give all of it the same correction");
    for (auto* b : { &m_addPoint, &m_deletePoint, &m_smooth, &m_undo, &m_redo, &m_flatten })
    {
        b->setWantsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }

    m_draw.setTooltip("Drag across the display to draw the pitch");
    m_draw.onClick = [this] { m_editor->drawMode = m_draw.getToggleState(); };
    m_spectrogram.setToggleState(true, juce::dontSendNotification);
    m_spectrogram.onClick = [this]
    {
        m_editor->showSpectrogram = m_spectrogram.getToggleState();
        m_editor->repaint();
    };
    m_keepTransient.setToggleState(true, juce::dontSendNotification);
    m_keepTransient.setTooltip("Leave the click at the start as it is");
    m_keepTransient.onClick = [this] { edited(); };
    m_bypass.onClick = [this] { if (m_previewing) playActiveBuffer(); };
    m_loop.setToggleState(true, juce::dontSendNotification);
    m_loop.onClick = [this] { if (m_previewing) playActiveBuffer(); };
    for (auto* b : { &m_draw, &m_spectrogram, &m_keepTransient, &m_bypass, &m_loop })
    {
        b->setWantsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }

    m_tuneLabel.setText("Global tune (semitones):", juce::dontSendNotification);
    addAndMakeVisible(m_tuneLabel);
    m_tune.setTitle("Global tune");
    m_tune.setRange(-24.0, 24.0, 0.01);
    m_tune.setDoubleClickReturnValue(true, 0.0);
    m_tune.setTextBoxStyle(juce::Slider::TextBoxRight, false, 70, ui::kInputHeight);
    m_tune.onValueChange = [this]
    {
        m_editor->setGlobalCents(m_tune.getValue() * 100.0);
        edited();
    };
    addAndMakeVisible(m_tune);

    m_targetLabel.setText("Auto target:", juce::dontSendNotification);
    addAndMakeVisible(m_targetLabel);
    m_target.setTitle("Auto target");
    m_target.setTextWhenNothingSelected("Choose a note");
    m_target.addItem("Chromatic (nearest)", 1);
    for (int i = 0; i < 12; ++i)
        m_target.addItem(sampleworks::noteName(60 + i).upToFirstOccurrenceOf("3", false, false), i + 2);
    m_target.onChange = [this] { tuneToTarget(); };
    m_target.setEnabled(KickTune::medianPitch(m_frames, {}, 0.0) > 0.0);
    addAndMakeVisible(m_target);

    m_info.setColour(juce::Label::textColourId, juce::Colour(0xff55d6be));
    addAndMakeVisible(m_info);

    m_preview.onClick = [this] { m_previewing ? stopPreview() : startPreview(); };
    m_cancel.onClick  = [this] { close(0); };
    m_apply.onClick   = [this] { apply(); };
    for (auto* b : { &m_preview, &m_cancel, &m_apply })
    {
        b->setWantsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    m_previewWatcher.onTick = [this]
    {
        // Stopped by itself, or from the main window.
        if (m_previewing && ! isTimerRunning() && ! (engineUsable() && m_audioEngine->isPlaying()))
            stopPreview();
    };

    setWantsKeyboardFocus(true);
    setSize(1000, 660);
    updateInfo();
}

KickTuneDialog::~KickTuneDialog()
{
    stopPreview();
}

//==============================================================================
double KickTuneDialog::semitonesToNote(double midi, int pitchClass)
{
    if (pitchClass < 0)
        return std::round(midi) - midi;
    return pitchClass + 12.0 * std::round((midi - pitchClass) / 12.0) - midi;
}

void KickTuneDialog::tuneToTarget()
{
    const double hz = KickTune::medianPitch(m_frames, m_editor->points, 0.0);
    if (hz > 0.0 && m_target.getSelectedId() > 0)
        m_tune.setValue(semitonesToNote(KickTune::hzToMidi(hz), m_target.getSelectedId() - 2),
                        juce::sendNotificationSync);
}

void KickTuneDialog::edited()
{
    updateInfo();
    if (m_previewing)
        startTimer(150);
}

void KickTuneDialog::updateInfo()
{
    m_deletePoint.setEnabled(m_editor->hasSelectedPoint());
    m_flatten.setEnabled(m_editor->hasRange());
    m_undo.setEnabled(m_editor->canUndo());
    m_redo.setEnabled(m_editor->canRedo());

    auto describe = [](double hz)
    {
        const double midi = KickTune::hzToMidi(hz);
        const int nearest = juce::roundToInt(midi);
        const double cents = (midi - nearest) * 100.0;
        return juce::String(hz, 2) + " Hz  " + sampleworks::noteName(nearest)
             + (cents >= 0.0 ? " +" : " ") + juce::String(cents, 1) + " ct";
    };
    const double before = KickTune::medianPitch(m_frames, {}, 0.0);
    juce::String text = "No reliable pitch found: tune by ear";
    if (before > 0.0)
    {
        text = "Detected: " + describe(before);
        if (! isUnchanged())
            text += "     Tuned: " + describe(KickTune::medianPitch(m_frames, m_editor->points, m_tune.getValue() * 100.0));
    }
    text += "     Attack: " + juce::String(1000.0 * m_transientEnd / m_sampleRate, 1) + " ms";
    m_info.setText(text, juce::dontSendNotification);
}

bool KickTuneDialog::isUnchanged() const
{
    if (std::abs(m_tune.getValue()) > 1.0e-6)
        return false;
    return std::all_of(m_editor->points.begin(), m_editor->points.end(),
                       [](const ControlPoint& p) { return std::abs(p.cents) < 1.0e-6; });
}

juce::AudioBuffer<float> KickTuneDialog::renderTuned() const
{
    return KickTune::render(m_audio, m_sampleRate, m_editor->points, m_tune.getValue() * 100.0,
                            m_keepTransient.getToggleState(), m_transientEnd);
}

//==============================================================================
bool KickTuneDialog::engineUsable() const noexcept
{
    return m_audioEngine != nullptr && m_documentLifeline != nullptr;
}

void KickTuneDialog::startPreview()
{
    if (! engineUsable())
        return;
    m_tuned = renderTuned();
    m_previewing = true;
    m_preview.setButtonText("Stop Preview");
    m_previewWatcher.startTimer(100);
    playActiveBuffer();
}

void KickTuneDialog::stopPreview()
{
    stopTimer();
    m_previewWatcher.stopTimer();
    if (m_previewing && engineUsable())
        m_audioEngine->stopSelectionPreview();
    m_previewing = false;
    m_preview.setButtonText("Preview");
}

void KickTuneDialog::playActiveBuffer()
{
    const auto& buffer = m_bypass.getToggleState() ? m_audio : m_tuned;
    if (! engineUsable()
        || ! m_audioEngine->startBufferPreview(buffer, m_sampleRate, buffer.getNumChannels(),
                                               m_loop.getToggleState(), m_fileStartSeconds))
        stopPreview();
}

void KickTuneDialog::timerCallback()
{
    stopTimer();
    if (! m_previewing)
        return;
    m_tuned = renderTuned();
    if (! m_bypass.getToggleState())
        playActiveBuffer();
}

void KickTuneDialog::apply()
{
    stopPreview();
    if (! isUnchanged() && onApply)
        onApply(renderTuned());
    close(1);
}

void KickTuneDialog::close(int result)
{
    stopPreview();
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState(result);
}

//==============================================================================
bool KickTuneDialog::keyPressed(const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (key.isKeyCode(juce::KeyPress::escapeKey))  { close(0); return true; }
    if (key.isKeyCode(juce::KeyPress::returnKey))  { apply(); return true; }
    if (key.isKeyCode(juce::KeyPress::spaceKey))   { m_preview.onClick(); return true; }
    if (key.isKeyCode(juce::KeyPress::deleteKey) || key.isKeyCode(juce::KeyPress::backspaceKey))
    {
        m_editor->deleteSelectedPoint();
        return true;
    }
    if (mods.isCommandDown() && (key.isKeyCode('Z') || key.isKeyCode('Y')))
    {
        key.isKeyCode('Y') || mods.isShiftDown() ? m_editor->redo() : m_editor->undo();
        return true;
    }
    return false;
}

void KickTuneDialog::paint(juce::Graphics& g)
{
    g.fillAll(sampleworks::ThemeManager::getInstance().getCurrent().panel);
}

void KickTuneDialog::resized()
{
    auto area = getLocalBounds().reduced(ui::kDialogPadding);

    auto row = area.removeFromTop(28);
    for (auto* b : { &m_addPoint, &m_deletePoint, &m_smooth, &m_undo, &m_redo, &m_flatten })
    {
        b->setBounds(row.removeFromLeft(b == &m_deletePoint || b == &m_flatten ? 112 : 76));
        row.removeFromLeft(ui::kButtonGap);
    }
    m_spectrogram.setBounds(row.removeFromRight(116));
    m_draw.setBounds(row.removeFromRight(132));
    area.removeFromTop(ui::kSectionGap);

    row = area.removeFromBottom(36);
    m_preview.setBounds(row.removeFromLeft(120));
    row.removeFromLeft(ui::kButtonGap);
    m_bypass.setBounds(row.removeFromLeft(84));
    m_loop.setBounds(row.removeFromLeft(70));
    m_apply.setBounds(row.removeFromRight(ui::kButtonWidth));
    row.removeFromRight(ui::kButtonGap);
    m_cancel.setBounds(row.removeFromRight(ui::kButtonWidth));
    area.removeFromBottom(ui::kSectionGap);

    row = area.removeFromBottom(ui::kInputHeight);
    m_tuneLabel.setBounds(row.removeFromLeft(170));
    m_keepTransient.setBounds(row.removeFromRight(160));
    row.removeFromRight(ui::kSectionGap);
    m_target.setBounds(row.removeFromRight(170));
    m_targetLabel.setBounds(row.removeFromRight(90));
    row.removeFromRight(ui::kSectionGap);
    m_tune.setBounds(row);
    area.removeFromBottom(ui::kRowGap);

    m_info.setBounds(area.removeFromBottom(24));
    area.removeFromBottom(ui::kRowGap);
    m_editor->setBounds(area);
}
