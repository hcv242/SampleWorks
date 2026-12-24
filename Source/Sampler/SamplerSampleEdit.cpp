/*
  ==============================================================================

    SamplerSampleEdit.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerSampleEdit.h"
#include "../DSP/RepitchEngine.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace sampler::sampleedit
{

using juce::int64;
using Buffer = juce::AudioBuffer<float>;

namespace
{
    // The history a zone keeps: this many edits, and no more than this much audio
    constexpr size_t kMaxHistory = 32;
    constexpr int64 kMaxHistoryBytes = 512LL * 1024 * 1024;

    Range within(const Zone& zone, Range range) { return range.getIntersectionWith({ 0, (int64) zone.numFrames() }); }

    int joinFrames(const Zone& zone)
    {
        return zone.wavetableFrame > 0 ? 0 : juce::roundToInt(kJoinMs / 1000.0 * zone.sample->sampleRate);
    }

    /** The buffer with this many channels (mono spread to both sides). */
    Buffer withChannels(const Buffer& in, int channels)
    {
        Buffer out(channels, in.getNumSamples());
        for (int ch = 0; ch < channels; ++ch)
            out.copyFrom(ch, 0, in, juce::jmin(ch, in.getNumChannels() - 1), 0, in.getNumSamples());
        return out;
    }

    /** The clip's audio at the zone's sample rate. */
    Buffer atRateOf(const Zone& zone, const SampleClip& clip)
    {
        const double from = clip.sampleRate, to = zone.sample->sampleRate;
        if (std::abs(from - to) < 0.01)
            return clip.audio;
        return RepitchEngine::apply(clip.audio, 12.0 * std::log2(from / to));
    }

    /** Where the zone's points go when [range) is replaced by this many frames. */
    LoopEdit::State mapped(LoopEdit::State s, Range range, int64 inserted)
    {
        const int64 total = s.totalSamples, newTotal = total - range.getLength() + inserted;
        const int64 shift = inserted - range.getLength(), last = range.getStart() + inserted;
        // A start marks the frame after it, an end the one before: an insertion
        // exactly there goes before a start and after an end
        auto start = [&](int64 p) { return p >= range.getEnd() ? p + shift : juce::jmin(p, last); };
        auto end = [&](int64 p) { return p <= range.getStart() ? p : p >= range.getEnd() ? p + shift : juce::jmin(p, last); };

        s.totalSamples = newTotal;
        s.sampleStart = s.sampleStart == 0 ? 0 : start(s.sampleStart);
        s.sampleEnd = s.sampleEnd == total ? newTotal : end(s.sampleEnd);
        if (s.sampleEnd <= s.sampleStart)
        {
            s.sampleStart = 0;
            s.sampleEnd = newTotal;
        }
        s.loopStart = start(s.loopStart);
        s.loopEnd = end(s.loopEnd);
        if (s.loopLength() < LoopEdit::kMinLoopLength)
        {
            // The loop went with the audio: off, its points where a sample without one has them
            const auto fresh = LoopEdit::makeInitial(newTotal, false, 0, 0, false, 0, 0);
            s.loopOn = false;
            s.loopStart = fresh.loopStart;
            s.loopEnd = fresh.loopEnd;
        }
        LoopEdit::normalise(s);
        return s;
    }

    /** Gives the zone the edited audio, what it had going to its undo history. */
    void commit(Zone& zone, const juce::String& action, Buffer&& audio, const LoopEdit::State& loop, const LoopEdit::State& original)
    {
        zone.undo.push_back({ action, zone.sample, zone.loop, zone.original });
        zone.redo.clear();
        int64 bytes = 0;
        for (size_t i = zone.undo.size(); i-- > 0;)
        {
            const auto& a = zone.undo[i].sample->audio;
            bytes += (int64) a.getNumChannels() * a.getNumSamples() * (int64) sizeof(float);
            if (i + 1 < zone.undo.size() && (bytes > kMaxHistoryBytes || zone.undo.size() - i > kMaxHistory))
            {
                zone.undo.erase(zone.undo.begin(), zone.undo.begin() + (std::ptrdiff_t) i + 1);
                break;
            }
        }

        auto sample = std::make_shared<SampleData>();
        sample->name = zone.sample->name;
        sample->sampleRate = zone.sample->sampleRate;
        sample->bitsPerSample = juce::jmax(24, zone.sample->bitsPerSample);   // fades and mixes need more than 16
        sample->audio = std::move(audio);
        zone.sample = std::move(sample);
        zone.loop = loop;
        zone.original = original;
        zone.prepare();
    }

    /** Replaces the range by the audio given (at the sample's rate; empty: only
        removes), blending the joins. Returns where the new audio is. */
    Range splice(Zone& zone, Range range, const Buffer& insert, const juce::String& action)
    {
        const auto& in = zone.sample->audio;
        const int64 total = in.getNumSamples(), added = insert.getNumSamples();
        const int64 newTotal = total - range.getLength() + added;
        if (newTotal < LoopEdit::kMinLoopLength || newTotal > std::numeric_limits<int>::max() / 2)
            return {};
        const int from = (int) range.getStart(), to = (int) range.getEnd(), length = (int) added, tail = (int) total - to;
        const int channels = juce::jmax(in.getNumChannels(), insert.getNumChannels());
        const int join = joinFrames(zone);

        Buffer out(channels, (int) newTotal);
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* old = in.getReadPointer(juce::jmin(ch, in.getNumChannels() - 1));
            float* d = out.getWritePointer(ch);
            std::copy(old, old + from, d);
            std::copy(old + to, old + total, d + from + length);
            // Fades one side into the other over n frames: w rises from 0 to 1
            auto blend = [](float* dest, const float* a, const float* b, int n)
            {
                for (int i = 0; i < n; ++i)
                {
                    const float w = (float) (i + 1) / (float) (n + 1);
                    dest[i] = a[i] * (1.0f - w) + b[i] * w;
                }
            };
            if (length > 0)
            {
                const float* clip = insert.getReadPointer(juce::jmin(ch, insert.getNumChannels() - 1));
                std::copy(clip, clip + length, d + from);
                // In: from what used to follow; out: into what used to come before
                if (from > 0)
                {
                    const int n = juce::jmin(join, length / 2, (int) total - from);
                    blend(d + from, old + from, clip, n);
                }
                if (tail > 0)
                {
                    const int n = juce::jmin(join, length / 2, to);
                    blend(d + from + length - n, clip + length - n, old + to - n, n);
                }
            }
            else if (from > 0 && tail > 0)
            {
                const int n = juce::jmin(join, from);
                blend(d + from - n, old + from - n, old + to - n, n);
            }
        }
        commit(zone, action, std::move(out), mapped(zone.loop, range, added), mapped(zone.original, range, added));
        return { range.getStart(), range.getStart() + added };
    }

    /** Changes the range in place: the edit gets a copy of its audio. */
    Range process(Zone& zone, Range range, const juce::String& action, const std::function<void(Buffer&)>& change)
    {
        range = within(zone, range);
        if (range.isEmpty())
            return {};
        auto part = copy(zone, range).audio;
        change(part);
        return splice(zone, range, part, action);
    }

    Cycles within(const Zone& zone, Cycles cycles)
    {
        return cycles.getIntersectionWith({ 0, zone.isWavetable() ? zone.wavetable->numFrames : 0 });
    }

    /** The clip as frames of the zone's size (each cycle whole, whatever the sample rates). */
    Buffer asCycles(const Zone& zone, const SampleClip& clip)
    {
        const int size = zone.wavetableFrame, count = cyclesIn(zone, clip);
        const int from = clip.cycle > 0 ? clip.cycle : juce::jmin(size, clip.audio.getNumSamples());
        Buffer out(clip.audio.getNumChannels(), count * size);
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            for (int c = 0; c < count; ++c)
                resampleCycle(clip.audio.getReadPointer(ch, c * from), from, out.getWritePointer(ch, c * size), size);
        return out;
    }

    /** Changes the frames in place, keeping their number: the edit gets a copy of their audio. */
    Cycles processCycles(Zone& zone, Cycles cycles, const juce::String& action, const std::function<void(Buffer&)>& change)
    {
        cycles = within(zone, cycles);
        return process(zone, samplesOf(zone, cycles), action, change).isEmpty() ? Cycles() : cycles;
    }

    /** ...one frame of one channel at a time. */
    Cycles processEach(Zone& zone, Cycles cycles, const juce::String& action, const std::function<void(float*, int)>& change)
    {
        return processCycles(zone, cycles, action, [&, size = zone.wavetableFrame](Buffer& b)
        {
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                for (int at = 0; at < b.getNumSamples(); at += size)
                    change(b.getWritePointer(ch, at), size);
        });
    }

    void step(Zone& zone, std::vector<SampleState>& from, std::vector<SampleState>& to)
    {
        if (from.empty())
            return;
        auto state = std::move(from.back());
        from.pop_back();
        to.push_back({ state.action, zone.sample, zone.loop, zone.original });
        zone.sample = state.sample;
        zone.loop = state.loop;
        zone.original = state.original;
        zone.prepare();
    }
}

