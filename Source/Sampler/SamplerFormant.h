/*
  ==============================================================================

    SamplerFormant.h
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
#include <complex>
#include <memory>
#include <vector>

namespace juce::dsp { class FFT; }

namespace sampler
{

/**
    A sample's spectral envelope as it goes: how loud each part of the spectrum is,
    whatever harmonics are there to sound it. For a voice, its formants.

    Every few milliseconds the pitch is found (by autocorrelation), and the
    spectrum is smoothed just enough for the harmonics to disappear, with a window
    of three periods (after CheapTrick, M. Morise 2015).
*/
struct FormantMap
{
    static constexpr int kPoints = 160;     // per frame, 33 Hz apart at the bottom and further apart higher up

    const void* source = nullptr;           // the sample it was made from (to reuse it)
    double sampleRate = 44100.0;            // the sample's
    int hop = 256;                          // sample frames between envelopes
    int numFrames = 0;
    std::vector<float> levels;              // numFrames x kPoints, natural log of the amplitude
    std::vector<float> peaks;               // the highest of each frame

    static std::shared_ptr<const FormantMap> build(const juce::AudioBuffer<float>& audio, double sampleRate, const void* source);

    /** Where a frequency is among the points, and the frequency of a point. */
    static float pointOf(float hz);
    static float frequencyOf(float point);

    /** The envelope at a position in the sample (kPoints values); returns its peak. */
    float envelopeAt(double position, float* out) const;
};

/**
    Puts the formants of a transposed sample back where they were: a filter of the
    envelope wanted over the envelope heard, which follows the sample. Minimum phase,
    so attacks stay sharp and there is no latency.
*/
class FormantFilter
{
public:
    static constexpr int kMaxBlock = 32;

    FormantFilter();
    ~FormantFilter();

    /** Allocates; not for the audio thread. */
    void prepare(double sampleRate);

    /** Starts afresh (silence before), for a new note. */
    void reset();

    /** The note sounds without the filter: when process() is next called, it fades in from here (no click). */
    void bypass();

    /** Whether process() has anything to do: a map, or the last of a filter fading out. */
    bool isActive(const FormantMap* map) const { return map != nullptr || m_active; }

    /** Samples until the filter next takes a position: process() uses it only at 0. */
    bool wantsPosition() const { return m_untilUpdate <= 0; }
    /** How far ahead that position should be, in samples. */
    int lookAhead() const { return m_interval; }

    /** Filters n <= kMaxBlock samples transposed by ratio, heard around position in the
        sample. No map: fades to the sound as it is. r may be null (mono). */
    void process(const FormantMap* map, double position, float ratio, float* l, float* r, int n);

private:
    void design(const FormantMap* map, double position, float ratio);
    void convolve(std::vector<float>& history, float* x, int n);

    double m_sampleRate = 48000.0;
    int m_taps = 512, m_size = 1024, m_interval = 256;
    int m_untilUpdate = 0;
    bool m_active = false, m_started = false, m_identity = false, m_bypassed = false;
    std::unique_ptr<juce::dsp::FFT> m_fft;
    std::vector<std::complex<float>> m_spectrum, m_work;
    std::vector<float> m_from, m_to;        // the filter, moving from one to the other...
    int m_fromLength = 4, m_toLength = 4;   // ...and how much of each matters
    std::vector<float> m_historyL, m_historyR;
};

} // namespace sampler
