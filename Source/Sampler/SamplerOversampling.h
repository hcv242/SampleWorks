/*
  ==============================================================================

    SamplerOversampling.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    To twice the sample rate and back, for the parts of a voice that make
    frequencies above what the host's rate can hold (they would fold back
    down as aliasing).

  ==============================================================================
*/

#pragma once

#include <array>

namespace sampler
{

/** The voices read their samples and run their filters and drive at this many times the host's rate. */
constexpr int kOversampling = 2;

/**
    A stereo half-band filter, for going up to twice the rate or down from it (one
    object does one of the two). Two chains of allpasses, each on every other sample:
    flat to 20 kHz at 44.1 kHz, 105 dB down where it would alias below that, and
    under 2 samples of delay.
*/
class HalfBand
{
public:
    void reset() { m_in = {}; m_out = {}; }

    /** n samples in, 2n out (not in place). */
    void up(const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            Lanes x { inL[i], inL[i], inR[i], inR[i] };
            allpasses(x);
            outL[2 * i] = x[0];
            outL[2 * i + 1] = x[1];
            outR[2 * i] = x[2];
            outR[2 * i + 1] = x[3];
        }
    }

    /** 2n samples in, n out. */
    void down(const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            Lanes x { inL[2 * i + 1], inL[2 * i], inR[2 * i + 1], inR[2 * i] };
            allpasses(x);
            outL[i] = 0.5f * (x[0] + x[1]);
            outR[i] = 0.5f * (x[2] + x[3]);
        }
    }

private:
    using Lanes = std::array<float, 4>;     // left: one chain, the other; right: the same
    static constexpr int kStages = 5;
    // An elliptic half-band (Valenzuela and Constantinides 1983): 10 coefficients, transition 0.0227 of the higher rate
    static constexpr float kCoefficients[kStages][2] = {
        { 0.03597963f, 0.13420095f },
        { 0.27074408f, 0.41880485f },
        { 0.55799462f, 0.67759445f },
        { 0.77509872f, 0.85315153f },
        { 0.91695894f, 0.97284795f }
    };

    void allpasses(Lanes& x)
    {
        for (size_t s = 0; s < (size_t) kStages; ++s)
        {
            const float a = kCoefficients[s][0], b = kCoefficients[s][1];
            const Lanes c { a, b, a, b };
            auto& in = m_in[s];
            auto& out = m_out[s];
            for (size_t k = 0; k < 4; ++k)
            {
                const float y = c[k] * (x[k] - out[k]) + in[k];
                in[k] = x[k];
                out[k] = y;
                x[k] = y;
            }
        }
    }

    std::array<Lanes, kStages> m_in {}, m_out {};
};

} // namespace sampler
