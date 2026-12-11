/*
  ==============================================================================

    LoopEditModelTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    Loop Editor rules: marker limits, Length Lock, crossfade limit, the
    sample-accurate audition and its position mapping, the seam measure and
    the edited result written on Apply / Export.

  ==============================================================================
*/

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "DSP/LoopEditModel.h"
#include <cmath>

class LoopEditModelTests : public juce::UnitTest
{
public:
    LoopEditModelTests() : juce::UnitTest("LoopEditModel", "DSP") {}

    void runTest() override
    {
        testInitialState();
        testMarkerLimits();
        testLengthLock();
        testCrossfadeLimit();
        testPreviewLayout();
        testPreviewPositionMapping();
        testSeamError();
        testRenderEdited();
        testZoom();
    }

private:
    using int64 = juce::int64;

    static juce::AudioBuffer<float> sine(int numSamples, double periodSamples, int channels = 2)
    {
        juce::AudioBuffer<float> b(channels, numSamples);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < numSamples; ++i)
                b.setSample(ch, i, 0.5f * (float) std::sin(2.0 * juce::MathConstants<double>::pi
                                                           * i / periodSamples + ch));
        return b;
    }

    void testInitialState()
    {
        beginTest("Opens with the file loop, else the selection, else no loop");
        auto s = LoopEdit::makeInitial(1000, true, 100, 900, true, 200, 300);
        expect(s.loopOn && s.loopStart == 100 && s.loopEnd == 900);
        expect(s.sampleStart == 0 && s.sampleEnd == 1000 && !s.trimsAudio());

        s = LoopEdit::makeInitial(1000, false, 0, 0, true, 200, 300);
        expect(s.loopOn && s.loopStart == 200 && s.loopEnd == 300);

        s = LoopEdit::makeInitial(1000, false, 0, 0, false, 0, 0);
        expect(!s.loopOn);
        expect(s.loopStart == 250 && s.loopEnd == 750);
    }

    void testMarkerLimits()
    {
        beginTest("Markers stay ordered; the loop pushes the sample start/end");
        auto s = LoopEdit::makeInitial(1000, true, 100, 900, false, 0, 0);

        LoopEdit::setSampleStart(s, 500);          // into the loop: stops at it
        expectEquals((int) s.sampleStart, 100);
        LoopEdit::setSampleEnd(s, 10);
        expectEquals((int) s.sampleEnd, 900);

        LoopEdit::setSampleStart(s, 50);
        LoopEdit::setLoopStart(s, 20, false);      // before the sample start: pushes it
        expectEquals((int) s.loopStart, 20);
        expectEquals((int) s.sampleStart, 20);

        LoopEdit::setLoopEnd(s, 5, false);         // never shorter than the minimum
        expectEquals((int) s.loopLength(), (int) LoopEdit::kMinLoopLength);

        LoopEdit::setLoopEnd(s, 5000, false);      // never past the file
        expectEquals((int) s.loopEnd, 1000);

        LoopEdit::cutToLoopEnd(s);
        LoopEdit::setLoopEnd(s, 600, false);
        LoopEdit::cutToLoopEnd(s);
        expectEquals((int) s.sampleEnd, 600);
        expect(s.trimsAudio());
    }

    void testLengthLock()
    {
        beginTest("Length Lock moves both loop points together");
        auto s = LoopEdit::makeInitial(1000, true, 100, 400, false, 0, 0);
        LoopEdit::setLoopEnd(s, 450, true);
        expect(s.loopStart == 150 && s.loopEnd == 450);
        LoopEdit::setLoopStart(s, 0, true);
        expect(s.loopStart == 0 && s.loopEnd == 300);
        LoopEdit::setLoopEnd(s, 5000, true);        // stops at the file end, length kept
        expect(s.loopEnd == 1000 && s.loopLength() == 300);
    }

    void testCrossfadeLimit()
    {
        beginTest("Crossfade fits before the loop start and in half the loop");
        auto s = LoopEdit::makeInitial(10000, true, 300, 5000, false, 0, 0);
        LoopEdit::setCrossfade(s, 100000);
        expectEquals((int) s.crossfade, 300);       // only 300 samples before the start
        LoopEdit::setLoopStart(s, 4000, false);
        expectEquals((int) s.crossfade, 300);
        LoopEdit::setCrossfade(s, 100000);
        expectEquals((int) s.crossfade, 500);       // half the 1000-sample loop
        LoopEdit::setLoopEnd(s, 4100, false);
        expectEquals((int) s.crossfade, 50);        // shrinks with the loop
        s.loopOn = false;
        LoopEdit::normalise(s);
        expectEquals((int) s.crossfade, 0);
    }

    void testPreviewLayout()
    {
        beginTest("Audition: head, then whole loop passes with the crossfade in each");
        auto src = sine(20000, 100.0);
        auto s = LoopEdit::makeInitial(20000, true, 5000, 9000, false, 0, 0);
        LoopEdit::setSampleStart(s, 1000);
        LoopEdit::setCrossfade(s, 200);

        const auto p = LoopEdit::renderPreview(src, s, 30000, 100000);
        expectEquals((int) p.headLength, 8000);
        expectEquals((int) p.loopLength, 4000);
        expect(p.buffer.getNumSamples() >= 30000);
        expectEquals((p.buffer.getNumSamples() - 8000) % 4000, 0);

        // Every sample maps back to the file and holds that audio, except the
        // crossfaded ones, which match the rendered crossfade.
        const auto fade = LoopEdit::renderCrossfade(src, s);
        int mismatches = 0;
        for (int i = 0; i < p.buffer.getNumSamples(); ++i)
        {
            const int64 f = LoopEdit::previewToFile(s, i);
            const float expected = f >= s.loopEnd - 200 ? fade.getSample(0, (int) (f - (s.loopEnd - 200)))
                                                        : src.getSample(0, (int) f);
            if (std::abs(p.buffer.getSample(0, i) - expected) > 1.0e-6f)
                ++mismatches;
        }
        expectEquals(mismatches, 0);

        beginTest("Audition with the loop off plays sample start to end once");
        s.loopOn = false;
        LoopEdit::normalise(s);
        const auto once = LoopEdit::renderPreview(src, s, 30000, 100000);
        expectEquals(once.buffer.getNumSamples(), 19000);
        expectEquals((int) once.loopLength, 0);
    }

    void testPreviewPositionMapping()
    {
        beginTest("Editing while auditioning carries on at the same point");
        auto s = LoopEdit::makeInitial(20000, true, 5000, 9000, false, 0, 0);
        // Still in the attack: same audio.
        expectEquals((int) LoopEdit::previewPositionFor(s, 3000, false), 3000);
        expect(!LoopEdit::previewIsLooping(s, 3000));
        expect(LoopEdit::previewIsLooping(s, 9500));

        // Looping and the point is still in the loop: same point, in a repeat.
        auto moved = s;
        LoopEdit::setLoopEnd(moved, 9500, false);
        const int64 pos = LoopEdit::previewPositionFor(moved, 6000, true);
        expectEquals((int) pos, 9500 + 1000);
        expectEquals((int) LoopEdit::previewToFile(moved, pos), 6000);

        // Point no longer in the loop: from the loop start.
        LoopEdit::setLoopStart(moved, 7000, false);
        const int64 pos2 = LoopEdit::previewPositionFor(moved, 6000, true);
        expectEquals((int) LoopEdit::previewToFile(moved, pos2), 7000);
    }

    void testSeamError()
    {
        beginTest("Seam measure: whole periods are seamless, half periods are not");
        auto src = sine(20000, 100.0, 1);
        auto good = LoopEdit::makeInitial(20000, true, 5000, 9000, false, 0, 0);   // 40 periods
        auto bad = LoopEdit::makeInitial(20000, true, 5000, 9050, false, 0, 0);    // 40.5
        const float goodDb = LoopEdit::seamErrorDb(src, good, 64);
        const float badDb = LoopEdit::seamErrorDb(src, bad, 64);
        expectLessThan(goodDb, -60.0f);
        expectGreaterThan(badDb, -6.0f);

        beginTest("A full crossfade makes the bad seam match the audio before the start");
        // (Within 64 samples of the end the fade is ~97-100 % done.)
        LoopEdit::setCrossfade(bad, 2000);
        expectLessThan(LoopEdit::seamErrorDb(src, bad, 64), -25.0f);
    }

    void testRenderEdited()
    {
        beginTest("Edited result: trimmed, crossfade written before the loop end");
        auto src = sine(20000, 100.0);
        auto s = LoopEdit::makeInitial(20000, true, 5000, 9050, false, 0, 0);
        LoopEdit::setSampleStart(s, 1000);
        LoopEdit::cutToLoopEnd(s);
        LoopEdit::setCrossfade(s, 300);
        const auto out = LoopEdit::renderEdited(src, s);
        expectEquals(out.getNumSamples(), 8050);
        expectEquals(out.getNumChannels(), 2);
        expectEquals(out.getSample(1, 0), src.getSample(1, 1000));
        const auto fade = LoopEdit::renderCrossfade(src, s);
        expectEquals(out.getSample(0, 8050 - 300), fade.getSample(0, 0));
        expectEquals(out.getSample(0, 8050 - 1), fade.getSample(0, 299));
        // Untouched before the crossfade.
        expectEquals(out.getSample(0, 8050 - 301), src.getSample(0, 9050 - 301));
    }

    void testZoom()
    {
        beginTest("Seam zoom runs 1:200 to 100:1, points from 6:1");
        expectEquals(LoopEdit::zoomLabel(0), juce::String("1:200"));
        expectEquals(LoopEdit::zoomLabel(LoopEdit::numZoomSteps() - 1), juce::String("100:1"));
        expectEquals(LoopEdit::zoomLabel(LoopEdit::defaultZoomStep()), juce::String("1:1"));
        expect(!LoopEdit::showsSamplePoints(LoopEdit::defaultZoomStep()));
        int firstWithPoints = -1;
        for (int i = 0; i < LoopEdit::numZoomSteps() && firstWithPoints < 0; ++i)
            if (LoopEdit::showsSamplePoints(i))
                firstWithPoints = i;
        expectEquals(LoopEdit::zoomLabel(firstWithPoints), juce::String("6:1"));
        expectEquals(LoopEdit::formatTime(62005, 44100.0), juce::String("1s406ms"));
    }
};

static LoopEditModelTests loopEditModelTests;
