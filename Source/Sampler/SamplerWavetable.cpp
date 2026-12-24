/*
  ==============================================================================

    SamplerWavetable.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerWavetable.h"
#include <juce_dsp/juce_dsp.h>

namespace sampler
{

std::shared_ptr<const Wavetable> Wavetable::build(const juce::AudioBuffer<float>& audio, int frameSize, const void* source)
{
    const int length = audio.getNumSamples();
    if (frameSize < kMinFrameSize || length < frameSize || audio.getNumChannels() == 0)
        return nullptr;
    auto table = std::make_shared<Wavetable>();
    table->frameSize = frameSize;
    table->source = source;
    table->numFrames = juce::jmin(kMaxFrames, length / frameSize);

    constexpr int N = kBaseSize;
    for (int k = 0; k < kLevels; ++k)
    {
        table->harmonics[(size_t) k] = k == 0 ? N / 2 - 1 : (N / 2) >> k;
        table->sizes[(size_t) k] = juce::jlimit(64, N, juce::nextPowerOfTwo(4 * table->harmonics[(size_t) k]));
        table->data[(size_t) k].assign((size_t) (table->numFrames * table->sizes[(size_t) k]), 0.0f);
    }

    juce::dsp::FFT forward(11);   // 2048
    std::vector<float> frame((size_t) N), spectrum((size_t) N * 2), level;
    const int channels = audio.getNumChannels();
    for (int f = 0; f < table->numFrames; ++f)
    {
        // The frame, mixed to mono and resampled to 2048 (cubic, wrapping round the cycle)
        auto sourceAt = [&](int i)
        {
            i = ((i % frameSize) + frameSize) % frameSize;
            float s = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
                s += audio.getSample(ch, f * frameSize + i);
            return s / (float) channels;
        };
        for (int i = 0; i < N; ++i)
        {
            const double x = (double) i * frameSize / N;
            const int i1 = (int) x;
            const float t = (float) (x - i1);
            const float y0 = sourceAt(i1 - 1), y1 = sourceAt(i1), y2 = sourceAt(i1 + 1), y3 = sourceAt(i1 + 2);
            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            frame[(size_t) i] = ((c3 * t + c2) * t + c1) * t + y1;
        }
        std::fill(spectrum.begin(), spectrum.end(), 0.0f);
        std::copy(frame.begin(), frame.end(), spectrum.begin());
        forward.performRealOnlyForwardTransform(spectrum.data(), true);   // bins 0..N/2, re/im interleaved

        // Each level: the harmonics it keeps, back to a table of its size (the
        // inverse transform scales by 1/size, the forward did not)
        for (int k = 0; k < kLevels; ++k)
        {
            const int size = table->sizes[(size_t) k], keep = table->harmonics[(size_t) k];
            juce::dsp::FFT inverse(juce::roundToInt(std::log2((double) size)));
            level.assign((size_t) size * 2, 0.0f);
            const float scale = (float) size / (float) N;
            for (int h = 0; h <= juce::jmin(keep, size / 2 - 1); ++h)
            {
                level[(size_t) (2 * h)] = spectrum[(size_t) (2 * h)] * scale;
                level[(size_t) (2 * h + 1)] = spectrum[(size_t) (2 * h + 1)] * scale;
            }
            inverse.performRealOnlyInverseTransform(level.data());
            std::copy(level.begin(), level.begin() + size, table->data[(size_t) k].begin() + (size_t) f * (size_t) size);
        }
    }
    return table;
}

int Wavetable::levelFor(double frequency, double sampleRate) const
{
    const double limit = 0.5 * sampleRate / juce::jmax(1.0, frequency);
    for (int k = 0; k < kLevels; ++k)
        if ((double) harmonics[(size_t) k] <= limit)
            return k;
    return kLevels - 1;
}

float Wavetable::read(int level, double phase, float position) const
{
    const int size = sizes[(size_t) level];
    const auto& d = data[(size_t) level];
    const float framePos = juce::jlimit(0.0f, 1.0f, position) * (float) (numFrames - 1);
    const int f0 = (int) framePos, f1 = juce::jmin(numFrames - 1, f0 + 1);
    const float blend = framePos - (float) f0;
    const double x = (phase - std::floor(phase)) * size;
    const int i1 = (int) x;
    const float t = (float) (x - i1);
    const int mask = size - 1;
    auto at = [&](int frame)
    {
        const float* p = d.data() + (size_t) frame * (size_t) size;
        const float y0 = p[(i1 - 1) & mask], y1 = p[i1 & mask], y2 = p[(i1 + 1) & mask], y3 = p[(i1 + 2) & mask];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    };
    const float a = at(f0);
    return f1 == f0 || blend <= 0.0f ? a : a + (at(f1) - a) * blend;
}

void resampleCycle(const float* in, int inSize, float* out, int outSize)
{
    if (inSize == outSize)
    {
        std::copy(in, in + inSize, out);
        return;
    }
    if (juce::isPowerOfTwo(inSize) && juce::isPowerOfTwo(outSize))
    {
        // Exactly: the spectrum, cut or zero-padded to the new length
        std::vector<float> from((size_t) inSize * 2, 0.0f), to((size_t) outSize * 2, 0.0f);
        std::copy(in, in + inSize, from.begin());
        juce::dsp::FFT(juce::roundToInt(std::log2((double) inSize))).performRealOnlyForwardTransform(from.data(), true);
        const float scale = (float) outSize / (float) inSize;
        for (int h = 0; h < juce::jmin(inSize, outSize) / 2; ++h)
        {
            to[(size_t) (2 * h)] = from[(size_t) (2 * h)] * scale;
            to[(size_t) (2 * h + 1)] = from[(size_t) (2 * h + 1)] * scale;
        }
        juce::dsp::FFT(juce::roundToInt(std::log2((double) outSize))).performRealOnlyInverseTransform(to.data());
        std::copy(to.begin(), to.begin() + outSize, out);
        return;
    }
    // Any other length: cubic, wrapping round the cycle
    auto at = [&](int i) { return in[((i % inSize) + inSize) % inSize]; };
    for (int i = 0; i < outSize; ++i)
    {
        const double x = (double) i * inSize / outSize;
        const int i1 = (int) x;
        const float t = (float) (x - i1);
        const float y0 = at(i1 - 1), y1 = at(i1), y2 = at(i1 + 1), y3 = at(i1 + 2);
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        out[i] = ((c3 * t + c2) * t + c1) * t + y1;
    }
}

int wavetableFrameSizeOf(const juce::File& file)
{
    juce::FileInputStream in(file);
    if (! in.openedOk())
        return 0;
    char riff[4], wave[4];
    if (in.read(riff, 4) != 4 || std::memcmp(riff, "RIFF", 4) != 0)
        return 0;
    in.readInt();
    if (in.read(wave, 4) != 4 || std::memcmp(wave, "WAVE", 4) != 0)
        return 0;
    while (! in.isExhausted())
    {
        char id[4];
        if (in.read(id, 4) != 4)
            break;
        const auto size = (juce::int64) (juce::uint32) in.readInt();
        const auto next = in.getPosition() + size + (size & 1);
        if (std::memcmp(id, "clm ", 4) == 0 && size > 3 && size < 4096)
        {
            juce::MemoryBlock text;
            in.readIntoMemoryBlock(text, (int) size);
            const auto s = text.toString();
            if (s.startsWith("<!>"))
            {
                const int frame = s.substring(3).getIntValue();
                if (frame >= 16 && frame <= 65536)
                    return frame;
            }
        }
        else if (std::memcmp(id, "srge", 4) == 0 && size >= 8)
        {
            in.readInt();   // version
            const int frame = in.readInt();
            if (frame >= 16 && frame <= 65536)
                return frame;
        }
        if (! in.setPosition(next))
            break;
    }
    return 0;
}

} // namespace sampler
