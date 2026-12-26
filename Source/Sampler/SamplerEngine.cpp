/*
  ==============================================================================

    SamplerEngine.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerEngine.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace sampler
{

using Stretch = signalsmith::stretch::SignalsmithStretch<float>;

//==============================================================================
// Envelope: attack, decay and release reach their targets in the times set,
// each along its curve (logarithmic, linear or exponential)

void Envelope::set(const EngineParams::Env& e)
{
    const double sr = m_sampleRate;
    auto step = [sr](float seconds) { return seconds > 0.0005f ? (float) (1.0 / (seconds * sr)) : 1.0f; };
    m_attackStep = step(e.attack);
    m_decayStep = step(e.decay);
    m_releaseStep = step(e.release);
    m_sustain = juce::jlimit(0.0f, 1.0f, e.sustain);
    m_attackCurve = e.attackCurve;
    m_decayCurve = e.decayCurve;
    m_releaseCurve = e.releaseCurve;
}

float Envelope::next()
{
    switch (m_stage)
    {
        case Stage::Idle:
            return 0.0f;
        case Stage::Attack:
            m_time += m_attackStep;
            if (m_time >= 1.0f)
            {
                m_level = 1.0f;
                m_stage = Stage::Decay;
                m_time = 0.0f;
            }
            else
                m_level = m_from + (1.0f - m_from) * envelopeCurve(m_time, m_attackCurve, true);
            break;
        case Stage::Decay:
            m_time += m_decayStep;
            if (m_time >= 1.0f)
            {
                m_level = m_sustain;
                m_stage = Stage::Sustain;
            }
            else
                m_level = 1.0f - (1.0f - m_sustain) * envelopeCurve(m_time, m_decayCurve, false);
            break;
        case Stage::Sustain:
            m_level = m_sustain;
            break;
        case Stage::Release:
            m_time += m_releaseStep;
            if (m_time >= 1.0f || m_from <= 0.0f)
            {
                m_level = 0.0f;
                m_stage = Stage::Idle;
            }
            else
                m_level = m_from * (1.0f - envelopeCurve(m_time, m_releaseCurve, false));
            break;
    }
    return m_level;
}

//==============================================================================
// Reading a zone's sample

namespace
{
    /** Windowed sinc interpolation: flat to 20 kHz at 44.1 kHz. (Oversampled, even a note at
        the sample's own pitch is read between its frames, where a short interpolator dulls it.) */
    struct SincTable
    {
        static constexpr int kTaps = 24, kBefore = kTaps / 2 - 1;    // the frame read is the last of the first half
        static constexpr int kPhases = 256;
        using Weights = std::array<float, kTaps>;
        std::array<Weights, kPhases + 1> phases;

        SincTable()
        {
            constexpr double cutoff = 0.51, beta = 5.0;     // of the sample's rate; the Kaiser window's shape
            auto bessel = [](double x)
            {
                double sum = 1.0, term = 1.0;
                for (int k = 1; k < 30; ++k)
                    sum += term *= juce::square(x / (2.0 * k));
                return sum;
            };
            for (int p = 0; p <= kPhases; ++p)
            {
                std::array<double, kTaps> h;
                double sum = 0.0;
                for (int k = 0; k < kTaps; ++k)
                {
                    const double x = k - kBefore - (double) p / kPhases;
                    const double w = juce::jmax(0.0, 1.0 - juce::square(x / (kTaps / 2)));
                    const double angle = juce::MathConstants<double>::twoPi * cutoff * x;
                    h[(size_t) k] = (std::abs(angle) < 1.0e-9 ? 1.0 : std::sin(angle) / angle) * bessel(beta * std::sqrt(w));
                    sum += h[(size_t) k];
                }
                for (int k = 0; k < kTaps; ++k)
                    phases[(size_t) p][(size_t) k] = (float) (h[(size_t) k] / sum);
            }
        }

        Weights at(float t) const
        {
            const float x = t * (float) kPhases;
            const int p = juce::jmin(kPhases - 1, (int) x);
            const auto& a = phases[(size_t) p];
            const auto& b = phases[(size_t) p + 1];
            Weights w;
            for (size_t k = 0; k < kTaps; ++k)
                w[k] = a[k] + (b[k] - a[k]) * (x - (float) p);
            return w;
        }
    };
    const SincTable sincTable;

    /** The frames the interpolation needs, from frame first on: the sample's own where they are
        in one piece, else put together in buffer, with the forward loop wrapped and its
        crossfade in. looped: before the loop's start comes its end. */
    inline const float* framesFrom(const Zone& z, int ch, juce::int64 first, bool looped, SincTable::Weights& buffer)
    {
        constexpr int count = SincTable::kTaps;
        const auto& audio = z.sample->audio;
        const float* x = audio.getReadPointer(juce::jmin(ch, audio.getNumChannels() - 1));
        const juce::int64 total = audio.getNumSamples();
        const bool forwardLoop = z.hasLoop() && z.loopMode == LoopMode::Forward;
        const juce::int64 start = forwardLoop ? z.loop.loopStart : 0, end = forwardLoop ? z.loop.loopEnd : total;
        const juce::int64 fade = forwardLoop && z.crossfade != nullptr ? z.crossfade->getNumSamples() : 0;
        const float* faded = fade > 0 ? z.crossfade->getReadPointer(juce::jmin(ch, z.crossfade->getNumChannels() - 1)) : nullptr;
        if (first >= (looped ? start : 0) && first + count <= juce::jmin(total, end - fade))
            return x + first;
        if (fade > 0 && first >= end - fade && first + count <= end)
            return faded + (first - (end - fade));

        juce::int64 i = first;
        if (forwardLoop && i >= end)
            i = start + (i - start) % (end - start);
        else if (forwardLoop && looped && i < start)
            i = end - 1 - (start - 1 - i) % (end - start);
        for (auto& frame : buffer)
        {
            frame = fade > 0 && i >= end - fade ? faded[i - (end - fade)] : x[juce::jlimit<juce::int64>(0, total - 1, i)];
            if (++i == end && forwardLoop)
                i = start;
        }
        return buffer.data();
    }

    /** The sound at a fractional frame (r: the left channel's when the sample is mono). */
    inline void interpolate(const Zone& z, double position, bool looped, float& l, float& r)
    {
        const auto i = (juce::int64) std::floor(position);
        const auto weights = sincTable.at((float) (position - (double) i));
        const bool fromLoop = looped && i >= z.loop.loopStart;
        auto channel = [&](int ch)
        {
            SincTable::Weights buffer;
            const float* x = framesFrom(z, ch, i - SincTable::kBefore, fromLoop, buffer);
            std::array<float, 4> sums {};
            for (size_t k = 0; k < SincTable::kTaps; k += 4)
                for (size_t lane = 0; lane < 4; ++lane)
                    sums[lane] += weights[k + lane] * x[k + lane];
            return sums[0] + sums[1] + sums[2] + sums[3];
        };
        l = channel(0);
        r = z.sample->audio.getNumChannels() > 1 ? channel(1) : l;
    }

    float lfoShapeValue(LfoShape shape, double phase, float held, float from, float to)
    {
        const float p = (float) phase;
        switch (shape)
        {
            case LfoShape::Sine:         return 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * p);
            case LfoShape::Triangle:     return p < 0.5f ? p * 2.0f : 2.0f - p * 2.0f;
            case LfoShape::SawUp:        return p;
            case LfoShape::SawDown:      return 1.0f - p;
            case LfoShape::Square:       return p < 0.5f ? 1.0f : 0.0f;
            case LfoShape::SampleHold:   return held;
            case LfoShape::SmoothRandom: return from + (to - from) * (0.5f - 0.5f * std::cos(juce::MathConstants<float>::pi * p));
            default:                     return 0.0f;
        }
    }

    /** A unison voice's detune (semitones), pan and level, from its place in its stack. */
    struct UnisonPlace { float detune = 0, pan = 0, gain = 1; };
    UnisonPlace unisonPlace(const EngineParams& params, int index, int size, float randomValue)
    {
        UnisonPlace p;
        // Spread evenly from -1 to +1 across the stack; louder stacks turned down
        const float t = size > 1 ? (float) index / (float) (size - 1) * 2.0f - 1.0f : 0.0f;
        p.detune = t * params.unisonDetune / 100.0f;
        p.pan = t * params.unisonSpread;
        p.gain = 1.0f / std::sqrt((float) juce::jmax(1, size));
        if (size > 1 && params.unisonMode == UnisonMode::Random)
            p.detune = randomValue * params.unisonDetune / 100.0f;
        else if (size > 1 && params.unisonMode == UnisonMode::Octaves)
        {
            static constexpr float octaves[] = { 0.0f, 12.0f, -12.0f, 0.0f, 12.0f, -12.0f, 24.0f, 0.0f };
            p.detune += octaves[index & 7];
        }
        return p;
    }

    /** The modulations of a sub-block. */
    struct Mods
    {
        float pitch = 0, position = 0, cutoff[2] {}, resonance[2] {}, envDepth[2] {}, shape[2] {}, keyTrack[2] {}, env[4][4] {}, drive = 0, volume = 1, pan = 0, fm = 0;
    };

    constexpr float kNotModulated = std::numeric_limits<float>::quiet_NaN();

    /** The destinations something is routed to (an LFO or a matrix slot, its amount not 0). */
    std::array<bool, (size_t) ModDest::Count> routedDestinations(const EngineParams& params)
    {
        std::array<bool, (size_t) ModDest::Count> routed {};
        for (const auto& l : params.lfos)
            if (l.amount != 0.0f)
                routed[(size_t) l.dest] = true;
        for (const auto& s : params.matrix)
            if (s.source != ModSource::Off && s.amount != 0.0f)
                routed[(size_t) s.dest] = true;
        return routed;
    }
}

