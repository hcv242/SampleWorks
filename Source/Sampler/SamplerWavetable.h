/*
  ==============================================================================

    SamplerWavetable.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace sampler
{

/**
    A wavetable: a sample cut into single-cycle frames, each kept as band-limited
    copies (one per octave: the higher a note, the fewer harmonics), so any note
    plays without aliasing. Frames are resampled to 2048 samples; the copies
    with fewer harmonics are shorter.
*/
struct Wavetable
{
    static constexpr int kBaseSize = 2048;
    static constexpr int kMinFrameSize = 16;
    static constexpr int kMaxFrameSize = 4096;
    static constexpr int kMaxFrames = 256;      // of a longer sample, the first ones
    static constexpr int kLevels = 10;          // 1023 harmonics, 512, 256, ... 2

    int numFrames = 0;
    int frameSize = 0;                          // of the source sample
    const void* source = nullptr;               // the sample it was made from (to reuse it)
    std::array<int, kLevels> sizes {};          // samples per frame at each level (powers of 2)
    std::array<int, kLevels> harmonics {};
    std::array<std::vector<float>, kLevels> data;   // numFrames x size, per level

    /** Builds the tables from @p audio (mono: the channels mixed), frames of @p frameSize samples. */
    static std::shared_ptr<const Wavetable> build(const juce::AudioBuffer<float>& audio, int frameSize, const void* source);

    /** The level for a note of @p frequency Hz at @p sampleRate: the most harmonics below Nyquist. */
    int levelFor(double frequency, double sampleRate) const;

    /** One sample at @p phase (0..1 of the cycle) and @p position (0..1 across the frames). */
    float read(int level, double phase, float position) const;
};

/** Resamples one cycle to another length, keeping its harmonics (those that fit). */
void resampleCycle(const float* in, int inSize, float* out, int outSize);

/** The frame size a wavetable file states: Serum, Vital and Bitwig write it in a
    'clm ' chunk ("<!>2048 ..."), Surge in a 'srge' chunk. 0 when it states none. */
int wavetableFrameSizeOf(const juce::File& file);

/** The frame sizes offered for a zone (0: not a wavetable), beside its sample's whole length (a single cycle). */
inline const std::array<int, 6>& wavetableFrameSizes()
{
    static const std::array<int, 6> sizes { 0, 256, 512, 1024, 2048, 4096 };
    return sizes;
}

} // namespace sampler
