/*
  ==============================================================================

    PercussionPitch.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Finds the note of a kick, tom, 808, conga or other pitched percussion hit.

    A drum has no steady pitch: a kick drops from a few hundred Hz to its body
    note within the first tens of milliseconds, and it is the body note that
    the ear hears as "the pitch". So the pitch is tracked over the hit, and the
    answer is the pitch it settles on, not the average.

    Pure DSP -- no UI.

  ==============================================================================
*/

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace PercussionPitch
{
    /** The range searched, in Hz. */
    constexpr double kMinHz = 25.0;
    constexpr double kMaxHz = 2500.0;
    /** Only this much audio is analysed, from the hit's onset. */
    constexpr double kMaxSeconds = 4.0;

    /** One point of the pitch track. */
    struct Point
    {
        double seconds = 0.0;   // from the start of the analysed audio
        double hz = 0.0;
        float  level = 0.0f;    // 0..1, relative to the loudest point
    };

    struct Result
    {
        double hz = 0.0;            // the settled pitch; 0 = no pitch found
        bool   clear = false;       // false: noisy or gliding, so check by ear
        std::vector<Point> track;   // only the moments that have a pitch

        bool found() const noexcept { return hz > 0.0; }
    };

    /** Finds the pitch of the (first) hit in @p audio. */
    Result detect(const juce::AudioBuffer<float>& audio, double sampleRate);

    /** Frequency to fractional MIDI note (A = 440 Hz = 69) and back. */
    double hzToNote(double hz) noexcept;
    double noteToHz(double note) noexcept;
}