//==============================================================================
// Voice

struct SamplerEngine::Voice
{
    bool active = false;
    int note = 60;
    int channel = 1;            // MIDI channel (MPE: the note's own)
    float velocity = 1.0f;
    juce::uint64 order = 0;
    std::shared_ptr<const Program> program;
    const Zone* zone = nullptr;
    int zoneIndex = -1;
    int programSlot = 0;
    // The zone's tuning and time stretch, as last edited: unlike the rest of the
    // zone, edits to them reach the note while it sounds (setBank)
    int root = 60, tuneCents = 0;
    bool zoneStretch = false;
    std::shared_ptr<const FormantMap> formants;   // null: they move with the pitch
    float bpm = 0.0f;

    double position = 0.0;      // where the sample is read, in frames
    int direction = 1;
    bool looped = false;        // the read point has been round the loop
    // Where the sample is heard: the read point, but for stretched zones, whose
    // stretcher reads ahead of its output
    double heardPosition = 0.0;
    int heardDirection = 1;
    bool released = false, heldByPedal = false;
    float pitch = 60.0f, targetPitch = 60.0f;
    // Unison: the stack (the note and zone) this voice is part of, its place in it
    // (0..stackSize-1) and its own random detune (-1..1, Random mode). The detune,
    // pan and level glide toward targets, so a change to the knobs reaches a held
    // note without steps
    juce::uint64 stack = 0;
    int unisonIndex = 0, stackSize = 1;
    float unisonRandom = 0.0f;
    float unisonDetune = 0.0f, unisonPan = 0.0f, unisonGain = 1.0f;
    float unisonDetuneTarget = 0.0f, unisonPanTarget = 0.0f, unisonGainTarget = 1.0f;
    int stealSamples = 0;       // > 0: fading out (to make room, or taken out of a unison stack)
    int stealLength = kStealLength;
    static constexpr int kStealLength = 96;
    int fadeInSamples = 0, fadeInLength = 1;   // > 0: fading in (added to a unison stack while sounding)

    Envelope amp, filterEnv, pitchEnv, positionEnv;
    std::array<FilterSlot, 2> filters;

    FormantFilter formantFilter;

    // Time-stretch
    bool stretched = false;
    std::unique_ptr<Stretch> stretch;
    std::vector<float> inL, inR, seekL, seekR;
    double inputCarry = 0.0;
    double readAhead = 0.0;     // how far the read point is ahead of what is heard, in frames given to the stretcher
    bool needsPriming = false;  // the stretcher starts at the next render
    int tailFrames = -1;
    // Wavetable zones: the cycle's phase and the position across the frames (eased per block)
    double wavePhase = 0.0;
    // FM: the modulator's phase (cycles) and its last output (for feedback)
    double fmPhase = 0.0;
    float fmLast = 0.0f;
    float wavePosition = -1.0f;        // the position, eased per block (-1: not yet set)
    // Scan (sample zones, Position Mode Scan): overlapping Hann-windowed grains, each
    // reading the sample at the note's pitch from where the position was when it began
    struct Grain { double read = 0.0; float phase = 0.0f; bool active = false; };
    static constexpr int kGrains = 8;
    std::array<Grain, kGrains> grains;
    bool scanning = false;
    float grainCountdown = 0.0f;       // output samples until the next grain
    juce::uint32 grainRandom = 1;      // jitter: a little of each grain's start and spacing
    float nextRandom() { grainRandom = grainRandom * 1664525u + 1013904223u; return (float) (grainRandom >> 8) / 16777216.0f; }

    std::vector<float> left, right, scratchL, scratchR;   // oversampled
    // The sample is read oversampled and brought down to the host's rate, which the stretcher
    // and formant filter run at; then up again for the filters and drive. Always, whatever is
    // in use, so that no setting moves the sound in time (a click)
    HalfBand sourceDown, filtersUp;
    std::array<float, kSubBlock> sourceL {}, sourceR {};  // at the host's rate

    /** Takes a zone's tuning and time stretch. */
    void setTuning(const Zone& z)
    {
        root = z.root;
        tuneCents = z.tuneCents;
        zoneStretch = z.stretch;
        formants = z.formants;
        bpm = z.bpm;
    }

    // A wavetable plays its cycle, and grains read the sample, at the note's pitch: neither is stretched
    bool wantsTimeStretch(const EngineParams& params) const { return (zoneStretch || params.stretchAll) && ! zone->isWavetable() && ! scanning; }

    /** Plays through the stretcher (primed when the voice is next rendered, where its
        speed is known) or straight from the sample, from the read point on. */
    void startReading(const EngineParams& params)
    {
        stretched = needsPriming = wantsTimeStretch(params);
        inputCarry = 0.0;
        tailFrames = -1;
        heardPosition = position;
        heardDirection = direction;
    }

    /** Carries on another voice's note from where it is heard, fading in. */
    void continueFrom(const Voice& other, int fadeSamples)
    {
        active = true;
        note = other.note;
        channel = other.channel;
        velocity = other.velocity;
        order = other.order;
        program = other.program;
        programSlot = other.programSlot;
        zone = other.zone;
        zoneIndex = other.zoneIndex;
        root = other.root;
        tuneCents = other.tuneCents;
        zoneStretch = other.zoneStretch;
        formants = other.formants;
        formantFilter.reset();
        bpm = other.bpm;
        position = other.heardPosition;   // (a stretcher of its own starts from what is heard)
        direction = other.heardDirection;
        looped = other.looped;
        released = other.released;
        heldByPedal = other.heldByPedal;
        pitch = other.pitch;
        targetPitch = other.targetPitch;
        stack = other.stack;
        unisonIndex = other.unisonIndex;
        stackSize = other.stackSize;
        unisonRandom = other.unisonRandom;
        unisonDetune = other.unisonDetune;
        unisonPan = other.unisonPan;
        unisonGain = other.unisonGain;
        unisonDetuneTarget = other.unisonDetuneTarget;
        unisonPanTarget = other.unisonPanTarget;
        unisonGainTarget = other.unisonGainTarget;
        stealSamples = 0;
        stealLength = kStealLength;
        fadeInSamples = fadeInLength = fadeSamples;
        amp = other.amp;
        filterEnv = other.filterEnv;
        pitchEnv = other.pitchEnv;
        positionEnv = other.positionEnv;
        for (auto& f : filters)
            f.reset();
        sourceDown.reset();
        filtersUp.reset();
        fmPhase = other.fmPhase;
        fmLast = other.fmLast;
        wavePhase = other.wavePhase;
        wavePosition = other.wavePosition;
        scanning = other.scanning;
        grains = other.grains;
        grainCountdown = other.grainCountdown;
        grainRandom = other.grainRandom;
    }

    /** Moves the read point; false when the sample has ended. */
    bool advance(double increment)
    {
        const double previous = position;
        const bool playing = advance(position, direction, increment);
        looped = looped || position < previous;
        return playing;
    }

    /** Moves a point through the sample and its loop; false when the sample has ended. */
    bool advance(double& position, int& direction, double increment) const
    {
        const auto& L = zone->loop;
        position += direction > 0 ? increment : -increment;
        if (zone->hasLoop())
        {
            const double start = (double) L.loopStart, end = (double) L.loopEnd, length = end - start;
            if (zone->loopMode == LoopMode::Forward)
            {
                if (position >= end)
                    position = start + std::fmod(position - start, length);
            }
            else
            {
                const double last = end - 1.0;
                for (int guard = 0; guard < 4 && (position > last || position < start); ++guard)
                {
                    if (position > last) { position = 2.0 * last - position; direction = -1; }
                    if (position < start) { position = 2.0 * start - position; direction = 1; }
                }
            }
            return true;
        }
        return position < (double) L.sampleEnd;
    }

