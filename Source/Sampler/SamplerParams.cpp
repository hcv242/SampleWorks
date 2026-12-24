/*
  ==============================================================================

    SamplerParams.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerParams.h"
#include "../Utils/NoteNames.h"

namespace sampler
{

namespace
{
    const juce::String minus = juce::String::fromUTF8("\xe2\x88\x92");

    juce::String signedText(float v, int decimals, const juce::String& unit)
    {
        // (JUCE reads 0 decimals as "as many as it takes": round instead)
        const auto magnitude = decimals > 0 ? juce::String(std::abs(v), decimals) : juce::String(juce::roundToInt(std::abs(v)));
        const bool zero = magnitude.getDoubleValue() == 0.0;
        return (zero ? juce::String() : v < 0 ? minus : juce::String("+")) + magnitude + unit;
    }

    /** The number in typed text ("1.2k", "−3 dB", "440Hz"). */
    float parseNumber(const juce::String& text)
    {
        auto t = text.trim().replace(minus, "-");
        float v = t.retainCharacters("0123456789.-+").getFloatValue();
        if (t.containsIgnoreCase("k"))   // "1.2k", "1.2 kHz"
            v *= 1000.0f;
        return v;
    }

    using Float = juce::AudioParameterFloat;
    using Attr = juce::AudioParameterFloatAttributes;

    std::unique_ptr<Float> floatParam(const juce::String& paramId, const juce::String& name, juce::NormalisableRange<float> range,
                                      float defaultValue, std::function<juce::String(float)> text,
                                      std::function<float(const juce::String&)> parse = nullptr)
    {
        if (parse == nullptr)
            parse = parseNumber;
        return std::make_unique<Float>(juce::ParameterID { paramId, 1 }, name, range, defaultValue,
                                       Attr().withStringFromValueFunction([text](float v, int) { return text(v); })
                                             .withValueFromStringFunction(parse));
    }

    juce::NormalisableRange<float> skewed(float lo, float hi, float centre)
    {
        juce::NormalisableRange<float> r(lo, hi);
        r.setSkewForCentre(centre);
        return r;
    }

    std::function<juce::String(float)> percent(bool bipolar = false)
    {
        return [bipolar](float v) { return bipolar ? signedText(v * 100.0f, 0, " %") : juce::String(juce::roundToInt(v * 100.0f)) + " %"; };
    }
    std::function<float(const juce::String&)> parsePercent() { return [](const juce::String& t) { return parseNumber(t) / 100.0f; }; }

    std::function<float(const juce::String&)> parseTime()
    {
        return [](const juce::String& t)
        {
            const float v = parseNumber(t);
            return t.containsIgnoreCase("ms") || ! t.containsIgnoreCase("s") ? v / 1000.0f : v;
        };
    }

    std::function<float(const juce::String&)> parseHz()
    {
        return [](const juce::String& t)
        {
            // A note name ("A3", "C#5") or a frequency
            const int note = sampleworks::parseNoteName(t.upToFirstOccurrenceOf(" ", false, false));
            if (note >= 0 && ! t.trim().containsOnly("0123456789.k "))
                return 440.0f * std::pow(2.0f, (float) (note - 69) / 12.0f);
            return parseNumber(t);
        };
    }
}

juce::String noteOfFrequency(float hz)
{
    if (hz <= 0.0f)
        return {};
    const float midi = 69.0f + 12.0f * std::log2(hz / 440.0f);
    const int nearest = juce::roundToInt(midi);
    if (nearest < 0 || nearest > 127)
        return {};
    const int cents = juce::roundToInt((midi - (float) nearest) * 100.0f);
    auto name = sampleworks::noteName(nearest);
    if (std::abs(cents) > 5)
        name << " " << signedText((float) cents, 0, "c");
    return name;
}

