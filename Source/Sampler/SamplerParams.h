/*
  ==============================================================================

    SamplerParams.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The plugin's parameters (all automatable, filter types included) and how
    each shows its value: Hz with the note, dB, ms/s, semitones, %, degrees.

  ==============================================================================
*/

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace sampler
{

/** The number of LFOs. */
constexpr int kNumLfos = 3;
/** The modulation matrix's slots (source -> destination -> amount). */
constexpr int kMatrixSlots = 8;


//==============================================================================
// Filters

enum class FilterKind
{
    Off, LP12, LP24, LPLadder, LPObxd12, LPObxd24, LPK35, LPDiode,
    HP12, HP24, HPK35, HPObxd12,
    BP12, BP24, Notch12, Notch24,
    Bell, LowShelf, HighShelf, Allpass,
    Phaser, FlangerPos, FlangerNeg, Vowel,
    Count
};

inline juce::StringArray filterKindNames()
{
    return { "Off", "LP 12 dB", "LP 24 dB", "LP Ladder", "LP OB-Xd 12", "LP OB-Xd 24", "LP K35", "LP Diode",
             "HP 12 dB", "HP 24 dB", "HP K35", "HP OB-Xd 12",
             "BP 12 dB", "BP 24 dB", "Notch 12 dB", "Notch 24 dB",
             "Bell", "Low Shelf", "High Shelf", "Allpass",
             "Phaser", "Flanger +", juce::String::fromUTF8("Flanger \xe2\x88\x92"), "Vowel" };
}

/** What the filter's Shape knob does for a type ("" when it does nothing). */
inline juce::String filterShapeName(FilterKind kind)
{
    switch (kind)
    {
        case FilterKind::Bell: case FilterKind::LowShelf: case FilterKind::HighShelf: return "Gain";
        case FilterKind::Phaser: return "Stages";
        case FilterKind::FlangerPos: case FilterKind::FlangerNeg: return "Mix";
        case FilterKind::Vowel: return "Vowel";
        default: return {};
    }
}

/** The Shape knob's value as shown for a type (0..1 in). */
juce::String filterShapeText(FilterKind kind, float shape);
/** Bell / shelf gain in dB for a Shape value. */
inline float shapeToGainDb(float shape) { return (shape * 2.0f - 1.0f) * 24.0f; }
/** Phaser stages (2..12, even) for a Shape value. */
inline int shapeToStages(float shape) { return 2 + 2 * juce::jlimit(0, 5, (int) std::floor(shape * 5.999f)); }
/** What the Resonance knob does for a type. */
inline juce::String filterResonanceName(FilterKind kind)
{
    switch (kind)
    {
        case FilterKind::Phaser: case FilterKind::FlangerPos: case FilterKind::FlangerNeg: return "Feedback";
        case FilterKind::Vowel: return "Sharpness";
        default: return "Resonance";
    }
}
/** What the Cutoff knob does for a type. */
inline juce::String filterCutoffName(FilterKind kind)
{
    switch (kind)
    {
        case FilterKind::Bell: case FilterKind::Phaser: case FilterKind::FlangerPos: case FilterKind::FlangerNeg: return "Frequency";
        case FilterKind::Vowel: return "Formant";
        default: return "Cutoff";
    }
}

//==============================================================================
// Envelope curves: -1 logarithmic .. 0 linear .. +1 exponential

/** The progress (0..1) of an envelope segment at time t (0..1) for a curve.
    Rising (attack): exponential starts slow, logarithmic starts fast.
    Falling (decay, release): exponential drops fast then tails off,
    logarithmic holds then drops. */
inline float envelopeCurve(float t, float curve, bool rising)
{
    const float k = std::abs(curve) * 8.0f;
    if (k < 0.01f)
        return t;
    const bool slowStart = rising ? curve > 0.0f : curve < 0.0f;
    return slowStart ? (std::exp(k * t) - 1.0f) / (std::exp(k) - 1.0f)
                     : (1.0f - std::exp(-k * t)) / (1.0f - std::exp(-k));
}

/** "Exp 40 %", "Linear", "Log 25 %". */
inline juce::String curveText(float curve)
{
    const int percent = juce::roundToInt(std::abs(curve) * 100.0f);
    return percent == 0 ? juce::String("Linear") : (curve > 0.0f ? "Exp " : "Log ") + juce::String(percent) + " %";
}

//==============================================================================
// LFOs

enum class LfoShape { Sine, Triangle, SawUp, SawDown, Square, SampleHold, SmoothRandom, Count };
inline juce::StringArray lfoShapeNames() { return { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H", "Smooth Random" }; }

/** The synced LFO lengths, in beats (quarter notes), with their names. */
struct SyncDivision { const char* name; double beats; };
inline const std::array<SyncDivision, 19>& syncDivisions()
{
    static const std::array<SyncDivision, 19> d { {
        { "1/64", 1.0 / 16 }, { "1/32T", 1.0 / 12 }, { "1/32", 1.0 / 8 }, { "1/16T", 1.0 / 6 }, { "1/16", 0.25 },
        { "1/16D", 0.375 }, { "1/8T", 1.0 / 3 }, { "1/8", 0.5 }, { "1/8D", 0.75 }, { "1/4T", 2.0 / 3 },
        { "1/4", 1.0 }, { "1/4D", 1.5 }, { "1/2", 2.0 }, { "1 bar", 4.0 }, { "2 bars", 8.0 },
        { "4 bars", 16.0 }, { "8 bars", 32.0 }, { "12 bars", 48.0 }, { "16 bars", 64.0 } } };
    return d;
}

/** What the LFOs and the matrix can move, in menu order (modDestGroups). Filter 2's
    follow Filter 1's in the same order, and every envelope has its four stages. */
enum class ModDest
{
    Off, Pitch, Position, FmAmount, Volume, Pan,
    CutoffBoth, Drive,
    Cutoff1, Resonance1, KeyTrack1, EnvDepth1, Shape1,
    Cutoff2, Resonance2, KeyTrack2, EnvDepth2, Shape2,
    AmpAttack, AmpDecay, AmpSustain, AmpRelease,
    FilterAttack, FilterDecay, FilterSustain, FilterRelease,
    PitchAttack, PitchDecay, PitchSustain, PitchRelease,
    PositionAttack, PositionDecay, PositionSustain, PositionRelease,
    Count
};
/** From a destination of Filter 1 to the same one of Filter 2. */
constexpr int kFilterDestStride = (int) ModDest::Cutoff2 - (int) ModDest::Cutoff1;

/** Consecutive choices shown under one name: a submenu, or the menu itself when unnamed. */
struct ChoiceGroup { juce::String name; juce::StringArray choices; };

/** The destinations by the panel's sections, in ModDest's order. */
inline std::vector<ChoiceGroup> modDestGroups()
{
    std::vector<ChoiceGroup> groups { { {}, { "Off", "Pitch", "Position", "FM Amount", "Volume", "Pan" } },
                                      { "Both Filters", { "Both Cutoffs", "Both Drives" } } };
    for (const juce::String filter : { "Filter 1", "Filter 2" })   // Shape: the filter type's own (vowel, phaser stages, flanger mix, bell / shelf gain)
        groups.push_back({ filter, { filter + " Cutoff", filter + " Resonance", filter + " Key Track", filter + " Env Depth", filter + " Shape" } });
    for (const juce::String env : { "Amp Env", "Filter Env", "Pitch Env", "Position Env" })
        groups.push_back({ env, { env + " Attack", env + " Decay", env + " Sustain", env + " Release" } });
    return groups;
}

inline juce::StringArray modDestNames()
{
    juce::StringArray names;
    for (const auto& group : modDestGroups())
        names.addArray(group.choices);
    jassert(names.size() == (int) ModDest::Count);
    return names;
}

/** The modulation matrix's sources. Envelopes, velocity, mod wheel and
    aftertouch are unipolar (0..1); the LFOs and Key are bipolar (-1..1:
    Key is +-1 five octaves from C3). */
enum class ModSource { Off, AmpEnv, FilterEnv, PitchEnv, PositionEnv, Lfo1, Lfo2, Lfo3, Velocity, Key, ModWheel, Aftertouch, Breath, Count };
inline juce::StringArray modSourceNames()
{
    return { "Off", "Amp Env", "Filter Env", "Pitch Env", "Position Env", "LFO 1", "LFO 2", "LFO 3",
             "Velocity", "Key", "Mod Wheel", "Aftertouch", "CC 2 Breath" };
}

//==============================================================================
// IDs

namespace id
{
    inline const juce::String volume = "volume", tune = "tune", fine = "fine", bendUp = "bendUp", bendDown = "bendDown",
        legacyBendRange = "bendRange",   // before Bend Up/Down: one range both ways (old states)
       
        velocity = "velocity", glide = "glide", polyphony = "polyphony",
        routing = "routing", balance = "balance",
        speed = "speed", speedSync = "speedSync", drivePosition = "drivePosition",
        stretchMode = "stretchMode", unisonVoices = "unisonVoices", unisonDetune = "unisonDetune", unisonSpread = "unisonSpread", unisonMode = "unisonMode", fmAmount = "fmAmount", fmRatio = "fmRatio", fmFine = "fmFine", fmFeedback = "fmFeedback", fmEnv = "fmEnv", legato = "legato",
        position = "position", positionMode = "positionMode", grainSize = "grainSize", startPhase = "startPhase";

    // Filters: "f1Type", "f2Cutoff", ...
    inline juce::String filter(int index, const char* name) { return "f" + juce::String(index + 1) + name; }

    // Envelopes: "ampAttack", "filterDecay", "pitchSustain", ...
    inline juce::String env(const char* envelope, const char* stage) { return juce::String(envelope) + stage; }
    inline const juce::String pitchEnvPitch = "pitchEnvPitch", positionEnvAmount = "positionEnvAmount";
    inline const juce::String legacyPitchEnvPosition = "pitchEnvPosition";   // before the Position envelope: the pitch envelope's depth to position (old states)

    // LFOs: "lfo1Shape", ...
    inline juce::String lfo(int index, const char* name) { return "lfo" + juce::String(index + 1) + name; }

    // Modulation matrix: "mm1Source", "mm1Dest", "mm1Amount", ...
    inline juce::String matrix(int slot, const char* name) { return "mm" + juce::String(slot + 1) + name; }
}

/** Shared with the parameters' text functions, so the Shape knob of each
    filter shows its value for the filter's current type. */
struct ParamContext
{
    std::array<std::atomic<int>, 2> filterKinds {};
};

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout(std::shared_ptr<ParamContext> context);

//==============================================================================
// Value text

/** "440 Hz · A3", "1.20 kHz · D5" (C3 = MIDI 60). */
juce::String hzWithNote(float hz);
/** "12 ms", "1.25 s". */
juce::String timeText(float seconds);
/** Note name of a frequency (nearest), with cents when off by more than 5. */
juce::String noteOfFrequency(float hz);

} // namespace sampler
