/*
  ==============================================================================

    PercussionPitch.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    See PercussionPitch.h.

  ==============================================================================
*/

#include "PercussionPitch.h"
#include "RepitchEngine.h"

#include <algorithm>
#include <cmath>

namespace
{
    // The audio is analysed at about this rate: enough for kMaxHz, and it
    // leaves out most of the click and hiss.
    constexpr double kAnalysisRate = 11025.0;
    // Long enough for two periods of the lowest note.
    constexpr double kWindowSeconds = 0.085;
    constexpr double kHopSeconds = 0.005;
    // A frame counts as pitched from this correlation up (1 = perfectly periodic).
    constexpr double kMinClarity = 0.6;
    // Frames this far below the loudest are the tail's noise floor.
    constexpr double kGateDb = -45.0;
    // Frames within this distance count as "the same pitch".
    constexpr double kSameSemitones = 0.35;

    struct Frame
    {
        double seconds, note, clarity, level;
    };

    // The loudest channel, resampled to about kAnalysisRate, without DC.
    std::vector<float> prepare(const juce::AudioBuffer<float>& audio, double sampleRate,
                               int start, double& rate)
    {
        const int length = std::min(audio.getNumSamples() - start,
                                    static_cast<int>(PercussionPitch::kMaxSeconds * sampleRate));
        int loudest = 0;
        float loudestRms = -1.0f;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        {
            const float rms = audio.getRMSLevel(ch, start, length);
            if (rms > loudestRms)
            {
                loudestRms = rms;
                loudest = ch;
            }
        }

        juce::AudioBuffer<float> mono(1, length);
        mono.copyFrom(0, 0, audio, loudest, start, length);

        rate = sampleRate;
        if (sampleRate > kAnalysisRate * 1.01)
        {
            const double semitones = std::min(RepitchEngine::kMaxSemitones,
                                              12.0 * std::log2(sampleRate / kAnalysisRate));
            mono = RepitchEngine::apply(mono, semitones);
            rate = sampleRate / RepitchEngine::speedRatio(semitones);
        }

        std::vector<float> x(static_cast<size_t>(mono.getNumSamples()));
        // One-pole high-pass at 10 Hz.
        const double k = std::exp(-juce::MathConstants<double>::twoPi * 10.0 / rate);
        double last = mono.getSample(0, 0), y = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double in = mono.getSample(0, static_cast<int>(i));
            y = k * (y + in - last);
            last = in;
            x[i] = static_cast<float>(y);
        }
        return x;
    }

    // Normalised correlation of x[0..n-lag) with x[lag..n), and the energy of
    // each side.
    double correlation(const float* x, int n, int lag, double& energyA, double& energyB)
    {
        double r = 0.0;
        energyA = energyB = 0.0;
        for (int i = 0; i + lag < n; ++i)
        {
            const double a = x[i], b = x[i + lag];
            r += a * b;
            energyA += a * a;
            energyB += b * b;
        }
        const double energy = std::sqrt(energyA * energyB);
        return energy > 1.0e-12 ? r / energy : 0.0;
    }

    // The period at x, in samples (0 = none): the first correlation peak that
    // is nearly as good as the best one (McLeod's rule, which avoids answering
    // an octave too low). Normalising by the geometric mean of both energies
    // keeps a fast decay from lowering or shifting the peak.
    double findPeriod(const float* x, int n, double rate, std::vector<double>& nsdf, double& clarity)
    {
        const int minLag = std::max(2, static_cast<int>(rate / PercussionPitch::kMaxHz));
        const int maxLag = std::min(n / 2, static_cast<int>(std::ceil(rate / PercussionPitch::kMinHz)));
        clarity = 0.0;
        if (maxLag < minLag + 2)
            return 0.0;

        nsdf.assign(static_cast<size_t>(maxLag) + 2, 0.0);
        double ea = 0.0, eb = 0.0;
        for (int lag = 1; lag <= maxLag + 1; ++lag)
            nsdf[static_cast<size_t>(lag)] = correlation(x, n, lag, ea, eb);

        // Peaks only count after the correlation first went negative.
        int from = 1;
        while (from <= maxLag && nsdf[static_cast<size_t>(from)] > 0.0)
            ++from;
        from = std::max(from, minLag);

        auto isPeak = [&](int lag)
        {
            const auto l = static_cast<size_t>(lag);
            return nsdf[l] > 0.0 && nsdf[l] >= nsdf[l - 1] && nsdf[l] > nsdf[l + 1];
        };
        // The height between the samples: a short period's true peak can fall
        // well above the nearest whole lag, and would lose to its own octave.
        auto height = [&](int lag)
        {
            const auto l = static_cast<size_t>(lag);
            const double a = nsdf[l - 1], b = nsdf[l], c = nsdf[l + 1];
            const double curve = a - 2.0 * b + c;
            return std::min(1.0, curve < 0.0 ? b - (a - c) * (a - c) / (8.0 * curve) : b);
        };
        double best = 0.0;
        for (int lag = from; lag <= maxLag; ++lag)
            if (isPeak(lag))
                best = std::max(best, height(lag));
        if (best <= 0.0)
            return 0.0;

        auto refine = [&](int lag)
        {
            const auto l = static_cast<size_t>(lag);
            const double a = nsdf[l - 1], b = nsdf[l], c = nsdf[l + 1];
            const double curve = a - 2.0 * b + c;
            return curve < 0.0 ? lag + 0.5 * (a - c) / curve : static_cast<double>(lag);
        };

        for (int lag = from; lag <= maxLag; ++lag)
        {
            if (! isPeak(lag) || height(lag) < 0.9 * best)
                continue;
            clarity = height(lag);
            double period = refine(lag);

            // A short period is only a few samples long: measure it over
            // several periods instead, for as long as they stay in step.
            for (int k = 2; k * period + 1.0 < maxLag; ++k)
            {
                const int around = static_cast<int>(std::lround(k * period));
                int peak = 0;
                for (int l = around - 1; l <= around + 1; ++l)
                    if (l > from && l <= maxLag && isPeak(l))
                        peak = l;
                if (peak == 0 || height(peak) < 0.9 * clarity)
                    break;
                period = refine(peak) / k;
            }
            return period;
        }
        return 0.0;
    }
}

