/*
  ==============================================================================

    SamplerEngineTests.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    Time stretch: the playhead starts at the sample's start and stays with
    what is heard, at any speed. Tuning and time stretch reach held notes.

  ==============================================================================
*/

#include <juce_core/juce_core.h>
#include "Sampler/SamplerEngine.h"
#include <cmath>

class SamplerEngineTests : public juce::UnitTest
{
public:
    SamplerEngineTests() : juce::UnitTest("SamplerEngine", "DSP") {}

    void runTest() override
    {
        testPlayheadStarts();
        testPlayheadMatchesSound();
        testSpeedChange();
        testLoop();
        testUnisonAdded();
        testTuningWhileHeld();
        testStretchWhileHeld();
        testStretchSwitchIsSmooth();
        testOtherProgramsLeaveNotes();
    }

private:
    static constexpr double kRate = 48000.0;
    static constexpr int kBlock = 64, kFrames = 96000, kOnset = 24000;

    /** Plays one note of a sample that is silent up to kOnset, then a tone. */
    struct Player
    {
        sampler::SamplerEngine engine;
        sampler::EngineParams params;
        sampler::Transport transport;
        bool started = false;
        int samples = 0;            // rendered so far

        explicit Player(float speed, bool loop = false)
        {
            auto data = std::make_shared<sampler::SampleData>();
            data->sampleRate = kRate;
            data->audio.setSize(1, kFrames);
            data->audio.clear();
            for (int i = kOnset; i < kFrames; ++i)
                data->audio.setSample(0, i, 0.5f * std::sin(juce::MathConstants<float>::twoPi * 440.0f * (float) i / (float) kRate));
            sampler::Zone zone;
            zone.sample = data;
            zone.stretch = true;
            zone.bpm = 120.0f;
            zone.loop.totalSamples = zone.loop.sampleEnd = kFrames;
            zone.loop.loopOn = loop;
            zone.loop.loopStart = 4000;
            zone.loop.loopEnd = 20000;
            zone.prepare();
            auto program = std::make_shared<sampler::Program>();
            program->zones.push_back(zone);
            auto bank = std::make_shared<sampler::Bank>();
            bank->programs[0] = program;
            engine.prepare(kRate, kBlock);
            engine.setBank(bank);
            params.speed = speed;
        }

        /** Renders a block (the first starts the note); its peak. */
        float render()
        {
            juce::AudioBuffer<float> buffer(2, kBlock);
            buffer.clear();
            juce::MidiBuffer midi;
            if (! std::exchange(started, true))
                midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
            engine.process(buffer, midi, params, transport);
            samples += kBlock;
            return buffer.getMagnitude(0, kBlock);
        }

        void renderTo(int sample) { while (samples < sample) render(); }
        float playhead(int voice = 0) const { return engine.playheads[(size_t) voice].position.load(); }
    };

    void testPlayheadStarts()
    {
        beginTest("Stretched: the playhead starts at the sample's start and moves at the speed");
        for (float speed : { 0.25f, 0.5f, 1.0f, 2.0f })
        {
            Player p(speed);
            p.render();
            expectWithinAbsoluteError(p.playhead(), speed * kBlock, 2.0f);
            p.renderTo(24000);
            expectWithinAbsoluteError(p.playhead(), speed * (float) p.samples, 2.0f);
        }
    }

    void testPlayheadMatchesSound()
    {
        beginTest("Stretched: a sound is heard when the playhead reaches it");
        auto check = [this](Player& p, float speed)
        {
            while (p.render() < 0.05f && p.samples < 10 * (int) kRate) {}
            // The stretcher's blocks (120 ms) smear an onset
            const float tolerance = 0.06f * (float) kRate * juce::jmax(1.0f, speed);
            logMessage("speed " + juce::String(speed) + ": heard at " + juce::String(p.playhead()) + " of " + juce::String(kOnset));
            expectWithinAbsoluteError(p.playhead(), (float) kOnset, tolerance);
        };
        for (float speed : { 0.25f, 1.0f, 2.0f })
        {
            Player p(speed);
            check(p, speed);
        }
        Player synced(1.0f);   // the host's tempo sets the speed, not the knob
        synced.params.speedSync = true;
        synced.transport.bpm = 60.0;
        synced.render();
        expectWithinAbsoluteError(synced.playhead(), 0.5f * kBlock, 2.0f);
        check(synced, 0.5f);
    }

