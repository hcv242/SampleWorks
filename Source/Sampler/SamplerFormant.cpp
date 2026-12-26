/*
  ==============================================================================

    SamplerFormant.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerFormant.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <thread>

namespace sampler
{

namespace
{
    constexpr float kPointCurve = 1500.0f;      // Hz: the points are about evenly spaced below this
    constexpr float kTopFrequency = 24000.0f;
    const float kPointStep = std::asinh(kTopFrequency / kPointCurve) / (float) (FormantMap::kPoints - 1);

    constexpr float kLowestPitch = 60.0f, kHighestPitch = 1200.0f;   // Hz, of the pitch looked for
    constexpr float kNoPitchWidth = 250.0f;     // Hz: the smoothing of a sound with no pitch
    constexpr float kNoPitchPeriod = 0.01f;     // s: a third of its window

    constexpr float dB(float decibels) { return decibels * 0.115129255f; }   // to natural log of amplitude

    /** The envelope of one sample, a frame at a time. */
    class Analyser
    {
    public:
        Analyser(const juce::AudioBuffer<float>& audio, double sampleRate)
            : m_audio(audio), m_rate(sampleRate),
              m_order(orderFor(sampleRate, 0.06 + 1.0 / kLowestPitch)), m_size(1 << m_order), m_fft(m_order),
              m_envelopeOrder(orderFor(sampleRate, 0.04)), m_envelopeSize(1 << m_envelopeOrder), m_envelopeFft(m_envelopeOrder),
              m_window((size_t) juce::roundToInt(sampleRate * 0.06)),
              m_windowCorrelation((size_t) m_size), m_work((size_t) m_size * 2), m_power((size_t) m_size / 2 + 1),
              m_sums((size_t) m_size / 2 + 2)
        {
            const auto length = m_window.size();
            for (size_t i = 0; i < length; ++i)
                m_window[i] = 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * ((float) i + 0.5f) / (float) length);
            std::fill(m_work.begin(), m_work.end(), 0.0f);
            std::copy(m_window.begin(), m_window.end(), m_work.begin());
            autocorrelate();
            std::copy(m_work.begin(), m_work.begin() + m_size, m_windowCorrelation.begin());
        }

        struct Pitch { float hz = 0.0f, width = kNoPitchWidth; };   // hz 0: none; width: between the harmonics that sound

        Pitch pitchAt(juce::int64 centre)
        {
            const int length = (int) m_window.size();
            std::fill(m_work.begin(), m_work.end(), 0.0f);
            for (int ch = 0; ch < m_audio.getNumChannels(); ++ch)
                for (int i = 0; i < length; ++i)
                    m_work[(size_t) i] += sample(ch, centre - length / 2 + i);
            float mean = 0.0f;
            for (int i = 0; i < length; ++i)
                mean += m_work[(size_t) i];
            mean /= (float) length;
            for (int i = 0; i < length; ++i)
                m_work[(size_t) i] = (m_work[(size_t) i] - mean) * m_window[(size_t) i];
            autocorrelate();   // leaves the power spectrum in m_power
            if (m_work[0] < 1.0e-7f)
                return {};

            const auto at = [this](int lag) { return m_work[(size_t) lag] / m_work[0] * m_windowCorrelation[0] / m_windowCorrelation[(size_t) lag]; };
            const int shortest = juce::jmax(2, (int) (m_rate / kHighestPitch)), longest = (int) (m_rate / kLowestPitch);
            float best = 0.0f, period = 0.0f;
            float before = at(shortest - 1), here = at(shortest);
            for (int lag = shortest; lag < longest; ++lag)
            {
                const float after = at(lag + 1);
                if (here > 0.5f && here >= before && here > after)
                {
                    // The shorter period where two are nearly as good (every multiple of one is)
                    const float score = here - 0.03f * std::log2((float) lag / (float) shortest);
                    if (score > best)
                    {
                        best = score;
                        period = (float) lag + 0.5f * (before - after) / (before - 2.0f * here + after);
                    }
                }
                before = here;
                here = after;
            }
            if (period <= 0.0f)
                return {};
            const float hz = (float) m_rate / period;
            return { hz, hz * (float) widestGap(hz) };
        }

        /** The envelope around a frame, to kPoints values. */
        void envelope(juce::int64 centre, Pitch pitch, float floor, float* out)
        {
            const float period = pitch.hz > 0.0f ? 1.0f / pitch.hz : kNoPitchPeriod;
            const int half = juce::jlimit(8, m_envelopeSize / 2 - 1, juce::roundToInt(1.5 * period * m_rate));
            const int bins = m_envelopeSize / 2;
            std::fill(m_power.begin(), m_power.end(), 0.0f);
            for (int ch = 0; ch < m_audio.getNumChannels(); ++ch)
            {
                std::fill(m_work.begin(), m_work.end(), 0.0f);
                float sum = 0.0f, weight = 0.0f, energy = 0.0f;
                for (int i = -half; i <= half; ++i)
                {
                    const float w = 0.5f + 0.5f * std::cos(juce::MathConstants<float>::pi * (float) i / (float) half);
                    m_work[(size_t) (i + half)] = w * sample(ch, centre + i);
                    sum += m_work[(size_t) (i + half)];
                    weight += w;
                    energy += w * w;
                }
                const float gain = 1.0f / std::sqrt(energy);   // (a window's length does not change the level)
                for (int i = -half; i <= half; ++i)
                {
                    const float w = 0.5f + 0.5f * std::cos(juce::MathConstants<float>::pi * (float) i / (float) half);
                    m_work[(size_t) (i + half)] = gain * (m_work[(size_t) (i + half)] - w * sum / weight);
                }
                m_envelopeFft.performRealOnlyForwardTransform(m_work.data(), true);
                for (int k = 0; k <= bins; ++k)
                    m_power[(size_t) k] += juce::square(m_work[(size_t) k * 2]) + juce::square(m_work[(size_t) k * 2 + 1]);
            }

            // Below the first harmonic there is nothing to go by: its level holds there
            const float binHz = (float) m_rate / (float) m_envelopeSize;
            const int first = juce::jlimit(1, bins, juce::roundToInt(pitch.width / binHz));
            for (int k = 0; k < first - k; ++k)
                m_power[(size_t) k] += m_power[(size_t) (first - k)];

            // Smoothed over two thirds of the way between harmonics...
            m_sums[0] = 0.0;
            for (int k = 0; k <= bins; ++k)
                m_sums[(size_t) k + 1] = m_sums[(size_t) k] + (double) m_power[(size_t) k];
            const auto sumTo = [&](float bin)   // of the power below a bin (mirrored at 0 Hz and Nyquist)
            {
                const float b = std::abs(bin);
                double total;
                if (b >= (float) bins)
                    total = m_sums[(size_t) bins] + (double) (b - (float) bins) * (double) m_power[(size_t) bins];
                else
                {
                    const int i = (int) b;
                    total = m_sums[(size_t) i] + (double) (b - (float) i) * (double) m_power[(size_t) i];
                }
                return bin < 0.0f ? -total : total;
            };
            const float reach = juce::jmax(0.5f, pitch.width / 3.0f / binHz);
            std::fill(m_work.begin(), m_work.end(), 0.0f);
            for (int k = 0; k <= bins; ++k)
            {
                const auto mean = (float) ((sumTo((float) k + 0.5f + reach) - sumTo((float) k + 0.5f - reach)) / (2.0 * reach));
                m_work[(size_t) k * 2] = 0.5f * std::log(mean + floor);
            }

            // ...and again in the cepstrum, which takes out what is left of them and
            // sharpens what the smoothing blurred
            m_envelopeFft.performRealOnlyInverseTransform(m_work.data());
            for (int q = 0; q <= bins; ++q)
            {
                const float x = juce::MathConstants<float>::pi * pitch.width * (float) q / (float) m_rate;
                const float lifter = x < 1.0e-4f ? 1.0f : std::sin(x) / x * (1.3f - 0.3f * std::cos(2.0f * x));
                m_work[(size_t) q] *= lifter;
                if (q > 0 && q < bins)
                    m_work[(size_t) (m_envelopeSize - q)] *= lifter;
            }
            std::fill(m_work.begin() + m_envelopeSize, m_work.end(), 0.0f);
            m_envelopeFft.performRealOnlyForwardTransform(m_work.data(), true);
            for (int p = 0; p < FormantMap::kPoints; ++p)
            {
                const float bin = juce::jmin((float) bins - 1.0f, FormantMap::frequencyOf((float) p) / binHz);
                const int i = (int) bin;
                const float a = m_work[(size_t) i * 2], b = m_work[(size_t) i * 2 + 2];
                out[p] = a + (b - a) * (bin - (float) i);
            }
        }

    private:
        static int orderFor(double rate, double seconds)
        {
            int order = 9;
            while ((double) (1 << order) < rate * seconds)
                ++order;
            return order;
        }

        float sample(int ch, juce::int64 i) const
        {
            return i >= 0 && i < m_audio.getNumSamples() ? m_audio.getSample(ch, (int) i) : 0.0f;
        }

        void autocorrelate()
        {
            m_fft.performRealOnlyForwardTransform(m_work.data(), true);
            for (int k = 0; k <= m_size / 2; ++k)
            {
                const float power = juce::square(m_work[(size_t) k * 2]) + juce::square(m_work[(size_t) k * 2 + 1]);
                m_power[(size_t) k] = power;
                m_work[(size_t) k * 2] = power;
                m_work[(size_t) k * 2 + 1] = 0.0f;
            }
            m_fft.performRealOnlyInverseTransform(m_work.data());
        }

        /** The most harmonics from one that sounds to the next: 1 for a voice, 2 for a
            clarinet, more for a chord (its "pitch" is far below its notes). */
        int widestGap(float hz) const
        {
            constexpr int kMost = 16;
            std::array<float, kMost + 1> level {};
            const float binHz = (float) m_rate / (float) m_size;
            const int count = juce::jmin(kMost, (int) (3000.0f / hz));
            for (int h = 1; h <= count; ++h)
            {
                const int low = juce::jmax(0, (int) (((float) h - 0.25f) * hz / binHz)), high = (int) (((float) h + 0.25f) * hz / binHz) + 1;
                for (int k = low; k <= juce::jmin(high, m_size / 2); ++k)
                    level[(size_t) h] = juce::jmax(level[(size_t) h], m_power[(size_t) k]);
            }
            int widest = 1, last = 0;
            for (int h = 1; h <= count; ++h)
            {
                float around = 0.0f;
                for (int o = juce::jmax(1, h - 3); o <= juce::jmin(count, h + 3); ++o)
                    around = juce::jmax(around, level[(size_t) o]);
                if (level[(size_t) h] < around * 0.004f)   // -24 dB
                    continue;
                widest = juce::jmax(widest, h - last);
                last = h;
            }
            return juce::jmin(widest, 6);
        }

        const juce::AudioBuffer<float>& m_audio;
        const double m_rate;
        const int m_order, m_size;
        juce::dsp::FFT m_fft;
        const int m_envelopeOrder, m_envelopeSize;
        juce::dsp::FFT m_envelopeFft;
        std::vector<float> m_window, m_windowCorrelation, m_work, m_power;
        std::vector<double> m_sums;
    };

    /** Runs work(from, to) over 0..count, split between the processor's cores. */
    template <typename Work>
    void inParallel(int count, const Work& work)
    {
        const int parts = juce::jlimit(1, 16, juce::jmin((int) std::thread::hardware_concurrency(), count / 32));
        std::vector<std::future<void>> others;
        for (int p = 1; p < parts; ++p)
            others.push_back(std::async(std::launch::async, [&work, count, parts, p] { work((int) ((juce::int64) count * p / parts), (int) ((juce::int64) count * (p + 1) / parts)); }));
        work(0, count / parts);
        for (auto& o : others)
            o.get();
    }
}

