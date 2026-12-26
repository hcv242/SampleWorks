/*
  ==============================================================================

    SamplerFilters.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerFilters.h"
// The comb filters' delays, long enough for the lowest cutoff at the voices' rate (kOversampling times the host's)
#define SST_FILTERS_COMB_EXTENSION_FACTOR 4
#include <sst/filters.h>
#include <cmath>

namespace sampler
{

namespace sf = sst::filters;

//==============================================================================
// sst-filters: the two channels in lanes 0 and 1 of one quad filter unit

struct FilterSlot::Sst
{
    sf::QuadFilterUnitState state {};
    sf::FilterCoefficientMaker<> coefficients;
    sf::FilterUnitQFPtr unit = nullptr;
    sf::FilterType type = sf::fut_none;
    sf::FilterSubType subtype = sf::st_Standard;
    static constexpr int kDelayLength = sf::utilities::MAX_FB_COMB + sf::utilities::SincTable::FIRipol_N;
    std::vector<float> delay = std::vector<float>((size_t) kDelayLength * 4, 0.0f);

    void reset()
    {
        std::fill(delay.begin(), delay.end(), 0.0f);
        for (int i = 0; i < 4; ++i)
        {
            state.DB[i] = delay.data() + (size_t) i * kDelayLength;
            state.active[i] = (int) 0xffffffff;
            state.WP[i] = 0;
        }
        std::fill(state.R, state.R + sf::n_filter_registers, SIMD_MM(setzero_ps)());
        coefficients.Reset();
    }
};

namespace
{
    struct SstType { sf::FilterType type; int subtype; };

    /** The sst-filters type of a kind; type fut_none when it is not one. */
    SstType sstTypeOf(FilterKind kind)
    {
        switch (kind)
        {
            case FilterKind::LP12:       return { sf::fut_lp12, sf::st_Standard };
            case FilterKind::LP24:       return { sf::fut_lp24, sf::st_Standard };
            case FilterKind::LPLadder:   return { sf::fut_vintageladder, sf::st_vintage_type3_compensated };
            case FilterKind::LPObxd12:   return { sf::fut_obxd_2pole_lp, sf::st_obxd2pole_standard };
            case FilterKind::LPObxd24:   return { sf::fut_obxd_4pole, sf::st_obxd4pole_24dB };
            case FilterKind::LPK35:      return { sf::fut_k35_lp, 1 };
            case FilterKind::LPDiode:    return { sf::fut_diode, sf::st_diode_24dB };
            case FilterKind::HP12:       return { sf::fut_hp12, sf::st_Standard };
            case FilterKind::HP24:       return { sf::fut_hp24, sf::st_Standard };
            case FilterKind::HPK35:      return { sf::fut_k35_hp, 1 };
            case FilterKind::HPObxd12:   return { sf::fut_obxd_2pole_hp, sf::st_obxd2pole_standard };
            case FilterKind::BP12:       return { sf::fut_bp12, sf::st_Standard };
            case FilterKind::BP24:       return { sf::fut_bp24, sf::st_Standard };
            case FilterKind::Notch12:    return { sf::fut_notch12, sf::st_Notch };
            case FilterKind::Notch24:    return { sf::fut_notch24, sf::st_Notch };
            case FilterKind::Bell:       return { sf::fut_cytomic_svf, sf::st_cytomic_bell };
            case FilterKind::LowShelf:   return { sf::fut_cytomic_svf, sf::st_cytomic_lowshelf };
            case FilterKind::HighShelf:  return { sf::fut_cytomic_svf, sf::st_cytomic_highshelf };
            case FilterKind::Allpass:    return { sf::fut_apf, sf::st_Standard };
            case FilterKind::FlangerPos: return { sf::fut_comb_pos, sf::st_comb_continuous_pos };
            case FilterKind::FlangerNeg: return { sf::fut_comb_pos, sf::st_comb_continuous_neg };
            default:                     return { sf::fut_none, 0 };
        }
    }

    // Formants (Hz), their bandwidths (Hz) and levels (dB) of A, E, I, O, U (tenor)
    constexpr float kFormantFreq[5][3] = { { 650, 1080, 2650 }, { 400, 1700, 2600 }, { 290, 1870, 2800 }, { 400, 800, 2600 }, { 350, 600, 2700 } };
    constexpr float kFormantWidth[5][3] = { { 80, 90, 120 }, { 70, 80, 100 }, { 40, 90, 100 }, { 40, 80, 100 }, { 40, 60, 100 } };
    constexpr float kFormantDb[5][3] = { { 0, -6, -7 }, { 0, -14, -12 }, { 0, -15, -18 }, { 0, -10, -12 }, { 0, -20, -17 } };
}

