/*
  ==============================================================================

    PercussionPitchTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Pitch detection for drum hits, on synthesised hits of known pitch, and
    tuning them to a note.

  ==============================================================================
*/

#include <juce_audio_basics/juce_audio_basics.h>
#include "../../Source/DSP/PercussionPitch.h"
#include "../../Source/DSP/RepitchEngine.h"

#include <cmath>
#include <vector>

class PercussionPitchTests : public juce::UnitTest
{
public:
    PercussionPitchTests() : juce::UnitTest("PercussionPitch", "DSP") {}

    void runTest() override
    {
        testKicks();
        testOtherHits();
        testAwkwardAudio();
        testNoPitch();
        testTuneToNote();
        testSpeed();
    }

private:
    static constexpr double kTwoPi = juce::MathConstants<double>::twoPi;

    struct Kick
    {
        double body = 50.0;          // Hz it settles on
        double sweep = 150.0;        // Hz above the body at the onset
        double sweepTime = 0.02;     // seconds, time constant of the pitch drop
        double decay = 0.18;         // seconds, time constant of the level
        double click = 0.3;          // noise burst level at the onset
        double drive = 0.0;          // tanh drive (adds harmonics)
        double seconds = 0.8;
    };

    static juce::AudioBuffer<float> kick(const Kick& k, double rate = 44100.0)
    {
        const int n = static_cast<int>(k.seconds * rate);
        juce::AudioBuffer<float> b(1, n);
        juce::Random random(7);
        double phase = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / rate;
            phase += (k.body + k.sweep * std::exp(-t / k.sweepTime)) / rate;
            double v = std::sin(kTwoPi * phase);
            if (k.drive > 0.0)
                v = std::tanh(k.drive * v + 0.3) - std::tanh(0.3);
            v *= std::exp(-t / k.decay);
            v += k.click * (random.nextDouble() * 2.0 - 1.0) * std::exp(-t / 0.004);
            b.setSample(0, i, static_cast<float>(0.7 * v));
        }
        return b;
    }

    // Decaying partials: { frequency, level, decay time }.
    struct Partial { double hz, level, decay; };
    static juce::AudioBuffer<float> partials(const std::vector<Partial>& list, double noise,
                                             double seconds = 0.6, double rate = 44100.0)
    {
        const int n = static_cast<int>(seconds * rate);
        juce::AudioBuffer<float> b(1, n);
        juce::Random random(11);
        for (int i = 0; i < n; ++i)
        {
            const double t = i / rate;
            double v = noise * (random.nextDouble() * 2.0 - 1.0) * std::exp(-t / 0.03);
            for (const auto& p : list)
                v += p.level * std::sin(kTwoPi * p.hz * t) * std::exp(-t / p.decay);
            b.setSample(0, i, static_cast<float>(0.5 * v));
        }
        return b;
    }

    static double centsApart(double a, double b) { return 1200.0 * std::log2(a / b); }

    void expectPitch(const juce::AudioBuffer<float>& audio, double rate, double hz, double cents,
                     const juce::String& what, bool shouldBeClear = true)
    {
        const auto r = PercussionPitch::detect(audio, rate);
        expect(r.found(), what + ": no pitch found");
        if (! r.found())
            return;
        const double off = centsApart(r.hz, hz);
        logMessage(what + ": " + juce::String(r.hz, 2) + " Hz, " + juce::String(off, 1) + " ct off"
                   + (r.clear ? "" : " (unclear)"));
        expect(std::abs(off) <= cents, what + ": " + juce::String(r.hz, 2) + " Hz, expected " + juce::String(hz, 2));
        if (shouldBeClear)
            expect(r.clear, what + " should be clear");
    }

    //==========================================================================
    void testKicks()
    {
        beginTest("Kicks: the body note, not the pitch drop");

        for (double body : { 34.0, 43.65, 50.0, 61.0, 78.0 })
        {
            Kick k;
            k.body = body;
            expectPitch(kick(k), 44100.0, body, 8.0, "Kick " + juce::String(body, 1));
        }

        Kick shortKick;
        shortKick.body = 55.0;
        shortKick.decay = 0.07;
        shortKick.seconds = 0.3;
        expectPitch(kick(shortKick), 44100.0, 55.0, 25.0, "Short kick", false);

        Kick hard;
        hard.body = 48.0;
        hard.sweep = 900.0;
        hard.sweepTime = 0.012;
        hard.click = 1.0;
        expectPitch(kick(hard), 44100.0, 48.0, 8.0, "Hard kick with a loud click");

        Kick eight08;
        eight08.body = 41.2;
        eight08.sweep = 60.0;
        eight08.decay = 0.7;
        eight08.seconds = 2.5;
        eight08.drive = 4.0;
        expectPitch(kick(eight08), 44100.0, 41.2, 4.0, "Driven 808");
    }

    void testOtherHits()
    {
        beginTest("Toms, congas, blocks, snares");

        Kick tom;
        tom.body = 98.0;
        tom.sweep = 25.0;
        tom.sweepTime = 0.05;
        tom.decay = 0.25;
        expectPitch(kick(tom), 44100.0, 98.0, 8.0, "Tom");

        // A drum head's partials are not harmonic.
        expectPitch(partials({ { 220.0, 1.0, 0.15 }, { 350.0, 0.35, 0.06 }, { 470.0, 0.25, 0.05 } }, 0.2),
                    44100.0, 220.0, 8.0, "Conga");
        expectPitch(partials({ { 880.0, 1.0, 0.03 }, { 2217.0, 0.3, 0.01 } }, 0.2, 0.2),
                    44100.0, 880.0, 10.0, "Wood block");
        expectPitch(partials({ { 1760.0, 1.0, 0.05 } }, 0.0, 0.3), 44100.0, 1760.0, 10.0, "High block");
        expectPitch(partials({ { 2350.0, 1.0, 0.04 } }, 0.0, 0.3), 44100.0, 2350.0, 10.0, "Top of the range");
        expectPitch(partials({ { 190.0, 1.0, 0.09 }, { 330.0, 0.4, 0.05 } }, 0.6),
                    44100.0, 190.0, 20.0, "Snare", false);
    }

    void testAwkwardAudio()
    {
        beginTest("Sample rates, leading silence, DC, stereo");

        Kick k;
        k.body = 52.0;
        for (double rate : { 8000.0, 22050.0, 48000.0, 96000.0, 192000.0 })
            expectPitch(kick(k, rate), rate, 52.0, 8.0, "At " + juce::String(rate, 0) + " Hz");

        const auto dry = kick(k);
        juce::AudioBuffer<float> b(2, dry.getNumSamples() + 30000);
        b.clear();
        b.copyFrom(1, 30000, dry, 0, 0, dry.getNumSamples());   // only on the right, after a pause
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.addSample(ch, i, 0.002f);
        expectPitch(b, 44100.0, 52.0, 8.0, "Late, right channel only, with DC");
    }

    void testNoPitch()
    {
        beginTest("Silence, noise and tiny buffers");

        expect(! PercussionPitch::detect({}, 44100.0).found());
        juce::AudioBuffer<float> b(1, 20000);
        b.clear();
        expect(! PercussionPitch::detect(b, 44100.0).found(), "Silence has no pitch");
        for (int length : { 1, 2, 10, 100, 1000 })
        {
            juce::AudioBuffer<float> tiny(1, length);
            for (int i = 0; i < length; ++i)
                tiny.setSample(0, i, i % 2 == 0 ? 0.5f : -0.5f);
            expect(! PercussionPitch::detect(tiny, 44100.0).clear);
        }

        juce::Random random(3);
        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample(0, i, random.nextFloat() - 0.5f);
        expect(! PercussionPitch::detect(b, 44100.0).clear, "Noise is not a clear pitch");
    }

    void testTuneToNote()
    {
        beginTest("Detect, then repitch to a note: it lands on the note");

        for (double body : { 41.0, 47.3, 53.9, 66.0 })
        {
            Kick k;
            k.body = body;
            const auto audio = kick(k);
            const double from = PercussionPitch::hzToNote(PercussionPitch::detect(audio, 44100.0).hz);
            for (int offset : { -5, 0, 4 })
            {
                const double target = std::round(from) + offset;
                const auto tuned = RepitchEngine::apply(audio, target - from);
                // Everything is resampled by one ratio, so the true pitch is known.
                const double truth = body * RepitchEngine::speedRatio(target - from);
                expectWithinAbsoluteError(centsApart(truth, PercussionPitch::noteToHz(target)), 0.0, 8.0);
                expectPitch(tuned, 44100.0, PercussionPitch::noteToHz(target), 8.0,
                            juce::String(body, 1) + " Hz to note " + juce::String(target, 0));
            }
        }
    }

    void testSpeed()
    {
        beginTest("Speed");
        Kick k;
        k.seconds = 10.0;
        k.decay = 5.0;
        const auto audio = kick(k);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        const auto r = PercussionPitch::detect(audio, 44100.0);
        logMessage("10 s file: " + juce::String(juce::Time::getMillisecondCounterHiRes() - start, 0) + " ms");
        expect(r.found());
    }
};

static PercussionPitchTests percussionPitchTests;
