/*
  ==============================================================================

    KickTuneTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The kick tuner: pitch track, correction envelope and rendering, on
    synthesised kicks of known pitch.

  ==============================================================================
*/

#include <juce_audio_basics/juce_audio_basics.h>
#include "../../Source/DSP/KickTune.h"

#include <cmath>

class KickTuneTests : public juce::UnitTest
{
public:
    KickTuneTests() : juce::UnitTest("KickTune", "DSP") {}

    void runTest() override
    {
        testPitch();
        testEnvelope();
        testTuning();
        testTransient();
        testNoAliasing();
        testEdgeCases();
    }

private:
    static juce::AudioBuffer<float> kick(double body, double decay = 0.18, double rate = 44100.0,
                                         double seconds = 0.7, int channels = 1)
    {
        juce::AudioBuffer<float> b(channels, static_cast<int>(seconds * rate));
        juce::Random random(5);
        double phase = 0.0;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / rate;
            phase += (body + 170.0 * std::exp(-t / 0.022)) / rate;
            const double v = 0.7 * std::sin(juce::MathConstants<double>::twoPi * phase) * std::exp(-t / decay)
                           + 0.25 * (random.nextDouble() * 2.0 - 1.0) * std::exp(-t / 0.003);
            for (int ch = 0; ch < channels; ++ch)
                b.setSample(ch, i, static_cast<float>(v));
        }
        return b;
    }

    void expectCents(double hz, double expected, double tolerance, const juce::String& what)
    {
        const double off = hz > 0.0 ? 1200.0 * std::log2(hz / expected) : 1.0e9;
        logMessage(what + ": " + juce::String(hz, 2) + " Hz, " + juce::String(off, 1) + " ct off");
        expect(std::abs(off) <= tolerance, what + ": " + juce::String(hz, 2) + " Hz, expected " + juce::String(expected, 2));
    }

    static double pitchOf(const juce::AudioBuffer<float>& audio, double rate = 44100.0)
    {
        return KickTune::medianPitch(KickTune::analyse(audio, rate), {}, 0.0);
    }

    void testPitch()
    {
        beginTest("Detected pitch is the kick's body note");
        for (double body : { 40.0, 50.0, 53.9, 61.0, 98.0 })
            expectCents(pitchOf(kick(body)), body, 6.0, "Kick " + juce::String(body, 1));
        expectCents(pitchOf(kick(55.0, 0.07, 44100.0, 0.3)), 55.0, 12.0, "Short kick");
        for (double rate : { 8000.0, 48000.0, 96000.0, 192000.0 })
            expectCents(pitchOf(kick(52.0, 0.18, rate), rate), 52.0, 6.0, "At " + juce::String(rate, 0) + " Hz");
    }

    void testEnvelope()
    {
        beginTest("The envelope holds its ends and is smooth between points");
        const std::vector<KickTune::ControlPoint> points { { 0.1, 100.0 }, { 0.2, 300.0 } };
        expectWithinAbsoluteError(KickTune::correctionAt({}, 0.5), 0.0, 1.0e-9);
        expectWithinAbsoluteError(KickTune::correctionAt(points, 0.0), 100.0, 1.0e-9);
        expectWithinAbsoluteError(KickTune::correctionAt(points, 0.15), 200.0, 1.0e-6);
        expectWithinAbsoluteError(KickTune::correctionAt(points, 9.0), 300.0, 1.0e-9);
    }

    void testTuning()
    {
        beginTest("Rendering moves the pitch by the envelope, by speed alone");
        const auto audio = kick(53.9);
        for (double cents : { -700.0, -31.0, 200.0, 1200.0 })
        {
            const auto out = KickTune::render(audio, 44100.0, {}, cents, false, 0);
            const double ratio = std::pow(2.0, cents / 1200.0);
            expectWithinAbsoluteError(out.getNumSamples() * ratio, static_cast<double>(audio.getNumSamples()), 3.0 * ratio);
            expectCents(pitchOf(out), 53.9 * ratio, 6.0, "By " + juce::String(cents, 0) + " cents");
        }

        // The same change drawn as an envelope, on top of a global one.
        const auto out = KickTune::render(audio, 44100.0, { { 0.0, 300.0 }, { 0.7, 300.0 } }, 200.0, false, 0);
        expectCents(pitchOf(out), 53.9 * std::pow(2.0, 500.0 / 1200.0), 6.0, "Envelope plus global");

        // An envelope that undoes a glide.
        juce::AudioBuffer<float> glide(1, 44100);
        double phase = 0.0;
        for (int i = 0; i < 44100; ++i)
        {
            phase += 60.0 * std::pow(2.0, -i / 44100.0 / 2.0) / 44100.0;   // falls 6 semitones
            glide.setSample(0, i, static_cast<float>(0.5 * std::sin(juce::MathConstants<double>::twoPi * phase)));
        }
        std::vector<KickTune::ControlPoint> points;
        for (int i = 0; i <= 50; ++i)
            points.push_back({ i / 50.0, 600.0 * i / 50.0 });
        const auto flat = KickTune::render(glide, 44100.0, points, 0.0, false, 0);
        const auto frames = KickTune::analyse(flat, 44100.0);
        for (const auto& f : frames)
            if (f.time > 0.1 && f.time < flat.getNumSamples() / 44100.0 - 0.1)
                expect(std::abs(1200.0 * std::log2(f.hz / 60.0)) < 10.0, "flat at " + juce::String(f.time, 2));
    }

    void testTransient()
    {
        beginTest("Preserve Transient copies the attack untouched");
        const auto audio = kick(50.0, 0.18, 44100.0, 0.7, 2);
        const int end = KickTune::findTransientEnd(audio, 44100.0);
        expect(end >= 88 && end <= 1103, "attack end: " + juce::String(end));

        const auto out = KickTune::render(audio, 44100.0, {}, 500.0, true, end);
        float worst = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < end; ++i)
                worst = juce::jmax(worst, std::abs(out.getSample(ch, i) - audio.getSample(ch, i)));
        expect(worst < 1.0e-5f, "attack changed by " + juce::String(worst, 7));
        expectCents(pitchOf(out), 50.0 * std::pow(2.0, 500.0 / 1200.0), 6.0, "Body");
    }

    void testNoAliasing()
    {
        beginTest("Pitching up does not alias; level is kept");
        juce::AudioBuffer<float> high(1, 44100), low(1, 44100);
        for (int i = 0; i < 44100; ++i)
        {
            high.setSample(0, i, static_cast<float>(0.5 * std::sin(juce::MathConstants<double>::twoPi * 15000.0 * i / 44100.0)));
            low.setSample(0, i, static_cast<float>(0.5 * std::sin(juce::MathConstants<double>::twoPi * 1000.0 * i / 44100.0)));
        }
        auto middleRms = [](const juce::AudioBuffer<float>& b)
            { return juce::Decibels::gainToDecibels(b.getRMSLevel(0, 2000, b.getNumSamples() - 4000)); };
        const float alias = middleRms(KickTune::render(high, 44100.0, {}, 1200.0, false, 0));   // 30 kHz: gone
        expect(alias < -70.0f, "15 kHz up an octave: " + juce::String(alias, 1) + " dB");
        for (double cents : { -500.0, 40.0, 1200.0 })
            expectWithinAbsoluteError(middleRms(KickTune::render(low, 44100.0, {}, cents, false, 0)), middleRms(low), 0.05f);
    }

    void testEdgeCases()
    {
        beginTest("Silence, noise-free tails, tiny buffers, speed");
        juce::AudioBuffer<float> silence(1, 20000);
        silence.clear();
        expect(pitchOf(silence) <= 0.0);
        for (int length : { 0, 1, 2, 7, 100 })
        {
            juce::AudioBuffer<float> tiny(1, length);
            tiny.clear();
            KickTune::analyse(tiny, 44100.0);
            const int end = KickTune::findTransientEnd(tiny, 44100.0);
            expect(end >= 0 && end <= length);
            KickTune::render(tiny, 44100.0, {}, 300.0, true, end);
        }

        const auto audio = kick(50.0, 2.0, 44100.0, 10.0, 2);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        KickTune::analyse(audio, 44100.0);
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        KickTune::render(audio, 44100.0, {}, 100.0, true, 200);
        logMessage("10 s stereo: analysis " + juce::String(t1 - t0, 0) + " ms, render "
                   + juce::String(juce::Time::getMillisecondCounterHiRes() - t1, 0) + " ms");
    }
};

static KickTuneTests kickTuneTests;
