/*
  ==============================================================================

    SamplerEngineTests.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    Time stretch: the playhead starts at the sample's start and stays with
    what is heard, at any speed. Tuning and time stretch reach held notes.
    Wavetables and single cycles: the oscillator's start phase, free-running at 0.
    Formants: kept when a vowel is transposed, and nothing else about it changed.
    Oversampling: what transposing, FM and drive add above the host's range does not fold back.

  ==============================================================================
*/

#include <juce_core/juce_core.h>
#include "Sampler/SamplerEngine.h"
#include <cmath>
#include <complex>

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
        testTuningWhileHeld();
        testStretchWhileHeld();
        testStretchSwitchIsSmooth();
        testOtherProgramsLeaveNotes();
        testFormantsKept();
        testFormantsAtRoot();
        testFormantsAttack();
        testFormantsSwitchIsSmooth();
        testAliasing();
        testOversamplingIsTransparent();
        testLoopSeam();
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
            engine.prepare(kRate);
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
            engine.prepare(kRate);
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
        /** Plays a note at sample offset; out starts where the note is heard. */
        void play(int note, int offset = 0)
        {
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::noteOn(1, note, 1.0f), offset);
            render(offset + 256, midi);
            out.erase(out.begin(), out.begin() + offset + sampler::SamplerEngine::kLatency);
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
            const int n = (int) (std::floor((double) out.size() * frequency / kRate) * kRate / frequency);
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
        const auto range = juce::FloatVectorOperations::findMinAndMax(o.out.data() + 32, (int) o.out.size() - 32);
        expectWithinAbsoluteError(range.getEnd(), 0.5f * 2.0f, 0.02f);   // four voices in phase, at 1/sqrt(4) each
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

    //==============================================================================
    // Formants

    static constexpr int kVowelFrames = 96000;

    /** A vowel: the harmonics of a pitch, louder around 700, 1100 and 2500 Hz. */
    static std::shared_ptr<sampler::SampleData> vowel(double pitch)
    {
        auto data = std::make_shared<sampler::SampleData>();
        data->sampleRate = kRate;
        data->audio.setSize(1, kVowelFrames);
        data->audio.clear();
        auto* x = data->audio.getWritePointer(0);
        for (int h = 1; h * pitch < 22000.0; ++h)
        {
            const double hz = h * pitch;
            double level = 0.03;
            for (double formant : { 700.0, 1100.0, 2500.0 })
                level += 1.0 / (1.0 + juce::square((hz - formant) / 120.0));
            level /= 1.0 + hz / 500.0;
            for (int i = 0; i < kVowelFrames; ++i)
                x[i] += (float) (level * std::cos(juce::MathConstants<double>::twoPi * std::fmod(hz * i / kRate, 1.0)));
        }
        data->audio.applyGain(0.5f / data->audio.getMagnitude(0, kVowelFrames));
        return data;
    }

    /** Plays a sample at its root plus some semitones, for a number of output samples. */
    static std::vector<float> play(std::shared_ptr<sampler::SampleData> data, int semitones, bool keep, bool stretch, int length,
                                   const sampler::EngineParams& params = {})
    {
        sampler::Zone zone;
        zone.sample = data;
        zone.formant = keep;
        zone.stretch = stretch;
        zone.prepare();
        auto program = std::make_shared<sampler::Program>();
        program->zones.push_back(zone);
        auto bank = std::make_shared<sampler::Bank>();
        bank->programs[0] = program;
        sampler::SamplerEngine engine;
        engine.prepare(kRate);
        engine.setBank(bank);
        juce::AudioBuffer<float> buffer(2, length);
        buffer.clear();
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60 + semitones, 1.0f), 0);
        engine.process(buffer, midi, params, {});
        return { buffer.getReadPointer(0), buffer.getReadPointer(0) + length };
    }

    /** The level (dB) of one frequency in a quarter of a second of sound. */
    static float levelAt(const float* x, double hz)
    {
        std::complex<double> sum;
        const int length = 12000;
        for (int i = 0; i < length; ++i)
            sum += (double) x[i] * (0.5 - 0.5 * std::cos(juce::MathConstants<double>::twoPi * i / length))
                 * std::polar(1.0, -juce::MathConstants<double>::twoPi * hz * i / kRate);
        return (float) (20.0 * std::log10(std::abs(sum) / length + 1.0e-9));
    }

    void testFormantsKept()
    {
        beginTest("Formants: Keep plays a vowel as if it were sung at the new pitch");
        const double root = 130.0;
        const auto sample = vowel(root);
        for (bool stretch : { false, true })
            for (int semitones : { -12, -3, 3, 12 })
            {
                const double pitch = root * std::pow(2.0, semitones / 12.0);
                const auto sung = vowel(pitch);
                auto error = [&](bool keep)   // of the harmonics up to 4 kHz, whatever the overall level
                {
                    const auto played = play(sample, semitones, keep, stretch, 36000);
                    std::vector<float> differences;
                    for (int h = 1; h * pitch < 4000.0; ++h)
                        differences.push_back(levelAt(played.data() + 20000, h * pitch) - levelAt(sung->audio.getReadPointer(0) + 20000, h * pitch));
                    float mean = 0.0f, squares = 0.0f;
                    for (float d : differences) mean += d / (float) differences.size();
                    for (float d : differences) squares += juce::square(d - mean) / (float) differences.size();
                    return std::sqrt(squares);
                };
                const float kept = error(true), shifted = error(false);
                logMessage(juce::String(semitones) + (stretch ? " stretched" : "") + ": kept within " + juce::String(kept, 1)
                           + " dB, shifted " + juce::String(shifted, 1) + " dB");
                expect(kept < (stretch ? 3.0f : 1.5f));
                expect(kept < 0.6f * shifted);
            }
    }

    void testFormantsAtRoot()
    {
        beginTest("Formants: at the root, Keep changes nothing");
        const auto sample = vowel(130.0);
        const auto kept = play(sample, 0, true, false, 20000), shifted = play(sample, 0, false, false, 20000);
        float difference = 0.0f;
        for (size_t i = 0; i < kept.size(); ++i)
            difference = juce::jmax(difference, std::abs(kept[i] - shifted[i]));
        expect(difference < 1.0e-5f, juce::String(difference));
    }

    void testFormantsAttack()
    {
        beginTest("Formants: Keep has no latency and does not smear an attack");
        auto sample = std::make_shared<sampler::SampleData>();
        sample->sampleRate = kRate;
        sample->audio.setSize(1, 48000);
        sample->audio.clear();
        juce::Random random(1);
        for (int i = 12000; i < 48000; ++i)
            sample->audio.setSample(0, i, (random.nextFloat() - 0.5f) * std::exp(-(float) (i - 12000) / 3000.0f));
        for (int semitones : { -12, 12 })
        {
            const auto played = play(sample, semitones, true, false, 30000);
            const int onset = semitones > 0 ? 6000 : 24000;
            float before = 0.0f, after = 0.0f;
            for (int i = 0; i < 480; ++i)
            {
                before += juce::square(played[(size_t) (onset - 8 - i)]);
                after += juce::square(played[(size_t) (onset + i)]);
            }
            expect(after > 0.0f && before < 1.0e-6f * after, juce::String(before / after));
        }
    }

    void testFormantsSwitchIsSmooth()
    {
        beginTest("Formants switched while a note is held: heard at once, no click");
        for (bool on : { true, false })
        for (int blocks : { 75, 76, 77, 78 })   // at different points of the wave
        {
            HeldTone p(false);
            p.params.tune = 12.0f;
            p.zone.formant = ! on;
            p.zone.prepare();
            p.publish();
            p.renderTo(p.samples + blocks * kBlock);
            p.zone.formant = on;
            p.zone.prepare();
            p.publish();
            float previous = 0.0f, step = 0.0f, peak = 0.0f;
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
                    peak = juce::jmax(peak, std::abs(x));
                }
            }
            expect(step < 1.5f * peak * juce::MathConstants<float>::twoPi * 880.0f / (float) kRate, juce::String(step / peak));
        }
    }

    static std::shared_ptr<sampler::SampleData> tone(double hz)
    {
        auto data = std::make_shared<sampler::SampleData>();
        data->sampleRate = kRate;
        data->audio.setSize(1, 48000);
        for (int i = 0; i < 48000; ++i)
            data->audio.setSample(0, i, (float) (0.5 * std::sin(juce::MathConstants<double>::twoPi * std::fmod(hz * i / kRate, 1.0))));
        return data;
    }

    void testAliasing()
    {
        beginTest("Oversampling: transposing, FM, filters and drive do not alias");
        // The level of an alias against the tone's own, dB
        auto alias = [this](const juce::String& what, double played, double sample, int semitones, const sampler::EngineParams& params, double at)
        {
            const auto out = play(tone(sample), semitones, false, false, 20000, params);
            const auto reference = play(tone(1000.0), 0, false, false, 20000);
            const float level = levelAt(out.data() + 4000, at) - levelAt(reference.data() + 4000, 1000.0);
            logMessage(what + ": " + juce::String(played) + " Hz folded to " + juce::String(at) + " Hz at " + juce::String(level, 1) + " dB");
            return level;
        };
        expect(alias("an octave up", 30000.0, 15000.0, 12, {}, 18000.0) < -80.0f);

        sampler::EngineParams driven;
        driven.filters[0].kind = sampler::FilterKind::LP12;
        driven.filters[0].cutoff = 20000.0f;
        driven.filters[0].drive = 6.0f;
        for (bool afterAmp : { false, true })
        {
            driven.driveAfterAmp = afterAmp;
            expect(alias(afterAmp ? "drive after the amp" : "drive", 45000.0, 9000.0, 0, driven, 3000.0) < -80.0f);
        }

        sampler::EngineParams fm;      // the modulator at the root, middle C, times the ratio
        fm.fmAmount = 1.0f;
        fm.fmRatio = 16.0f;
        const double modulator = hz(60) * 16.0, sideband = hz(60) + 8.0 * modulator;
        expect(alias("FM", sideband, hz(60), 0, fm, kRate - sideband) < -60.0f);
    }

    void testOversamplingIsTransparent()
    {
        beginTest("Oversampling: the sound itself is as it was, up to 18 kHz");
        const auto reference = play(tone(1000.0), 0, false, false, 20000);
        for (double hz : { 50.0, 5000.0, 12000.0, 18000.0 })
        {
            const auto out = play(tone(hz), 0, false, false, 20000);
            expectWithinAbsoluteError(levelAt(out.data() + 4000, hz) - levelAt(reference.data() + 4000, 1000.0), 0.0f, 0.1f);
        }
    }

    void testLoopSeam()
    {
        beginTest("A loop's end runs into its start, whatever comes before the loop");
        // A 480 Hz sine looped by the cycle, noise before it
        auto data = tone(480.0);
        juce::Random random(1);
        for (int i = 0; i < 1000; ++i)
            data->audio.setSample(0, i, random.nextFloat() - 0.5f);
        sampler::Zone zone;
        zone.sample = data;
        zone.loop = LoopEdit::makeInitial(48000, true, 1000, 1100, false, 0, 0);
        zone.prepare();
        auto program = std::make_shared<sampler::Program>();
        program->zones.push_back(zone);
        auto bank = std::make_shared<sampler::Bank>();
        bank->programs[0] = program;
        sampler::SamplerEngine engine;
        engine.prepare(kRate);
        engine.setBank(bank);
        juce::AudioBuffer<float> buffer(2, 20000);
        buffer.clear();
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 67, 1.0f), 0);
        engine.process(buffer, midi, {}, {});
        const double played = 480.0 * std::pow(2.0, 7.0 / 12.0);
        const auto* x = buffer.getReadPointer(0) + 4000;
        for (int harmonic : { 2, 3, 5 })
            expect(levelAt(x, played * harmonic) - levelAt(x, played) < -80.0f, juce::String(harmonic) + ": " + juce::String(levelAt(x, played * harmonic) - levelAt(x, played), 1) + " dB");
    }
};

static SamplerEngineTests samplerEngineTests;