    void testSpeedChange()
    {
        beginTest("Stretched: the playhead stays with the sound after the speed changes");
        for (auto [from, to] : { std::pair { 0.25f, 2.0f }, std::pair { 2.0f, 0.25f } })
        {
            Player p(from), steady(to);
            p.renderTo(4800);
            p.params.speed = to;
            float last = p.playhead();
            while (p.render() < 0.05f && p.samples < 10 * (int) kRate)
            {
                expect(p.playhead() >= last, "never moves back");
                last = p.playhead();
            }
            while (steady.render() < 0.05f && steady.samples < 10 * (int) kRate) {}
            expectWithinAbsoluteError(p.playhead(), steady.playhead(), 0.03f * (float) kRate * juce::jmax(1.0f, to));
        }
    }

    void testLoop()
    {
        beginTest("Stretched: the playhead stays in the loop");
        Player p(1.0f, true);
        p.renderTo(20000 + 8000);
        expectWithinAbsoluteError(p.playhead(), 4000.0f + (float) (p.samples - 20000), 2.0f);
    }

    void testUnisonAdded()
    {
        beginTest("Stretched: a unison voice added to a held note starts where the note is heard");
        Player p(0.25f);
        p.renderTo(24000);
        p.params.unisonVoices = 2;
        p.render();
        expect(p.engine.playheads[1].zone.load() == 0);
        expectWithinAbsoluteError(p.playhead(1), p.playhead(0), 2.0f);
    }

    /** A held 440 Hz tone (kOnset passed), whose zone is edited as the editor does it. */
    struct HeldTone : Player
    {
        sampler::Zone zone;

        explicit HeldTone(bool stretch, bool stretchAll = false) : Player(1.0f)
        {
            auto data = std::make_shared<sampler::SampleData>();
            data->sampleRate = kRate;
            data->audio.setSize(1, 10 * (int) kRate);
            for (int i = 0; i < data->audio.getNumSamples(); ++i)
                data->audio.setSample(0, i, 0.5f * (float) std::sin(juce::MathConstants<double>::twoPi * 440.0 * i / kRate));
            zone.sample = data;
            zone.stretch = stretch;
            zone.bpm = 120.0f;
            zone.prepare();
            params.stretchAll = stretchAll;
            publish();
            renderTo(24000);
        }

        void publish(int extraZones = 0)
        {
            auto program = std::make_shared<sampler::Program>();
            program->zones.assign((size_t) (1 + extraZones), zone);
            auto bank = std::make_shared<sampler::Bank>();
            bank->programs[0] = program;
            engine.setBank(bank);
        }

        /** The frequency heard, a quarter of a second from now (the stretcher's latency), by its zero crossings. */
        float frequency()
        {
            renderTo(samples + 12000);
            double first = -1.0, last = 0.0;
            int crossings = 0;
            float previous = 0.0f;
            for (int block = 0; block < 300; ++block)
            {
                juce::AudioBuffer<float> buffer(2, kBlock);
                buffer.clear();
                engine.process(buffer, {}, params, transport);
                for (int i = 0; i < kBlock; ++i)
                {
                    const float x = buffer.getSample(0, i);
                    if (previous < 0.0f && x >= 0.0f)
                    {
                        last = samples + i + previous / (previous - x);
                        if (first < 0.0) first = last; else ++crossings;
                    }
                    previous = x;
                }
                samples += kBlock;
            }
            return crossings > 0 ? (float) (crossings * kRate / (last - first)) : 0.0f;
        }

        /** How fast the playhead moves, in sample frames per output sample. */
        float rate()
        {
            renderTo(samples + 12000);
            const float from = playhead();
            const int start = samples;
            renderTo(samples + 12000);
            return (playhead() - from) / (float) (samples - start);
        }
    };