FilterSlot::FilterSlot() : m_sst(std::make_unique<Sst>()) { m_sst->reset(); }
FilterSlot::~FilterSlot() = default;

void FilterSlot::prepare(double sampleRate)
{
    m_sampleRate = sampleRate;
    m_sst->coefficients.setSampleRateAndBlockSize((float) sampleRate, kSubBlock);
    reset();
}

void FilterSlot::reset()
{
    m_sst->reset();
    m_phaser = {};
    for (auto& f : m_formants)
        for (int c = 0; c < 2; ++c)
            f.ic1[c] = f.ic2[c] = 0.0f;
}

void FilterSlot::setup(FilterKind kind, float cutoffHz, float resonance, float shape, float driveDb)
{
    if (kind != m_kind)
    {
        m_kind = kind;
        reset();
    }
    const float nyquistSafe = (float) m_sampleRate * 0.45f;
    cutoffHz = juce::jlimit(10.0f, nyquistSafe, cutoffHz);
    resonance = juce::jlimit(0.0f, 1.0f, resonance);

    m_driveOn = driveDb > 0.05f;
    m_drive = juce::Decibels::decibelsToGain(driveDb);
    m_driveMakeup = 1.0f / std::sqrt(m_drive);

    const auto sst = sstTypeOf(kind);
    if (sst.type != sf::fut_none)
    {
        auto& s = *m_sst;
        if (s.type != sst.type || s.subtype != (sf::FilterSubType) sst.subtype)
        {
            s.type = sst.type;
            s.subtype = (sf::FilterSubType) sst.subtype;
            s.unit = sf::GetQFPtrFilterUnit(s.type, s.subtype);
            s.reset();
        }
        float extra = 0.0f;
        if (kind == FilterKind::Bell || kind == FilterKind::LowShelf || kind == FilterKind::HighShelf)
            extra = juce::Decibels::decibelsToGain(shapeToGainDb(shape));
        else if (kind == FilterKind::FlangerPos || kind == FilterKind::FlangerNeg)
            extra = shape;   // wet amount
        const float note = 12.0f * std::log2(cutoffHz / 440.0f);   // sst: semitones from A440
        s.coefficients.MakeCoeffs(note, resonance, s.type, s.subtype, nullptr, false, extra);
        s.coefficients.updateState(s.state);
        return;
    }

    if (kind == FilterKind::Phaser)
    {
        m_phaserStages = shapeToStages(shape);
        const float g = std::tan(juce::MathConstants<float>::pi * cutoffHz / (float) m_sampleRate);
        m_phaserG = g / (1.0f + g);
        m_phaserFeedback = resonance * 0.92f;
    }
    else if (kind == FilterKind::Vowel)
    {
        // The vowel (A..U, blended), its formants moved by the knob (1 kHz: as sung)
        const float position = juce::jlimit(0.0f, 4.0f, shape * 4.0f);
        const int a = juce::jmin(3, (int) std::floor(position));
        const float t = position - (float) a;
        const float shift = cutoffHz / 1000.0f;
        const float sharpness = 0.5f + 2.5f * resonance;
        for (int i = 0; i < 3; ++i)
        {
            auto& f = m_formants[i];
            const float freq = juce::jlimit(30.0f, nyquistSafe, (kFormantFreq[a][i] * (1 - t) + kFormantFreq[a + 1][i] * t) * shift);
            const float width = (kFormantWidth[a][i] * (1 - t) + kFormantWidth[a + 1][i] * t) * std::sqrt(shift);
            const float q = juce::jmax(0.5f, freq / juce::jmax(10.0f, width) * sharpness * 0.5f);
            f.g = std::tan(juce::MathConstants<float>::pi * freq / (float) m_sampleRate);
            f.k = 1.0f / q;
            f.a1 = 1.0f / (1.0f + f.g * (f.g + f.k));
            f.a2 = f.g * f.a1;
            f.a3 = f.g * f.a2;
            f.gain = juce::Decibels::decibelsToGain(kFormantDb[a][i] * (1 - t) + kFormantDb[a + 1][i] * t);
        }
    }
}