SampleClip copy(const Zone& zone, Range range)
{
    SampleClip clip;
    range = within(zone, range);
    if (zone.sample == nullptr || range.isEmpty())
        return clip;
    const auto& in = zone.sample->audio;
    clip.sampleRate = zone.sample->sampleRate;
    clip.audio.setSize(in.getNumChannels(), (int) range.getLength());
    for (int ch = 0; ch < in.getNumChannels(); ++ch)
        clip.audio.copyFrom(ch, 0, in, ch, (int) range.getStart(), (int) range.getLength());
    return clip;
}

bool canRemove(const Zone& zone, Range range)
{
    range = within(zone, range);
    return ! range.isEmpty() && zone.numFrames() - range.getLength() >= LoopEdit::kMinLoopLength;
}

void remove(Zone& zone, Range range, const juce::String& action)
{
    if (canRemove(zone, range))
        splice(zone, within(zone, range), {}, action);
}

Range paste(Zone& zone, Range range, const SampleClip& clip, const juce::String& action)
{
    if (clip.isEmpty())
        return {};
    const int64 total = zone.numFrames();
    return splice(zone, { juce::jlimit<int64>(0, total, range.getStart()), juce::jlimit<int64>(0, total, range.getEnd()) },
                  atRateOf(zone, clip), action);
}