    /** The frame read at the playhead plus an offset (position modulation). */
    void read(double offset, float& l, float& r) const
    {
        const auto& L = zone->loop;
        double p = position + offset;
        bool wrapped = looped;
        if (zone->hasLoop())
        {
            if (zone->loopMode == LoopMode::Forward)
            {
                wrapped = wrapped || p >= (double) L.loopEnd;
                if (p >= (double) L.loopEnd)
                    p = (double) L.loopStart + std::fmod(p - (double) L.loopStart, (double) (L.loopEnd - L.loopStart));
            }
            else
                p = juce::jlimit((double) L.sampleStart, (double) L.loopEnd - 1.0, p);
        }
        else if (p >= (double) L.sampleEnd)
        {
            l = r = 0.0f;
            return;
        }
        p = juce::jmax((double) L.sampleStart, p);
        interpolate(*zone, p, wrapped, l, r);
    }

    /** Fills count frames of the sample at its own pitch (resampled to the
        host rate) for the stretcher; false once the sample has ended. */
    bool generate(float* l, float* r, int count, double step, double offset)
    {
        bool playing = true;
        for (int i = 0; i < count; ++i)
        {
            if (playing)
            {
                read(offset, l[i], r[i]);
                playing = advance(step);
            }
            else
                l[i] = r[i] = 0.0f;
        }
        return playing;
    }

    /** Starts the stretcher at the read point, primed with the sample from there
        on, so its output starts at once (no latency). */
    void prime(float speed, double step, double offset)
    {
        needsPriming = false;
        heardPosition = position;
        heardDirection = direction;
        const int length = juce::jmin((int) seekL.size(), stretch->outputSeekLength(speed));
        if (! generate(seekL.data(), seekR.data(), length, step, offset))
            tailFrames = stretch->inputLatency() + stretch->outputLatency();
        float* inputs[2] = { seekL.data(), seekR.data() };
        stretch->outputSeek(inputs, length);
        readAhead = length;
    }

    /** Moves the heard point on after the stretcher was given count frames: it
        stays behind the read point by the stretcher's latency at this speed. */
    void advanceHeard(int count, float speed, double step)
    {
        const double latency = stretch->inputLatency() + (double) speed * stretch->outputLatency();
        const double heard = juce::jmax(0.0, readAhead + count - latency);
        readAhead += count - heard;
        if (! advance(heardPosition, heardDirection, heard * step))
            heardPosition = (double) zone->loop.sampleEnd;
    }
};

//==============================================================================

SamplerEngine::SamplerEngine()
{
    clearKnobValues();
    m_rpnMsb.fill(127);
    m_rpnLsb.fill(127);
    for (int i = 0; i < kMaxVoices; ++i)
        m_voices.push_back(std::make_unique<Voice>());
}

SamplerEngine::~SamplerEngine() = default;

void SamplerEngine::prepare(double sampleRate)
{
    m_sampleRate = sampleRate;
    clearKnobValues();
    m_voiceFadeLength = juce::jmax(32, juce::roundToInt(sampleRate * 0.02));
    m_mixDown.reset();
    for (auto& v : m_voices)
    {
        v->active = false;
        v->amp.setSampleRate(sampleRate);
        v->filterEnv.setSampleRate(sampleRate);
        v->pitchEnv.setSampleRate(sampleRate);
        v->positionEnv.setSampleRate(sampleRate);
        for (auto& f : v->filters)
            f.prepare(sampleRate * kOversampling);
        v->left.assign(FilterSlot::kSubBlock, 0.0f);
        v->right.assign(FilterSlot::kSubBlock, 0.0f);
        v->scratchL.assign(FilterSlot::kSubBlock, 0.0f);
        v->scratchR.assign(FilterSlot::kSubBlock, 0.0f);
        v->formantFilter.prepare(sampleRate);
        // The stretcher (quality preset); its buffers allocated here, not on the audio thread
        if (v->stretch == nullptr)
            v->stretch = std::make_unique<Stretch>(1234 + (long) m_voices.size());
        v->stretch->presetDefault(2, (float) sampleRate);
        const int maxInput = kSubBlock * 5 + 4;
        v->inL.assign((size_t) maxInput, 0.0f);
        v->inR.assign((size_t) maxInput, 0.0f);
        const int seekMax = v->stretch->outputSeekLength(4.0f) + 16;
        v->seekL.assign((size_t) seekMax, 0.0f);
        v->seekR.assign((size_t) seekMax, 0.0f);
    }
}

void SamplerEngine::setBank(std::shared_ptr<const Bank> bank)
{
    m_bank = std::move(bank);
    if (m_bank == nullptr)
        return;
    // An edited program: the notes sounding take their zone's new tuning and stretch.
    // It is the same zone if it plays the same sample at the same place in the program
    // (zones may share a sample, so not once some were added or removed)
    for (auto& v : m_voices)
    {
        if (! v->active)
            continue;
        const auto& program = m_bank->programs[(size_t) v->programSlot];
        if (program == nullptr || program->zones.size() != v->program->zones.size())
            continue;
        const auto& zone = program->zones[(size_t) v->zoneIndex];
        if (zone.sample == v->zone->sample)
            v->setTuning(zone);
    }
}

void SamplerEngine::clearKnobValues()
{
    m_knobs.fill(kNotModulated);
    for (auto& k : knobValues)
        k.store(kNotModulated);
}

void SamplerEngine::allNotesOff()
{
    for (auto& v : m_voices)
        if (v->active)
        {
            v->released = true;
            v->heldByPedal = false;
            v->amp.noteOff();
            v->filterEnv.noteOff();
            v->pitchEnv.noteOff();
            v->positionEnv.noteOff();
        }
    m_keysDown.fill(false);
    m_heldCount = 0;
}

void SamplerEngine::pressKey(int note)
{
    releaseKey(note);
    if (m_heldCount < (int) m_held.size())
        m_held[(size_t) m_heldCount++] = note;
}

void SamplerEngine::releaseKey(int note)
{
    for (int i = 0; i < m_heldCount; ++i)
        if (m_held[(size_t) i] == note)
        {
            for (int j = i + 1; j < m_heldCount; ++j)
                m_held[(size_t) (j - 1)] = m_held[(size_t) j];
            --m_heldCount;
            return;
        }
}

void SamplerEngine::handleMidi(const juce::MidiMessage& m, const EngineParams& params)
{
    const int channel = juce::jlimit(1, 16, m.getChannel());
    const bool member = params.mpe && channel != 1;   // an MPE member channel: its own note's expression
    if (m.isNoteOn())
        noteOn(m.getNoteNumber(), m.getFloatVelocity(), params, channel);
    else if (m.isNoteOff())
        noteOff(m.getNoteNumber(), channel, params);
    else if (m.isPitchWheel())
    {
        const float bend = juce::jlimit(-1.0f, 1.0f, (float) (m.getPitchWheelValue() - 8192) / 8192.0f);
        if (member)
            m_channelBend[(size_t) channel] = bend;
        else
            m_bend = bend;
    }
    else if (m.isController() && (m.getControllerNumber() == 101 || m.getControllerNumber() == 100 || m.getControllerNumber() == 6))
    {
        // RPN 0 (pitch bend sensitivity): MPE controllers set the member channels' range this way
        const int value = m.getControllerValue();
        if (m.getControllerNumber() == 101)
            m_rpnMsb[(size_t) channel] = value;
        else if (m.getControllerNumber() == 100)
            m_rpnLsb[(size_t) channel] = value;
        else if (member && m_rpnMsb[(size_t) channel] == 0 && m_rpnLsb[(size_t) channel] == 0)
            m_mpeBendRange = (float) juce::jlimit(1, 96, value);
    }
    else if (m.isController() && m.getControllerNumber() == 1)
        m_modWheel = (float) m.getControllerValue() / 127.0f;
    else if (m.isController() && m.getControllerNumber() == 2)
        m_breath = (float) m.getControllerValue() / 127.0f;
    else if (m.isChannelPressure())
    {
        const float pressure = (float) m.getChannelPressureValue() / 127.0f;
        if (member)
            m_channelPressure[(size_t) channel] = pressure;
        else
            m_pressure = pressure;
    }
    else if (m.isAftertouch())
        m_polyPressure[(size_t) juce::jlimit(0, 127, m.getNoteNumber())] = (float) m.getAfterTouchValue() / 127.0f;
    else if (m.isSustainPedalOn())
        m_sustainPedal = true;
    else if (m.isSustainPedalOff())
    {
        m_sustainPedal = false;
        for (auto& v : m_voices)
            if (v->active && v->heldByPedal)
            {
                v->heldByPedal = false;
                v->released = true;
                v->amp.noteOff();
                v->filterEnv.noteOff();
                v->pitchEnv.noteOff();
                v->positionEnv.noteOff();
            }
    }
    else if (m.isProgramChange())
        currentProgram.store(juce::jlimit(0, 127, m.getProgramChangeNumber()));
    else if (m.isAllNotesOff() || m.isAllSoundOff())
        allNotesOff();
}

