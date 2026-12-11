/*
  ==============================================================================

    TrimSilenceDialogTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    Trim Silence: its four settings make the right engine recipe, the fades
    stay inside the kept margins, and the preview guard.

  ==============================================================================
*/

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "UI/TrimSilenceDialog.h"
#include "DSP/HeadTailEngine.h"
#include <cmath>

class TrimSilenceDialogTests : public juce::UnitTest
{
public:
    TrimSilenceDialogTests() : juce::UnitTest("TrimSilenceDialog", "DSP") {}

    void runTest() override
    {
        beginTest("Preview guard");
        expect(!TrimSilenceDialog::previewIsPlayable(0, 2));
        expect(!TrimSilenceDialog::previewIsPlayable(44100, 0));
        expect(TrimSilenceDialog::previewIsPlayable(1, 1));

        beginTest("Settings make a detect-and-trim recipe");
        TrimSilenceDialog::Settings s;
        s.thresholdDb = -45.0f;
        s.keepBeforeMs = 5.0f;
        s.keepAfterMs = 100.0f;
        s.fadeEdges = true;
        auto r = TrimSilenceDialog::makeRecipe(s);
        expect(r.detectEnabled);
        expectEquals(r.thresholdDB, -45.0f);
        expectEquals(r.leadingPadMs, 5.0f);
        expectEquals(r.trailingPadMs, 100.0f);
        expect(!r.headTrimEnabled && !r.tailTrimEnabled);
        expect(!r.prependSilenceEnabled && !r.appendSilenceEnabled);
        expect(r.fadeInEnabled && r.fadeOutEnabled);
        s.fadeEdges = false;
        r = TrimSilenceDialog::makeRecipe(s);
        expect(!r.fadeInEnabled && !r.fadeOutEnabled);

        beginTest("Silence before and after is cut, the margins kept, the sound untouched");
        const double sr = 48000.0;
        juce::AudioBuffer<float> buf(1, 48000);   // 1 s: silence, 0.5 s tone, silence
        buf.clear();
        for (int i = 12000; i < 36000; ++i)
            buf.setSample(0, i, 0.5f * (float) std::sin(2.0 * juce::MathConstants<double>::pi * 440.0 * i / sr));
        s.fadeEdges = true;
        s.thresholdDb = -50.0f;
        s.keepBeforeMs = 5.0f;     // 240 samples
        s.keepAfterMs = 100.0f;    // 4800 samples
        r = TrimSilenceDialog::makeRecipeFor(s, buf, sr);
        juce::AudioBuffer<float> out;
        const auto report = HeadTailEngine::process(buf, sr, r, out);
        expect(report.success);
        const int expectedLength = 24000 + 240 + 4800;
        expect(std::abs(out.getNumSamples() - expectedLength) <= 4,
               "length " + juce::String(out.getNumSamples()) + " vs " + juce::String(expectedLength));
        // The fade-in covers only the 240 kept samples before the sound:
        // the first sample of the tone after them is unchanged.
        const int toneStart = out.getNumSamples() - 4800 - 24000;
        expectWithinAbsoluteError(out.getSample(0, toneStart + 100), buf.getSample(0, 12100), 1.0e-6f);

        beginTest("A sound right at the file start gets no fade into its attack");
        juce::AudioBuffer<float> early(1, 48000);
        early.clear();
        for (int i = 48; i < 24000; ++i)    // starts 1 ms in
            early.setSample(0, i, 0.5f * (float) std::sin(2.0 * juce::MathConstants<double>::pi * 440.0 * i / sr));
        r = TrimSilenceDialog::makeRecipeFor(s, early, sr);
        expect(r.fadeInMs <= 1.01f, "fade-in " + juce::String(r.fadeInMs) + " ms");
    }
};

static TrimSilenceDialogTests trimSilenceDialogTests;
