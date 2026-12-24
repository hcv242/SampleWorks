/*
  ==============================================================================

    KickTune.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    See KickTune.h.

  ==============================================================================
*/

#include "KickTune.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>

using juce::jlimit;
using juce::jmax;
using juce::jmin;

namespace
{
using namespace KickTune;

constexpr double kPi = juce::MathConstants<double>::pi;
constexpr double kTwoPi = juce::MathConstants<double>::twoPi;

using Estimate = std::pair<double, float>;   // Hz, confidence

std::pair<int, int> lagRange(int n, double sampleRate)
{
    return { jmax(2, static_cast<int>(std::floor(sampleRate / kMaxHz))),
             jmin(n / 2, static_cast<int>(std::ceil(sampleRate / kMinHz))) };
}

// YIN difference-function estimator.
Estimate yin(const float* x, int n, double sampleRate)
{
    const auto [minTau, maxTau] = lagRange(n, sampleRate);
    if (maxTau <= minTau + 2)
        return { 0.0, 0.0f };

    std::vector<double> cmnd(static_cast<size_t>(maxTau) + 1, 1.0);
    double running = 0.0;
    for (int tau = 1; tau <= maxTau; ++tau)
    {
        double sum = 0.0;
        for (int i = 0; i < n - maxTau; ++i)
        {
            const double d = static_cast<double>(x[i]) - static_cast<double>(x[i + tau]);
            sum += d * d;
        }
        running += sum;
        cmnd[static_cast<size_t>(tau)] = running > 0.0 ? sum * tau / running : 1.0;
    }
    auto at = [&cmnd](int tau) { return cmnd[static_cast<size_t>(tau)]; };

    int best = -1;
    constexpr double threshold = 0.18;
    for (int tau = minTau; tau <= maxTau; ++tau)
        if (at(tau) < threshold)
        {
            while (tau + 1 <= maxTau && at(tau + 1) < at(tau))
                ++tau;
            best = tau;
            break;
        }
    if (best < 0)
    {
        best = minTau;
        for (int tau = minTau + 1; tau <= maxTau; ++tau)
            if (at(tau) < at(best))
                best = tau;
    }

    // Parabolic interpolation around the minimum.
    double period = best;
    if (best < maxTau)
    {
        const double s0 = at(best - 1), s1 = at(best), s2 = at(best + 1);
        const double curve = 2.0 * (2.0 * s1 - s2 - s0);
        if (std::abs(curve) > 1.0e-12)
            period += jlimit(-1.0, 1.0, (s2 - s0) / curve);
    }
    return { sampleRate / period, static_cast<float>(jlimit(0.0, 1.0, 1.0 - at(best))) };
}

// Normalised square difference: an independent estimate, useful when YIN locks
// onto a strong harmonic.
Estimate nsdf(const float* x, int n, double sampleRate)
{
    const auto [minTau, maxTau] = lagRange(n, sampleRate);
    if (maxTau <= minTau + 2)
        return { 0.0, 0.0f };

    std::vector<double> values(static_cast<size_t>(maxTau) + 1, 0.0);
    for (int tau = minTau; tau <= maxTau; ++tau)
    {
        double cross = 0.0, energy = 0.0;
        for (int i = 0; i < n - tau; ++i)
        {
            const double a = x[i], b = x[i + tau];
            cross += a * b;
            energy += a * a + b * b;
        }
        values[static_cast<size_t>(tau)] = energy > 1.0e-15 ? 2.0 * cross / energy : 0.0;
    }
    auto at = [&values](int tau) { return values[static_cast<size_t>(tau)]; };

    // The first peak nearly as high as the highest: two periods correlate as
    // well as one, so the highest alone can be an octave too low.
    std::vector<int> peaks;
    double highest = 0.0;
    for (int tau = minTau + 1; tau < maxTau; ++tau)
        if (at(tau) > 0.0 && at(tau) >= at(tau - 1) && at(tau) > at(tau + 1))
        {
            peaks.push_back(tau);
            highest = jmax(highest, at(tau));
        }
    for (int tau : peaks)
    {
        if (at(tau) < 0.9 * highest)
            continue;
        const double a = at(tau - 1), b = at(tau), c = at(tau + 1);
        const double curve = a - 2.0 * b + c;
        const double period = std::abs(curve) > 1.0e-12 ? tau + 0.5 * (a - c) / curve : tau;
        return { sampleRate / period, static_cast<float>(jlimit(0.0, 1.0, b)) };
    }
    return { 0.0, 0.0f };
}

Estimate combinedPitch(const float* x, int n, double sampleRate)
{
    const auto y = yin(x, n, sampleRate);
    const auto m = nsdf(x, n, sampleRate);
    if (y.first <= 0.0) return m;
    if (m.first <= 0.0) return y;
    if (std::abs(1200.0 * std::log2(y.first / m.first)) < 45.0)
        return { std::sqrt(y.first * m.first), jmax(y.second, m.second) };
    // They disagree: the stronger one, but less certain.
    return y.second >= m.second ? Estimate(y.first, y.second * 0.72f)
                                : Estimate(m.first, m.second * 0.72f);
}

// Compares octave-related candidates by their harmonics in a windowed
// spectrum, the fundamental counting most. Fewer octave errors on driven kicks.
Estimate harmonicRefine(const float* x, int n, double sampleRate, double seedHz,
                        juce::dsp::FFT& fft, std::vector<float>& work)
{
    if (seedHz <= 0.0 || n < 128)
        return { seedHz, 0.0f };

    const int fftSize = fft.getSize();
    work.assign(static_cast<size_t>(fftSize) * 2, 0.0f);
    for (int i = 0; i < n; ++i)
        work[static_cast<size_t>(i)] = x[i] * static_cast<float>(0.5 - 0.5 * std::cos(kTwoPi * i / (n - 1)));
    fft.performFrequencyOnlyForwardTransform(work.data());

    auto magnitudeAt = [&](double hz)
    {
        const double bin = hz * fftSize / sampleRate;
        if (bin < 1.0 || bin >= fftSize * 0.5 - 1.0)
            return 0.0;
        const auto k = static_cast<size_t>(bin);
        const double frac = bin - static_cast<double>(k);
        return work[k] * (1.0 - frac) + work[k + 1] * frac;
    };
    auto score = [&](double f0)
    {
        double sum = 0.0, weights = 0.0;
        for (int h = 1; h <= 8; ++h)
        {
            const double weight = h == 1 ? 2.5 : 1.0 / std::sqrt(static_cast<double>(h));
            sum += weight * magnitudeAt(f0 * h);
            weights += weight;
        }
        return sum / weights;
    };

    double bestHz = seedHz, bestScore = 0.0, runnerUp = 0.0;
    for (double factor : { 0.5, 2.0 / 3.0, 1.0, 1.5, 2.0 })
    {
        const double candidate = seedHz * factor;
        if (candidate < kMinHz || candidate > kMaxHz)
            continue;
        const double value = score(candidate);
        if (value > bestScore)
        {
            runnerUp = bestScore;
            bestScore = value;
            bestHz = candidate;
        }
        else
        {
            runnerUp = jmax(runnerUp, value);
        }
    }
    return { bestHz, bestScore > 0.0 ? static_cast<float>(jlimit(0.0, 1.0, (bestScore - runnerUp * 0.65) / bestScore))
                                     : 0.0f };
}
}

