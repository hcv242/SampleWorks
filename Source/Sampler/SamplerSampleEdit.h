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
    int cycle = 0;      // > 0: wavetable frames, each this long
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

    // Edits to a wavetable's frames, whole ones: ranges count frames, not samples
    // ("cycles" here, to tell them apart). As above, each returns what to select
    // afterwards, and an empty range when it can't be made.
    using Cycles = juce::Range<int>;

    /** The samples these frames cover. */
    Range samplesOf(const Zone& zone, Cycles cycles);
    SampleClip copyCycles(const Zone& zone, Cycles cycles);
    /** How many frames the clip makes in this zone: copied frames as many as they
        were; plain audio is cut into frames (shorter than one: stretched to one). */
    int cyclesIn(const Zone& zone, const SampleClip& clip);
    /** False when removing them would leave no frame. */
    bool canRemoveCycles(const Zone& zone, Cycles cycles);
    void removeCycles(Zone& zone, Cycles cycles, const juce::String& action);
    /** Puts the clip's frames, resampled to the zone's frame size, in place of these
        (an empty range: inserts them there). A wavetable holds 256 at most. */
    Cycles pasteCycles(Zone& zone, Cycles cycles, const SampleClip& clip, const juce::String& action);
    /** Mixes the clip's frames into these, one by one from the first (a single one:
        into each). A frame this would clip is turned down to 0 dB. */
    Cycles mergeCycles(Zone& zone, Cycles cycles, const SampleClip& clip);
    Cycles cropCycles(Zone& zone, Cycles cycles);
    /** Swaps them with the frame before (-1) or after (1). */
    Cycles moveCycles(Zone& zone, Cycles cycles, int direction);
    /** Puts them in the opposite order. */
    Cycles flipCycles(Zone& zone, Cycles cycles);
    /** Replaces the frames between the first and the last by a blend from one to the other. */
    Cycles morphCycles(Zone& zone, Cycles cycles);

    // Each frame on its own
    Cycles silenceCycles(Zone& zone, Cycles cycles);
    Cycles reverseCycles(Zone& zone, Cycles cycles);
    Cycles invertCycles(Zone& zone, Cycles cycles);
    Cycles normalizeCycles(Zone& zone, Cycles cycles);
    /** Tilts each frame so its end meets its start (no step in the cycle), centred on zero. */
    Cycles smoothCycles(Zone& zone, Cycles cycles);

    void undo(Zone& zone);
    void redo(Zone& zone);
}

} // namespace sampler
