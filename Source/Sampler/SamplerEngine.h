/*
  ==============================================================================

    SamplerEngine.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The voices: each plays a zone (sample start, loop with its crossfade,
    ping-pong, end), through the amp, filter and pitch envelopes, two
    filters in series or parallel (tanh drive after each), modulated by
    two global unipolar LFOs (free, or synced and locked to the song
    position). All of that runs at twice the host's rate (SamplerOversampling),
    against aliasing. Zones set to Stretch play through Signalsmith Stretch: time
    and pitch apart. Zones that keep their formants are filtered to put them
    back after the transposition (SamplerFormant).

  ==============================================================================
*/

#pragma once

#include "SamplerModel.h"
#include "SamplerFilters.h"
#include "SamplerOversampling.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <random>


namespace sampler
{

/** The knobs modulation can move, as the engine reports them to the UI. */
namespace ModKnob
{
    enum : int
    {
        Volume, Tune, Position, FmAmount,
        Filter1,                  // six a filter, in the panel's order: cutoff, resonance, drive, key track, env, shape
        Filter2 = Filter1 + 6,
        Envelopes = Filter2 + 6,  // four an envelope (amp, filter, pitch, position): attack, decay, sustain, release
        Count = Envelopes + 16
    };
}

enum class UnisonMode { Classic, Spread, Random, Octaves };

/** The parameter values for a block, read from the processor's parameters. */
struct EngineParams
{
    float volumeDb = -6.0f, tune = 0.0f, fine = 0.0f, bendUp = 2.0f, bendDown = 2.0f, velocity = 0.75f, glide = 0.0f;
    int polyphony = 32;
    float speed = 1.0f;
    bool speedSync = false;
    bool stretchAll = false;        // every zone stretched (else the zones set to Stretch)
    float position = 0.0f;          // 0..1: wavetable zones across the frames; sample zones the start, or the scan point
    bool positionScan = false;      // sample zones: Position scans the sample with grains (else sets where notes start)
    float grainSize = 0.08f;        // seconds
    float startPhase = 0.0f;        // degrees, wavetable zones: 0 runs free, above 0 where each note starts in the cycle
    bool mpe = true;                // always on: channels 2-16 bend their own notes (no UI or parameter)
    bool legato = false;            // one note at a time, joined: no new attack while a key is held
    int unisonVoices = 1;
    float unisonDetune = 15.0f;     // cents, between the outermost voices and the centre
    float unisonSpread = 0.6f;      // 0..1 of the stereo field
    UnisonMode unisonMode = UnisonMode::Classic;
    float fmAmount = 0.0f, fmRatio = 1.0f, fmFine = 0.0f, fmFeedback = 0.0f;
    int fmEnv = 0;                  // the envelope shaping the FM depth: 0 none, 1 filter, 2 pitch
    bool parallel = false;
    bool driveAfterAmp = false;   // tanh drive after the amp envelope (else after each filter)
    float balance = 0.5f;

    struct Filter { FilterKind kind = FilterKind::Off; float cutoff = 1000, resonance = 0, drive = 0, keyTrack = 0, envAmount = 0, shape = 0.5f; };
    std::array<Filter, 2> filters;

    struct Env { float attack = 0, decay = 0.3f, sustain = 1, release = 0.1f, attackCurve = 0, decayCurve = 0.6f, releaseCurve = 0.6f; };
    Env amp, filterEnv, pitchEnv, positionEnv;
    float pitchEnvPitch = 0.0f, positionEnvAmount = 0.0f;

    struct Lfo
    {
        LfoShape shape = LfoShape::Sine;
        bool sync = false, songPosition = true, retrigger = false;
        float rate = 2.0f, phase = 0.0f, amount = 0.0f;
        int division = 10;
        ModDest dest = ModDest::Off;
    };
    std::array<Lfo, kNumLfos> lfos;

    struct MatrixSlot { ModSource source = ModSource::Off; ModDest dest = ModDest::Off; float amount = 0.0f; };
    std::array<MatrixSlot, kMatrixSlots> matrix;
};

/** The host's transport for a block. */
struct Transport
{
    double bpm = 120.0;
    bool playing = false;
    bool hasPosition = false;
    double ppq = 0.0;   // quarter notes at the block's start
};

class Envelope
{
public:
    void setSampleRate(double sr) { m_sampleRate = sr; }
    void set(const EngineParams::Env& e);
    void noteOn() { m_stage = Stage::Attack; m_time = 0.0f; m_from = m_level; }
    void noteOff() { if (m_stage != Stage::Idle && m_stage != Stage::Release) { m_stage = Stage::Release; m_time = 0.0f; m_from = m_level; } }
    void kill() { m_stage = Stage::Idle; m_level = 0.0f; }
    bool isActive() const { return m_stage != Stage::Idle; }
    float level() const { return m_level; }
    float next();

private:
    enum class Stage { Idle, Attack, Decay, Sustain, Release };
    Stage m_stage = Stage::Idle;
    double m_sampleRate = 44100.0;
    float m_level = 0.0f, m_sustain = 1.0f;
    float m_time = 0.0f, m_from = 0.0f;   // progress through the segment (0..1), and the level it started at
    float m_attackStep = 1.0f, m_decayStep = 1.0f, m_releaseStep = 1.0f;
    float m_attackCurve = 0.0f, m_decayCurve = 0.6f, m_releaseCurve = 0.6f;
};

class SamplerEngine
{
public:
    SamplerEngine();
    ~SamplerEngine();