//==============================================================================

float FormantMap::pointOf(float hz)          { return std::asinh(hz / kPointCurve) / kPointStep; }
float FormantMap::frequencyOf(float point)   { return kPointCurve * std::sinh(point * kPointStep); }

std::shared_ptr<const FormantMap> FormantMap::build(const juce::AudioBuffer<float>& audio, double sampleRate, const void* source)
{
    auto map = std::make_shared<FormantMap>();
    map->source = source;
    map->sampleRate = sampleRate;
    map->hop = juce::jmax(16, juce::roundToInt(sampleRate * 0.006));
    map->numFrames = audio.getNumSamples() / map->hop + 1;
    map->levels.resize((size_t) map->numFrames * kPoints);
    map->peaks.resize((size_t) map->numFrames);

    // The pitch at every other frame, then the envelopes
    std::vector<Analyser::Pitch> pitches((size_t) (map->numFrames + 1) / 2);
    const int numPitches = (int) pitches.size();
    inParallel(numPitches, [&](int from, int to)
    {
        Analyser analyser(audio, sampleRate);
        for (int p = from; p < to; ++p)
            pitches[(size_t) p] = analyser.pitchAt((juce::int64) p * 2 * map->hop);
    });

    // Everything 100 dB below the sample's peak is taken for silence
    const float floor = juce::jmax(1.0e-12f, juce::square(audio.getMagnitude(0, audio.getNumSamples())) * 1.0e-10f);
    inParallel(map->numFrames, [&](int from, int to)
    {
        Analyser analyser(audio, sampleRate);
        for (int f = from; f < to; ++f)
        {
            // The middle one of three pitches: a stray octave is not followed
            std::array<Analyser::Pitch, 3> near;
            for (int i = 0; i < 3; ++i)
                near[(size_t) i] = pitches[(size_t) juce::jlimit(0, numPitches - 1, f / 2 + i - 1)];
            std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.hz < b.hz; });
            analyser.envelope((juce::int64) f * map->hop, near[1], floor, map->levels.data() + (size_t) f * kPoints);
        }
    });
    for (int f = 0; f < map->numFrames; ++f)
    {
        const auto* frame = map->levels.data() + (size_t) f * kPoints;
        map->peaks[(size_t) f] = *std::max_element(frame, frame + kPoints);
    }
    return map;
}