Range merge(Zone& zone, int64 at, const SampleClip& clip)
{
    if (clip.isEmpty())
        return {};
    const auto added = atRateOf(zone, clip);
    const auto& in = zone.sample->audio;
    const int64 total = in.getNumSamples();
    at = juce::jlimit<int64>(0, total, at);
    const int64 end = at + added.getNumSamples(), newTotal = juce::jmax(total, end);
    if (newTotal > std::numeric_limits<int>::max() / 2)
        return {};
    const int channels = juce::jmax(in.getNumChannels(), added.getNumChannels());
    auto out = withChannels(in, channels);
    out.setSize(channels, (int) newTotal, true, true);
    // The clip eased in and out, so its edges do not click
    const int length = added.getNumSamples(), join = juce::jmin(joinFrames(zone), length / 2);
    for (int ch = 0; ch < channels; ++ch)
    {
        const float* clipData = added.getReadPointer(juce::jmin(ch, added.getNumChannels() - 1));
        float* d = out.getWritePointer(ch, (int) at);
        for (int i = 0; i < length; ++i)
        {
            const int edge = juce::jmin(i, length - 1 - i);
            d[i] += clipData[i] * (edge < join ? (float) (edge + 1) / (float) (join + 1) : 1.0f);
        }
    }
    const Range atEnd { total, total };
    commit(zone, "Merge", std::move(out), mapped(zone.loop, atEnd, newTotal - total), mapped(zone.original, atEnd, newTotal - total));
    return { at, end };
}