    void testTuningWhileHeld()
    {
        beginTest("Tuning edited while a note is held is heard");
        for (bool stretch : { false, true })
        {
            HeldTone p(stretch);
            expectWithinAbsoluteError(p.frequency(), 440.0f, 3.0f);
            p.zone.tuneCents = 700;
            p.publish();
            expectWithinAbsoluteError(p.frequency(), 659.3f, 4.0f);
            p.zone.root = 72;
            p.publish();
            expectWithinAbsoluteError(p.frequency(), 329.6f, 3.0f);
            p.params.tune = 12.0f;
            expectWithinAbsoluteError(p.frequency(), 659.3f, 4.0f);
            p.params.fine = 100.0f;
            expectWithinAbsoluteError(p.frequency(), 698.5f, 4.0f);
        }
    }

    void testStretchWhileHeld()
    {
        beginTest("Time stretch switched and set while a note is held is heard");
        for (bool all : { false, true })   // the Time Stretch switch, or the zone's own
        {
            HeldTone p(false);
            p.params.speed = 0.5f;
            expectWithinAbsoluteError(p.rate(), 1.0f, 0.01f);
            auto set = [&](bool on)
            {
                if (all)
                    p.params.stretchAll = on;
                else
                {
                    p.zone.stretch = on;
                    p.publish();
                }
            };
            set(true);
            expectWithinAbsoluteError(p.rate(), 0.5f, 0.01f);
            p.params.speed = 0.25f;
            expectWithinAbsoluteError(p.rate(), 0.25f, 0.01f);
            expectWithinAbsoluteError(p.frequency(), 440.0f, 3.0f);
            p.params.speedSync = true;   // 120 BPM in the host
            p.zone.bpm = 240.0f;
            p.publish();
            expectWithinAbsoluteError(p.rate(), 0.5f, 0.01f);
            set(false);
            expectWithinAbsoluteError(p.rate(), 1.0f, 0.01f);
        }
    }

    void testStretchSwitchIsSmooth()
    {
        beginTest("Time stretch switched while a note is held: no gap, jump or click");
        for (bool on : { true, false })
        {
            HeldTone p(! on);
            const float before = p.playhead();
            p.zone.stretch = on;
            p.publish();
            float previous = 0.0f, step = 0.0f;
            for (int block = 0; block < 100; ++block)
            {
                juce::AudioBuffer<float> buffer(2, kBlock);
                buffer.clear();
                p.engine.process(buffer, {}, p.params, p.transport);
                for (int i = 0; i < kBlock; ++i)
                {
                    const float x = buffer.getSample(0, i);
                    if (block + i > 0)
                        step = juce::jmax(step, std::abs(x - previous));
                    previous = x;
                }
                if (block > 20)
                    expect(p.engine.playheads[1].zone.load() == -1, "one voice is left");
            }
            // The steepest step of the tone itself, at the level it is played
            const float level = 0.5f * juce::Decibels::decibelsToGain(p.params.volumeDb);
            const float steepest = level * juce::MathConstants<float>::twoPi * 440.0f / (float) kRate;
            logMessage("largest step " + juce::String(step / steepest) + " of the tone's own");
            expect(step < 1.5f * steepest);
            expectWithinAbsoluteError(p.playhead(), before + 100.0f * kBlock, 4.0f);
        }
    }

    void testOtherProgramsLeaveNotes()
    {
        beginTest("A held note keeps its tuning when its program is replaced or its zones change places");
        HeldTone p(false);
        p.zone.tuneCents = 700;
        p.publish(1);
        expectWithinAbsoluteError(p.frequency(), 440.0f, 3.0f);
        auto other = std::make_shared<sampler::SampleData>(*p.zone.sample);
        p.zone.sample = other;
        p.publish();
        expectWithinAbsoluteError(p.frequency(), 440.0f, 3.0f);
    }
};

static SamplerEngineTests samplerEngineTests;