float FormantMap::envelopeAt(double position, float* out) const
{
    const double at = juce::jlimit(0.0, (double) (numFrames - 1), position / hop);
    const int i = juce::jmin(numFrames - 1, (int) at), j = juce::jmin(numFrames - 1, i + 1);
    const float t = (float) (at - i);
    const float* a = levels.data() + (size_t) i * kPoints;
    const float* b = levels.data() + (size_t) j * kPoints;
    for (int p = 0; p < kPoints; ++p)
        out[p] = a[p] + (b[p] - a[p]) * t;
    return peaks[(size_t) i] + (peaks[(size_t) j] - peaks[(size_t) i]) * t;
}

//==============================================================================

FormantFilter::FormantFilter() = default;
FormantFilter::~FormantFilter() = default;

void FormantFilter::prepare(double sampleRate)
{
    m_sampleRate = sampleRate;
    int order = 10;     // 1024 and 512 taps at 44.1 and 48 kHz, more at higher rates
    while (sampleRate > 50000.0 * (1 << (order - 10)) && order < 12)
        ++order;
    m_size = 1 << order;
    m_taps = m_size / 2;
    m_interval = m_size / 4;
    m_fft = std::make_unique<juce::dsp::FFT>(order);
    m_spectrum.assign((size_t) m_size, {});
    m_work = m_spectrum;
    m_from.assign((size_t) m_taps, 0.0f);
    m_to = m_from;
    m_historyL.assign((size_t) (m_taps + kMaxBlock), 0.0f);
    m_historyR = m_historyL;
    reset();
}