Range crop(Zone& zone, Range range)
{
    range = within(zone, range);
    if (range.getLength() < LoopEdit::kMinLoopLength)
        return {};
    auto cropped = [&](const LoopEdit::State& s)
    {
        return mapped(mapped(s, { range.getEnd(), s.totalSamples }, 0), { 0, range.getStart() }, 0);
    };
    commit(zone, "Crop", copy(zone, range).audio, cropped(zone.loop), cropped(zone.original));
    return { 0, range.getLength() };
}

Range silence(Zone& zone, Range range)
{
    return process(zone, range, "Silence", [](Buffer& b) { b.clear(); });
}

Range fadeIn(Zone& zone, Range range)
{
    return process(zone, range, "Fade In", [](Buffer& b) { b.applyGainRamp(0, b.getNumSamples(), 0.0f, 1.0f); });
}

Range fadeOut(Zone& zone, Range range)
{
    return process(zone, range, "Fade Out", [](Buffer& b) { b.applyGainRamp(0, b.getNumSamples(), 1.0f, 0.0f); });
}

Range reverse(Zone& zone, Range range)
{
    return process(zone, range, "Reverse", [](Buffer& b) { b.reverse(0, b.getNumSamples()); });
}

Range normalize(Zone& zone, Range range)
{
    return process(zone, range, "Normalize", [](Buffer& b)
    {
        const float peak = b.getMagnitude(0, b.getNumSamples());
        if (peak > 0.0f)
            b.applyGain(1.0f / peak);
    });
}

Range samplesOf(const Zone& zone, Cycles cycles)
{
    return { (int64) cycles.getStart() * zone.wavetableFrame, (int64) cycles.getEnd() * zone.wavetableFrame };
}

SampleClip copyCycles(const Zone& zone, Cycles cycles)
{
    auto clip = copy(zone, samplesOf(zone, within(zone, cycles)));
    clip.cycle = zone.wavetableFrame;
    return clip;
}

int cyclesIn(const Zone& zone, const SampleClip& clip)
{
    if (clip.isEmpty() || zone.wavetableFrame <= 0)
        return 0;
    return juce::jmax(1, clip.audio.getNumSamples() / (clip.cycle > 0 ? clip.cycle : zone.wavetableFrame));
}

bool canRemoveCycles(const Zone& zone, Cycles cycles)
{
    cycles = within(zone, cycles);
    return ! cycles.isEmpty() && cycles.getLength() < zone.wavetable->numFrames;
}

void removeCycles(Zone& zone, Cycles cycles, const juce::String& action)
{
    if (canRemoveCycles(zone, cycles))
        remove(zone, samplesOf(zone, within(zone, cycles)), action);
}

Cycles pasteCycles(Zone& zone, Cycles cycles, const SampleClip& clip, const juce::String& action)
{
    if (! zone.isWavetable())
        return {};
    const int count = zone.wavetable->numFrames, added = cyclesIn(zone, clip);
    cycles = { juce::jlimit(0, count, cycles.getStart()), juce::jlimit(0, count, cycles.getEnd()) };
    if (added == 0 || count - cycles.getLength() + added > Wavetable::kMaxFrames)
        return {};
    splice(zone, samplesOf(zone, cycles), asCycles(zone, clip), action);
    return Cycles::withStartAndLength(cycles.getStart(), added);
}

Cycles mergeCycles(Zone& zone, Cycles cycles, const SampleClip& clip)
{
    cycles = within(zone, cycles);
    const int added = cyclesIn(zone, clip), size = zone.wavetableFrame;
    if (added == 0 || cycles.isEmpty())
        return {};
    // One frame goes into every one selected; several go into as many, selected or not
    if (added > 1)
        cycles = within(zone, Cycles::withStartAndLength(cycles.getStart(), added));
    const auto mix = asCycles(zone, clip);
    const auto samples = samplesOf(zone, cycles);
    auto part = withChannels(copy(zone, samples).audio, juce::jmax(mix.getNumChannels(), zone.sample->audio.getNumChannels()));
    for (int c = 0; c < cycles.getLength(); ++c)
    {
        for (int ch = 0; ch < part.getNumChannels(); ++ch)
            part.addFrom(ch, c * size, mix, juce::jmin(ch, mix.getNumChannels() - 1), (added > 1 ? c : 0) * size, size);
        const float peak = part.getMagnitude(c * size, size);
        if (peak > 1.0f)
            part.applyGain(c * size, size, 1.0f / peak);
    }
    splice(zone, samples, part, "Merge");
    return cycles;
}

