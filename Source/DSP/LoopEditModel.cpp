/*
  ==============================================================================

    LoopEditModel.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "LoopEditModel.h"
#include "LoopFinder.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace LoopEdit
{
using int64 = juce::int64;

//==============================================================================
State makeInitial(int64 totalSamples,
                  bool hasLoop, int64 loopStart, int64 loopEnd,
                  bool hasSelection, int64 selectionStart, int64 selectionEnd)
{
    State s;
    s.totalSamples = std::max<int64>(0, totalSamples);
    s.sampleStart = 0;
    s.sampleEnd = s.totalSamples;

    if (hasLoop && loopEnd - loopStart >= kMinLoopLength)
    {
        s.loopOn = true;
        s.loopStart = loopStart;
        s.loopEnd = loopEnd;
    }
    else if (hasSelection && selectionEnd - selectionStart >= kMinLoopLength)
    {
        s.loopOn = true;
        s.loopStart = selectionStart;
        s.loopEnd = selectionEnd;
    }
    else
    {
        s.loopOn = false;
        s.loopStart = s.totalSamples / 4;
        s.loopEnd = s.totalSamples - s.totalSamples / 4;
    }

    normalise(s);
    return s;
}

int64 maxCrossfade(const State& s)
{
    if (!s.loopOn)
        return 0;
    return std::max<int64>(0, std::min(s.loopStart, s.loopLength() / 2));
}

void normalise(State& s)
{
    const int64 total = std::max<int64>(0, s.totalSamples);
    s.totalSamples = total;

    s.sampleStart = juce::jlimit<int64>(0, total, s.sampleStart);
    s.sampleEnd = juce::jlimit<int64>(s.sampleStart, total, s.sampleEnd);

    if (total < kMinLoopLength)
    {
        s.loopOn = false;
        s.loopStart = 0;
        s.loopEnd = total;
        s.crossfade = 0;
        return;
    }

    // Loop inside the file and at least kMinLoopLength long.
    s.loopStart = juce::jlimit<int64>(0, total - kMinLoopLength, s.loopStart);
    s.loopEnd = juce::jlimit<int64>(s.loopStart + kMinLoopLength, total, s.loopEnd);

    if (s.loopOn)
    {
        // The kept audio has to contain the loop.
        s.sampleStart = std::min(s.sampleStart, s.loopStart);
        s.sampleEnd = std::max(s.sampleEnd, s.loopEnd);
    }
    else if (s.sampleEnd - s.sampleStart < 1 && total > 0)
    {
        s.sampleEnd = std::min(total, s.sampleStart + 1);
        s.sampleStart = s.sampleEnd - 1;
    }

    s.crossfade = juce::jlimit<int64>(0, maxCrossfade(s), s.crossfade);
}

void setSampleStart(State& s, int64 position)
{
    const int64 limit = s.loopOn ? s.loopStart : s.sampleEnd - 1;
    s.sampleStart = juce::jlimit<int64>(0, std::max<int64>(0, limit), position);
    normalise(s);
}

void setSampleEnd(State& s, int64 position)
{
    const int64 limit = s.loopOn ? s.loopEnd : s.sampleStart + 1;
    s.sampleEnd = juce::jlimit<int64>(std::min(limit, s.totalSamples), s.totalSamples, position);
    normalise(s);
}

void moveLoop(State& s, int64 delta)
{
    const int64 length = s.loopLength();
    const int64 newStart = juce::jlimit<int64>(0, s.totalSamples - length, s.loopStart + delta);
    s.loopStart = newStart;
    s.loopEnd = newStart + length;
    // Push the sample start / end along rather than refusing the move.
    if (s.loopOn)
    {
        s.sampleStart = std::min(s.sampleStart, s.loopStart);
        s.sampleEnd = std::max(s.sampleEnd, s.loopEnd);
    }
    normalise(s);
}

void setLoopStart(State& s, int64 position, bool lengthLock)
{
    if (lengthLock)
    {
        moveLoop(s, position - s.loopStart);
        return;
    }
    s.loopStart = juce::jlimit<int64>(0, s.loopEnd - kMinLoopLength, position);
    if (s.loopOn)
        s.sampleStart = std::min(s.sampleStart, s.loopStart);
    normalise(s);
}

void setLoopEnd(State& s, int64 position, bool lengthLock)
{
    if (lengthLock)
    {
        moveLoop(s, position - s.loopEnd);
        return;
    }
    s.loopEnd = juce::jlimit<int64>(s.loopStart + kMinLoopLength, s.totalSamples, position);
    if (s.loopOn)
        s.sampleEnd = std::max(s.sampleEnd, s.loopEnd);
    normalise(s);
}

void setLoopLength(State& s, int64 length)
{
    setLoopEnd(s, s.loopStart + std::max<int64>(kMinLoopLength, length), false);
}

void setCrossfade(State& s, int64 length)
{
    s.crossfade = juce::jlimit<int64>(0, maxCrossfade(s), length);
}

void cutToLoopEnd(State& s)
{
    if (s.loopOn)
        s.sampleEnd = s.loopEnd;
    normalise(s);
}

//==============================================================================
juce::AudioBuffer<float> renderCrossfade(const juce::AudioBuffer<float>& source, const State& s)
{
    if (!s.loopOn || s.crossfade <= 0)
        return {};
    return LoopFinder::crossfadeLoopEnd(source, s.loopStart, s.loopEnd, s.crossfade, s.curve);
}

Preview renderPreview(const juce::AudioBuffer<float>& source, const State& s,
                      int64 minSamples, int64 maxSamples)
{
    Preview p;
    const int numChannels = source.getNumChannels();
    const int64 total = source.getNumSamples();
    if (numChannels <= 0 || total <= 0 || s.totalSamples != total)
        return p;

    const auto copyRange = [&](int64 from, int64 to, int64 dest)
    {
        for (int ch = 0; ch < numChannels; ++ch)
            p.buffer.copyFrom(ch, static_cast<int>(dest), source, ch,
                              static_cast<int>(from), static_cast<int>(to - from));
    };

    if (!s.loopOn)
    {
        const int64 length = s.sampleEnd - s.sampleStart;
        if (length <= 0)
            return p;
        p.buffer.setSize(numChannels, static_cast<int>(length));
        copyRange(s.sampleStart, s.sampleEnd, 0);
        p.headLength = length;
        return p;
    }

    const int64 head = s.loopEnd - s.sampleStart;
    const int64 loop = s.loopLength();
    if (head <= 0 || loop <= 0)
        return p;

    // Passes of the loop after the first one (which ends the head).
    // At least two passes in total, even over maxSamples: the seam has to be
    // heard (and measured) at least once.
    int64 repeats = 1;
    if (minSamples > head + loop)
        repeats = (minSamples - head + loop - 1) / loop;
    if (head + repeats * loop > maxSamples)
        repeats = std::max<int64>(1, (maxSamples - head) / loop);
    const int64 length = head + repeats * loop;
    if (length > std::numeric_limits<int>::max())
        return p;

    p.buffer.setSize(numChannels, static_cast<int>(length));
    copyRange(s.sampleStart, s.loopEnd, 0);
    for (int64 r = 0; r < repeats; ++r)
        copyRange(s.loopStart, s.loopEnd, head + r * loop);

    // The crossfade sits at the end of every pass.
    const auto fade = renderCrossfade(source, s);
    if (fade.getNumSamples() > 0)
    {
        const int64 n = fade.getNumSamples();
        for (int64 r = 0; r <= repeats; ++r)
        {
            const int64 passEnd = head + r * loop;
            for (int ch = 0; ch < numChannels; ++ch)
                p.buffer.copyFrom(ch, static_cast<int>(passEnd - n), fade, ch, 0, static_cast<int>(n));
        }
    }

    p.headLength = head;
    p.loopLength = loop;
    return p;
}

int64 previewToFile(const State& s, int64 previewPosition)
{
    previewPosition = std::max<int64>(0, previewPosition);
    if (!s.loopOn || s.loopLength() <= 0)
        return std::min(s.sampleStart + previewPosition, s.sampleEnd);

    const int64 head = s.loopEnd - s.sampleStart;
    if (previewPosition < head)
        return s.sampleStart + previewPosition;
    return s.loopStart + (previewPosition - head) % s.loopLength();
}

bool previewIsLooping(const State& s, int64 previewPosition)
{
    return s.loopOn && s.loopLength() > 0 && previewPosition >= s.loopEnd - s.sampleStart;
}

int64 previewPositionFor(const State& s, int64 filePosition, bool wasLooping)
{
    if (!s.loopOn || s.loopLength() <= 0)
        return juce::jlimit<int64>(0, std::max<int64>(0, s.sampleEnd - s.sampleStart - 1),
                                   filePosition - s.sampleStart);

    const int64 head = s.loopEnd - s.sampleStart;
    if (!wasLooping && filePosition >= s.sampleStart && filePosition < s.loopEnd)
        return filePosition - s.sampleStart;
    if (filePosition >= s.loopStart && filePosition < s.loopEnd)
        return head + (filePosition - s.loopStart);
    return head;
}

float seamErrorDb(const juce::AudioBuffer<float>& source, const State& s, int halfWindow)
{
    if (!s.loopOn || source.getNumSamples() != s.totalSamples)
        return 0.0f;

    // Window: limited by the audio before the loop start (the reference) and
    // by the loop itself (both sides of the wrap come from inside it).
    const int64 w64 = std::min<int64>({ static_cast<int64>(halfWindow), s.loopStart,
                                        s.loopLength() / 2 });
    if (w64 < 4)
        return 0.0f;
    const int w = static_cast<int>(w64);
    const int numChannels = source.getNumChannels();

    // [0, 2w): the audio around the loop start as it is in the file.
    // [2w, 4w): what is heard at the wrap: the end of the loop (crossfaded),
    //           then the loop start.
    juce::AudioBuffer<float> t(numChannels, 4 * w);
    const int ls = static_cast<int>(s.loopStart);
    const int le = static_cast<int>(s.loopEnd);
    for (int ch = 0; ch < numChannels; ++ch)
    {
        t.copyFrom(ch, 0, source, ch, ls - w, 2 * w);
        t.copyFrom(ch, 2 * w, source, ch, le - w, w);
        t.copyFrom(ch, 3 * w, source, ch, ls, w);
    }

    const auto fade = renderCrossfade(source, s);
    const int n = fade.getNumSamples();
    if (n > 0)
    {
        // The crossfade replaces [loopEnd - n, loopEnd); the part of it inside the window.
        const int inWindow = std::min(n, w);
        for (int ch = 0; ch < numChannels; ++ch)
            t.copyFrom(ch, 3 * w - inWindow, fade, ch, n - inWindow, inWindow);
    }

    return LoopFinder::measureSeamErrorDb(t, w, 3 * w, w);
}

juce::AudioBuffer<float> renderEdited(const juce::AudioBuffer<float>& source, const State& s)
{
    const int64 length = s.sampleEnd - s.sampleStart;
    if (source.getNumSamples() != s.totalSamples || length <= 0
        || length > std::numeric_limits<int>::max())
        return {};

    juce::AudioBuffer<float> out(source.getNumChannels(), static_cast<int>(length));
    for (int ch = 0; ch < source.getNumChannels(); ++ch)
        out.copyFrom(ch, 0, source, ch, static_cast<int>(s.sampleStart), static_cast<int>(length));

    const auto fade = renderCrossfade(source, s);
    if (const int n = fade.getNumSamples(); n > 0)
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            out.copyFrom(ch, static_cast<int>(s.loopEnd - s.sampleStart) - n, fade, ch, 0, n);
    return out;
}

//==============================================================================
namespace
{
    // Positive: pixels per sample (N:1). Negative: samples per pixel (1:N).
    constexpr std::array<int, 18> kZoomSteps { -200, -100, -50, -20, -10, -5, -2, 1,
                                               2, 3, 4, 6, 8, 12, 16, 25, 50, 100 };
}

int numZoomSteps() { return static_cast<int>(kZoomSteps.size()); }

int defaultZoomStep()
{
    for (int i = 0; i < numZoomSteps(); ++i)
        if (kZoomSteps[static_cast<size_t>(i)] == 1)
            return i;
    return 0;
}

static int stepValue(int step)
{
    return kZoomSteps[static_cast<size_t>(juce::jlimit(0, numZoomSteps() - 1, step))];
}

double pixelsPerSample(int step)
{
    const int v = stepValue(step);
    return v > 0 ? static_cast<double>(v) : 1.0 / static_cast<double>(-v);
}

juce::String zoomLabel(int step)
{
    const int v = stepValue(step);
    return v > 0 ? juce::String(v) + ":1" : "1:" + juce::String(-v);
}

bool showsSamplePoints(int step)
{
    return stepValue(step) >= 6;
}

juce::String formatTime(int64 samples, double sampleRate)
{
    if (sampleRate <= 0.0)
        return "0s000ms";
    const int64 ms = static_cast<int64>(std::floor(static_cast<double>(samples) * 1000.0 / sampleRate));
    return juce::String(ms / 1000) + "s" + juce::String(ms % 1000).paddedLeft('0', 3) + "ms";
}

} // namespace LoopEdit