namespace KickTune
{

double hzToMidi(double hz) noexcept     { return 69.0 + 12.0 * std::log2(hz / 440.0); }
double midiToHz(double midi) noexcept   { return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0); }

std::vector<PitchFrame> analyse(const juce::AudioBuffer<float>& audio, double sampleRate)
{
    std::vector<PitchFrame> frames;
    const int length = audio.getNumSamples(), channels = audio.getNumChannels();
    if (length < 2 || channels < 1 || sampleRate <= 0.0)
        return frames;

    // Averaging groups of samples before the periodicity search keeps the kick
    // band and cuts the cost, which grows with the square of the rate.
    const int decimation = jmax(1, juce::roundToInt(sampleRate / 11025.0));
    const double rate = sampleRate / decimation;
    // 100 ms: enough cycles of a low fundamental.
    const int window = static_cast<int>(rate * 0.1);
    const int hop = jmax(1, static_cast<int>(rate * 0.0058));

    // Half a window of silence either side, so the track covers the whole hit.
    std::vector<float> mono(static_cast<size_t>(length / decimation + 1 + 2 * (window / 2)), 0.0f);
    for (int i = 0; i < length; ++i)
    {
        float s = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
            s += audio.getSample(ch, i);
        mono[static_cast<size_t>(window / 2 + i / decimation)] += s / static_cast<float>(channels * decimation);
    }

    int order = 7;
    while ((1 << order) < window)
        ++order;
    juce::dsp::FFT fft(order);
    std::vector<float> frame(static_cast<size_t>(window)), work;
    std::vector<double> energies;
    double loudest = 0.0;

    for (int start = 0; start + window <= static_cast<int>(mono.size()); start += hop)
    {
        double mean = 0.0, energy = 0.0;
        for (int i = 0; i < window; ++i)
            mean += mono[static_cast<size_t>(start + i)];
        mean /= window;
        // Not windowed here: a taper makes low notes read sharp (by up to a
        // third of a semitone), as only a few cycles fit.
        for (int i = 0; i < window; ++i)
        {
            const double v = mono[static_cast<size_t>(start + i)] - mean;
            frame[static_cast<size_t>(i)] = static_cast<float>(v);
            energy += v * v;
        }
        energy /= window;
        energies.push_back(energy);
        loudest = jmax(loudest, energy);

        PitchFrame f;
        f.time = start / rate;
        if (energy > 1.0e-10)
        {
            const auto [seed, periodic] = combinedPitch(frame.data(), window, rate);
            const auto [hz, harmonic] = harmonicRefine(frame.data(), window, rate, seed, fft, work);
            if (hz >= kMinHz && hz <= kMaxHz)
            {
                f.hz = hz;
                f.confidence = periodic * (0.65f + 0.35f * harmonic);
            }
        }
        frames.push_back(f);
    }

    // The noise left when the hit has faded (50 dB down) has no pitch to show.
    for (size_t i = 0; i < frames.size(); ++i)
        if (energies[i] < loudest * 1.0e-5)
            frames[i].hz = frames[i].confidence = 0.0f;
    return frames;
}

