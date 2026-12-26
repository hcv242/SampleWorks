/*
  ==============================================================================

    SamplerModel.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The instrument the plugin plays: samples (audio held in memory, saved in
    the plugin's state) and the zones that map them onto keys and velocities,
    each with its sample start/end and loop as SampleWorks' Loop Editor keeps
    them (LoopEdit::State: crossfade included).

    A Program is never changed once the audio thread may see it: an edit
    makes a new one (sharing the samples) and swaps it in.

  ==============================================================================
*/

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>
#include "../DSP/LoopEditModel.h"
#include "SamplerFormant.h"
#include "SamplerWavetable.h"
#include <array>
#include <memory>
#include <vector>

namespace sampler
{

struct SampleData
{
    juce::String name;
    juce::AudioBuffer<float> audio;   // 1 or 2 channels
    double sampleRate = 44100.0;
    int bitsPerSample = 24;
};

enum class LoopMode { Forward, PingPong };

/** A zone's sample and the points on it, as they were before an edit (SamplerSampleEdit). */
struct SampleState
{
    juce::String action;            // the edit, as Undo names it
    std::shared_ptr<const SampleData> sample;
    LoopEdit::State loop, original;
};

struct Zone
{
    std::shared_ptr<const SampleData> sample;
    juce::String name;
    juce::String sourceFile;        // the audio file it was loaded from (empty: from an instrument): where its file arrows step from
    int keyLow = 0, keyHigh = 127;
    int velLow = 1, velHigh = 127;
    int root = 60;                  // key at which the sample plays at its recorded pitch
    int tuneCents = 0;
    float volumeDb = 0.0f;
    float pan = 0.0f;               // -1..1
    int roundRobin = 0;             // 0 = always, 1..n = position in the cycle
    juce::String group;
    LoopEdit::State loop;           // start/end, loop points (end exclusive) and crossfade
    LoopEdit::State original;       // as loaded: what Reset goes back to
    LoopMode loopMode = LoopMode::Forward;
    bool stretch = false;           // time-stretch: plays at the Speed (or host tempo), pitch kept apart
    bool formant = false;           // keep the formants when transposed
    float bpm = 0.0f;               // the sample's tempo (for syncing to the host), 0: unknown
    int wavetableFrame = 0;         // > 0: a wavetable of frames this long (single cycles), played by Position

    // The sample's edits, latest last (kept while the plugin is open, not saved)
    std::vector<SampleState> undo, redo;

    // Derived (prepare()): the crossfaded samples that replace
    // [loop.loopEnd - n, loop.loopEnd) when the loop is played forwards
    std::shared_ptr<const juce::AudioBuffer<float>> crossfade;
    // ...and the wavetable's band-limited frames (wavetableFrame > 0)
    std::shared_ptr<const Wavetable> wavetable;
    // ...and the sample's formants (formant on)
    std::shared_ptr<const FormantMap> formants;
    bool isWavetable() const { return wavetable != nullptr; }
    /** A wavetable of one frame: a plain oscillator. */
    bool isSingleCycle() const { return isWavetable() && wavetable->numFrames == 1; }

    int numFrames() const { return sample ? sample->audio.getNumSamples() : 0; }
    bool hasLoop() const { return loop.loopOn && loop.loopEnd > loop.loopStart; }
    /** Makes the loop state valid for the sample and renders the crossfade. */
    void prepare();
};

struct Program
{
    juce::String name;
    juce::String sourceFile;   // the file it was loaded from (an instrument, or its first sample): where the file arrows step from
    int sourceIndex = 0;       // which program of a file that holds many (sourceCount of them; 0 = it does not)
    int sourceCount = 0;
    std::vector<Zone> zones;
    int roundRobinLength() const;
};

/** The 128 programs MIDI Program Change chooses from (empty slots: nullptr). */
struct Bank
{
    std::array<std::shared_ptr<const Program>, 128> programs {};
};

/** Every file the sampler opens: SampleWorks' instrument formats and audio files. */
juce::StringArray loadableExtensions();
bool canLoad(const juce::File& file);
/** An audio file (a sample), not an instrument. */
bool isAudioFile(const juce::File& file);
/** The file before or after (direction -1 or 1) this one in its folder, of the
    same kind (samples step through samples, instruments through instruments),
    in name order, wrapping around. None when it is the only one. */
juce::File siblingFile(const juce::File& file, int direction);

/** Reads an instrument (any format SampleWorks reads) or an audio file. Of a
    file that holds many programs (a disk image, a bank, a wave ROM), the one
    of that index (wrapping around). */
juce::Result loadProgram(const juce::File& file, Program& program,
                         const std::function<void(double)>& progress = nullptr, int index = 0);

/** Adds audio files as zones, rooted at the note in their name (else in
    their metadata). In an empty program they are spread over the keyboard;
    in one with zones each gets its root key only. */
juce::Result addAudioFiles(const juce::Array<juce::File>& files, Program& program);

/** Whether an audio file's sample is a single-cycle wave: as short as one, not
    dying away as a hit does, and with no loop but over the whole of it. */
bool looksLikeSingleCycle(const SampleData& sample, const LoopEdit::State& loop);
/** Makes an instrument's zone an oscillator when its sample is one cycle, looped
    whole, at its root's pitch (its tuning kept). */
void detectSingleCycle(Zone& zone);

/** Finds the tempo of the zones' samples that have none from their file or
    name, by listening to them (phrases and loops). */
void detectTempos(Program& program);

/** Spreads zones that only know their root over the keys around it; those that
    do not know it (-1) get consecutive roots from C3. */
void autoMap(std::vector<Zone*>& zones);

/** The program as a ValueTree, samples embedded (FLAC, lossless). */
juce::ValueTree toValueTree(const Program& program);
std::shared_ptr<Program> fromValueTree(const juce::ValueTree& tree);

} // namespace sampler
