/*
  ==============================================================================

    InstrumentReadersRoland.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================

    Roland SR-JV80 expansion board wave ROM dumps (for boards you own).

    The format, from public reverse engineering (nukeykt's JV-880 emulator,
    hackyourlife/srscramble, giulioz's Roland ROM decoder):

    - Scrambling: within each 1 MB block, address bit j of the plain image
      sits on ROM address bit kAddress[j], and plain data bit j on ROM data
      bit kData[j]. Bits 20 and up of the address are not swapped.
    - Header (plain image): "Roland JV80" at 0, the board's ID at 0x20, its
      date at 0x30, the sample count (big-endian u16) at 0x60 and the offset
      of the sample table (big-endian u32) at 0x80.
    - Sample table: 18 bytes per sample. Bytes 1-3 start address, 4-6 loop
      start, 7-9 end address (24-bit big-endian, absolute), 0x0C loop type,
      0x0D root key.
    - PCM: differential. Each byte is a signed 8-bit delta; it is shifted
      left by a 4-bit exponent and added to the running value. The exponents
      sit at the start of each 1 MB block, one nibble per 16 bytes: the byte
      at block + (offset >> 5), its high nibble when bit 4 of the offset is
      set, else the low one.

    Not in the public notes: the sample rate (32 kHz is assumed), how the
    loop type byte maps to forward / alternating loops, and the multisample
    (wave) table that groups samples into key splits. The samples are
    grouped here by a run of rising root keys instead.

  ==============================================================================
*/

#include "InstrumentReadersMore.h"

