/*
  ==============================================================================

    LoopEditModel.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The Loop Editor's state and rules, kept apart from the UI so they can be
    tested: the sample start/end (what is kept when the edit is applied), the
    sustain loop (one loop shared by every channel), its crossfade, the
    sample-accurate loop preview and the seam view's zoom scale.
    Pure logic -- no UI, no undo.

  ==============================================================================
*/

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "LoopRecipe.h"

namespace LoopEdit
{
    /** Shortest loop the editor allows, in samples. */
    constexpr juce::int64 kMinLoopLength = 4;

    struct State
    {
        juce::int64 totalSamples = 0;

        // Audio before sampleStart and from sampleEnd on is cut when applied.
        juce::int64 sampleStart = 0;
        juce::int64 sampleEnd = 0;          // exclusive

        bool loopOn = false;
        juce::int64 loopStart = 0;          // inclusive
        juce::int64 loopEnd = 0;            // exclusive: playback wraps from loopEnd-1 to loopStart

        // The last `crossfade` samples of the loop are mixed with the samples
        // leading into loopStart, so the wrap continues the way the audio
        // before the loop start did (written into the file when applied).
        juce::int64 crossfade = 0;
        LoopRecipe::CrossfadeCurve curve = LoopRecipe::CrossfadeCurve::Linear;

        // The sample's root note (smpl MIDI unity note); -1: none in the file
        int rootNote = -1;

        juce::int64 loopLength() const { return loopEnd - loopStart; }
        bool trimsAudio() const { return sampleStart > 0 || sampleEnd < totalSamples; }

        bool operator== (const State& o) const
        {
            return totalSamples == o.totalSamples && sampleStart == o.sampleStart
                && sampleEnd == o.sampleEnd && loopOn == o.loopOn
                && loopStart == o.loopStart && loopEnd == o.loopEnd
                && crossfade == o.crossfade && curve == o.curve && rootNote == o.rootNote;
        }
        bool operator!= (const State& o) const { return !(*this == o); }
    };

    /**
     * The state the editor opens with: the file's sampler loop when it has
     * one, otherwise the selection (as a new loop), otherwise no loop (with
     * loop points placed over the middle half, ready to be switched on).
     */
    State makeInitial(juce::int64 totalSamples,
                      bool hasLoop, juce::int64 loopStart, juce::int64 loopEnd,
                      bool hasSelection, juce::int64 selectionStart, juce::int64 selectionEnd);

    /** Longest crossfade the loop allows: it needs that much audio before the
        loop start, and fits in half the loop. 0 when the loop is off. */
    juce::int64 maxCrossfade(const State& s);

    /** Enforce 0 <= sampleStart <= loopStart < loopEnd <= sampleEnd <= total
        (loop >= kMinLoopLength) and the crossfade limit. */
    void normalise(State& s);

    // Edits. Each keeps the state valid. Moving a loop point past the sample
    // start or end pushes that marker along; moving the sample start or end
    // into the loop stops at the loop.
    void setSampleStart(State& s, juce::int64 position);
    void setSampleEnd(State& s, juce::int64 position);
    void setLoopStart(State& s, juce::int64 position, bool lengthLock);
    void setLoopEnd(State& s, juce::int64 position, bool lengthLock);
    void setLoopLength(State& s, juce::int64 length);     // moves the end
    void moveLoop(State& s, juce::int64 delta);           // both points together
    void setCrossfade(State& s, juce::int64 length);
    void cutToLoopEnd(State& s);                          // sample end = loop end

    //==========================================================================
    // Audio

    /** The samples that replace [loopEnd - n, loopEnd) for the crossfade (n
        may be less than s.crossfade only if the state was not normalised).
        Empty when the loop is off or has no crossfade. */
    juce::AudioBuffer<float> renderCrossfade(const juce::AudioBuffer<float>& source, const State& s);

    /**
     * A sample-accurate audition of the edit: the audio from the sample start
     * through the loop, then the loop (with its crossfade) repeated until the
     * buffer holds at least @p minSamples (and two passes), never more than
     * @p maxSamples unless the part before the loop alone is longer. With the
     * loop off: sample start to sample end, once.
     */
    struct Preview
    {
        juce::AudioBuffer<float> buffer;
        juce::int64 headLength = 0;     // samples before the first wrap (sampleStart..loopEnd)
        juce::int64 loopLength = 0;     // 0 when the loop is off
    };
    Preview renderPreview(const juce::AudioBuffer<float>& source, const State& s,
                          juce::int64 minSamples, juce::int64 maxSamples);

    /** Where in the file a position in a preview of @p s comes from. */
    juce::int64 previewToFile(const State& s, juce::int64 previewPosition);

    /** True if @p previewPosition is past the first pass (in the repeats). */
    bool previewIsLooping(const State& s, juce::int64 previewPosition);

    /**
     * Where to carry on in a new preview of @p s after the edit changed while
     * playing at file position @p filePosition, so the audition continues
     * instead of starting over: in the part before the loop it continues at
     * the same audio; once looping, at the same point of the (new) loop, or at
     * its start when that point is no longer in it.
     */
    juce::int64 previewPositionFor(const State& s, juce::int64 filePosition, bool wasLooping);

    /**
     * Seam error in dB (lower is better; -120 for silence): how far the audio
     * heard around the wrap (the loop end, with its crossfade, then the loop
     * start) is from the audio that naturally leads into the loop start.
     * 0 when the loop is off or too close to the file start to measure.
     */
    float seamErrorDb(const juce::AudioBuffer<float>& source, const State& s, int halfWindow);

    /** The result of applying @p s to @p source: sampleStart..sampleEnd with
        the crossfade written in. Loop points in it are relative to sampleStart. */
    juce::AudioBuffer<float> renderEdited(const juce::AudioBuffer<float>& source, const State& s);

    //==========================================================================
    // Seam-view zoom: steps from 1:200 (200 samples per pixel) to 100:1
    // (100 pixels per sample).

    int numZoomSteps();
    int defaultZoomStep();                       // 1:1
    double pixelsPerSample(int step);
    juce::String zoomLabel(int step);            // "1:200" ... "1:1" ... "100:1"
    bool showsSamplePoints(int step);            // 6:1 and closer

    /** Time as ExSC shows it: "1s406ms". */
    juce::String formatTime(juce::int64 samples, double sampleRate);
}