void FormantFilter::reset()
{
    std::fill(m_historyL.begin(), m_historyL.end(), 0.0f);
    std::fill(m_historyR.begin(), m_historyR.end(), 0.0f);
    m_untilUpdate = 0;
    m_active = m_started = m_identity = m_bypassed = false;
}

void FormantFilter::bypass()
{
    if (m_bypassed)
        return;
    reset();
    std::fill(m_to.begin(), m_to.end(), 0.0f);
    m_to[0] = 1.0f;
    m_toLength = 4;
    m_started = m_identity = m_bypassed = true;
}

void FormantFilter::design(const FormantMap* map, double position, float ratio)
{
    std::fill(m_to.begin(), m_to.end(), 0.0f);
    m_to[0] = 1.0f;
    m_identity = map == nullptr || std::abs(ratio - 1.0f) < 1.0e-4f;
    m_toLength = 4;
    if (m_identity)
        return;

    // The gain wanted at each frequency (log): the sample's envelope there, over the
    // envelope that transposing brought there
    std::array<float, FormantMap::kPoints> envelope;
    const float peak = map->envelopeAt(position, envelope.data());
    const auto levelAt = [&envelope](float hz)
    {
        const float p = juce::jmin((float) FormantMap::kPoints - 1.001f, FormantMap::pointOf(hz));
        const int i = (int) p;
        return envelope[(size_t) i] + (envelope[(size_t) i + 1] - envelope[(size_t) i]) * (p - (float) i);
    };
    const float sampleTop = 0.5f * (float) map->sampleRate;         // the sample has nothing above this...
    const float top = sampleTop * ratio;                            // ...so transposed, nothing above this
    const float depth = juce::jmin(1.0f, 6.0f * std::abs(std::log2(ratio)));
    const int bins = m_size / 2;
    for (int k = 0; k <= bins; ++k)
    {
        const float hz = (float) ((double) k * m_sampleRate / m_size);
        const float heard = levelAt(juce::jmin(sampleTop, hz / ratio));
        float gain = levelAt(juce::jmin(sampleTop, hz)) - heard;
        // Never louder than the sample is there, so noise is not raised out of place, but where
        // the sample has next to nothing (a converter's last bits) there is nothing to raise
        if (gain > 0.0f)
            gain = juce::jmin(gain, dB(48.0f)) * juce::jlimit(0.0f, 1.0f, (heard - peak + dB(110.0f)) / dB(20.0f));
        gain = juce::jmax(gain, dB(-48.0f));
        if (ratio < 1.0f && hz > 0.9f * top)
            gain += (dB(-48.0f) - gain) * depth * juce::jmin(1.0f, (hz - 0.9f * top) / (0.1f * top));
        m_spectrum[(size_t) k] = gain;
        if (k > 0 && k < bins)
            m_spectrum[(size_t) (m_size - k)] = gain;
    }

    // That gain with minimum phase: its cepstrum folded onto positive time
    m_fft->perform(m_spectrum.data(), m_work.data(), true);
    for (int q = 1; q < bins; ++q)
    {
        m_work[(size_t) q] = 2.0f * m_work[(size_t) q].real();
        m_work[(size_t) (m_size - q)] = 0.0f;
    }
    m_fft->perform(m_work.data(), m_spectrum.data(), false);
    for (int k = 0; k <= bins; ++k)
    {
        const auto s = m_spectrum[(size_t) k];
        m_spectrum[(size_t) k] = std::polar(std::exp(s.real()), s.imag());
        if (k > 0 && k < bins)
            m_spectrum[(size_t) (m_size - k)] = std::conj(m_spectrum[(size_t) k]);
    }
    m_fft->perform(m_spectrum.data(), m_work.data(), true);
    const int fade = m_taps / 4;
    for (int i = 0; i < m_taps; ++i)
        m_to[(size_t) i] = m_work[(size_t) i].real() * juce::jmin(1.0f, (float) (m_taps - i) / (float) fade);

    // Its tail left out once what remains is 90 dB down
    float whole = 0.0f, tail = 0.0f;
    for (float h : m_to)
        whole += h * h;
    m_toLength = m_taps;
    while (m_toLength > 4 && (tail += juce::square(m_to[(size_t) m_toLength - 1])) < whole * 1.0e-9f)
        --m_toLength;
}