void SamplerEngine::noteOn(int note, float velocity, const EngineParams& params, int channel)
{
    if (m_bank == nullptr)
        return;
    const int slot = juce::jlimit(0, 127, currentProgram.load());
    const auto& program = m_bank->programs[(size_t) slot];
    if (program == nullptr || program->zones.empty())
        return;
    m_keysDown[(size_t) note] = true;
    pressKey(note);

    if (params.legato)
    {
        // Another key held: the sounding note moves to this one (no new attack, the
        // sample carries on), gliding by Glide
        bool joined = false;
        if (m_heldCount > 1)
            for (auto& v : m_voices)
                if (v->active && ! v->released && v->stealSamples == 0)
                {
                    v->note = note;
                    v->channel = channel;
                    v->targetPitch = (float) note;
                    if (params.glide <= 0.0005f)
                        v->pitch = (float) note;
                    joined = true;
                }
        if (joined)
        {
            m_lastNotePitch = (float) note;
            return;
        }
        // Else a new note: one at a time, so whatever still sounds fades out
        for (auto& v : m_voices)
            if (v->active && v->stealSamples == 0)
                v->stealSamples = v->stealLength = Voice::kStealLength;
    }
    const int velocity127 = juce::jlimit(1, 127, juce::roundToInt(velocity * 127.0f));
    const int rrLength = program->roundRobinLength();
    const int rrPosition = rrLength > 0 ? (m_roundRobin % rrLength) + 1 : 0;
    ++m_roundRobin;

    // LFOs set to restart with each note
    for (int l = 0; l < kNumLfos; ++l)
        if (params.lfos[(size_t) l].retrigger && ! (params.lfos[(size_t) l].sync && params.lfos[(size_t) l].songPosition))
            m_lfos[(size_t) l].phase = params.lfos[(size_t) l].phase / 360.0f;

    const float startPitch = m_lastNotePitch;
    m_lastNotePitch = (float) note;

    // Unison: the polyphony counts notes, so each note may take that many voices
    const int unison = juce::jlimit(1, 8, params.unisonVoices);
    const int voiceLimit = juce::jmin(kMaxVoices, params.polyphony * unison);
    m_unisonVoices = unison;
    const juce::uint64 noteStacks = ++m_stackCounter;

    for (int zi = 0; zi < (int) program->zones.size(); ++zi)
    for (int u = 0; u < unison; ++u)
    {
        const auto& zone = program->zones[(size_t) zi];
        if (note < zone.keyLow || note > zone.keyHigh || velocity127 < zone.velLow || velocity127 > zone.velHigh)
            continue;
        if (zone.roundRobin > 0 && zone.roundRobin != rrPosition)
            continue;
        if (zone.sample == nullptr || zone.numFrames() < 4)
            continue;

        // Room within the polyphony: the oldest voices fade out
        int sounding = 0;
        for (auto& v : m_voices)
            if (v->active && v->stealSamples == 0)
                ++sounding;
        while (sounding >= voiceLimit)
        {
            Voice* oldest = nullptr;
            for (auto& v : m_voices)
                if (v->active && v->stealSamples == 0 && (oldest == nullptr || v->order < oldest->order))
                    oldest = v.get();
            if (oldest == nullptr)
                break;
            oldest->stealSamples = oldest->stealLength = Voice::kStealLength;
            --sounding;
        }

        Voice* voice = nullptr;
        for (auto& v : m_voices)
            if (! v->active) { voice = v.get(); break; }
        if (voice == nullptr)
        {
            for (auto& v : m_voices)
                if (voice == nullptr || v->order < voice->order)
                    voice = v.get();
        }

        auto& v = *voice;
        v.active = true;
        v.note = note;
        v.channel = channel;
        v.velocity = velocity;
        v.order = ++m_noteCounter;
        v.program = program;
        v.zone = &zone;
        v.zoneIndex = zi;
        v.programSlot = slot;
        v.setTuning(zone);
        v.position = (double) zone.loop.sampleStart;
        v.direction = 1;
        v.looped = false;
        v.released = false;
        v.heldByPedal = false;
        v.stealSamples = 0;
        v.stealLength = Voice::kStealLength;
        v.fadeInSamples = 0;
        v.targetPitch = (float) note;
        v.pitch = params.glide > 0.0005f && startPitch >= 0.0f ? startPitch : (float) note;
        {
            // Its place in the stack (kept, so the knobs can move it while it sounds)
            std::uniform_real_distribution<float> random(0.0f, 1.0f);
            v.stack = noteStacks * 1024 + (juce::uint64) zi;
            v.unisonIndex = u;
            v.stackSize = unison;
            v.unisonRandom = random(m_random) * 2.0f - 1.0f;
            const auto place = unisonPlace(params, u, unison, v.unisonRandom);
            v.unisonDetune = v.unisonDetuneTarget = place.detune;
            v.unisonPan = v.unisonPanTarget = place.pan;
            v.unisonGain = v.unisonGainTarget = place.gain;

            // The other modes: each voice starts a little later into the sample (up to
            // 24 ms; the first voice at the start, so the attack stays), so the voices
            // are out of phase from the start and don't sweep like a flanger
            double startMs = 0.0;
            if (unison > 1 && params.unisonMode != UnisonMode::Classic)
            {
                const float golden = std::fmod((float) u * 0.6180339f, 1.0f);   // spread evenly, no two alike
                startMs = u == 0 ? 0.0 : 3.0 + 21.0 * (params.unisonMode == UnisonMode::Random ? random(m_random) : golden);
            }
            // Position Mode Start: the Position knob sets where the note starts in the sample
            const auto length = juce::jmax<juce::int64>(0, zone.loop.sampleEnd - zone.loop.sampleStart);
            const auto startFrames = (juce::int64) (startMs / 1000.0 * zone.sample->sampleRate)
                                   + (params.positionScan || zone.isWavetable() ? 0 : (juce::int64) (juce::jlimit(0.0f, 1.0f, params.position) * (float) length));
            v.position = (double) juce::jmin(zone.loop.sampleStart + startFrames, juce::jmax(zone.loop.sampleStart, zone.loop.sampleEnd - 4));
        }
        v.amp.set(params.amp);
        v.filterEnv.set(params.filterEnv);
        v.pitchEnv.set(params.pitchEnv);
        v.positionEnv.set(params.positionEnv);
        v.amp.kill();
        v.filterEnv.kill();
        v.pitchEnv.kill();
        v.positionEnv.kill();
        v.amp.noteOn();
        v.filterEnv.noteOn();
        v.pitchEnv.noteOn();
        v.positionEnv.noteOn();
        for (auto& f : v.filters)
            f.reset();
        v.sourceDown.reset();
        v.filtersUp.reset();

        v.fmPhase = 0.0;
        v.fmLast = 0.0f;
        if (zone.isWavetable())
        {
            // An oscillator: started at the Start Phase, or (0) running free, so wherever it
            // would be had it run at the note's pitch since the engine started
            double phase = (double) params.startPhase / 360.0;
            if (params.startPhase <= 0.0f)
            {
                const double semitones = (double) note + zone.tuneCents / 100.0 + params.tune + params.fine / 100.0 + v.unisonDetune;
                phase = (double) m_clock / m_sampleRate * 440.0 * std::pow(2.0, (semitones - 69.0) / 12.0);
            }
            if (unison > 1 && params.unisonMode != UnisonMode::Classic)
                phase += (double) u * 0.6180339;   // the voices out of phase, the first at the phase set
            v.wavePhase = phase - std::floor(phase);
        }
        v.wavePosition = -1.0f;
        v.scanning = params.positionScan && ! zone.isWavetable();
        for (auto& g : v.grains)
            g.active = false;
        v.formantFilter.reset();
        v.grainCountdown = 0.0f;
        v.grainRandom = (juce::uint32) (v.order * 2654435761u) | 1u;
        v.startReading(params);
    }
}

void SamplerEngine::noteOff(int note, int channel, const EngineParams& params)
{
    const bool mpe = params.mpe;
    m_keysDown[(size_t) note] = false;
    releaseKey(note);
    if (params.legato && m_heldCount > 0)
    {
        // Legato: back to the last key still held (if this note was the one sounding)
        const int back = m_held[(size_t) (m_heldCount - 1)];
        bool moved = false;
        for (auto& v : m_voices)
            if (v->active && v->note == note && ! v->released && v->stealSamples == 0)
            {
                v->note = back;
                v->targetPitch = (float) back;
                if (params.glide <= 0.0005f)
                    v->pitch = (float) back;
                moved = true;
            }
        if (moved)
            m_lastNotePitch = (float) back;
        return;
    }
    for (auto& v : m_voices)
        if (v->active && v->note == note && ! v->released && (! mpe || v->channel == channel))
        {
            if (m_sustainPedal)
            {
                v->heldByPedal = true;
                continue;
            }
            v->released = true;
            v->amp.noteOff();
            v->filterEnv.noteOff();
            v->pitchEnv.noteOff();
            v->positionEnv.noteOff();
        }
}

