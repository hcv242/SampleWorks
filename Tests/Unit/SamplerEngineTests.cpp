/*
  ==============================================================================

    SamplerEngineTests.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    Time stretch: the playhead starts at the sample's start and stays with
    what is heard, at any speed.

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
};

static SamplerEngineTests samplerEngineTests;