    static constexpr int kMaxVoices = 64;
    /** The delay of the oversampling filters, in samples. */
    static constexpr int kLatency = 5;
    /** Modulation moves in steps of this many samples. */
    static constexpr int kSubBlock = FilterSlot::kSubBlock / kOversampling;

    void prepare(double sampleRate);
    /** The programs, swapped in by the processor (between blocks). Notes already
        sounding take the edits to their zone's tuning and time stretch. */
    void setBank(std::shared_ptr<const Bank> bank);
    /** The program that notes play: set by MIDI Program Change or the UI. */
    std::atomic<int> currentProgram { 0 };

    /** Renders a block (adds to the buffer, which the caller clears). */
    void process(juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi,
                 const EngineParams& params, const Transport& transport);

    void allNotesOff();

    /** For the UI: the LFO values (0..1) and the playheads of the sounding
        voices (zone index, position in frames). */
    std::array<std::atomic<float>, kNumLfos> lfoValues {};
    struct Playhead { std::atomic<int> zone { -1 }; std::atomic<float> position { 0.0f }; };
    std::array<Playhead, 8> playheads;
    /** For the UI: where modulation has each knob (ModKnob, in its parameter's
        units) for the newest note held; NaN for a knob nothing modulates, and
        for all of them once no key is held. */
    std::array<std::atomic<float>, ModKnob::Count> knobValues;
    void clearKnobValues();

private:
    struct Voice;
    std::vector<std::unique_ptr<Voice>> m_voices;
    std::shared_ptr<const Bank> m_bank;
    double m_sampleRate = 44100.0;
    juce::int64 m_clock = 0;                    // samples rendered so far: what free-running oscillators run on
    juce::uint64 m_noteCounter = 0;
    juce::uint64 m_stackCounter = 0;            // each note's unison stack (a note and a zone) has its own id
    int m_unisonVoices = 1;                     // the voice count the stacks were last built for
    int m_voiceFadeLength = 960;                // samples: voices added or taken away by a Voices or stretch change fade this long
    int m_roundRobin = 0;
    float m_bend = 0.0f;                        // channel 1 (or any channel, MPE off): every note
    std::array<float, 17> m_channelBend {};     // MPE: each member channel's bend (-1..1)
    float m_mpeBendRange = 48.0f;               // semitones (RPN 0 on a member channel sets it)
    std::array<int, 17> m_rpnMsb, m_rpnLsb;     // the RPN each channel selected (CC 101/100; 127: none)
    bool m_sustainPedal = false;
    float m_modWheel = 0.0f;                    // CC 1 (any channel), 0..1
    float m_breath = 0.0f;                      // CC 2 (any channel), 0..1
    float m_pressure = 0.0f;                    // channel pressure (channel 1, or any channel with MPE off)
    std::array<float, 17> m_channelPressure {}; // MPE: each member channel's pressure
    std::array<float, 128> m_polyPressure {};   // polyphonic aftertouch, per key
    float m_lastNotePitch = -1.0f;
    std::array<bool, 128> m_keysDown {};
    std::array<int, 128> m_held {};             // the keys held, in the order they were pressed (legato goes back to the last)
    int m_heldCount = 0;
    void pressKey(int note);
    void releaseKey(int note);

    struct LfoState { double phase = 0.0; float value = 0.0f, held = 0.0f, from = 0.0f, to = 0.0f; };
    std::array<LfoState, kNumLfos> m_lfos;
    std::mt19937 m_random { 12345 };

    std::array<float, FilterSlot::kSubBlock> m_mixL {}, m_mixR {};   // the voices of a sub-block, oversampled
    HalfBand m_mixDown;
    std::array<float, ModKnob::Count> m_knobs;  // knobValues, as of the last sub-block

    void handleMidi(const juce::MidiMessage& m, const EngineParams& params);
    void noteOn(int note, float velocity, const EngineParams& params, int channel = 1);
    void noteOff(int note, int channel, const EngineParams& params);
    /** Unison changes reach the notes already sounding: voices added to or faded
        out of each stack when the count changes, and every voice's detune, pan and
        level re-aimed (they glide there in renderVoices). */
    void updateUnison(const EngineParams& params);
    /** Time stretch switched on or off reaches the notes already
        sounding: they crossfade into or out of the stretcher. */
    void updateStretch(const EngineParams& params);
    void advanceLfos(int numSamples, const EngineParams& params, const Transport& transport, double blockPpq);
    void renderVoices(juce::AudioBuffer<float>& buffer, int start, int numSamples,
                      const EngineParams& params, const Transport& transport);
};

} // namespace sampler
