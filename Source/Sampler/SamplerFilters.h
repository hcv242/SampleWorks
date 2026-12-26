/*
  ==============================================================================

    SamplerFilters.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    One filter of a voice (stereo): the low/high/band-pass, notch, ladder,
    OB-Xd, K35, diode, bell/shelf, allpass and comb (flanger) filters are the
    Surge synthesizer's (sst-filters, GPL-3.0); the phaser and the vowel
    (formant) filter are SampleWorks' own. After the filter: tanh drive.

  ==============================================================================
*/

#pragma once

#include "SamplerParams.h"
#include <memory>
#include <vector>

namespace sampler
{

class FilterSlot
{
public:
    FilterSlot();
    ~FilterSlot();

    /** Coefficients change smoothly over blocks of this many samples. */
    static constexpr int kSubBlock = 64;

    void prepare(double sampleRate);
    void reset();

    /** The settings for the next sub-block (kSubBlock samples or fewer). */
    void setup(FilterKind kind, float cutoffHz, float resonance, float shape, float driveDb);

    /** Filters (then drives) n <= kSubBlock samples in place. */
    void process(float* left, float* right, int n);

    FilterKind getKind() const { return m_kind; }

    /** The tanh drive alone (dB), for driving after the amp envelope. */
    static void drive(float* left, float* right, int n, float driveDb);

private:
    struct Sst;
    std::unique_ptr<Sst> m_sst;

    // Phaser: up to 12 first-order allpass stages a channel
    struct Phaser
    {
        float state[2][12] {};
        float feedback[2] {};
    } m_phaser;
    int m_phaserStages = 4;
    float m_phaserG = 0.1f, m_phaserFeedback = 0.0f;

    // Vowel: three formant band-passes a channel (Cytomic SVF)
    struct Formant { float ic1[2] {}, ic2[2] {}; float g = 0.1f, k = 1.0f, a1 = 0, a2 = 0, a3 = 0, gain = 1.0f; };
    Formant m_formants[3];

    FilterKind m_kind = FilterKind::Off;
    double m_sampleRate = 44100.0;
    float m_drive = 1.0f, m_driveMakeup = 1.0f;
    bool m_driveOn = false;

    void processPhaser(float* left, float* right, int n);
    void processVowel(float* left, float* right, int n);
};

} // namespace sampler