juce::String hzWithNote(float hz)
{
    juce::String text = hz >= 1000.0f ? juce::String(hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz"
                                      : juce::String(hz, hz < 100.0f ? 1 : 0) + " Hz";
    // The nearest note (the cents are left out: the read-outs are short)
    const float midi = 69.0f + 12.0f * std::log2(juce::jmax(1.0f, hz) / 440.0f);
    const int nearest = juce::roundToInt(midi);
    if (nearest >= 0 && nearest <= 127)
        text << juce::String::fromUTF8(" \xc2\xb7 ") << sampleworks::noteName(nearest);
    return text;
}

juce::String timeText(float seconds)
{
    if (seconds < 1.0f)
        return juce::String(seconds * 1000.0f, seconds < 0.01f ? 1 : 0) + " ms";
    return juce::String(seconds, 2) + " s";
}

juce::String filterShapeText(FilterKind kind, float shape)
{
    switch (kind)
    {
        case FilterKind::Bell: case FilterKind::LowShelf: case FilterKind::HighShelf:
            return signedText(shapeToGainDb(shape), 1, " dB");
        case FilterKind::Phaser:
            return juce::String(shapeToStages(shape)) + " stages";
        case FilterKind::FlangerPos: case FilterKind::FlangerNeg:
            return juce::String(juce::roundToInt(shape * 100.0f)) + " % wet";
        case FilterKind::Vowel:
        {
            // A - E - I - O - U, with the blend between neighbours
            static const char* vowels[] = { "A", "E", "I", "O", "U" };
            const float position = shape * 4.0f;
            const int a = juce::jlimit(0, 4, (int) std::floor(position));
            const int b = juce::jmin(4, a + 1);
            const float t = position - (float) a;
            if (t < 0.05f || a == b) return vowels[a];
            if (t > 0.95f) return vowels[b];
            return juce::String(vowels[a]) + juce::String::fromUTF8("\xe2\x86\x92") + vowels[b] + " " + juce::String(juce::roundToInt(t * 100.0f)) + " %";
        }
        default:
            return juce::String::fromUTF8("\xe2\x80\x94");
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout(std::shared_ptr<ParamContext> context)
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto dB = [](float v) { return v <= -59.9f ? juce::String::fromUTF8("\xe2\x88\x92\xe2\x88\x9e dB") : signedText(v, 1, " dB"); };

    // Global
    layout.add(floatParam(id::volume, "Volume", { -60.0f, 12.0f, 0.1f }, -6.0f, dB));
    layout.add(floatParam(id::tune, "Tune", { -24.0f, 24.0f, 1.0f }, 0.0f, [](float v) { return signedText(v, 0, " st"); }));
    layout.add(floatParam(id::fine, "Fine", { -100.0f, 100.0f, 1.0f }, 0.0f, [](float v) { return signedText(v, 0, " ct"); }));
    // Pitch bend: how far the wheel bends up (fully up) and down (fully down), in semitones
    auto semitones = [](float v) { return juce::String(juce::roundToInt(v)) + " st"; };
    layout.add(floatParam(id::bendUp, "Bend Up", { 0.0f, 48.0f, 1.0f }, 2.0f, semitones));
    layout.add(floatParam(id::bendDown, "Bend Down", { 0.0f, 48.0f, 1.0f }, 2.0f, semitones));
    layout.add(floatParam(id::velocity, "Velocity", { 0.0f, 1.0f }, 0.75f, percent(), parsePercent()));
    layout.add(floatParam(id::glide, "Glide", skewed(0.0f, 2.0f, 0.2f), 0.0f, [](float v) { return v <= 0.0005f ? juce::String("Off") : timeText(v); }, parseTime()));
    layout.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID { id::polyphony, 1 }, "Polyphony", 1, 64, 32,
                                                         juce::AudioParameterIntAttributes().withStringFromValueFunction(
                                                             [](int v, int) { return juce::String(v) + (v == 1 ? " voice" : " voices"); })));

    // Time-stretch (zones set to Stretch or Formant)
    juce::NormalisableRange<float> speedRange(0.25f, 4.0f);
    speedRange.setSkewForCentre(1.0f);
    layout.add(floatParam(id::speed, "Speed", speedRange, 1.0f, [](float v) { return juce::String(juce::roundToInt(v * 100.0f)) + " %"; }, parsePercent()));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id::speedSync, 1 }, "Sync Speed to Tempo", false));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::stretchMode, 1 }, "Time Stretch",
                                                            juce::StringArray { "Per Zone", "All Zones" }, 0));

    // Position: in wavetable zones, the frame (0 the first, 1 the last). In sample
    // zones, by the Position Mode: Start (where each note starts in the sample) or
    // Scan (grains read around that point, held there while the note sounds). The
    // LFOs, the matrix and the position envelope move it
    layout.add(floatParam(id::position, "Position", { 0.0f, 1.0f }, 0.0f, percent(), parsePercent()));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::positionMode, 1 }, "Position Mode",
                                                            juce::StringArray { "Start", "Scan" }, 0));
    layout.add(floatParam(id::grainSize, "Grain Size", skewed(0.01f, 0.5f, 0.08f), 0.08f, [](float v) { return timeText(v); }, parseTime()));
    // Start Phase (wavetable and single-cycle zones, played as an oscillator): 0 runs free,
    // so a note starts wherever the oscillator has got to; above 0 each key press starts
    // it at that phase (360 is the cycle's beginning)
    layout.add(floatParam(id::startPhase, "Start Phase", { 0.0f, 360.0f, 1.0f }, 0.0f,
                          [](float v) { return v < 0.5f ? juce::String("Free") : juce::String(juce::roundToInt(v)) + juce::String::fromUTF8("\xc2\xb0"); }));

    // FM: a sine modulator for each voice, at Ratio times the note's frequency (Fine
    // detunes it), phase-modulating the sample or wavetable it plays; Amount is the
    // depth (up to an index of 8), Feedback turns the sine toward a saw, and Envelope
    // lets the filter, pitch or position envelope shape the depth over the note
    layout.add(floatParam(id::fmAmount, "FM Amount", { 0.0f, 1.0f }, 0.0f, percent(), parsePercent()));
    layout.add(floatParam(id::fmRatio, "FM Ratio", { 0.5f, 16.0f, 0.5f }, 1.0f,
                          [](float v) { return juce::String(v, v == std::floor(v) ? 0 : 1); }));
    layout.add(floatParam(id::fmFine, "FM Fine", { -50.0f, 50.0f, 0.1f }, 0.0f, [](float v) { return signedText(v, 1, " ct"); }));
    layout.add(floatParam(id::fmFeedback, "FM Feedback", { 0.0f, 1.0f }, 0.0f, percent(), parsePercent()));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::fmEnv, 1 }, "FM Envelope",
                                                            juce::StringArray { "None", "Filter Env", "Pitch Env", "Position Env" }, 0));

    // Legato: one note at a time; a note played while another is held carries on
    // the sounding one (no new attack), gliding to it by Glide; letting go goes
    // back to the key still held
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id::legato, 1 }, "Legato", false));

    // Unison: each note played by several voices, detuned and spread across the stereo field
    layout.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID { id::unisonVoices, 1 }, "Unison Voices", 1, 8, 1,
                                                         juce::AudioParameterIntAttributes().withStringFromValueFunction(
                                                             [](int v, int) { return v == 1 ? juce::String("Off") : juce::String(v) + " voices"; })));
    layout.add(floatParam(id::unisonDetune, "Unison Detune", { 0.0f, 100.0f, 0.1f }, 15.0f, [](float v) { return juce::String(v, 1) + " ct"; }));
    layout.add(floatParam(id::unisonSpread, "Unison Spread", { 0.0f, 1.0f }, 0.6f, percent(), parsePercent()));
    // How the voices differ: Classic (evenly detuned, all starting together: a sweep at the
    // start), Spread (each starting a little later into the sample: no sweep), Random
    // (detune and start drawn anew for each note) and Octaves (stacked an octave apart)
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::unisonMode, 1 }, "Unison Mode",
                                                            juce::StringArray { "Classic", "Spread", "Random", "Octaves" }, 0));

    // Filters
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::routing, 1 }, "Filter Routing",
                                                            juce::StringArray { "Series", "Parallel" }, 0));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::drivePosition, 1 }, "Drive Position",
                                                            juce::StringArray { "Before Amp Env", "After Amp Env" }, 0));
    layout.add(floatParam(id::balance, "Filter Balance", { 0.0f, 1.0f }, 0.5f, [](float v)
    {
        const int a = juce::roundToInt((1.0f - v) * 100.0f);
        return "F1 " + juce::String(a) + " / F2 " + juce::String(100 - a);
    }, parsePercent()));
    for (int f = 0; f < 2; ++f)
    {
        const juce::String n = "Filter " + juce::String(f + 1) + " ";
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::filter(f, "Type"), 1 }, n + "Type",
                                                                filterKindNames(), f == 0 ? (int) FilterKind::LP24 : (int) FilterKind::Off));
        layout.add(floatParam(id::filter(f, "Cutoff"), n + "Cutoff", skewed(20.0f, 20000.0f, 1000.0f), f == 0 ? 8000.0f : 1000.0f, hzWithNote, parseHz()));
        layout.add(floatParam(id::filter(f, "Resonance"), n + "Resonance", { 0.0f, 1.0f }, 0.2f, percent(), parsePercent()));
        layout.add(floatParam(id::filter(f, "Drive"), n + "Drive", { 0.0f, 36.0f, 0.1f }, 0.0f, [](float v) { return v < 0.05f ? juce::String("0 dB") : signedText(v, 1, " dB"); }));
        layout.add(floatParam(id::filter(f, "KeyTrack"), n + "Key Track", { 0.0f, 1.0f }, 0.0f, percent(), parsePercent()));
        layout.add(floatParam(id::filter(f, "EnvAmount"), n + "Env Amount", { -8.0f, 8.0f, 0.01f }, 0.0f, [](float v) { return signedText(v, 2, " oct"); }));
        layout.add(floatParam(id::filter(f, "Shape"), n + "Shape", { 0.0f, 1.0f }, 0.5f, [context, f](float v)
        {
            const auto kind = (FilterKind) context->filterKinds[(size_t) f].load();
            return filterShapeText(kind, v);
        }, parsePercent()));
    }

    // Envelopes
    struct EnvDefaults { const char* key; const char* name; float a, d, s, r; };
    for (auto e : { EnvDefaults { "amp", "Amp", 0.002f, 0.3f, 1.0f, 0.15f },
                    EnvDefaults { "filter", "Filter", 0.002f, 0.4f, 0.0f, 0.3f },
                    EnvDefaults { "pitch", "Pitch", 0.0f, 0.2f, 0.0f, 0.2f },
                    EnvDefaults { "position", "Position", 0.0f, 0.5f, 0.0f, 0.3f } })
    {
        const juce::String n = juce::String(e.name) + " Env ";
        layout.add(floatParam(id::env(e.key, "Attack"), n + "Attack", skewed(0.0f, 10.0f, 0.5f), e.a, timeText, parseTime()));
        layout.add(floatParam(id::env(e.key, "Decay"), n + "Decay", skewed(0.0f, 20.0f, 1.0f), e.d, timeText, parseTime()));
        layout.add(floatParam(id::env(e.key, "Sustain"), n + "Sustain", { 0.0f, 1.0f }, e.s, percent(), parsePercent()));
        layout.add(floatParam(id::env(e.key, "Release"), n + "Release", skewed(0.0f, 20.0f, 1.0f), e.r, timeText, parseTime()));
        // Curves of the segments
        auto parseCurve = [](const juce::String& t)
        {
            const float v = juce::jlimit(0.0f, 1.0f, std::abs(parseNumber(t)) / 100.0f);
            return t.containsIgnoreCase("log") || t.trim().startsWith("-") || t.contains(minus) ? -v : v;
        };
        layout.add(floatParam(id::env(e.key, "AttackCurve"), n + "Attack Curve", { -1.0f, 1.0f }, 0.0f, curveText, parseCurve));
        layout.add(floatParam(id::env(e.key, "DecayCurve"), n + "Decay Curve", { -1.0f, 1.0f }, 0.6f, curveText, parseCurve));
        layout.add(floatParam(id::env(e.key, "ReleaseCurve"), n + "Release Curve", { -1.0f, 1.0f }, 0.6f, curveText, parseCurve));
    }
    layout.add(floatParam(id::pitchEnvPitch, "Pitch Env to Pitch", { -48.0f, 48.0f, 0.01f }, 0.0f, [](float v) { return signedText(v, 2, " st"); }));
    layout.add(floatParam(id::positionEnvAmount, "Position Env to Position", { -1.0f, 1.0f }, 0.0f, percent(true), parsePercent()));

    // LFOs
    juce::StringArray divisions;
    for (auto& d : syncDivisions())
        divisions.add(d.name);
    for (int l = 0; l < kNumLfos; ++l)
    {
        const juce::String n = "LFO " + juce::String(l + 1) + " ";
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::lfo(l, "Shape"), 1 }, n + "Shape", lfoShapeNames(), 0));
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id::lfo(l, "Sync"), 1 }, n + "Tempo Sync", l == 1));
        layout.add(floatParam(id::lfo(l, "Rate"), n + "Rate", skewed(0.01f, 40.0f, 2.0f), 2.0f,
                              [](float v) { return juce::String(v, v < 1.0f ? 3 : v < 10.0f ? 2 : 1) + " Hz"; }));
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::lfo(l, "Division"), 1 }, n + "Sync Length", divisions, 10));
        layout.add(floatParam(id::lfo(l, "Phase"), n + "Phase", { 0.0f, 360.0f, 1.0f }, 0.0f,
                              [](float v) { return juce::String(juce::roundToInt(v)) + juce::String::fromUTF8("\xc2\xb0"); }));
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id::lfo(l, "SongPos"), 1 }, n + "Song Position", true));
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id::lfo(l, "Retrigger"), 1 }, n + "Retrigger", false));
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::lfo(l, "Dest"), 1 }, n + "Destination", modDestNames(),
                                                                l == 0 ? (int) ModDest::Cutoff1 : (int) ModDest::Off));
        layout.add(floatParam(id::lfo(l, "Amount"), n + "Amount", { -1.0f, 1.0f }, 0.0f, percent(true), parsePercent()));
    }

    // Modulation matrix
    for (int m = 0; m < kMatrixSlots; ++m)
    {
        const juce::String n = "Matrix " + juce::String(m + 1) + " ";
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::matrix(m, "Source"), 1 }, n + "Source", modSourceNames(), 0));
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id::matrix(m, "Dest"), 1 }, n + "Destination", modDestNames(), 0));
        layout.add(floatParam(id::matrix(m, "Amount"), n + "Amount", { -1.0f, 1.0f, 0.01f }, 0.0f, percent(true), parsePercent()));
    }
    return layout;
}

} // namespace sampler