Cycles cropCycles(Zone& zone, Cycles cycles)
{
    cycles = within(zone, cycles);
    return crop(zone, samplesOf(zone, cycles)).isEmpty() ? Cycles() : Cycles(0, cycles.getLength());
}

Cycles moveCycles(Zone& zone, Cycles cycles, int direction)
{
    cycles = within(zone, cycles);
    const auto to = cycles + direction;
    if (cycles.isEmpty() || direction == 0 || within(zone, to) != to)
        return {};
    // The frames passed over go to the other side
    const int size = zone.wavetableFrame, length = cycles.getLength() * size;
    processCycles(zone, cycles.getUnionWith(to), "Move", [&](Buffer& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            float* d = b.getWritePointer(ch);
            std::rotate(d, direction > 0 ? d + length : d + b.getNumSamples() - length, d + b.getNumSamples());
        }
    });
    return to;
}

Cycles flipCycles(Zone& zone, Cycles cycles)
{
    return processCycles(zone, cycles, "Reverse Order", [size = zone.wavetableFrame](Buffer& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int from = 0, to = b.getNumSamples() - size; from < to; from += size, to -= size)
                std::swap_ranges(b.getWritePointer(ch, from), b.getWritePointer(ch, from) + size, b.getWritePointer(ch, to));
    });
}

Cycles morphCycles(Zone& zone, Cycles cycles)
{
    cycles = within(zone, cycles);
    if (cycles.getLength() < 3)
        return {};
    return processCycles(zone, cycles, "Morph", [size = zone.wavetableFrame, last = cycles.getLength() - 1](Buffer& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int c = 1; c < last; ++c)
            {
                const float w = (float) c / (float) last;
                b.copyFrom(ch, c * size, b, ch, 0, size);
                b.applyGain(ch, c * size, size, 1.0f - w);
                b.addFrom(ch, c * size, b, ch, last * size, size, w);
            }
    });
}

Cycles silenceCycles(Zone& zone, Cycles cycles)
{
    return processCycles(zone, cycles, "Silence", [](Buffer& b) { b.clear(); });
}

Cycles reverseCycles(Zone& zone, Cycles cycles)
{
    return processEach(zone, cycles, "Reverse", [](float* d, int n) { std::reverse(d, d + n); });
}

Cycles invertCycles(Zone& zone, Cycles cycles)
{
    return processCycles(zone, cycles, "Invert", [](Buffer& b) { b.applyGain(-1.0f); });
}

Cycles normalizeCycles(Zone& zone, Cycles cycles)
{
    return processCycles(zone, cycles, "Normalize", [size = zone.wavetableFrame](Buffer& b)
    {
        for (int at = 0; at < b.getNumSamples(); at += size)
            if (const float peak = b.getMagnitude(at, size); peak > 0.0f)
                b.applyGain(at, size, 1.0f / peak);
    });
}

Cycles smoothCycles(Zone& zone, Cycles cycles)
{
    return processEach(zone, cycles, "Smooth Ends", [](float* d, int n)
    {
        // Where the cycle's two ends each lead (a straight line on from the last two
        // samples) should be the same place: half the step is taken off at each end
        const float after = 2.0f * d[n - 1] - d[n - 2], step = after - d[0];
        float mean = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            d[i] -= step * ((float) i / (float) n - 0.5f);
            mean += d[i] / (float) n;
        }
        for (int i = 0; i < n; ++i)
            d[i] -= mean;
    });
}

void undo(Zone& zone) { step(zone, zone.undo, zone.redo); }
void redo(Zone& zone) { step(zone, zone.redo, zone.undo); }

} // namespace sampler::sampleedit