double correctionAt(const std::vector<ControlPoint>& points, double time)
{
    if (points.empty()) return 0.0;
    if (time <= points.front().time) return points.front().cents;
    if (time >= points.back().time) return points.back().cents;
    const auto it = std::lower_bound(points.begin(), points.end(), time,
                                     [](const ControlPoint& p, double t) { return p.time < t; });
    if (it == points.begin()) return it->cents;
    const auto& a = *(it - 1);
    const auto& b = *it;
    const double u = (time - a.time) / jmax(1.0e-9, b.time - a.time);
    // Smoothstep: no corners at the points.
    return juce::jmap(u * u * (3.0 - 2.0 * u), a.cents, b.cents);
}

double medianPitch(const std::vector<PitchFrame>& frames, const std::vector<ControlPoint>& points,
                   double globalCents)
{
    std::vector<double> values;
    for (const auto& f : frames)
        if (f.hz > 0.0 && f.confidence > kReliable)
            values.push_back(f.hz * std::pow(2.0, (correctionAt(points, f.time) + globalCents) / 1200.0));
    if (values.empty())
        return 0.0;
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

int findTransientEnd(const juce::AudioBuffer<float>& audio, double sampleRate)
{
    const int length = audio.getNumSamples(), channels = audio.getNumChannels();
    if (length < 8 || channels < 1 || sampleRate <= 0.0)
        return 0;
    auto samples = [sampleRate](double seconds) { return juce::roundToInt(sampleRate * seconds); };

    // The attack is where the sample-to-sample difference (the high end) is
    // strong, within the first 30 ms.
    const int search = jmin(length - 1, samples(0.030));
    const int window = jmax(4, samples(0.0005));
    std::vector<float> flux(static_cast<size_t>(search), 0.0f), envelope(static_cast<size_t>(search), 0.0f);
    for (int i = 1; i < search; ++i)
    {
        float value = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
            value += std::abs(audio.getSample(ch, i) - audio.getSample(ch, i - 1));
        flux[static_cast<size_t>(i)] = value / static_cast<float>(channels);
    }

    float peak = 0.0f;
    int peakIndex = 1;
    for (int i = 1; i < search; ++i)
    {
        const int first = jmax(1, i - window / 2), last = jmin(search, i + window / 2);
        double sum = 0.0;
        for (int j = first; j < last; ++j)
            sum += static_cast<double>(flux[static_cast<size_t>(j)]) * flux[static_cast<size_t>(j)];
        const auto rms = static_cast<float>(std::sqrt(sum / jmax(1, last - first)));
        envelope[static_cast<size_t>(i)] = rms;
        if (rms > peak)
        {
            peak = rms;
            peakIndex = i;
        }
    }
    if (peak < 1.0e-6f)
        return jmin(length, samples(0.004));

    const float threshold = peak * 0.28f;
    const int maximumEnd = jmin(search - 1, samples(0.025));
    const int minimumEnd = jmin(maximumEnd, samples(0.002));
    for (int i = jmax(peakIndex, minimumEnd); i < maximumEnd; ++i)
    {
        // Below the threshold for 1 ms, so a single dip does not count.
        const int confirm = jmin(maximumEnd, i + jmax(2, samples(0.001)));
        bool stayedBelow = true;
        for (int j = i; j < confirm && stayedBelow; ++j)
            stayedBelow = envelope[static_cast<size_t>(j)] < threshold;
        if (stayedBelow)
            return i;
    }
    return jlimit(minimumEnd, maximumEnd, peakIndex + samples(0.003));
}

juce::AudioBuffer<float> render(const juce::AudioBuffer<float>& audio, double sampleRate,
                                const std::vector<ControlPoint>& points, double globalCents,
                                bool keepTransient, int transientEnd)
{
    const int length = audio.getNumSamples(), channels = audio.getNumChannels();
    if (length < 2 || channels < 1 || sampleRate <= 0.0)
        return {};

    // First the source position of every output sample...
    std::vector<double> positions;
    positions.reserve(static_cast<size_t>(length) * 2);
    const double ramp = jmax(1.0, sampleRate * 0.004);
    for (double position = 0.0; position <= length - 1;)
    {
        positions.push_back(position);
        double cents = globalCents + correctionAt(points, position / sampleRate);
        if (keepTransient)
            cents *= jlimit(0.0, 1.0, (position - transientEnd) / ramp);
        position += std::pow(2.0, jlimit(-kMaxCents, kMaxCents, cents) / 1200.0);
    }

    // ...then windowed-sinc interpolation there. Where the source is read
    // faster the cutoff drops with the speed, and the kernel widens to match,
    // so nothing aliases. At normal speed on whole samples it is a plain copy.
    constexpr double zeroCrossings = 24.0;
    const int outLength = static_cast<int>(positions.size());
    juce::AudioBuffer<float> out(channels, outLength);
    std::vector<double> weights;
    for (int n = 0; n < outLength; ++n)
    {
        const double position = positions[static_cast<size_t>(n)];
        const double next = n + 1 < outLength ? positions[static_cast<size_t>(n + 1)] : position + 1.0;
        const double speed = next - position;
        const double cutoff = speed <= 1.0 ? 1.0 : jmax(0.95, 2.0 - speed) / speed;
        const double radius = zeroCrossings / cutoff;

        const int first = jmax(0, static_cast<int>(std::ceil(position - radius)));
        const int last = jmin(length - 1, static_cast<int>(std::floor(position + radius)));
        weights.clear();
        double weightSum = 0.0;
        // sin(pi * cutoff * distance) stepped by rotation: one sin per sample.
        const double step = kPi * cutoff;
        const double cosStep = std::cos(step), sinStep = std::sin(step);
        const double winStep = kPi / radius;
        const double cosWin = std::cos(winStep), sinWin = std::sin(winStep);
        const double d0 = first - position;
        double s = std::sin(step * d0), c = std::cos(step * d0);
        double ws = std::sin(winStep * d0), wc = std::cos(winStep * d0);
        for (int i = first; i <= last; ++i)
        {
            const double x = step * (i - position);
            const double sinc = std::abs(x) < 1.0e-6 ? 1.0 : s / x;
            const double weight = sinc * (0.5 + 0.5 * wc);
            weights.push_back(weight);
            weightSum += weight;
            const double s2 = s * cosStep + c * sinStep;
            c = c * cosStep - s * sinStep;
            s = s2;
            const double ws2 = ws * cosWin + wc * sinWin;
            wc = wc * cosWin - ws * sinWin;
            ws = ws2;
        }
        const double norm = std::abs(weightSum) > 1.0e-12 ? 1.0 / weightSum : 0.0;
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* source = audio.getReadPointer(ch, first);
            double sum = 0.0;
            for (size_t i = 0; i < weights.size(); ++i)
                sum += weights[i] * source[i];
            out.setSample(ch, n, static_cast<float>(sum * norm));
        }
    }
    return out;
}

}  // namespace KickTune
