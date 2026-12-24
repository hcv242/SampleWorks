/*
  ==============================================================================

    KickTune.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The kick tuner's analysis and rendering, ported from Hugo Caldeira
    Vinagre's KickTune 0.6.0: a pitch track over the hit (YIN and NSDF, checked
    against the harmonics), a sparse envelope of pitch corrections in cents, and
    a renderer that follows it by varying the playback speed.

    Nothing is time-stretched: the length changes with the pitch.

    Pure DSP -- no UI.

  ==============================================================================
*/

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace KickTune
{
    constexpr double kMinHz = 20.0;
    constexpr double kMaxHz = 1200.0;
    /** The most a hit can be moved, either way. */
    constexpr double kMaxCents = 3600.0;
    /** Frames less certain than this are left out of the detected pitch. */
    constexpr float kReliable = 0.35f;

    struct PitchFrame
    {
        double time = 0.0;          // seconds
        double hz = 0.0;            // 0 = no pitch here
        float  confidence = 0.0f;   // 0..1
    };

    /** A correction at one moment of the source audio. */
    struct ControlPoint
    {
        double time = 0.0;
        double cents = 0.0;
    };

    /** The pitch over the whole of @p audio, a frame every few milliseconds. */
    std::vector<PitchFrame> analyse(const juce::AudioBuffer<float>& audio, double sampleRate);

    /** The correction at @p time: smooth between the points, held outside them. */
    double correctionAt(const std::vector<ControlPoint>& points, double time);

    /** The median pitch after the corrections, in Hz; 0 when no frame is reliable. */
    double medianPitch(const std::vector<PitchFrame>& frames,
                       const std::vector<ControlPoint>& points, double globalCents);

    /** Where the attack (click) ends, in samples: 2 to 25 ms. */
    int findTransientEnd(const juce::AudioBuffer<float>& audio, double sampleRate);

    /** Renders @p audio with its pitch moved by @p globalCents plus the
        envelope. With @p keepTransient the attack before @p transientEnd is
        copied as it is, and the change fades in over the 4 ms after it. */
    juce::AudioBuffer<float> render(const juce::AudioBuffer<float>& audio, double sampleRate,
                                    const std::vector<ControlPoint>& points, double globalCents,
                                    bool keepTransient, int transientEnd);

    double hzToMidi(double hz) noexcept;
    double midiToHz(double midi) noexcept;
}