void SamplerEngine::updateUnison(const EngineParams& params)
{
    const int unison = juce::jlimit(1, 8, params.unisonVoices);
    if (unison != m_unisonVoices)
    {
        // The count changed: each sounding stack grows (new voices copied from one of
        // its own, so they are at the same point of the note, and faded in) or shrinks
        // (its last voices faded out). Voices a stack lost to stealing stay lost.
        std::array<juce::uint64, kMaxVoices> stacks {};
        int numStacks = 0;
        for (auto& v : m_voices)
            if (v->active && v->stealSamples == 0 && v->stackSize != unison
                && std::find(stacks.begin(), stacks.begin() + numStacks, v->stack) == stacks.begin() + numStacks)
                stacks[(size_t) numStacks++] = v->stack;

        std::uniform_real_distribution<float> random(0.0f, 1.0f);
        for (int s = 0; s < numStacks; ++s)
        {
            const auto id = stacks[(size_t) s];
            Voice* leader = nullptr;    // the lowest place left: what new voices copy
            int oldSize = unison;
            for (auto& v : m_voices)
                if (v->active && v->stealSamples == 0 && v->stack == id)
                {
                    oldSize = v->stackSize;
                    if (leader == nullptr || v->unisonIndex < leader->unisonIndex)
                        leader = v.get();
                }
            if (leader == nullptr)
                continue;

            for (auto& v : m_voices)
                if (v->active && v->stealSamples == 0 && v->stack == id)
                {
                    v->stackSize = unison;
                    if (v->unisonIndex >= unison)
                        v->stealSamples = v->stealLength = m_voiceFadeLength;
                }

            const Zone& zone = *leader->zone;
            for (int u = oldSize; u < unison; ++u)
            {
                if (leader->tailFrames >= 0)
                    break;   // a stretched sample that has ended: nothing to copy
                Voice* voice = nullptr;
                for (auto& v : m_voices)
                    if (! v->active) { voice = v.get(); break; }
                if (voice == nullptr)
                    break;   // every voice in use: the stack stays as it is

                auto& v = *voice;
                v.continueFrom(*leader, m_voiceFadeLength);
                v.grainRandom = (juce::uint32) ((v.order + (juce::uint64) u * 7919u) * 2654435761u) | 1u;

                v.unisonIndex = u;
                v.stackSize = unison;
                v.unisonRandom = random(m_random) * 2.0f - 1.0f;
                const auto place = unisonPlace(params, u, unison, v.unisonRandom);
                v.unisonDetune = v.unisonDetuneTarget = place.detune;
                v.unisonPan = v.unisonPanTarget = place.pan;
                v.unisonGain = v.unisonGainTarget = place.gain;

                // Out of phase with the others, as a stack started by a note is (but in
                // Classic, where the voices start together)
                const bool apart = params.unisonMode != UnisonMode::Classic;
                v.wavePhase = leader->wavePhase + (apart ? std::fmod((double) u * 0.6180339, 1.0) : 0.0);
                v.wavePhase -= std::floor(v.wavePhase);
                if (apart && ! zone.isWavetable() && ! v.scanning)
                {
                    const float golden = std::fmod((float) u * 0.6180339f, 1.0f);
                    const double ms = 3.0 + 21.0 * (params.unisonMode == UnisonMode::Random ? random(m_random) : golden);
                    if (! v.advance(ms / 1000.0 * zone.sample->sampleRate))
                    {
                        v.active = false;   // past the sample's end
                        v.program.reset();
                        v.zone = nullptr;
                        continue;
                    }
                }
                v.startReading(params);
            }
        }
        m_unisonVoices = unison;
    }

    // Every sounding voice: where the knobs now put it (it glides there)
    for (auto& v : m_voices)
        if (v->active)
        {
            const auto place = unisonPlace(params, v->unisonIndex, v->stackSize, v->unisonRandom);
            v->unisonDetuneTarget = place.detune;
            v->unisonPanTarget = place.pan;
            v->unisonGainTarget = place.gain;
        }
}

void SamplerEngine::updateStretch(const EngineParams& params)
{
    for (auto& voice : m_voices)
    {
        auto& v = *voice;
        if (! v.active || v.stealSamples > 0 || v.tailFrames >= 0)   // (tailFrames: the sample has ended, the stretcher plays out)
            continue;
        if (v.wantsTimeStretch(params) == v.stretched)
            continue;
        // Into or out of the stretcher: another voice carries the note on, crossfaded with this one
        Voice* next = nullptr;
        for (auto& other : m_voices)
            if (! other->active) { next = other.get(); break; }
        if (next == nullptr)
        {
            // Every voice in use: this one changes over by itself
            v.position = v.heardPosition;
            v.direction = v.heardDirection;
            v.startReading(params);
            continue;
        }
        next->continueFrom(v, m_voiceFadeLength);
        next->startReading(params);
        v.stealSamples = v.stealLength = m_voiceFadeLength;
    }
}

void SamplerEngine::advanceLfos(int numSamples, const EngineParams& params, const Transport& transport, double blockPpq)
{
    std::uniform_real_distribution<float> random(0.0f, 1.0f);
    for (int l = 0; l < kNumLfos; ++l)
    {
        const auto& p = params.lfos[(size_t) l];
        auto& s = m_lfos[(size_t) l];
        const double beats = syncDivisions()[(size_t) juce::jlimit(0, (int) syncDivisions().size() - 1, p.division)].beats;
        const double previous = s.phase;
        if (p.sync && p.songPosition && transport.hasPosition)
        {
            // Locked to the song: the phase follows the position in the song, plus the Phase knob
            const double value = blockPpq / beats + p.phase / 360.0;
            s.phase = value - std::floor(value);
        }
        else
        {
            const double hz = p.sync ? transport.bpm / 60.0 / beats : (double) p.rate;
            s.phase += hz * numSamples / m_sampleRate;
            s.phase -= std::floor(s.phase);
        }
        if (s.phase < previous)   // wrapped: a new random value
        {
            s.held = random(m_random);
            s.from = s.to;
            s.to = random(m_random);
        }
        s.value = lfoShapeValue(p.shape, s.phase, s.held, s.from, s.to);
        lfoValues[(size_t) l].store(s.value);
    }
}

void SamplerEngine::process(juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi,
                            const EngineParams& params, const Transport& transport)
{
    const int total = buffer.getNumSamples();
    updateUnison(params);
    updateStretch(params);
    auto events = midi.cbegin();
    int position = 0;
    while (position < total)
    {
        // MIDI at or before this point
        while (events != midi.cend() && (*events).samplePosition <= position)
        {
            handleMidi((*events).getMessage(), params);
            ++events;
        }
        int next = juce::jmin(total, position + kSubBlock);
        if (events != midi.cend())
            next = juce::jmin(next, juce::jmax(position + 1, (*events).samplePosition));
        const int n = next - position;
        const double ppq = transport.ppq + position / m_sampleRate * transport.bpm / 60.0;
        advanceLfos(n, params, transport, ppq);
        renderVoices(buffer, position, n, params, transport);
        m_clock += n;
        position = next;
    }
    for (; events != midi.cend(); ++events)
        handleMidi((*events).getMessage(), params);

    // Playheads for the display
    size_t shown = 0;
    for (auto& v : m_voices)
        if (v->active && shown < playheads.size())
        {
            playheads[shown].zone.store(v->zoneIndex);
            playheads[shown].position.store((float) v->heardPosition);
            ++shown;
        }
    for (; shown < playheads.size(); ++shown)
        playheads[shown].zone.store(-1);
    for (size_t k = 0; k < knobValues.size(); ++k)
        knobValues[k].store(m_knobs[k], std::memory_order_relaxed);
}