namespace PercussionPitch
{

double hzToNote(double hz) noexcept
{
    return hz > 0.0 ? 69.0 + 12.0 * std::log2(hz / 440.0) : 0.0;
}

double noteToHz(double note) noexcept
{
    return 440.0 * std::pow(2.0, (note - 69.0) / 12.0);
}

Result detect(const juce::AudioBuffer<float>& audio, double sampleRate)
{
    Result result;
    const int numSamples = audio.getNumSamples();
    if (numSamples <= 0 || audio.getNumChannels() <= 0 || sampleRate <= 0.0)
        return result;

    // The onset: the first sample within 40 dB of the peak.
    const float peak = audio.getMagnitude(0, numSamples);
    if (peak < 1.0e-5f)
        return result;
    int start = numSamples;
    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
    {
        const float* x = audio.getReadPointer(ch);
        for (int i = 0; i < start; ++i)
            if (std::abs(x[i]) >= peak * 0.01f)
                start = i;
    }

    double rate = sampleRate;
    const auto x = prepare(audio, sampleRate, start, rate);
    const int total = static_cast<int>(x.size());
    const int window = std::min(total, static_cast<int>(kWindowSeconds * rate));
    const int hop = std::max(1, static_cast<int>(kHopSeconds * rate));

    std::vector<Frame> frames;
    std::vector<double> nsdf;
    double loudest = 0.0;
    for (int at = 0; at + window <= total; at += hop)
    {
        double energy = 0.0;
        for (int i = 0; i < window; ++i)
            energy += static_cast<double>(x[static_cast<size_t>(at + i)]) * x[static_cast<size_t>(at + i)];
        const double level = std::sqrt(energy / window);
        loudest = std::max(loudest, level);
        if (level < loudest * juce::Decibels::decibelsToGain(kGateDb))
            continue;

        double clarity = 0.0;
        const double period = findPeriod(x.data() + at, window, rate, nsdf, clarity);
        if (period <= 0.0 || clarity < kMinClarity)
            continue;
        const double seconds = (start / sampleRate) + (at + 0.25 * window) / rate;
        frames.push_back({ seconds, hzToNote(rate / period), clarity, level });
    }
    frames.erase(std::remove_if(frames.begin(), frames.end(), [&](const Frame& f)
                     { return f.level < loudest * juce::Decibels::decibelsToGain(kGateDb); }),
                 frames.end());
    if (frames.empty())
        return result;

    // The note where the hit spends the most (audible) time. Amplitude is
    // compressed, so a loud but short pitch drop does not outweigh the body.
    auto weight = [&](const Frame& f) { return std::sqrt(f.level / loudest) * f.clarity * f.clarity; };
    double totalWeight = 0.0, bestWeight = 0.0, settled = frames.front().note;
    for (const auto& candidate : frames)
    {
        totalWeight += weight(candidate);
        double sum = 0.0;
        for (const auto& f : frames)
        {
            const double d = (f.note - candidate.note) / kSameSemitones;
            if (std::abs(d) < 1.0)
                sum += weight(f) * (1.0 - d * d);
        }
        if (sum > bestWeight)
        {
            bestWeight = sum;
            settled = candidate.note;
        }
    }

    double noteSum = 0.0, weightSum = 0.0, claritySum = 0.0;
    for (const auto& f : frames)
    {
        if (std::abs(f.note - settled) <= kSameSemitones)
        {
            const double w = weight(f);
            noteSum += w * f.note;
            claritySum += w * f.clarity;
            weightSum += w;
        }
        result.track.push_back({ f.seconds, noteToHz(f.note), static_cast<float>(f.level / loudest) });
    }

    result.hz = noteToHz(noteSum / weightSum);
    result.clear = claritySum / weightSum > 0.85 && weightSum > 0.4 * totalWeight;
    return result;
}

}  // namespace PercussionPitch