void FilterSlot::process(float* left, float* right, int n)
{
    switch (m_kind)
    {
        case FilterKind::Off:
            break;
        case FilterKind::Phaser:
            processPhaser(left, right, n);
            break;
        case FilterKind::Vowel:
            processVowel(left, right, n);
            break;
        default:
        {
            auto& s = *m_sst;
            if (s.unit == nullptr)
                break;
            for (int i = 0; i < n; ++i)
            {
                const auto in = SIMD_MM(set_ps)(0.0f, 0.0f, right[i], left[i]);
                const auto out = s.unit(&s.state, in);
                alignas(16) float lanes[4];
                SIMD_MM(store_ps)(lanes, out);
                // Guard against a filter blowing up (denormals, NaN)
                left[i] = std::isfinite(lanes[0]) ? lanes[0] : 0.0f;
                right[i] = std::isfinite(lanes[1]) ? lanes[1] : 0.0f;
            }
            s.coefficients.updateCoefficients(s.state);
            break;
        }
    }

    if (m_driveOn)
        for (int i = 0; i < n; ++i)
        {
            left[i] = std::tanh(left[i] * m_drive) * m_driveMakeup;
            right[i] = std::tanh(right[i] * m_drive) * m_driveMakeup;
        }
}

void FilterSlot::drive(float* left, float* right, int n, float driveDb)
{
    if (driveDb <= 0.05f)
        return;
    const float g = juce::Decibels::decibelsToGain(driveDb), makeup = 1.0f / std::sqrt(g);
    for (int i = 0; i < n; ++i)
    {
        left[i] = std::tanh(left[i] * g) * makeup;
        right[i] = std::tanh(right[i] * g) * makeup;
    }
}

void FilterSlot::processPhaser(float* left, float* right, int n)
{
    float* channels[2] = { left, right };
    for (int c = 0; c < 2; ++c)
    {
        auto* x = channels[c];
        auto* st = m_phaser.state[c];
        float fb = m_phaser.feedback[c];
        for (int i = 0; i < n; ++i)
        {
            const float input = x[i];
            float v = input + fb * m_phaserFeedback;
            for (int k = 0; k < m_phaserStages; ++k)
            {
                // TPT one-pole allpass
                const float w = (v - st[k]) * m_phaserG;
                const float lp = w + st[k];
                st[k] = lp + w;
                v = 2.0f * lp - v;
            }
            fb = std::tanh(v);
            x[i] = 0.5f * (input + v);
        }
        m_phaser.feedback[c] = fb;
    }
}

void FilterSlot::processVowel(float* left, float* right, int n)
{
    float* channels[2] = { left, right };
    for (int c = 0; c < 2; ++c)
    {
        auto* x = channels[c];
        for (int i = 0; i < n; ++i)
        {
            const float v0 = x[i];
            float sum = 0.0f;
            for (auto& f : m_formants)
            {
                // Cytomic SVF band-pass, unity gain at its centre
                const float v3 = v0 - f.ic2[c];
                const float v1 = f.a1 * f.ic1[c] + f.a2 * v3;
                const float v2 = f.ic2[c] + f.a2 * f.ic1[c] + f.a3 * v3;
                f.ic1[c] = 2.0f * v1 - f.ic1[c];
                f.ic2[c] = 2.0f * v2 - f.ic2[c];
                sum += v1 * f.k * f.gain;
            }
            x[i] = sum * 3.0f;   // the formants pass a narrow part of the spectrum: made up
        }
    }
}

} // namespace sampler