namespace sampleworks::instruments
{

namespace
{
constexpr int kBlock = 0x100000;
constexpr int kAddress[20] = { 2, 0, 3, 4, 1, 9, 13, 10, 18, 17, 6, 15, 11, 16, 8, 5, 12, 7, 14, 19 };
constexpr int kData[8] = { 2, 0, 4, 5, 7, 6, 3, 1 };
constexpr int kEntrySize = 0x12;
constexpr double kSampleRate = 32000.0;

int be16(const juce::uint8* p) { return (p[0] << 8) | p[1]; }
int be24(const juce::uint8* p) { return (p[0] << 16) | (p[1] << 8) | p[2]; }
juce::int64 be32(const juce::uint8* p) { return ((juce::int64) p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

struct RomSample
{
    int start = 0, loop = 0, end = 0, loopType = 0, root = 60;
};

/** The sample table of a plain image; empty if it is not a sane one. */
std::vector<RomSample> sampleTable(const std::vector<juce::uint8>& image)
{
    const int size = (int) image.size();
    if (size < 0x100)
        return {};
    const auto* d = image.data();
    const int count = be16(d + 0x60);
    const auto table = be32(d + 0x80);
    if (count <= 0 || count > 8192 || table < 0x84 || table + (juce::int64) count * kEntrySize > size)
        return {};
    std::vector<RomSample> samples;
    for (int i = 0; i < count; ++i)
    {
        const auto* e = d + table + i * kEntrySize;
        RomSample s;
        s.start = be24(e + 1);
        s.loop = be24(e + 4);
        s.end = be24(e + 7);
        s.loopType = e[0x0C];
        s.root = e[0x0D];
        if (s.start >= s.end || s.end >= size || s.loop < s.start || s.loop > s.end || s.root > 127)
            return {};
        samples.push_back(s);
    }
    return samples;
}
} // namespace

std::vector<juce::uint8> descrambleSrJv80(const juce::uint8* rom, size_t size)
{
    std::vector<juce::uint8> plain(size);
    for (size_t i = 0; i < size; ++i)
    {
        size_t address = i & ~(size_t) (kBlock - 1);
        for (int j = 0; j < 20; ++j)
            if (i & ((size_t) 1 << j))
                address |= (size_t) 1 << kAddress[j];
        const auto in = rom[address];
        juce::uint8 out = 0;
        for (int j = 0; j < 8; ++j)
            if (in & (1 << kData[j]))
                out |= (juce::uint8) (1 << j);
        plain[i] = out;
    }
    return plain;
}

std::vector<juce::uint8> scrambleSrJv80(const juce::uint8* plain, size_t size)
{
    std::vector<juce::uint8> rom(size);
    for (size_t i = 0; i < size; ++i)
    {
        size_t address = i & ~(size_t) (kBlock - 1);
        for (int j = 0; j < 20; ++j)
            if (i & ((size_t) 1 << j))
                address |= (size_t) 1 << kAddress[j];
        juce::uint8 out = 0;
        for (int j = 0; j < 8; ++j)
            if (plain[i] & (1 << j))
                out |= (juce::uint8) (1 << kData[j]);
        rom[address] = out;
    }
    return rom;
}

void decodeSrJv80(const std::vector<juce::uint8>& image, int start, int length, float* out)
{
    juce::int64 value = 0;
    for (int n = 0; n < length; ++n)
    {
        const int address = start + n;
        const int block = address & ~(kBlock - 1);
        const auto exponents = image[(size_t) (block | ((address & (kBlock - 1)) >> 5))];
        const int shift = (address & 0x10) != 0 ? exponents >> 4 : exponents & 15;
        value += (juce::int64) (juce::int8) image[(size_t) address] << shift;
        // 8-bit deltas shifted by up to 10 run in the chip's 20-bit range
        out[n] = (float) juce::jlimit(-1.0, 1.0, (double) value / (double) (1 << 18));
    }
}

bool isSrJv80Rom(const juce::File& file)
{
    const auto size = file.getSize();
    return file.hasFileExtension("bin;rom") && size >= kBlock && size <= 16 * kBlock && size % kBlock == 0;
}

juce::Result readSrJv80(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice)
{
    juce::MemoryBlock content;
    if (! isSrJv80Rom(file) || ! file.loadFileAsData(content))
        return juce::Result::fail("This is not an SR-JV80 wave ROM dump (whole 1 MB blocks, up to 16 MB).");

    const auto* raw = (const juce::uint8*) content.getData();
    auto image = descrambleSrJv80(raw, content.getSize());
    auto samples = sampleTable(image);
    if (samples.empty())
    {
        // a dump that was descrambled already
        image.assign(raw, raw + content.getSize());
        samples = sampleTable(image);
    }
    if (samples.empty())
        return juce::Result::fail("No SR-JV80 sample table was found in this file.");

    juce::String id;
    for (int i = 0x20; i < 0x30 && image[(size_t) i] >= 0x20 && image[(size_t) i] < 0x7F; ++i)
        id << (juce::juce_wchar) image[(size_t) i];
    id = id.trim();
    if (id.isEmpty())
        id = file.getFileNameWithoutExtension();

    // Multisamples: runs of rising root keys, split halfway between roots
    std::vector<int> group(samples.size()), keyLow(samples.size()), keyHigh(samples.size());
    int groupCount = 0;
    for (size_t i = 0; i < samples.size();)
    {
        size_t j = i + 1;
        while (j < samples.size() && samples[j].root > samples[j - 1].root)
            ++j;
        for (size_t k = i; k < j; ++k)
        {
            group[k] = groupCount;
            keyLow[k] = k == i ? 0 : keyHigh[k - 1] + 1;
            keyHigh[k] = k + 1 == j ? 127 : (samples[k].root + samples[k + 1].root) / 2;
        }
        ++groupCount;
        i = j;
    }

    juce::StringArray names;
    for (int g = 0; g < groupCount; ++g)
        names.add(juce::String::formatted("Wave %03d", g + 1));
    const auto wanted = more::chosenPrograms(choice, names);

    for (size_t i = 0; i < samples.size(); ++i)
    {
        if (! wanted.contains(group[i]))
            continue;
        const auto& s = samples[i];
        ExtractedSample out;
        out.name = id + juce::String::formatted(" %04d", (int) i + 1);
        out.sampleRate = kSampleRate;
        out.bitsPerSample = 24;
        out.rootNote = s.root;
        const int length = s.end - s.start + 1;
        out.audio.setSize(1, length);
        decodeSrJv80(image, s.start, length, out.audio.getWritePointer(0));
        if (s.loop < s.end)
        {
            out.loopStart = s.loop - s.start;
            out.loopEnd = length - 1;
        }
        ZoneMapping zone;
        zone.keyLow = keyLow[i];
        zone.keyHigh = keyHigh[i];
        zone.group = names[group[i]];
        out.zones.push_back(zone);
        if (! sink(out))
            return juce::Result::fail("Cancelled.");
        if (progress)
            progress((double) (i + 1) / (double) samples.size());
    }
    return juce::Result::ok();
}

} // namespace sampleworks::instruments
