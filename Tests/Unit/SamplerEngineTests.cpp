/*
  ==============================================================================

    SamplerEngineTests.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    Time stretch: the playhead starts at the sample's start and stays with
    what is heard, at any speed. Wavetables and single cycles: the oscillator's
    start phase, free-running at 0.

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
        testStartPhase();
        testFreeRunning();
        testStartPhaseUnison();
        testStartPhaseLegato();
        testSingleCycleFiles();
        testSingleCycleInstrumentZones();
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

    /** Notes of a one-cycle sine, 600 samples long (no envelope, filters or level changes). */
    struct Oscillator
    {
        sampler::SamplerEngine engine;
        sampler::EngineParams params;
        std::vector<float> out;

        Oscillator()
        {
            sampler::Zone zone;
            zone.sample = cycle(600, 1);
            zone.wavetableFrame = 600;
            zone.prepare();
            auto program = std::make_shared<sampler::Program>();
            program->zones.push_back(zone);
            auto bank = std::make_shared<sampler::Bank>();
            bank->programs[0] = program;
            engine.prepare(kRate, kBlock);
            engine.setBank(bank);
            params.volumeDb = 0.0f;
            params.velocity = 0.0f;
            params.amp.attack = 0.0f;
            params.amp.release = 0.0f;
        }

        void render(int samples, const juce::MidiBuffer& midi = {})
        {
            juce::AudioBuffer<float> buffer(2, samples);
            buffer.clear();
            engine.process(buffer, midi, params, {});
            out.assign(buffer.getReadPointer(0), buffer.getReadPointer(0) + samples);
        }
        /** Plays a note at sample offset; out starts at the note. */
        void play(int note, int offset = 0)
        {
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::noteOn(1, note, 1.0f), offset);
            render(offset + 256, midi);
            out.erase(out.begin(), out.begin() + offset);
        }
        void stop(int note)
        {
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::noteOff(1, note), 0);
            render(256, midi);
        }
        /** The phase (0..1) of the sine at out's start, by correlation over whole periods. */
        double phase(double frequency) const
        {
            const int n = (int) (std::floor(256 * frequency / kRate) * kRate / frequency);
            double s = 0, c = 0;
            for (int i = 0; i < n; ++i)
            {
                const double w = juce::MathConstants<double>::twoPi * frequency * i / kRate;
                s += out[(size_t) i] * std::sin(w);
                c += out[(size_t) i] * std::cos(w);
            }
            const double p = std::atan2(c, s) / juce::MathConstants<double>::twoPi;
            return p - std::floor(p);
        }
    };

    /** A sine of the cycles given. */
    static std::shared_ptr<sampler::SampleData> cycle(int length, int cycles)
    {
        auto data = std::make_shared<sampler::SampleData>();
        data->sampleRate = 44100.0;
        data->audio.setSize(1, length);
        for (int i = 0; i < length; ++i)
            data->audio.setSample(0, i, 0.5f * std::sin(juce::MathConstants<float>::twoPi * (float) (i * cycles) / (float) length));
        return data;
    }
    static double hz(int note) { return juce::MidiMessage::getMidiNoteInHertz(note); }
    /** How far apart two phases are, round the cycle. */
    static double apart(double a, double b) { const double d = std::abs(a - b); return std::min(d, 1.0 - d); }

    void testStartPhase()
    {
        beginTest("Oscillator: above 0, every key press starts at the start phase");
        for (float degrees : { 1.0f, 90.0f, 200.0f, 360.0f })
            for (int note : { 76, 88 })
            {
                Oscillator o;
                o.params.startPhase = degrees;
                for (int offset : { 0, 37, 101 })
                {
                    o.play(note, offset);
                    expect(apart(o.phase(hz(note)), degrees / 360.0) < 0.01,
                           juce::String(degrees) + " degrees, note " + juce::String(note) + ": started at " + juce::String(o.phase(hz(note)) * 360.0));
                    o.stop(note);
                }
            }
    }

    void testFreeRunning()
    {
        beginTest("Oscillator: at 0 it runs free, a note starting where the oscillator has got to");
        const int note = 77;
        Oscillator o;
        double first = 0.0;
        int at = 0;
        bool moved = false;
        for (int offset : { 0, 37, 101, 13 })
        {
            o.play(note, offset);
            at += offset;
            const double expected = at * hz(note) / kRate;
            const double phase = o.phase(hz(note));
            expect(apart(phase, expected - std::floor(expected)) < 0.01, "at sample " + juce::String(at));
            if (offset == 0) first = phase;
            moved = moved || apart(phase, first) > 0.05;
            o.stop(note);
            at += 512;
        }
        expect(moved);
    }

    void testStartPhaseUnison()
    {
        beginTest("Oscillator: Classic unison voices all start at the start phase");
        Oscillator o;
        o.params.startPhase = 90.0f;
        o.params.unisonVoices = 4;
        o.params.unisonDetune = 0.0f;
        o.params.unisonSpread = 0.0f;
        o.render(100);
        o.play(76);
        expect(apart(o.phase(hz(76)), 0.25) < 0.01);
        expectWithinAbsoluteError(o.out[0], 0.5f * 2.0f, 0.02f);   // four voices in phase, at 1/sqrt(4) each
    }

    void testStartPhaseLegato()
    {
        beginTest("Oscillator: a legato note carries on the cycle");
        Oscillator o;
        o.params.startPhase = 90.0f;
        o.params.legato = true;
        o.play(76);
        const double expected = 0.25 + 256 * hz(76) / kRate;
        o.play(83);
        expect(apart(o.phase(hz(83)), expected - std::floor(expected)) < 0.01);
    }

    void testSingleCycleFiles()
    {
        beginTest("Single cycles: which files' samples are taken for one");
        auto looks = [](const sampler::SampleData& s, bool loop = false, int start = 0, int end = 0)
        {
            return sampler::looksLikeSingleCycle(s, LoopEdit::makeInitial(s.audio.getNumSamples(), loop, start, end, false, 0, 0));
        };
        expect(looks(*cycle(600, 1)));
        expect(looks(*cycle(4096, 1)));
        expect(looks(*cycle(600, 1), true, 0, 600));
        expect(! looks(*cycle(600, 1), true, 200, 400), "a loop within it");
        expect(! looks(*cycle(8000, 1)), "too long");
        auto hit = cycle(2000, 20);
        for (int i = 0; i < 2000; ++i)
            hit->audio.applyGain(i, 1, std::exp(-(float) i / 200.0f));
        expect(! looks(*hit), "dies away");
        sampler::SampleData silence;
        silence.audio.setSize(1, 600);
        silence.audio.clear();
        expect(! looks(silence), "silent");

        // From a file
        const auto file = juce::File::createTempFile(".wav");
        {
            const auto data = cycle(600, 1);
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(file);
            juce::WavAudioFormat wav;
            auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions().withSampleRate(44100.0).withNumChannels(1).withBitsPerSample(16));
            writer->writeFromAudioSampleBuffer(data->audio, 0, 600);
        }
        sampler::Program program;
        expect(sampler::addAudioFiles({ file }, program).wasOk());
        expect(program.zones.size() == 1 && program.zones[0].isSingleCycle());
        file.deleteFile();
    }

    void testSingleCycleInstrumentZones()
    {
        beginTest("Single cycles: an instrument's zone becomes one at its root's pitch, its tuning kept");
        auto zoneOf = [](int root, int cycles, int tune)
        {
            sampler::Zone z;
            z.sample = cycle(600, cycles);      // 73.5 Hz: D1 (38) + 1.7 cents
            z.root = root;
            z.tuneCents = tune;
            z.loop = LoopEdit::makeInitial(600, true, 0, 600, false, 0, 0);
            sampler::detectSingleCycle(z);
            z.prepare();
            return z;
        };
        expect(zoneOf(38, 1, 0).isSingleCycle());
        expectEquals(zoneOf(38, 1, 0).tuneCents, 2);
        expectEquals(zoneOf(38, 1, 10).tuneCents, 12);
        expect(! zoneOf(50, 2, 0).isWavetable(), "two cycles");
        expect(! zoneOf(60, 1, 0).isWavetable(), "transposed");
    }
};

static SamplerEngineTests samplerEngineTests;
