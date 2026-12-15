/*
  ==============================================================================

    SamplerExport.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerExport.h"
#include "../Instrument/InstrumentModel.h"
#include "../Instrument/InstrumentWriters.h"

namespace sampler
{

namespace ins = sampleworks::instrument;

juce::StringArray exportFormats() { return ins::savableFormats(); }
juce::String exportFormatDescription(const juce::String& format) { return ins::formatDescription(format); }
juce::String exportFormatExtension(const juce::String& format) { return ins::formatExtension(format); }

namespace
{
    /** Writes a 24-bit WAV with its root and loop in the smpl chunk. */
    juce::Result writeWav(const juce::AudioBuffer<float>& audio, double sampleRate, const juce::File& file,
                          int root, int loopStart, int loopEnd, bool pingPong)
    {
        std::unordered_map<juce::String, juce::String> metadata;
        metadata["MidiUnityNote"] = juce::String(root);
        metadata["NumSampleLoops"] = "0";
        if (loopStart >= 0 && loopEnd > loopStart)
        {
            metadata["NumSampleLoops"] = "1";
            metadata["Loop0Type"] = pingPong ? "1" : "0";
            metadata["Loop0Start"] = juce::String(loopStart);
            metadata["Loop0End"] = juce::String(loopEnd);   // inclusive
        }
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream>(file);
        if (! static_cast<juce::FileOutputStream*>(out.get())->openedOk())
            return juce::Result::fail("Could not write " + file.getFullPathName());
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor(out, juce::AudioFormatWriterOptions()
                                                   .withSampleRate(sampleRate)
                                                   .withNumChannels(audio.getNumChannels())
                                                   .withBitsPerSample(24)
                                                   .withMetadataValues(metadata));
        if (writer == nullptr)
            return juce::Result::fail("Could not write " + file.getFileName());
        if (! writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()))
            return juce::Result::fail("Could not write " + file.getFileName());
        return juce::Result::ok();
    }
}

juce::Result exportProgram(const Program& program, const juce::File& destination, const juce::String& format)
{
    if (program.zones.empty())
        return juce::Result::fail("The program has no zones.");

    // The samples as they play, in a temporary folder the writers copy from
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile("Sampler export " + juce::String::toHexString(juce::Random::getSystemRandom().nextInt64()));
    if (! folder.createDirectory())
        return juce::Result::fail("Could not create a temporary folder.");
    struct Cleanup { juce::File f; ~Cleanup() { f.deleteRecursively(); } } cleanup { folder };

    ins::Instrument instrument;
    instrument.name = program.name.isNotEmpty() ? program.name : destination.getFileNameWithoutExtension();
    juce::StringArray usedNames;
    for (const auto& z : program.zones)
    {
        if (z.sample == nullptr || z.numFrames() < 1)
            continue;
        auto state = z.loop;
        state.totalSamples = z.numFrames();
        if (state.sampleEnd <= state.sampleStart)
        {
            state.sampleStart = 0;
            state.sampleEnd = z.numFrames();
        }
        const auto audio = LoopEdit::renderEdited(z.sample->audio, state);
        const bool looped = z.hasLoop();
        const int loopStart = looped ? (int) (state.loopStart - state.sampleStart) : -1;
        const int loopEnd = looped ? (int) (state.loopEnd - 1 - state.sampleStart) : -1;   // inclusive

        // A unique, file-safe name
        auto base = ins::writers::safeName(z.name.isNotEmpty() ? z.name : z.sample->name);
        if (base.isEmpty())
            base = "Sample";
        auto name = base;
        for (int n = 2; usedNames.contains(name, true); ++n)
            name = base + " " + juce::String(n);
        usedNames.add(name);
        const auto file = folder.getChildFile(name + ".wav");
        const auto written = writeWav(audio, z.sample->sampleRate, file, z.root, loopStart, loopEnd, z.loopMode == LoopMode::PingPong);
        if (written.failed())
            return written;

        ins::Zone out;
        out.sample = file;
        out.name = name;
        out.keyLow = z.keyLow;
        out.keyHigh = z.keyHigh;
        out.velLow = z.velLow;
        out.velHigh = z.velHigh;
        out.root = z.root;
        out.tuneCents = z.tuneCents;
        out.volumeDb = z.volumeDb;
        out.pan = z.pan;
        out.roundRobin = z.roundRobin;
        out.group = z.group;
        out.loopStart = loopStart;
        out.loopEnd = loopEnd;
        out.loopType = z.loopMode == LoopMode::PingPong ? 1 : 0;
        instrument.zones.push_back(out);
    }
    if (instrument.zones.empty())
        return juce::Result::fail("The program has no samples.");
    return ins::saveInstrument(instrument, destination, format);
}

} // namespace sampler