void FormantFilter::convolve(std::vector<float>& history, float* x, int n)
{
    // history: the last m_taps samples, then these
    float* now = history.data() + m_taps;
    std::copy(x, x + n, now);
    std::array<float, kMaxBlock> from {}, to {};
    for (int t = 0; t < juce::jmax(m_fromLength, m_toLength); t += 4)
    {
        const float* in = now - t;
        const float a0 = m_from[(size_t) t], a1 = m_from[(size_t) t + 1], a2 = m_from[(size_t) t + 2], a3 = m_from[(size_t) t + 3];
        const float b0 = m_to[(size_t) t], b1 = m_to[(size_t) t + 1], b2 = m_to[(size_t) t + 2], b3 = m_to[(size_t) t + 3];
        for (int i = 0; i < n; ++i)
        {
            from[(size_t) i] += a0 * in[i] + a1 * in[i - 1] + a2 * in[i - 2] + a3 * in[i - 3];
            to[(size_t) i]   += b0 * in[i] + b1 * in[i - 1] + b2 * in[i - 2] + b3 * in[i - 3];
        }
    }
    const float step = 1.0f / (float) m_interval;
    const float start = 1.0f - (float) m_untilUpdate * step;
    for (int i = 0; i < n; ++i)
    {
        const float t = juce::jmin(1.0f, start + step * (float) (i + 1));
        x[i] = from[(size_t) i] + (to[(size_t) i] - from[(size_t) i]) * t;
    }
    std::copy(history.begin() + n, history.begin() + n + m_taps, history.begin());
}

void FormantFilter::process(const FormantMap* map, double position, float ratio, float* l, float* r, int n)
{
    m_bypassed = false;
    if (m_untilUpdate <= 0)
    {
        const bool wasIdentity = m_identity;
        std::swap(m_from, m_to);
        m_fromLength = m_toLength;
        design(map, position, ratio);
        if (! m_started)
        {
            m_from = m_to;
            m_fromLength = m_toLength;
        }
        m_started = true;
        m_untilUpdate = m_interval;
        m_active = map != nullptr || ! wasIdentity;   // (no map: over once it has faded out)
    }
    convolve(m_historyL, l, n);
    if (r != nullptr)
        convolve(m_historyR, r, n);
    m_untilUpdate -= n;
}

} // namespace sampler
