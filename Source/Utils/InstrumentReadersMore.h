/*
  ==============================================================================

    InstrumentReadersMore.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Helpers shared by the readers of formats whose zones point at sample
    files (or at parts of them): the zones are collected as Regions, then
    emitRegions loads each distinct sample part once and hands it over with
    the zones which play it.

  ==============================================================================
*/

#pragma once

#include "InstrumentReaders.h"
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace sampleworks::instruments::more
{

struct Region
{
    juce::File file;                                // the sample file, or
    std::shared_ptr<juce::MemoryBlock> data;        // its bytes (from an archive)
    std::shared_ptr<ExtractedSample> audio;         // or the decoded audio itself, or
    std::function<bool(ExtractedSample&)> load;     // what reads it
    juce::String dataKey;                           // identifies those three (no file)
    juce::String name;                              // sample name (default: the file's)

    juce::int64 start = 0, end = -1;                // part of the sample played (end exclusive; -1: to the end)
    juce::int64 cutFromEnd = 0;                     // ...when to the end: less this much
    bool reverse = false;                           // that part played backwards
    int loopStart = -1, loopEnd = -1;               // in the file, end inclusive; -1: none given
    int loopType = 0;                               // 0 forward, 1 alternating
    int loopCrossfade = 0;                          // its length in samples
    bool loopFromFile = true;                       // no loop given: use the file's own
    bool tuneFromFile = false;                      // add the tuning of the file's smpl pitch

    ZoneMapping zone;                               // root -1: the file's; tuneCents: total playback tuning
};

juce::Result emitRegions(std::vector<Region>& regions, const SampleSink& sink, const ProgressCallback& progress,
                         const juce::String& formatName);

/** The numbers of the programs to read of a file which holds those `names`:
    the one chosen, else all. */
juce::Range<int> chosenPrograms(ProgramChoice* choice, const juce::StringArray& names);

/** Interleaved 16-bit samples. */
juce::AudioBuffer<float> pcm16(const juce::uint8* data, size_t frames, int channels, bool bigEndian);

/** `path` relative to `folder` (or absolute); if missing, a file of that name
    below the folder `levelsUp` levels up. */
juce::File findSampleFile(const juce::File& folder, const juce::String& path, int levelsUp);

/** Finds samples beside an instrument, whose paths are often those of
    another computer. */
class SampleFinder
{
public:
    /** `others`: more folders to search, after the instrument's and the one above it. */
    explicit SampleFinder(const juce::File& instrumentFolder, std::vector<juce::File> others = {});

    /** The file of `path` (forward slashes); one that does not exist, to be
        named as missing, if there is none. */
    juce::File find(const juce::String& path);

private:
    using Index = std::multimap<juce::String, juce::File>;
    struct Top
    {
        juce::File folder;
        bool withSubfolders;           // searched for the name alone too
        std::optional<Index> index;    // the files by name, made when first needed
    };

    juce::File findNew(const juce::String& path);
    static juce::File search(Top& top, const juce::StringArray& parts);

    const juce::File folder;
    std::vector<Top> tops;
    std::map<juce::String, juce::File> found;
};

/** Adds `region`, which plays at the same pitch on every key: a zone for each. */
void addUntracked(std::vector<Region>& regions, Region region);

/** Reads numbers of either byte order from memory: zeros beyond its end, and
    `ok` turns false. */
class Bytes
{
public:
    Bytes(const void* d, size_t s, bool isBigEndian = false) : data(static_cast<const juce::uint8*>(d)), size(s), big(isBigEndian) {}
    explicit Bytes(const juce::MemoryBlock& block, bool isBigEndian = false) : Bytes(block.getData(), block.getSize(), isBigEndian) {}

    int u8()            { return take(1) ? data[pos - 1] : 0; }
    int s8()            { return (juce::int8) u8(); }
    int u16()           { return (int) number(2); }
    int s16()           { return (juce::int16) number(2); }
    juce::uint32 u32()  { return (juce::uint32) number(4); }
    int s32()           { return (int) number(4); }
    juce::uint64 u64()  { return number(8); }
    float f32()         { const auto v = u32(); float f; std::memcpy(&f, &v, 4); return f; }
    double f64()        { const auto v = u64(); double f; std::memcpy(&f, &v, 8); return f; }
    void skip(size_t n) { take(n); }
    void seek(size_t to) { ok = ok && to <= size; pos = juce::jmin(to, size); }
    size_t left() const { return size - pos; }
    const juce::uint8* here() const { return data + pos; }
    /** The next `n` bytes on their own (empty beyond the end), which are skipped. */
    Bytes part(size_t n) { return take(n) ? Bytes(data + pos - n, n, big) : Bytes(data, 0, big); }
    /** `n` bytes of text, up to a null (UTF-8, or Latin-1 if it is not valid). */
    juce::String text(size_t n);
    /** `n` UTF-16 characters, up to a null. */
    juce::String text16(size_t n);

    const juce::uint8* data;
    size_t size, pos = 0;
    bool big, ok = true;

private:
    bool take(size_t n)
    {
        if (n > size - pos) { ok = false; pos = size; return false; }
        pos += n;
        return true;
    }
    juce::uint64 number(size_t n)
    {
        juce::uint64 v = 0;
        if (take(n))
            for (size_t i = 0; i < n; ++i)
                v = (v << 8) | data[big ? pos - n + i : pos - 1 - i];
        return v;
    }
};

std::unique_ptr<juce::XmlElement> parseXml(const juce::String& text);

/** "-3dB", or a linear amplitude (1 = 0 dB), in dB. */
double volumeToDb(const juce::String& text);

} // namespace sampleworks::instruments::more
