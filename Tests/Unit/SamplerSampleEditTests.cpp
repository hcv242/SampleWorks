/*
  ==============================================================================

    SamplerSampleEditTests.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    Edits to a zone's sample: the audio they make, where the start, end and
    loop go, undo and redo, and that the original sample is never changed.

  ==============================================================================
*/

#include <juce_core/juce_core.h>
#include "Sampler/SamplerSampleEdit.h"
#include <cmath>

class SamplerSampleEditTests : public juce::UnitTest
{
public:
    SamplerSampleEditTests() : juce::UnitTest("SamplerSampleEdit", "DSP") {}

    void runTest() override
    {
        testRemove();
        testRemoveLoop();
        testPaste();
        testPasteOver();
        testPasteConverts();
        testMerge();
        testCrop();
        testProcesses();
        testJoins();
        testUndoRedo();
        testHistoryLimit();
        testState();
        testCyclesRemoveAndPaste();
        testCyclesFromElsewhere();
        testCyclesLimits();
        testCyclesMerge();
        testCyclesOrder();
        testCyclesProcesses();
    }

private:
    using Range = sampler::sampleedit::Range;
    using int64 = juce::int64;

    /** A ramp (each frame its own value), 10000 frames; start 1000, end 9000, loop 4000-6000. */
    static sampler::Zone makeZone(int channels = 1, double rate = 44100.0)
    {
        auto data = std::make_shared<sampler::SampleData>();
        data->name = "ramp";
        data->sampleRate = rate;
        data->bitsPerSample = 16;
        data->audio.setSize(channels, 10000);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < 10000; ++i)
                data->audio.setSample(ch, i, value(i));
        sampler::Zone z;
        z.sample = data;
        z.loop = LoopEdit::makeInitial(10000, true, 4000, 6000, false, 0, 0);
        LoopEdit::setSampleStart(z.loop, 1000);
        LoopEdit::setSampleEnd(z.loop, 9000);
        z.prepare();
        return z;
    }

    static float value(int frame) { return (float) frame / 20000.0f; }

    static sampler::SampleClip makeClip(int frames, float level, int channels = 1, double rate = 44100.0)
    {
        sampler::SampleClip c;
        c.sampleRate = rate;
        c.audio.setSize(channels, frames);
        for (int ch = 0; ch < channels; ++ch)
            juce::FloatVectorOperations::fill(c.audio.getWritePointer(ch), level, frames);
        return c;
    }

    void expectFrame(const sampler::Zone& z, int frame, float expected, int ch = 0)
    {
        expectWithinAbsoluteError(z.sample->audio.getSample(ch, frame), expected, 1.0e-5f);
    }

    void expectLoop(const LoopEdit::State& s, int64 start, int64 end, int64 loopStart, int64 loopEnd)
    {
        expect(s.loopOn);
        expectEquals(s.sampleStart, start);
        expectEquals(s.sampleEnd, end);
        expectEquals(s.loopStart, loopStart);
        expectEquals(s.loopEnd, loopEnd);
    }

    static constexpr int kCycle = 256;

    /** A wavetable: frame c is a sine at level (c + 1) / 10. */
    static sampler::Zone makeWavetable(int cycles, int size = kCycle, double rate = 44100.0)
    {
        auto data = std::make_shared<sampler::SampleData>();
        data->name = "table";
        data->sampleRate = rate;
        data->audio.setSize(1, cycles * size);
        for (int i = 0; i < cycles * size; ++i)
            data->audio.setSample(0, i, (float) (i / size + 1) * 0.1f * sine(i % size, size));
        sampler::Zone z;
        z.sample = data;
        z.wavetableFrame = size;
        z.prepare();
        return z;
    }

    static float sine(int i, int size) { return (float) std::sin(juce::MathConstants<double>::twoPi * i / size); }

    /** The frames' levels, in tenths: "1 2 3" as made. */
    static juce::String levels(const sampler::Zone& z)
    {
        juce::StringArray s;
        const int size = z.wavetableFrame;
        for (int c = 0; c < z.wavetable->numFrames; ++c)
            s.add(juce::String(juce::roundToInt(z.sample->audio.getSample(0, c * size + size / 4) * 10.0f)));
        return s.joinIntoString(" ");
    }

    void testCyclesRemoveAndPaste()
    {
        namespace edit = sampler::sampleedit;
        using Cycles = edit::Cycles;
        beginTest("Wavetable: delete, paste before, after and over, crop, undo");
        auto z = makeWavetable(5);
        const auto before = z.sample;
        const auto clip = edit::copyCycles(z, { 1, 3 });
        expectEquals(clip.cycle, kCycle);
        edit::removeCycles(z, { 1, 3 }, "Delete");
        expectEquals(levels(z), juce::String("1 4 5"));
        expectEquals(z.wavetable->numFrames, 3);
        expect(edit::pasteCycles(z, { 0, 0 }, clip, "Paste") == Cycles(0, 2));
        expectEquals(levels(z), juce::String("2 3 1 4 5"));
        expect(edit::pasteCycles(z, { 5, 5 }, clip, "Paste") == Cycles(5, 7));
        expectEquals(levels(z), juce::String("2 3 1 4 5 2 3"));
        expect(edit::pasteCycles(z, { 1, 5 }, clip, "Paste") == Cycles(1, 3));
        expectEquals(levels(z), juce::String("2 2 3 2 3"));
        for (int i = 0; i < 4; ++i)
            edit::undo(z);
        expect(z.sample == before);
        expectEquals(levels(z), juce::String("1 2 3 4 5"));   // the original, never changed
        expect(edit::cropCycles(z, { 2, 4 }) == Cycles(0, 2));
        expectEquals(levels(z), juce::String("3 4"));
    }

    void testCyclesFromElsewhere()
    {
        namespace edit = sampler::sampleedit;
        beginTest("Wavetable: frames from another size and rate keep their shape");
        for (int from : { 64, 1024, 300 })
        {
            auto z = makeWavetable(2);
            const auto clip = edit::copyCycles(makeWavetable(3, from, 96000.0), { 0, 3 });
            expectEquals(edit::cyclesIn(z, clip), 3);
            edit::pasteCycles(z, { 2, 2 }, clip, "Paste");
            expectEquals(z.numFrames(), 5 * kCycle);
            float error = 0.0f;
            for (int i = 0; i < 3 * kCycle; ++i)
                error = juce::jmax(error, std::abs(z.sample->audio.getSample(0, 2 * kCycle + i) - (float) (i / kCycle + 1) * 0.1f * sine(i % kCycle, kCycle)));
            expectLessThan(error, 1.0e-3f);
        }

        beginTest("Wavetable: plain audio is cut into frames, a shorter piece stretched to one");
        auto z = makeWavetable(2);
        expectEquals(edit::cyclesIn(z, makeClip(kCycle * 2 + 100, 0.5f)), 2);
        expectEquals(edit::cyclesIn(z, makeClip(100, 0.5f)), 1);
        edit::pasteCycles(z, { 1, 1 }, makeClip(100, 0.5f), "Paste");
        expectEquals(levels(z), juce::String("1 5 2"));
    }

    void testCyclesLimits()
    {
        namespace edit = sampler::sampleedit;
        beginTest("Wavetable: never empty, never over 256 frames");
        auto z = makeWavetable(3);
        const auto kept = z.sample;
        expect(! edit::canRemoveCycles(z, { 0, 3 }));
        edit::removeCycles(z, { 0, 3 }, "Delete");
        expect(z.sample == kept);
        z = makeWavetable(200);
        const auto clip = edit::copyCycles(z, { 0, 57 });
        expect(edit::pasteCycles(z, { 10, 10 }, clip, "Paste").isEmpty());
        expect(z.undo.empty());
        expect(! edit::pasteCycles(z, { 10, 11 }, clip, "Paste").isEmpty());
        expectEquals(z.wavetable->numFrames, 256);
    }

    void testCyclesMerge()
    {
        namespace edit = sampler::sampleedit;
        using Cycles = edit::Cycles;
        beginTest("Wavetable: merge mixes one frame into all selected, several one by one");
        auto z = makeWavetable(5);
        const auto one = edit::copyCycles(z, { 0, 1 }), two = edit::copyCycles(z, { 0, 2 });
        expect(edit::mergeCycles(z, { 1, 4 }, one) == Cycles(1, 4));
        expectEquals(levels(z), juce::String("1 3 4 5 5"));
        expect(edit::mergeCycles(z, { 2, 3 }, two) == Cycles(2, 4));
        expectEquals(levels(z), juce::String("1 3 5 7 5"));
        expect(edit::mergeCycles(z, { 4, 5 }, two) == Cycles(4, 5));   // past the last: left out
        expectEquals(levels(z), juce::String("1 3 5 7 6"));

        beginTest("Wavetable: merge does not clip");
        z = makeWavetable(9);
        edit::mergeCycles(z, { 7, 9 }, edit::copyCycles(z, { 8, 9 }));
        expectWithinAbsoluteError(z.sample->audio.getMagnitude(7 * kCycle, kCycle), 1.0f, 1.0e-5f);
        expectWithinAbsoluteError(z.sample->audio.getMagnitude(8 * kCycle, kCycle), 1.0f, 1.0e-5f);
    }

    void testCyclesOrder()
    {
        namespace edit = sampler::sampleedit;
        using Cycles = edit::Cycles;
        beginTest("Wavetable: move, reverse order, morph");
        auto z = makeWavetable(6);
        expect(edit::moveCycles(z, { 1, 3 }, 1) == Cycles(2, 4));
        expectEquals(levels(z), juce::String("1 4 2 3 5 6"));
        expect(edit::moveCycles(z, { 2, 4 }, -1) == Cycles(1, 3));
        expectEquals(levels(z), juce::String("1 2 3 4 5 6"));
        const auto kept = z.sample;
        expect(edit::moveCycles(z, { 0, 2 }, -1).isEmpty());
        expect(edit::moveCycles(z, { 4, 6 }, 1).isEmpty());
        expect(z.sample == kept);
        expect(edit::flipCycles(z, { 0, 5 }) == Cycles(0, 5));
        expectEquals(levels(z), juce::String("5 4 3 2 1 6"));
        edit::silenceCycles(z, { 1, 4 });
        expectEquals(levels(z), juce::String("5 0 0 0 1 6"));
        expect(edit::morphCycles(z, { 0, 5 }) == Cycles(0, 5));
        expectEquals(levels(z), juce::String("5 4 3 2 1 6"));
        expect(edit::morphCycles(z, { 0, 2 }).isEmpty());
    }

    void testCyclesProcesses()
    {
        namespace edit = sampler::sampleedit;
        beginTest("Wavetable: invert, reverse and normalize work frame by frame");
        auto z = makeWavetable(4);
        edit::invertCycles(z, { 1, 2 });
        expectEquals(levels(z), juce::String("1 -2 3 4"));
        edit::reverseCycles(z, { 2, 4 });   // a sine backwards: upside down
        expectEquals(levels(z), juce::String("1 -2 -3 -4"));
        edit::normalizeCycles(z, { 0, 3 });
        expectEquals(levels(z), juce::String("10 -10 -10 -4"));

        beginTest("Wavetable: Smooth Ends takes out the step where the cycle repeats");
        auto data = std::make_shared<sampler::SampleData>();
        data->audio.setSize(1, kCycle * 2);
        for (int i = 0; i < kCycle * 2; ++i)
            data->audio.setSample(0, i, (float) (i % kCycle) / (float) kCycle);   // a saw: all step
        z.sample = data;
        z.prepare();
        edit::smoothCycles(z, { 1, 2 });
        expectWithinAbsoluteError(z.sample->audio.getMagnitude(kCycle, kCycle), 0.0f, 1.0e-3f);
        expectFrame(z, kCycle - 1, (float) (kCycle - 1) / (float) kCycle);
    }

    void testRemove()
    {
        beginTest("Delete closes the gap and the points follow");
        auto z = makeZone();
        const auto before = z.sample;
        sampler::sampleedit::remove(z, { 2000, 3000 }, "Delete");
        expectEquals(z.numFrames(), 9000);
        expectFrame(z, 1500, value(1500));
        expectFrame(z, 2000, value(3000));
        expectFrame(z, 8999, value(9999));
        expectLoop(z.loop, 1000, 8000, 3000, 5000);
        expectLoop(z.original, 1000, 8000, 3000, 5000);
        expectEquals(z.loop.totalSamples, (int64) 9000);
        // The sample itself is never changed: others may be playing it
        expect(before != z.sample);
        expectEquals(before->audio.getNumSamples(), 10000);
        expectEquals(before->audio.getSample(0, 2500), value(2500));

        beginTest("Delete refuses to leave nothing");
        expect(! sampler::sampleedit::canRemove(z, { 0, 9000 }));
        expect(! sampler::sampleedit::canRemove(z, {}));
        const auto kept = z.sample;
        sampler::sampleedit::remove(z, { 0, 9000 }, "Delete");
        expect(z.sample == kept);
    }

    void testRemoveLoop()
    {
        beginTest("Deleting part of the loop shortens it, all of it switches it off");
        auto z = makeZone();
        sampler::sampleedit::remove(z, { 5000, 7000 }, "Delete");
        expectLoop(z.loop, 1000, 7000, 4000, 5000);
        sampler::sampleedit::remove(z, { 3500, 5500 }, "Delete");
        expect(! z.loop.loopOn);
        expectEquals(z.loop.sampleStart, (int64) 1000);
        expectEquals(z.loop.sampleEnd, (int64) 5000);

        beginTest("Deleting everything between start and end leaves the whole sample");
        z = makeZone();
        sampler::sampleedit::remove(z, { 500, 9500 }, "Delete");
        expectEquals(z.loop.sampleStart, (int64) 0);
        expectEquals(z.loop.sampleEnd, (int64) 1000);
    }

    void testPaste()
    {
        beginTest("Paste inserts and moves what follows");
        auto z = makeZone();
        const auto added = sampler::sampleedit::paste(z, { 4000, 4000 }, makeClip(500, 0.9f), "Paste");
        expect(added == Range(4000, 4500));
        expectEquals(z.numFrames(), 10500);
        expectFrame(z, 3999, value(3999));
        expectFrame(z, 4250, 0.9f);
        expectFrame(z, 4500, value(4000));
        expectLoop(z.loop, 1000, 9500, 4500, 6500);   // before the loop, not in it

        beginTest("Pasting at the very end reaches a sample end that was there");
        z = makeZone();
        LoopEdit::setSampleEnd(z.loop, 10000);
        sampler::sampleedit::paste(z, { 10000, 10000 }, makeClip(500, 0.9f), "Paste");
        expectLoop(z.loop, 1000, 10500, 4000, 6000);
        expectFrame(z, 10499, 0.9f);

        beginTest("Pasting nothing does nothing");
        z = makeZone();
        expect(sampler::sampleedit::paste(z, { 10, 10 }, {}, "Paste").isEmpty());
        expect(z.undo.empty());
    }

    void testPasteOver()
    {
        beginTest("Paste over a selection replaces it");
        auto z = makeZone();
        const auto added = sampler::sampleedit::paste(z, { 4000, 6000 }, makeClip(500, 0.9f), "Paste");
        expect(added == Range(4000, 4500));
        expectEquals(z.numFrames(), 8500);
        expectFrame(z, 4250, 0.9f);
        expectFrame(z, 4500, value(6000));
        expectLoop(z.loop, 1000, 7500, 4000, 4500);
    }

    void testPasteConverts()
    {
        beginTest("Pasted audio takes the sample's rate; stereo makes a mono sample stereo");
        auto z = makeZone();
        auto clip = makeClip(1000, 0.5f, 2, 88200.0);
        clip.audio.clear(1, 0, 1000);
        const auto added = sampler::sampleedit::paste(z, { 2000, 2000 }, clip, "Paste");
        expectEquals(added.getLength(), (int64) 500);
        expectEquals(z.sample->audio.getNumChannels(), 2);
        expectEquals(z.sample->sampleRate, 44100.0);
        expectWithinAbsoluteError(z.sample->audio.getSample(0, 2250), 0.5f, 0.01f);
        expectWithinAbsoluteError(z.sample->audio.getSample(1, 2250), 0.0f, 0.01f);
        expectFrame(z, 100, value(100), 1);
    }

    void testMerge()
    {
        beginTest("Merge mixes without moving anything");
        auto z = makeZone();
        auto at = sampler::sampleedit::merge(z, 2000, makeClip(1000, 0.25f));
        expect(at == Range(2000, 3000));
        expectEquals(z.numFrames(), 10000);
        expectFrame(z, 1999, value(1999));
        expectFrame(z, 2500, value(2500) + 0.25f);
        expectFrame(z, 3000, value(3000));
        expectLoop(z.loop, 1000, 9000, 4000, 6000);

        beginTest("Merge past the end makes the sample longer");
        at = sampler::sampleedit::merge(z, 9500, makeClip(1000, 0.25f));
        expect(at == Range(9500, 10500));
        expectEquals(z.numFrames(), 10500);
        expectFrame(z, 10200, 0.25f);
        expectLoop(z.loop, 1000, 9000, 4000, 6000);
    }

    void testCrop()
    {
        beginTest("Crop keeps the selection");
        auto z = makeZone();
        const auto kept = sampler::sampleedit::crop(z, { 3000, 7000 });
        expect(kept == Range(0, 4000));
        expectEquals(z.numFrames(), 4000);
        expectFrame(z, 0, value(3000));
        expectFrame(z, 3999, value(6999));
        expectLoop(z.loop, 0, 4000, 1000, 3000);

        beginTest("Crop away from the loop switches it off");
        z = makeZone();
        sampler::sampleedit::crop(z, { 7000, 8000 });
        expect(! z.loop.loopOn);
        expectEquals(z.loop.sampleEnd, (int64) 1000);
    }

    void testProcesses()
    {
        const Range range { 2000, 4000 };
        beginTest("Silence, fades, reverse and normalize change only the range");
        auto z = makeZone();
        sampler::sampleedit::silence(z, range);
        expectFrame(z, 3000, 0.0f);
        expectFrame(z, 1999, value(1999));
        expectFrame(z, 4000, value(4000));
        expectLoop(z.loop, 1000, 9000, 4000, 6000);

        z = makeZone();
        sampler::sampleedit::fadeIn(z, range);
        expectWithinAbsoluteError(z.sample->audio.getSample(0, 3000), value(3000) * 0.5f, 1.0e-3f);
        z = makeZone();
        sampler::sampleedit::fadeOut(z, range);
        expectWithinAbsoluteError(z.sample->audio.getSample(0, 3500), value(3500) * 0.25f, 1.0e-3f);

        z = makeZone();
        sampler::sampleedit::reverse(z, range);
        expectFrame(z, 2500, value(3499));

        z = makeZone();
        sampler::sampleedit::normalize(z, { 0, 10000 });
        expectWithinAbsoluteError(z.sample->audio.getMagnitude(0, 10000), 1.0f, 1.0e-5f);
        expectFrame(z, 5000, value(5000) / value(9999));
    }

    void testJoins()
    {
        beginTest("Joins do not step");
        auto biggestStep = [](const sampler::Zone& z)
        {
            float step = 0.0f;
            for (int i = 1; i < z.numFrames(); ++i)
                step = juce::jmax(step, std::abs(z.sample->audio.getSample(0, i) - z.sample->audio.getSample(0, i - 1)));
            return step;
        };
        auto z = makeZone();
        sampler::sampleedit::remove(z, { 2000, 8000 }, "Delete");
        expectLessThan(biggestStep(z), 0.01f);
        z = makeZone();
        sampler::sampleedit::paste(z, { 3000, 3000 }, makeClip(1000, -0.9f), "Paste");
        expectLessThan(biggestStep(z), 0.03f);
        z = makeZone();
        sampler::sampleedit::merge(z, 3000, makeClip(1000, 0.9f));
        expectLessThan(biggestStep(z), 0.03f);
        z = makeZone();
        sampler::sampleedit::silence(z, { 5000, 9000 });
        expectLessThan(biggestStep(z), 0.01f);

        beginTest("A wavetable's frames stay exact");
        z = makeZone();
        z.wavetableFrame = 2048;
        sampler::sampleedit::remove(z, { 2048, 4096 }, "Delete");
        expectEquals(z.sample->audio.getSample(0, 2047), value(2047));
        expectEquals(z.sample->audio.getSample(0, 2048), value(4096));
    }

    void testUndoRedo()
    {
        beginTest("Undo and redo");
        auto z = makeZone();
        const auto first = z.sample;
        const auto loop = z.loop;
        sampler::sampleedit::remove(z, { 2000, 3000 }, "Delete");
        const auto second = z.sample;
        sampler::sampleedit::reverse(z, { 0, 500 });
        expectEquals((int) z.undo.size(), 2);
        expectEquals(z.undo.back().action, juce::String("Reverse"));
        sampler::sampleedit::undo(z);
        expect(z.sample == second);
        sampler::sampleedit::undo(z);
        expect(z.sample == first);
        expect(z.loop == loop);
        expect(z.undo.empty());
        sampler::sampleedit::undo(z);   // nothing left: nothing happens
        expect(z.sample == first);
        sampler::sampleedit::redo(z);
        expect(z.sample == second);
        expectEquals(z.redo.back().action, juce::String("Reverse"));
        sampler::sampleedit::silence(z, { 0, 100 });
        expect(z.redo.empty());
    }

    void testHistoryLimit()
    {
        beginTest("The history is limited");
        auto z = makeZone();
        for (int i = 0; i < 40; ++i)
            sampler::sampleedit::reverse(z, { 0, 1000 });
        expectEquals((int) z.undo.size(), 32);
    }

    void testState()
    {
        beginTest("An edited sample is saved with the plugin, peaks over 0 dB included");
        sampler::Program program;
        auto z = makeZone();
        sampler::sampleedit::merge(z, 5000, makeClip(1000, 1.5f));
        program.zones.push_back(z);
        const auto restored = sampler::fromValueTree(sampler::toValueTree(program));
        expect(restored != nullptr && restored->zones.size() == 1);
        const auto& back = restored->zones.front();
        expectEquals(back.numFrames(), z.numFrames());
        expectFrame(back, 5500, value(5500) + 1.5f);
        expect(back.loop == z.loop);

        beginTest("An edited 16-bit sample is saved with 24");
        z = makeZone();
        sampler::sampleedit::fadeIn(z, { 0, 10000 });
        expectEquals(z.sample->bitsPerSample, 24);
    }
};

static SamplerSampleEditTests samplerSampleEditTests;
