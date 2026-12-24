/*
  ==============================================================================

    SamplerSampleEdit.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Edits to a zone's sample: cut, paste, mix, fade... They only ever change
    the copy in memory (which the plugin's state saves), never the file it was
    loaded from. Each makes a new sample for the zone, so other zones playing
    the same one, and notes already sounding, keep theirs; the zone's start,
    end and loop follow the audio they mark, and the zone keeps what it had
    before for Undo.

  ==============================================================================
*/

#pragma once

#include "SamplerModel.h"

namespace sampler
{

/** Copied audio, shared by every Sampler open in the host. Message thread. */
struct SampleClip
{
    juce::AudioBuffer<float> audio;
    double sampleRate = 44100.0;
    bool isEmpty() const { return audio.getNumSamples() == 0; }
};

namespace sampleedit
{
    using Range = juce::Range<juce::int64>;

    /** Joins are blended over this long, so an edit does not click (a wavetable's
        are left as they are: its frames must stay exact). */
    constexpr double kJoinMs = 2.0;

    SampleClip copy(const Zone& zone, Range range);

    // Each returns the frames to select afterwards. An edit that can't be made
    // (nothing would be left of the sample, or it would be too long) returns an
    // empty range and leaves the zone alone.

    /** False when removing the range would leave no sample. */
    bool canRemove(const Zone& zone, Range range);
    /** Removes the range: what follows it moves up. Selects nothing. */
    void remove(Zone& zone, Range range, const juce::String& action);
    /** Puts the clip in place of the range (an empty range: inserts it there). */
    Range paste(Zone& zone, Range range, const SampleClip& clip, const juce::String& action);
    /** Mixes the clip into the sample from a frame on (longer than what is left: the sample grows). */
    Range merge(Zone& zone, juce::int64 at, const SampleClip& clip);
    /** Keeps only the range. */
    Range crop(Zone& zone, Range range);

    // These keep the length
    Range silence(Zone& zone, Range range);
    Range fadeIn(Zone& zone, Range range);
    Range fadeOut(Zone& zone, Range range);
    Range reverse(Zone& zone, Range range);
    /** Raises (or lowers) the range's peak to 0 dB. */
    Range normalize(Zone& zone, Range range);

    void undo(Zone& zone);
    void redo(Zone& zone);
}

} // namespace sampler