void SamplerEngine::renderVoices(juce::AudioBuffer<float>& buffer, int start, int n,
                                 const EngineParams& params, const Transport& transport)
{
    // LFO modulations (the same for every voice; the matrix adds each voice's own below)
    Mods lfoMods;
    for (int l = 0; l < kNumLfos; ++l)
    {
        const auto& p = params.lfos[(size_t) l];
        const float value = m_lfos[(size_t) l].value * p.amount;
        switch (p.dest)
        {
            case ModDest::Pitch:      lfoMods.pitch += value * 12.0f; break;
            case ModDest::Position:   lfoMods.position += value; break;
            case ModDest::Cutoff1:    lfoMods.cutoff[0] += value * 4.0f; break;
            case ModDest::Cutoff2:    lfoMods.cutoff[1] += value * 4.0f; break;
            case ModDest::CutoffBoth: lfoMods.cutoff[0] += value * 4.0f; lfoMods.cutoff[1] += value * 4.0f; break;
            case ModDest::Resonance1: lfoMods.resonance[0] += value; break;
            case ModDest::Resonance2: lfoMods.resonance[1] += value; break;
            case ModDest::Drive:      lfoMods.drive += value * 24.0f; break;
            case ModDest::Volume:
                lfoMods.volume *= p.amount >= 0.0f ? 1.0f - p.amount * m_lfos[(size_t) l].value
                                                : 1.0f + p.amount * (1.0f - m_lfos[(size_t) l].value);
                break;
            case ModDest::Pan:        lfoMods.pan += p.amount * (m_lfos[(size_t) l].value * 2.0f - 1.0f); break;
            case ModDest::FmAmount:   lfoMods.fm += value; break;
            case ModDest::EnvDepth1:  lfoMods.envDepth[0] += value * 4.0f; break;
            case ModDest::EnvDepth2:  lfoMods.envDepth[1] += value * 4.0f; break;
            case ModDest::Shape1:     lfoMods.shape[0] += value; break;
            case ModDest::Shape2:     lfoMods.shape[1] += value; break;
            case ModDest::KeyTrack1:  lfoMods.keyTrack[0] += value; break;
            case ModDest::KeyTrack2:  lfoMods.keyTrack[1] += value; break;
            default:
                if (p.dest >= ModDest::AmpAttack && p.dest <= ModDest::PositionRelease)
                    lfoMods.env[((int) p.dest - (int) ModDest::AmpAttack) / 4][((int) p.dest - (int) ModDest::AmpAttack) % 4] += value;
                break;
        }
    }

    // What the voices read, filter and drive is oversampled
    const double rate = m_sampleRate * kOversampling;
    const int oversampled = n * kOversampling;
    std::fill(m_mixL.begin(), m_mixL.begin() + oversampled, 0.0f);
    std::fill(m_mixR.begin(), m_mixR.begin() + oversampled, 0.0f);

    const float master = juce::Decibels::decibelsToGain(params.volumeDb, -60.0f);
    const float unisonCoef = (float) std::exp(-(double) n / (0.015 * m_sampleRate));
    const float glideCoef = params.glide > 0.0005f ? (float) std::exp(-(double) n / (params.glide * 0.25 * m_sampleRate)) : 0.0f;

    // The voice whose modulation the knobs show: the newest note still held
    const Voice* shownVoice = nullptr;
    for (auto& v : m_voices)
        if (v->active && ! v->released && v->stealSamples == 0 && (shownVoice == nullptr || v->order > shownVoice->order))
            shownVoice = v.get();
    m_knobs.fill(kNotModulated);
    const auto routed = routedDestinations(params);
    auto isRouted = [&routed](ModDest first, int offset = 0) { return routed[(size_t) first + (size_t) offset]; };

    for (auto& voicePtr : m_voices)
    {
        auto& v = *voicePtr;
        if (! v.active)
            continue;
        const bool shown = &v == shownVoice;
        const auto& zone = *v.zone;
        // The modulation matrix: each slot's source, for this voice, scaled by its amount
        Mods mods = lfoMods;
        for (const auto& slot : params.matrix)
        {
            if (slot.source == ModSource::Off || slot.dest == ModDest::Off || slot.amount == 0.0f)
                continue;
            const bool lfo = slot.source >= ModSource::Lfo1 && slot.source <= ModSource::Lfo3;
            float source = 0.0f;      // as the source runs: 0..1, or -1..1 for the LFOs and Key
            switch (slot.source)
            {
                case ModSource::AmpEnv:      source = v.amp.level(); break;
                case ModSource::FilterEnv:   source = v.filterEnv.level(); break;
                case ModSource::PitchEnv:    source = v.pitchEnv.level(); break;
                case ModSource::PositionEnv: source = v.positionEnv.level(); break;
                case ModSource::Lfo1: case ModSource::Lfo2: case ModSource::Lfo3:
                    source = m_lfos[(size_t) ((int) slot.source - (int) ModSource::Lfo1)].value * 2.0f - 1.0f;
                    break;
                case ModSource::Velocity:    source = v.velocity; break;
                case ModSource::Key:         source = juce::jlimit(-1.0f, 1.0f, (float) (v.note - 60) / 60.0f); break;
                case ModSource::ModWheel:    source = m_modWheel; break;
                case ModSource::Breath:      source = m_breath; break;
                case ModSource::Aftertouch:
                    source = juce::jmax(params.mpe && v.channel != 1 ? m_channelPressure[(size_t) v.channel] : m_pressure,
                                        m_polyPressure[(size_t) juce::jlimit(0, 127, v.note)]);
                    break;
                default: break;
            }
            const float unipolar = lfo || slot.source == ModSource::Key ? source * 0.5f + 0.5f : source;   // 0..1 (for Volume)
            const float value = source * slot.amount;
            switch (slot.dest)
            {
                case ModDest::Pitch:      mods.pitch += value * 12.0f; break;
                case ModDest::Position:   mods.position += value; break;
                case ModDest::Cutoff1:    mods.cutoff[0] += value * 4.0f; break;
                case ModDest::Cutoff2:    mods.cutoff[1] += value * 4.0f; break;
                case ModDest::CutoffBoth: mods.cutoff[0] += value * 4.0f; mods.cutoff[1] += value * 4.0f; break;
                case ModDest::Resonance1: mods.resonance[0] += value; break;
                case ModDest::Resonance2: mods.resonance[1] += value; break;
                case ModDest::Drive:      mods.drive += value * 24.0f; break;
                case ModDest::Volume:     // +: the source opens the level (silent at 0); -: it closes it
                    mods.volume *= slot.amount >= 0.0f ? 1.0f - slot.amount * (1.0f - unipolar) : 1.0f + slot.amount * unipolar;
                    break;
                case ModDest::Pan:        mods.pan += value; break;
                case ModDest::FmAmount:   mods.fm += value; break;
                case ModDest::EnvDepth1:  mods.envDepth[0] += value * 4.0f; break;   // octaves at the envelope's peak
                case ModDest::EnvDepth2:  mods.envDepth[1] += value * 4.0f; break;
                case ModDest::Shape1:     mods.shape[0] += value; break;
                case ModDest::Shape2:     mods.shape[1] += value; break;
                case ModDest::KeyTrack1:  mods.keyTrack[0] += value; break;
                case ModDest::KeyTrack2:  mods.keyTrack[1] += value; break;
                default:   // an envelope's stage: [envelope][attack, decay, sustain, release]
                    if (slot.dest >= ModDest::AmpAttack && slot.dest <= ModDest::PositionRelease)
                        mods.env[((int) slot.dest - (int) ModDest::AmpAttack) / 4][((int) slot.dest - (int) ModDest::AmpAttack) % 4] += value;
                    break;
            }
        }

        // The envelopes, with their stages modulated: a time scales up to 16 times longer or shorter
        // at full amount, and up to half a second is added (or taken away, to none); sustain moves by the amount
        {
            auto modded = [&mods](EngineParams::Env e, int index)
            {
                const auto* m = mods.env[index];
                auto time = [](float t, float amount) { return amount == 0.0f ? t : juce::jmax(0.0f, t * std::exp2(4.0f * amount) + 0.5f * amount); };
                e.attack = time(e.attack, m[0]);
                e.decay = time(e.decay, m[1]);
                e.sustain = juce::jlimit(0.0f, 1.0f, e.sustain + m[2]);
                e.release = time(e.release, m[3]);
                return e;
            };
            const std::array<EngineParams::Env, 4> envs { modded(params.amp, 0), modded(params.filterEnv, 1),
                                                          modded(params.pitchEnv, 2), modded(params.positionEnv, 3) };
            v.amp.set(envs[0]);
            v.filterEnv.set(envs[1]);
            v.pitchEnv.set(envs[2]);
            v.positionEnv.set(envs[3]);
            if (shown)
                for (int e = 0; e < 4; ++e)
                {
                    const float stages[] = { envs[(size_t) e].attack, envs[(size_t) e].decay, envs[(size_t) e].sustain, envs[(size_t) e].release };
                    for (int s = 0; s < 4; ++s)
                        if (isRouted(ModDest::AmpAttack, e * 4 + s))
                            m_knobs[(size_t) (ModKnob::Envelopes + e * 4 + s)] = stages[s];
                }
        }

        // Unison: detune, pan and level glide to where the knobs put them (about 15 ms)
        const float unisonPanFrom = v.unisonPan, unisonGainFrom = v.unisonGain;   // (eased across the sub-block)
        v.unisonDetune = v.unisonDetuneTarget + (v.unisonDetune - v.unisonDetuneTarget) * unisonCoef;
        v.unisonPan = v.unisonPanTarget + (v.unisonPan - v.unisonPanTarget) * unisonCoef;
        v.unisonGain = v.unisonGainTarget + (v.unisonGain - v.unisonGainTarget) * unisonCoef;

        // Pitch: glide toward the note, then the envelopes, bend, tuning and LFOs
        v.pitch = v.targetPitch + (v.pitch - v.targetPitch) * glideCoef;
        const float pitchEnvValue = v.pitchEnv.level();
        const float semitones = v.pitch - (float) v.root + (float) v.tuneCents / 100.0f
                              + params.tune + params.fine / 100.0f + m_bend * (m_bend >= 0.0f ? params.bendUp : params.bendDown)
                              + (params.mpe && v.channel != 1 ? m_channelBend[(size_t) v.channel] * m_mpeBendRange : 0.0f)
                              + pitchEnvValue * params.pitchEnvPitch + mods.pitch + v.unisonDetune;
        const double frames = (double) juce::jmax<juce::int64>(1, zone.loop.sampleEnd - zone.loop.sampleStart);
        const float positionEnvValue = v.positionEnv.level();
        const double offset = (double) (positionEnvValue * params.positionEnvAmount + mods.position) * frames;

        // FM: the modulator's depth (an index up to 8 radians), its step per sample,
        // and the sample's cycle at its root note (frames), which the index is a part of
        const float fmEnvValue = params.fmEnv == 1 ? v.filterEnv.level() : params.fmEnv == 2 ? pitchEnvValue
                               : params.fmEnv == 3 ? positionEnvValue : 1.0f;
        const float fmDepth = juce::jlimit(0.0f, 1.0f, params.fmAmount + mods.fm) * fmEnvValue;
        const float fmIndex = 8.0f * fmDepth;
        const bool fm = fmIndex > 0.0001f && ! v.stretched;
        const double noteFrequency = 440.0 * std::pow(2.0, ((double) v.root + semitones - 69.0) / 12.0);
        const double fmIncrement = noteFrequency * params.fmRatio * std::pow(2.0, params.fmFine / 1200.0) / rate;
        const double rootCycle = zone.sample->sampleRate / (440.0 * std::pow(2.0, ((double) v.root - 69.0) / 12.0));
        const float fmBeta = params.fmFeedback * 1.5f;
        auto modulator = [&]   // the phase offset, in cycles of the carrier
        {
            const float m = std::sin(juce::MathConstants<float>::twoPi * (float) v.fmPhase + fmBeta * v.fmLast);
            v.fmLast = m;
            v.fmPhase += fmIncrement;
            if (v.fmPhase >= 1.0)
                v.fmPhase -= std::floor(v.fmPhase);
            return (double) (fmIndex * m) / juce::MathConstants<double>::twoPi;
        };
        if (! fm)
            v.fmLast = 0.0f;

        if (shown)
        {
            if (isRouted(ModDest::Volume))
                m_knobs[ModKnob::Volume] = params.volumeDb + juce::Decibels::gainToDecibels(mods.volume, -100.0f);
            if (isRouted(ModDest::Pitch) || params.pitchEnvPitch != 0.0f)
                m_knobs[ModKnob::Tune] = params.tune + pitchEnvValue * params.pitchEnvPitch + mods.pitch;
            if (isRouted(ModDest::Position) || params.positionEnvAmount != 0.0f)
                m_knobs[ModKnob::Position] = params.position + positionEnvValue * params.positionEnvAmount + mods.position;
            if (isRouted(ModDest::FmAmount) || (params.fmEnv != 0 && params.fmAmount > 0.0f))
                m_knobs[ModKnob::FmAmount] = fmDepth;
        }

        bool playing = true;
        double soundRate = 0.0;   // how fast the sound moves through the sample, in frames per sample at the host's rate
        if (zone.isWavetable())
        {
            // The cycle at the note's frequency, from the band-limited copy for it at the
            // host's rate (oversampling is for what FM adds);
            // the position eased across the block (no steps when it moves)
            const auto& table = *zone.wavetable;
            const double frequency = 440.0 * std::pow(2.0, ((double) v.root + semitones - 69.0) / 12.0);
            const double increment = frequency / rate;
            const int level = table.levelFor(frequency, m_sampleRate);
            const float target = juce::jlimit(0.0f, 1.0f, params.position + positionEnvValue * params.positionEnvAmount + mods.position);
            const float from = v.wavePosition < 0.0f ? target : v.wavePosition;
            for (int i = 0; i < oversampled; ++i)
            {
                const float position = from + (target - from) * (float) (i + 1) / (float) oversampled;
                double phase = v.wavePhase;
                if (fm)
                {
                    phase += modulator();
                    phase -= std::floor(phase);
                }
                const float s = table.read(level, phase, position);
                v.left[(size_t) i] = v.right[(size_t) i] = s;
                v.wavePhase += increment;
                if (v.wavePhase >= 1.0)
                    v.wavePhase -= std::floor(v.wavePhase);
            }
            v.wavePosition = target;
        }
        else if (v.scanning)
        {
            // Scan: the read point follows the position (eased across the block); a grain
            // starts every quarter of the grain size (4 overlapping, a little jitter so
            // they don't comb), each reading at the note's pitch
            const double increment = std::pow(2.0, semitones / 12.0) * zone.sample->sampleRate / rate;
            const double first = (double) zone.loop.sampleStart, last = (double) zone.loop.sampleEnd - 1.0;
            const float target = juce::jlimit(0.0f, 1.0f, params.position + positionEnvValue * params.positionEnvAmount + mods.position);
            const float from = v.wavePosition < 0.0f ? target : v.wavePosition;
            const float grainLength = juce::jmax(16.0f, params.grainSize * (float) rate);
            const float window = 1.0f / grainLength, spacing = grainLength * 0.25f;
            for (int i = 0; i < oversampled; ++i)
            {
                if ((v.grainCountdown -= 1.0f) <= 0.0f)
                {
                    for (auto& g : v.grains)
                        if (! g.active)
                        {
                            const float position = from + (target - from) * (float) i / (float) oversampled;
                            const double jitter = (double) (v.nextRandom() - 0.5f) * 0.1 * grainLength * increment;
                            g.read = first + (double) position * (last - first) + jitter;
                            g.phase = 0.0f;
                            g.active = true;
                            break;
                        }
                    v.grainCountdown += spacing * (0.9f + 0.2f * v.nextRandom());
                }
                const double fmOffset = fm ? modulator() * rootCycle : 0.0;
                float l = 0.0f, r = 0.0f;
                for (auto& g : v.grains)
                {
                    if (! g.active)
                        continue;
                    const float w = 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * g.phase);
                    const double p = juce::jlimit(first, last, g.read + fmOffset);
                    float gl, gr;
                    interpolate(zone, p, false, gl, gr);
                    l += w * gl;
                    r += w * gr;
                    g.read += increment;
                    if ((g.phase += window) >= 1.0f)
                        g.active = false;
                }
                v.left[(size_t) i] = l * 0.5f;    // 4 Hann windows overlapping sum to 2
                v.right[(size_t) i] = r * 0.5f;
            }
            v.wavePosition = target;
            v.position = first + (double) target * (last - first);   // the playhead the sample view shows
        }
        else if (v.stretched)
        {
            const double step = zone.sample->sampleRate / m_sampleRate;
            const float speed = juce::jlimit(0.25f, 4.0f, params.speedSync && v.bpm > 0.0f && transport.bpm > 0.0
                                                              ? (float) (transport.bpm / v.bpm) : params.speed);
            v.stretch->setTransposeSemitones(semitones);
            if (v.needsPriming)
                v.prime(speed, step, offset);
            v.inputCarry += n * (double) speed;
            const int count = juce::jmin((int) v.inL.size(), (int) v.inputCarry);
            v.inputCarry -= count;
            if (v.tailFrames < 0)
            {
                if (! v.generate(v.inL.data(), v.inR.data(), count, step, offset))
                    v.tailFrames = v.stretch->inputLatency() + v.stretch->outputLatency();   // the sample ended: play out what is held
            }
            else
            {
                std::fill(v.inL.begin(), v.inL.begin() + count, 0.0f);
                std::fill(v.inR.begin(), v.inR.begin() + count, 0.0f);
            }
            if (v.tailFrames >= 0)
            {
                playing = v.tailFrames > 0;
                v.tailFrames = juce::jmax(0, v.tailFrames - n);
            }
            v.advanceHeard(count, speed, step);
            float* inputs[2] = { v.inL.data(), v.inR.data() };
            float* outputs[2] = { v.sourceL.data(), v.sourceR.data() };
            v.stretch->process(inputs, count, outputs, n);
            soundRate = speed * step;
        }
        else
        {
            const double increment = std::pow(2.0, semitones / 12.0) * zone.sample->sampleRate / rate;
            constexpr double fade = 64.0 * kOversampling;
            for (int i = 0; i < oversampled; ++i)
            {
                if (playing)
                {
                    v.read(fm ? offset + modulator() * rootCycle : offset, v.left[(size_t) i], v.right[(size_t) i]);
                    playing = v.advance(increment);
                    // A short fade into the sample's end, against clicks
                    if (! zone.hasLoop())
                    {
                        const double left = ((double) zone.loop.sampleEnd - v.position) / increment;
                        if (left < fade)
                        {
                            const float g = (float) juce::jmax(0.0, left / fade);
                            v.left[(size_t) i] *= g;
                            v.right[(size_t) i] *= g;
                        }
                    }
                }
                else
                    v.left[(size_t) i] = v.right[(size_t) i] = 0.0f;
            }
            soundRate = increment * kOversampling;
        }
        if (! v.stretched)
            v.sourceDown.down(v.left.data(), v.right.data(), v.sourceL.data(), v.sourceR.data(), n);

        // Formants kept: put back where they are in the sample
        if (v.formantFilter.isActive(v.formants.get()))
        {
            double at = 0.0;
            if (v.formantFilter.wantsPosition() && v.formants != nullptr)
            {
                at = v.stretched ? v.heardPosition : v.position;
                int direction = v.stretched ? v.heardDirection : v.direction;
                v.advance(at, direction, soundRate * v.formantFilter.lookAhead());
                if (! v.scanning)
                    at += offset;
            }
            const bool stereo = zone.sample->audio.getNumChannels() > 1;
            v.formantFilter.process(v.formants.get(), at, std::pow(2.0f, semitones / 12.0f), v.sourceL.data(), stereo ? v.sourceR.data() : nullptr, n);
            if (! stereo)
                std::copy(v.sourceL.begin(), v.sourceL.begin() + n, v.sourceR.begin());
        }
        else
            v.formantFilter.bypass();
        v.filtersUp.up(v.sourceL.data(), v.sourceR.data(), v.left.data(), v.right.data(), n);

        // Filters, set from the knobs, key tracking, filter envelope and LFOs
        const float filterEnvValue = v.filterEnv.level();
        for (int f = 0; f < 2; ++f)
        {
            const auto& fp = params.filters[(size_t) f];
            const float keyTrack = juce::jlimit(0.0f, 1.0f, fp.keyTrack + mods.keyTrack[f]);
            const float octaves = keyTrack * (float) (v.note - 60) / 12.0f + (fp.envAmount + mods.envDepth[f]) * filterEnvValue + mods.cutoff[f];
            const float cutoff = fp.cutoff * std::pow(2.0f, octaves);
            if (shown)
            {
                auto* k = &m_knobs[(size_t) (f == 0 ? ModKnob::Filter1 : ModKnob::Filter2)];
                const int ofFilter = f * kFilterDestStride;
                const bool depthRouted = isRouted(ModDest::EnvDepth1, ofFilter), keyTrackRouted = isRouted(ModDest::KeyTrack1, ofFilter);
                if (isRouted(ModDest::Cutoff1, ofFilter) || isRouted(ModDest::CutoffBoth) || depthRouted || keyTrackRouted
                    || fp.envAmount != 0.0f || fp.keyTrack != 0.0f)
                    k[0] = cutoff;
                if (isRouted(ModDest::Resonance1, ofFilter)) k[1] = fp.resonance + mods.resonance[f];
                if (isRouted(ModDest::Drive))                k[2] = fp.drive + mods.drive;
                if (keyTrackRouted)                          k[3] = keyTrack;
                if (depthRouted)                             k[4] = fp.envAmount + mods.envDepth[f];
                if (isRouted(ModDest::Shape1, ofFilter))     k[5] = fp.shape + mods.shape[f];
            }
            v.filters[(size_t) f].setup(fp.kind, cutoff,
                                        fp.resonance + mods.resonance[f], juce::jlimit(0.0f, 1.0f, fp.shape + mods.shape[f]),
                                        params.driveAfterAmp ? 0.0f : juce::jmax(0.0f, fp.drive + mods.drive));
        }
        if (! params.parallel)
        {
            v.filters[0].process(v.left.data(), v.right.data(), oversampled);
            v.filters[1].process(v.left.data(), v.right.data(), oversampled);
        }
        else
        {
            std::copy(v.left.begin(), v.left.begin() + oversampled, v.scratchL.begin());
            std::copy(v.right.begin(), v.right.begin() + oversampled, v.scratchR.begin());
            v.filters[0].process(v.left.data(), v.right.data(), oversampled);
            v.filters[1].process(v.scratchL.data(), v.scratchR.data(), oversampled);
            const float a = 1.0f - params.balance, b = params.balance;
            for (int i = 0; i < oversampled; ++i)
            {
                v.left[(size_t) i] = v.left[(size_t) i] * a + v.scratchL[(size_t) i] * b;
                v.right[(size_t) i] = v.right[(size_t) i] * a + v.scratchR[(size_t) i] * b;
            }
        }

        // Amp: envelope, velocity, zone level and pan, LFO volume and pan
        const float velocityGain = (1.0f - params.velocity) + params.velocity * v.velocity * v.velocity;
        // (the unison level and pan ramp across the sub-block, so a change to them has no steps)
        const float gain = (params.driveAfterAmp ? 1.0f : master) * velocityGain * juce::Decibels::decibelsToGain(zone.volumeDb) * mods.volume;
        auto panGains = [&](float unisonPan, float& l, float& r)
        {
            const float pan = juce::jlimit(-1.0f, 1.0f, zone.pan + mods.pan + unisonPan);
            l = juce::jmin(1.0f, std::cos((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f) * juce::MathConstants<float>::sqrt2);
            r = juce::jmin(1.0f, std::sin((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f) * juce::MathConstants<float>::sqrt2);
        };
        float panL0, panR0, panL, panR;
        panGains(unisonPanFrom, panL0, panR0);
        panGains(v.unisonPan, panL, panR);
        const bool driveLater = params.driveAfterAmp;
        for (int i = 0; i < n; ++i)
        {
            const float ramp = (float) (i + 1) / (float) n;
            float g = gain * (unisonGainFrom + (v.unisonGain - unisonGainFrom) * ramp) * v.amp.next();
            v.filterEnv.next();
            v.pitchEnv.next();
            v.positionEnv.next();
            if (v.fadeInSamples > 0)
                g *= 1.0f - (float) v.fadeInSamples-- / (float) v.fadeInLength;
            if (v.stealSamples > 0)
            {
                g *= (float) v.stealSamples / (float) v.stealLength;
                if (--v.stealSamples == 0)
                {
                    v.amp.kill();
                    playing = false;
                }
            }
            for (int k = i * kOversampling; k < (i + 1) * kOversampling; ++k)
            {
                v.left[(size_t) k] *= g;
                v.right[(size_t) k] *= g;
            }
        }
        if (driveLater)
        {
            // After the envelope: each filter's drive in turn (with the LFO's)
            for (int f = 0; f < 2; ++f)
                FilterSlot::drive(v.left.data(), v.right.data(), oversampled, juce::jmax(0.0f, params.filters[(size_t) f].drive + mods.drive));
            // Master level after the drive, so the drive acts on the envelope's level
        }
        const float post = driveLater ? master : 1.0f;
        for (int i = 0; i < oversampled; ++i)
        {
            const float ramp = (float) (i + 1) / (float) oversampled;
            m_mixL[(size_t) i] += v.left[(size_t) i] * post * (panL0 + (panL - panL0) * ramp);
            m_mixR[(size_t) i] += v.right[(size_t) i] * post * (panR0 + (panR - panR0) * ramp);
        }

        if (! v.stretched)
        {
            v.heardPosition = v.position;
            v.heardDirection = v.direction;
        }
        if (! playing || ! v.amp.isActive())
        {
            v.active = false;
            v.program.reset();
            v.zone = nullptr;
        }
    }

    // The mix, down to the host's rate
    m_mixDown.down(m_mixL.data(), m_mixR.data(), m_mixL.data(), m_mixR.data(), n);
    if (buffer.getNumChannels() > 1)
    {
        buffer.addFrom(0, start, m_mixL.data(), n);
        buffer.addFrom(1, start, m_mixR.data(), n);
    }
    else
    {
        buffer.addFrom(0, start, m_mixL.data(), n, 0.5f);
        buffer.addFrom(0, start, m_mixR.data(), n, 0.5f);
    }
}

} // namespace sampler
