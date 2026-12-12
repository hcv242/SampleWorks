/*
  ==============================================================================

    InstrumentWritersBinary.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Writers of Reason NN-XT, Polyend Tracker, Roland SP-404MK2, MC-707/MC-101
    and ZEN-Core instruments: C++ ports of the corresponding creators of
    ConvertWithMoss by Jürgen Moßgraber
    (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0), conveyed here
    under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentWriters.h"
#include "InstrumentWritersMore.h"
#include "RolandTemplates.h"
#include <map>
#include <set>

namespace sampleworks::instrument::writers
{

using namespace detail;
using namespace more;

namespace
{
    juce::Result failWriting(const juce::File& f) { return juce::Result::fail("Could not write " + f.getFullPathName()); }

    void putLE16(juce::uint8* p, int v) { p[0] = (juce::uint8) (v & 0xFF); p[1] = (juce::uint8) ((v >> 8) & 0xFF); }
    void putLE32(juce::uint8* p, juce::int64 v) { for (int i = 0; i < 4; ++i) p[i] = (juce::uint8) ((v >> (8 * i)) & 0xFF); }
    void putBE32(juce::uint8* p, juce::int64 v) { for (int i = 0; i < 4; ++i) p[i] = (juce::uint8) ((v >> (8 * (3 - i))) & 0xFF); }
    void putFloatLE(juce::uint8* p, float f) { juce::uint32 v; std::memcpy(&v, &f, 4); putLE32(p, v); }

    juce::int16 toS16(float v) { return (juce::int16) juce::jlimit(-32768, 32767, (int) std::lrint(v * 32768.0f)); }

    /** A zone's sample at `rate`, with the factor which converts its positions. */
    struct Resampled
    {
        juce::AudioBuffer<float> audio;
        double scale = 1.0;
        int at(int frame) const { return juce::jlimit(0, audio.getNumSamples(), (int) std::lrint(frame * scale)); }
    };

    bool loadAt(const juce::File& file, double rate, Resampled& out)
    {
        double fileRate = 0.0;
        if (! loadAudio(file, out.audio, fileRate))
            return false;
        if (out.audio.getNumChannels() > 2)
            out.audio.setSize(2, out.audio.getNumSamples(), true);
        out.scale = rate / fileRate;
        out.audio = resample(out.audio, fileRate, rate);
        return out.audio.getNumSamples() > 0;
    }

    int levelFromDb(double db) { return juce::jlimit(0, 127, (int) std::lrint(std::pow(10.0, db / 20.0) * 127.0)); }

    juce::String asciiName(const juce::String& name, int length)
    {
        juce::String s;
        for (auto c : name)
            s << (c >= 32 && c < 127 ? (juce::juce_wchar) c : (juce::juce_wchar) '_');
        return s.substring(0, length);
    }

    void putName(juce::uint8* p, const juce::String& name, int length, char pad)
    {
        const auto s = asciiName(name, length);
        for (int i = 0; i < length; ++i)
            p[i] = (juce::uint8) (i < s.length() ? (char) s[i] : pad);
    }

    std::vector<const Zone*> zonesByKey(const Instrument& instrument)
    {
        std::vector<const Zone*> zones;
        for (auto& z : instrument.zones)
            zones.push_back(&z);
        std::stable_sort(zones.begin(), zones.end(), [](const Zone* a, const Zone* b)
        {
            if (a->keyLow != b->keyLow) return a->keyLow < b->keyLow;
            if (a->velLow != b->velLow) return a->velLow < b->velLow;
            return a->roundRobin < b->roundRobin;
        });
        return zones;
    }
}

//==============================================================================
// Reason NN-XT (.sxt) with the samples in a folder beside it

namespace
{
    struct BigEndian
    {
        juce::MemoryOutputStream out;
        void byte(int v) { out.writeByte((char) v); }
        void u32(juce::int64 v) { out.writeIntBigEndian((int) (juce::uint32) v); }
        void s16(int v) { out.writeShortBigEndian((short) v); }
        void version(int major, int minor, int revision) { byte(0xBC); byte(major); byte(minor); byte(revision); byte(0); }
        void string(const juce::String& s) { u32((juce::int64) s.getNumBytesAsUTF8()); out.write(s.toRawUTF8(), s.getNumBytesAsUTF8()); }
    };

    void iffChunk(juce::MemoryOutputStream& out, const char* id, const juce::MemoryBlock& data)
    {
        out.write(id, 4);
        out.writeIntBigEndian((int) data.getSize());
        out << data;
        if (data.getSize() % 2 != 0)
            out.writeByte(0);
    }

    void iffGroup(juce::MemoryOutputStream& out, const char* group, const char* type, const juce::MemoryBlock& data)
    {
        out.write(group, 4);
        out.writeIntBigEndian((int) data.getSize() + 4);
        out.write(type, 4);
        out << data;
        if (data.getSize() % 2 != 0)
            out.writeByte(0);
    }
}

juce::Result writeNnxt(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);
    const auto folderName = safeName(destination.getFileNameWithoutExtension()) + " samples";
    auto result = copySamples(set, destination.getSiblingFile(folderName));
    if (result.failed())
        return result;

    juce::StringArray groupNames;
    for (auto& z : instrument.zones)
        groupNames.addIfNotAlreadyThere(z.group);

    BigEndian groups, zones, zoneReferences;
    juce::MemoryOutputStream references;
    groups.version(2, 0, 0);
    groups.u32(groupNames.size());
    for (int g = 0; g < groupNames.size(); ++g)
    {
        groups.byte(8);      // polyphony
        groups.byte(47);     // key mode
        groups.byte(0);      // portamento
        groups.u32(-536);    // LFO 1 rate
    }

    std::map<juce::String, juce::int64> lengths;
    int index = 0;
    for (auto& z : instrument.zones)
    {
        // The sample reference: relative to the patch, in the samples folder
        BigEndian ref;
        ref.version(1, 1, 0);
        ref.version(1, 1, 0);
        ref.byte(1);
        ref.u32(0);
        ref.u32(2);
        ref.string(folderName);
        ref.string(set.nameOf(z));
        ref.version(1, 2, 0);
        ref.byte(0);
        ref.version(1, 5, 0);
        ref.byte(0);
        ref.string(juce::File::createFileWithoutCheckingPath(set.nameOf(z)).getFileNameWithoutExtension());
        ref.string({});
        ref.string({});
        ref.byte(13);
        ref.string({});
        iffChunk(references, "REFE", ref.out.getMemoryBlock());

        zoneReferences.byte(1);
        zoneReferences.version(4, 1, 0);
        zoneReferences.byte(1);
        zoneReferences.u32(index++);

        const auto path = z.sample.getFullPathName();
        if (lengths.count(path) == 0)
            lengths[path] = lengthOf(z.sample);
        const auto length = lengths[path];

        // Tuning in octaves, semitones and cents
        const int semitones = (int) std::lrint(z.tuneCents / 100.0);
        const int cent = juce::jlimit(-50, 50, z.tuneCents - semitones * 100);
        const int octave = juce::jlimit(-5, 5, semitones / 12);
        const int semitone = juce::jlimit(-12, 12, semitones - octave * 12);

        auto& w = zones;
        w.u32(juce::jmax(0, groupNames.indexOf(z.group)));
        w.byte(z.keyLow); w.byte(z.keyHigh);
        w.byte(juce::jlimit(1, 127, z.velLow)); w.byte(juce::jlimit(1, 127, z.velHigh));
        w.byte(z.root);
        w.s16(0);                                   // sample tune
        w.u32(0);                                   // start
        w.u32(length);                              // end
        w.u32(z.hasLoop() ? z.loopStart : 0);
        w.u32(z.hasLoop() ? z.loopEnd : 0);
        w.u32(length);
        w.byte(z.hasLoop() ? (z.loopType == 1 ? 2 : 1) : 0);
        w.byte(0);                                  // output pair
        w.byte(0); w.byte(128);                     // velocity fades off
        w.byte(z.roundRobin > 0 ? 1 : 0);           // alternate
        for (int i = 0; i < 11; ++i) w.u32(0);      // modulation and velocity amounts
        for (int v : { 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1 }) w.byte(v);
        w.byte(1); w.u32(-536); w.byte(10); w.u32(-10500); w.byte(1); w.byte(101);   // LFO 1
        w.u32(0); w.u32(0); w.u32(0); w.byte(89);
        w.u32(-536); w.u32(-10500); w.byte(1); w.u32(0); w.u32(0);                    // LFO 2
        w.u32(-10500); w.byte(1); w.u32(-13159); w.byte(0); w.u32(-14400); w.byte(1); // mod envelope
        w.u32(-1200); w.u32(0); w.u32(-1200); w.u32(0); w.u32(0); w.u32(0);
        w.byte(2);                                  // pitch wheel range
        w.byte(octave); w.s16(semitone); w.s16(cent);
        w.u32(100);                                 // key to pitch
        w.byte(0); w.u32(14100); w.u32(0); w.byte(61); w.u32(0);                      // filter (off)
        w.u32(-10500); w.byte(1); w.u32(-13159); w.byte(0); w.u32(-14400); w.byte(1); // amp envelope
        w.u32(-7271); w.u32(1000); w.u32(-5186); w.u32(0);
        w.u32((juce::int64) (std::cbrt(std::pow(10.0, z.volumeDb / 20.0)) * 1440.0 - 1440.0));
        w.u32((juce::int64) std::lrint(juce::jlimit(-1.0, 1.0, z.pan) * 1000.0));
        w.byte(87); w.u32(0);
    }

    BigEndian body;
    body.version(1, 0, 0);
    body.out << groups.out.getMemoryBlock();
    body.version(2, 2, 0);
    body.u32((juce::int64) instrument.zones.size());
    body.out << zones.out.getMemoryBlock() << zoneReferences.out.getMemoryBlock();
    for (int i = 0; i < 2; ++i)
    {
        body.version(1, 0, 0);
        body.version(1, 2, 0);
        body.byte(0);
        body.version(1, 4, 0);
        body.byte(0);
    }

    BigEndian desc, author, parameters;
    desc.version(1, 3, 0);
    desc.byte(18);
    desc.string(instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension());
    desc.string("NNXT Digital Sampler");
    author.version(1, 3, 0);
    author.string("SampleWorks");
    author.string({});
    parameters.version(1, 0, 0);
    for (int v : { 9, 5, 0, 6, 0, 7, 0, 8, 0, 9, 0, 10, 0, 11, 0, 12, 0, 13, 100, 0 })
        parameters.byte(v);

    juce::MemoryOutputStream children;
    iffGroup(children, "CAT ", "REFS", references.getMemoryBlock());
    iffChunk(children, "DESC", desc.out.getMemoryBlock());
    iffChunk(children, "AUTH", author.out.getMemoryBlock());
    iffChunk(children, "PARM", parameters.out.getMemoryBlock());
    iffChunk(children, "BODY", body.out.getMemoryBlock());
    juce::MemoryOutputStream file;
    iffGroup(file, "FORM", "PTCH", children.getMemoryBlock());
    return destination.replaceWithData(file.getData(), file.getDataSize()) ? juce::Result::ok() : failWriting(destination);
}

//==============================================================================
// Polyend Tracker instrument (.pti): one sample at 44.1 kHz, 16 bits

juce::Result writePolyend(const Instrument& instrument, const juce::File& destination)
{
    if (instrument.zones.empty())
        return juce::Result::fail("The instrument has no zones.");
    // The tracker plays one sample: the zone of middle C, else the first
    const Zone* zone = &instrument.zones.front();
    for (auto& z : instrument.zones)
        if (z.keyLow <= 60 && 60 <= z.keyHigh) { zone = &z; break; }
    Resampled s;
    if (! loadAt(zone->sample, 44100.0, s))
        return juce::Result::fail("Could not read " + zone->sample.getFullPathName());
    const int frames = s.audio.getNumSamples(), channels = s.audio.getNumChannels();
    juce::MemoryBlock block((size_t) (388 + frames * channels * 2 + 4), true);
    auto* d = (juce::uint8*) block.getData();
    auto norm = [frames](int frame) { return juce::jlimit(0, 65535, (int) std::lrint(frame / (double) frames * 65535.0)); };

    d[0] = 'T'; d[1] = 'I';
    putLE16(d + 2, 1);
    const int firmware[] = { 1, 9, 1, 1 };
    for (int i = 0; i < 4; ++i) { d[4 + i] = (juce::uint8) firmware[i]; d[8 + i] = 9; }
    putLE16(d + 12, 372);
    d[16] = 1;                                              // active
    d[20] = 0;                                              // a wave
    putName(d + 21, instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension(), 31, 0);
    putLE32(d + 60, frames);
    putLE16(d + 64, 2048);
    putLE16(d + 78, 0);
    putLE16(d + 84, 65535);
    if (zone->hasLoop())
    {
        d[76] = (juce::uint8) (zone->loopType == 1 ? 3 : 1);
        putLE16(d + 80, norm(s.at(zone->loopStart)));
        putLE16(d + 82, norm(s.at(zone->loopEnd + 1)));
    }
    else
    {
        d[76] = 0;
        putLE16(d + 82, 65535);
    }
    for (int e = 0; e < 6; ++e)
    {
        auto* env = d + 92 + e * 20;
        putFloatLE(env, 1.0f);
        putFloatLE(env + 12, 1.0f);
        putLE16(env + 16, 1000);
        env[19] = e == 0 ? 1 : 0;                           // the volume envelope is on
        d[212 + e * 8] = 2;                                 // LFO: triangle
        d[212 + e * 8 + 1] = 10;
    }
    putFloatLE(d + 260, 1.0f);                              // no filter
    // The tracker plays the sample at its pitch on C: the zone's root goes into the tuning
    const int cents = zone->tuneCents + (60 - zone->root) * 100;
    const int semitones = juce::jlimit(-24, 24, (int) std::lrint(cents / 100.0));
    d[270] = (juce::uint8) (juce::int8) semitones;
    d[271] = (juce::uint8) (juce::int8) juce::jlimit(-100, 100, cents - semitones * 100);
    d[272] = (juce::uint8) juce::jlimit(0, 100, (int) std::lrint(std::pow(10.0, zone->volumeDb / 20.0) * 50.0));
    putLE16(d + 276, juce::jlimit(0, 100, (int) std::lrint(juce::jlimit(-1.0, 1.0, zone->pan) * 50.0 + 50.0)));
    putLE16(d + 378, 4410);
    d[382] = 1;
    d[386] = 16;
    // The channels one after the other
    for (int ch = 0; ch < channels; ++ch)
        for (int i = 0; i < frames; ++i)
            putLE16(d + 388 + 2 * ((size_t) ch * (size_t) frames + (size_t) i), (juce::uint16) toS16(s.audio.getSample(ch, i)));
    return destination.replaceWithData(block.getData(), block.getSize()) ? juce::Result::ok() : failWriting(destination);
}

//==============================================================================
// Roland SP-404MK2: a project folder with PADCONF.BIN and the pads' samples
// (SMPL/BANKn-mm.SMP, 48 kHz, 16 bits, big endian) - one zone per pad

juce::Result writeSp404(const Instrument& instrument, const juce::File& destination)
{
    const auto name = safeName(destination.getFileNameWithoutExtension());
    const auto folder = destination.getParentDirectory().getChildFile(name);
    const auto smpl = folder.getChildFile("SMPL");
    if (! smpl.createDirectory().wasOk())
        return juce::Result::fail("Could not create " + smpl.getFullPathName());

    constexpr int header = 0xA0, padCount = 160, recordSize = 172;
    constexpr int nameStart = header + padCount * recordSize, marksStart = nameStart + padCount * 24;
    juce::MemoryBlock conf(52000, true);
    auto* d = (juce::uint8*) conf.getData();
    std::memcpy(d, "RFPD", 4);
    putBE32(d + 0x04, padCount);
    putBE32(d + 0x08, 0x03000000);
    putBE32(d + 0x0C, padCount * recordSize + padCount * 24);
    putBE32(d + 0x10, 0x000124B8);
    putBE32(d + 0x1C, 0x40); putBE32(d + 0x20, 0x40); putBE32(d + 0x24, 0x40);
    for (int i = 0; i < 5; ++i)
        putBE32(d + 0x2C + i * 4, 0x20);
    for (int bank = 0; bank < 10; ++bank)
        putBE32(d + 0x40 + bank * 4, 24000);
    const auto project = asciiName(instrument.name.isNotEmpty() ? instrument.name : name, header - 0x80 - 1);
    std::memcpy(d + 0x80, project.toRawUTF8(), (size_t) project.length());
    for (int i = 0; i < padCount; ++i)
    {
        std::memset(d + marksStart + i * 128 + 4, 0xFF, 124);
        std::memset(d + nameStart + i * 24, ' ', 24);
        auto* r = d + header + i * recordSize;
        putBE32(r + 0x0C, 127); putBE32(r + 0x10, 1); putBE32(r + 0x18, 1); putBE32(r + 0x24, 12000);
        putBE32(r + 0x40, 10000); putBE32(r + 0x44, 1); putBE32(r + 0x48, 0x40);
        putBE32(r + 0x50, 1); putBE32(r + 0x54, 2); putBE32(r + 0x5C, 100);
    }

    const auto zones = zonesByKey(instrument);
    if ((int) zones.size() > padCount)
        return juce::Result::fail("The SP-404MK2 has 160 pads; the instrument has " + juce::String((int) zones.size()) + " zones.");
    for (int index = 0; index < (int) zones.size(); ++index)
    {
        const auto& z = *zones[(size_t) index];
        Resampled s;
        if (! loadAt(z.sample, 48000.0, s))
            return juce::Result::fail("Could not read " + z.sample.getFullPathName());
        const int frames = s.audio.getNumSamples(), channels = s.audio.getNumChannels();
        const int bytesPerFrame = channels * 2;
        juce::MemoryBlock smp((size_t) (512 + frames * bytesPerFrame), true);
        auto* w = (juce::uint8*) smp.getData();
        std::memcpy(w, "RFWV", 4);
        putBE32(w + 4, (juce::int64) smp.getSize() - 8);
        putBE32(w + 8, 48000);
        putBE32(w + 12, channels);
        putBE32(w + 16, 16);
        for (int i = 0; i < frames; ++i)
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto v = (juce::uint16) toS16(s.audio.getSample(ch, i));
                w[512 + (i * channels + ch) * 2] = (juce::uint8) (v >> 8);
                w[512 + (i * channels + ch) * 2 + 1] = (juce::uint8) (v & 0xFF);
            }
        const int bank = index / 16, pad = index % 16;
        const auto file = smpl.getChildFile(juce::String::formatted("BANK%d-%02d.SMP", bank + 1, pad + 1));
        if (! file.replaceWithData(smp.getData(), smp.getSize()))
            return failWriting(file);

        auto* r = d + header + index * recordSize;
        auto position = [bytesPerFrame](int frame) { return 512 + (juce::int64) frame * bytesPerFrame; };
        const int stop = z.hasLoop() ? juce::jlimit(1, frames, s.at(z.loopEnd + 1)) : frames;
        putBE32(r + 0x00, (juce::int64) smp.getSize());
        putBE32(r + 0x04, position(0));
        putBE32(r + 0x08, position(stop));
        putBE32(r + 0x0C, juce::jmax(1, levelFromDb(z.volumeDb)));
        putBE32(r + 0x28, 0x01);                            // fixed velocity
        if (z.hasLoop())
        {
            putBE32(r + 0x2C, position(juce::jlimit(0, stop - 1, s.at(z.loopStart))));
            putBE32(r + 0x30, 1);
            putBE32(r + 0x14, 0x7FFFFFFF);
            putBE32(r + 0x3C, z.loopType == 1 ? 2 : 0);
        }
        else
            putBE32(r + 0x2C, position(0));
        // A pad plays its sample at its pitch: a one-key zone's transposition goes into the tuning
        const int cents = z.tuneCents + (z.keyLow == z.keyHigh ? (z.keyLow - z.root) * 100 : 0);
        const int semitones = cents / 100;
        putBE32(r + 0x44, 0);                               // pitch, not vinyl
        putBE32(r + 0x34, semitones);
        putBE32(r + 0x38, cents - semitones * 100);
        putBE32(r + 0x48, juce::jlimit(0, 127, 0x40 + (int) std::lrint(juce::jlimit(-1.0, 1.0, z.pan) * 63.0)));
        const auto padName = asciiName(z.name.isNotEmpty() ? z.name : z.sample.getFileNameWithoutExtension(), 23);
        std::memcpy(d + nameStart + index * 24, padName.toRawUTF8(), (size_t) padName.length());
        d[nameStart + index * 24 + padName.length()] = 0;
    }
    const auto padconf = folder.getChildFile("PADCONF.BIN");
    return padconf.replaceWithData(conf.getData(), conf.getSize()) ? juce::Result::ok() : failWriting(padconf);
}

//==============================================================================
// Roland MC-707 / MC-101 project (.mpj): the init project with the samples
// as user samples and a user tone which plays them (the one sample, or a
// multisample map of all keys)

namespace
{
    struct PoolSample
    {
        juce::String name;
        int root = 60, level = 127, start = 0, loopStart = 0, end = 0;
        bool loop = false;
        juce::AudioBuffer<float> audio;   // stereo, 44.1 kHz
    };

    juce::String uniqueSampleName(const juce::String& base, int maxLength, std::set<juce::String>& used)
    {
        auto name = asciiName(base.trim().isNotEmpty() ? base.trim() : juce::String("Sample"), maxLength);
        for (int n = 2; used.count(name.toUpperCase()) != 0; ++n)
            name = name.substring(0, maxLength - juce::String(n).length()) + juce::String(n);
        used.insert(name.toUpperCase());
        return name;
    }
}

juce::Result writeMc707(const Instrument& instrument, const juce::File& destination)
{
    using namespace templates;
    if (instrument.zones.empty())
        return juce::Result::fail("The instrument has no zones.");
    juce::MemoryInputStream gz(mc707MpjGz, mc707MpjGzSize, false);
    juce::GZIPDecompressorInputStream unzip(&gz, false, juce::GZIPDecompressorInputStream::gzipFormat);
    juce::MemoryBlock project;
    unzip.readIntoMemoryBlock(project);
    auto* d = (juce::uint8*) project.getData();
    if (project.getSize() < 0x80 || std::memcmp(d + 2, "PRJ5", 4) != 0)
        return juce::Result::fail("The MC-707 template is damaged.");
    size_t usr = 0, usda = 0, prj = 0;
    for (int i = 0; i < 7; ++i)
    {
        const auto* e = d + 0x10 + i * 16;
        const auto offset = (size_t) (e[8] | (e[9] << 8) | (e[10] << 16) | ((juce::uint32) e[11] << 24));
        const juce::String tag((const char*) e, 4);
        if (tag == "USRa") usr = offset;
        if (tag == "USDa") usda = offset;
        if (tag == "PRJa") prj = offset;
    }
    const auto name = instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension();
    putName(d + prj + 0x10, destination.getFileNameWithoutExtension(), 16, ' ');

    // The sample pool: one sample per distinct zone sample, root, level and loop
    std::vector<PoolSample> pool;
    std::map<juce::String, int> slotOf;
    std::set<juce::String> usedNames;
    const bool single = instrument.zones.size() == 1;
    auto addSample = [&](const Zone& z) -> int
    {
        const int level = single ? levelFromDb(z.volumeDb) : 127;
        const auto key = z.sample.getFullPathName() + "|" + juce::String(z.root) + "|" + juce::String(level) + "|"
                         + juce::String(z.loopStart) + "|" + juce::String(z.loopEnd);
        if (slotOf.count(key) != 0)
            return slotOf[key];
        if (pool.size() >= 500)
            return -1;
        Resampled s;
        if (! loadAt(z.sample, 44100.0, s))
            return -1;
        PoolSample p;
        p.name = uniqueSampleName(z.name.isNotEmpty() ? z.name : z.sample.getFileNameWithoutExtension(), 12, usedNames);
        p.root = z.root;
        p.level = level;
        const int frames = s.audio.getNumSamples();
        p.audio.setSize(2, frames);
        for (int ch = 0; ch < 2; ++ch)
            p.audio.copyFrom(ch, 0, s.audio, juce::jmin(ch, s.audio.getNumChannels() - 1), 0, frames);
        p.end = frames - 1;
        if (z.hasLoop())
        {
            p.loop = true;
            p.loopStart = juce::jlimit(0, frames - 1, s.at(z.loopStart));
            p.end = juce::jlimit(p.loopStart, frames - 1, s.at(z.loopEnd + 1) - 1);
        }
        pool.push_back(std::move(p));
        return slotOf[key] = (int) pool.size() - 1;
    };

    juce::MemoryBlock tone(mc707Tone, mc707ToneSize);
    auto* t = (juce::uint8*) tone.getData();
    putName(t, name, 16, ' ');
    constexpr int partial = 0xC8;
    if (single)
    {
        const auto& z = instrument.zones.front();
        const int slot = addSample(z);
        if (slot < 0)
            return juce::Result::fail("Could not read " + z.sample.getFullPathName());
        t[partial + 0x17] = 2;
        t[partial + 0x18] = 0;
        putLE16(t + partial + 0x1A, slot + 1);
        putLE16(t + partial + 0x1C, 0);
        const int coarse = juce::jlimit(-48, 48, z.tuneCents / 100);
        t[partial + 0x02] = (juce::uint8) (juce::int8) coarse;
        t[partial + 0x03] = (juce::uint8) (juce::int8) juce::jlimit(-50, 50, z.tuneCents - coarse * 100);
        t[partial + 0x06] = (juce::uint8) (juce::int8) juce::jlimit(-64, 63, (int) std::lrint(z.pan * 64.0));
    }
    else
    {
        // A multisample map: each key plays the loudest velocity layer's zone
        auto* map = d + usr + 0x10 + 0x180C10;
        putName(map, name, 16, ' ');
        bool any = false;
        for (int key = 0; key < 128; ++key)
        {
            const Zone* best = nullptr;
            for (auto& z : instrument.zones)
                if (z.keyLow <= key && key <= z.keyHigh && (best == nullptr || z.velHigh > best->velHigh))
                    best = &z;
            if (best == nullptr)
                continue;
            const int slot = addSample(*best);
            if (slot < 0)
                continue;
            putLE16(map + 16 + key * 4, slot + 1);
            map[16 + key * 4 + 2] = (juce::uint8) levelFromDb(best->volumeDb);
            any = true;
        }
        if (! any)
            return juce::Result::fail("Could not read the instrument's samples.");
        t[partial + 0x17] = 3;
        t[partial + 0x18] = 0x08;
        putLE16(t + partial + 0x1A, 1);
        putLE16(t + partial + 0x1C, 1);
        t[partial + 0x02] = 0;
        t[partial + 0x03] = 0;
        t[partial + 0x06] = 0;
    }
    putLE16(t + partial + 0x00, 127);
    putLE16(t + partial + 0x22, 100);
    std::memcpy(d + usr + 0x10, t, mc707ToneSize);

    // The samples' parameters
    for (size_t i = 0; i < pool.size(); ++i)
    {
        const auto& p = pool[i];
        auto* r = d + usr + 0x10 + 0x176800 + i * 84;
        putName(r, p.name, 16, ' ');
        putLE32(r + 0x10, 1);
        r[0x40] = (juce::uint8) (p.end == p.audio.getNumSamples() - 1 ? 1 : 0);
        r[0x41] = (juce::uint8) p.level;
        r[0x44] = (juce::uint8) (p.loop ? 1 : 0);
        r[0x45] = (juce::uint8) p.root;
        putLE32(r + 0x48, p.start);
        putLE32(r + 0x4C, p.loop ? p.loopStart : 0);
        putLE32(r + 0x50, p.end);
    }

    // The user sample data: an SMPh header, then an SMPd chunk per sample (channels one after the other)
    juce::MemoryOutputStream payload;
    {
        juce::uint8 smph[32] = { 'S', 'M', 'P', 'h' };
        smph[4] = 0x20;
        smph[8] = 2;
        putLE32(smph + 12, (juce::int64) pool.size());
        payload.write(smph, 32);
    }
    for (size_t i = 0; i < pool.size(); ++i)
    {
        const auto& p = pool[i];
        const int frames = p.audio.getNumSamples();
        const int words = frames * 2;
        const int dataSize = (2 * words + 256 + 1023) / 1024 * 1024;
        juce::MemoryBlock chunk((size_t) (0x30 + dataSize), true);
        auto* c = (juce::uint8*) chunk.getData();
        std::memcpy(c, "SMPd", 4);
        c[4] = 0x30;
        putLE16(c + 6, (words + 32767) / 32768);
        putLE32(c + 8, dataSize);
        putLE32(c + 0x0C, words);
        for (int k = 0; k < 16; ++k) c[0x10 + k] = 0;
        const auto fileName = asciiName(p.name + ".wav", 16);
        std::memcpy(c + 0x10, fileName.toRawUTF8(), (size_t) fileName.length());
        putLE32(c + 0x20, 0x8000 + (juce::int64) i);
        putLE32(c + 0x24, 44100);
        for (int ch = 0; ch < 2; ++ch)
            for (int f = 0; f < frames; ++f)
                putLE16(c + 0x30 + 64 + 2 * (ch * frames + f), (juce::uint16) toS16(p.audio.getSample(ch, f)));
        payload << chunk;
    }

    // The project up to USDa, then USDa: a block header with one record spanning the payload
    juce::MemoryOutputStream out;
    out.write(d, usda);
    out.writeInt(1);
    out.writeInt((int) payload.getDataSize());
    out.writeInt(16);
    out.writeInt(0);
    out << payload.getMemoryBlock();
    auto result = out.getMemoryBlock();
    putLE32((juce::uint8*) result.getData() + 0x10 + 6 * 16 + 12, 16 + (juce::int64) payload.getDataSize());
    return destination.replaceWithData(result.getData(), result.getSize()) ? juce::Result::ok() : failWriting(destination);
}

//==============================================================================
// Roland ZEN-Core (.svz): mono samples at 48 kHz (a stereo sample as a left
// and a right one), key maps and one tone, a partial per velocity layer

namespace
{
    struct SvzSample
    {
        juce::String name;
        std::vector<juce::int16> pcm;
        int root = 60, level = 127, loopStart = 0, end = 0;
        bool loop = false;
    };

    juce::String contentName(const juce::String& base, juce::uint32 hash)
    {
        const auto ascii = asciiName(base, 64);
        const auto prefix = ascii.length() > 11 ? ascii.substring(0, 7) + ascii.substring(ascii.length() - 4) : ascii;
        return prefix + "_" + juce::String::toHexString((int) (hash & 0xFFFF)).paddedLeft('0', 4);
    }

    juce::uint32 crc32(const void* data, size_t size, juce::uint32 crc = 0)
    {
        static juce::uint32 table[256];
        static bool made = false;
        if (! made)
        {
            for (juce::uint32 i = 0; i < 256; ++i)
            {
                auto c = i;
                for (int k = 0; k < 8; ++k)
                    c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                table[i] = c;
            }
            made = true;
        }
        crc = ~crc;
        for (size_t i = 0; i < size; ++i)
            crc = table[(crc ^ ((const juce::uint8*) data)[i]) & 0xFF] ^ (crc >> 8);
        return ~crc;
    }

    juce::MemoryBlock svzBlock(const std::vector<juce::MemoryBlock>& records)
    {
        juce::MemoryOutputStream out;
        out.writeInt((int) records.size());
        out.writeInt(records.empty() ? 0 : (int) records[0].getSize());
        out.writeInt(16 + 4 * (int) records.size());
        out.writeInt(0);
        for (auto& r : records)
            out.writeInt((int) crc32(r.getData(), r.getSize()));
        for (auto& r : records)
            out << r;
        return out.getMemoryBlock();
    }
}

juce::Result writeZenCore(const Instrument& instrument, const juce::File& destination)
{
    using namespace templates;
    if (instrument.zones.empty())
        return juce::Result::fail("The instrument has no zones.");
    auto toneName = asciiName((instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension()).trim(), 16);
    if (toneName.isEmpty())
        toneName = "Tone";

    // The samples (each channel its own), by zone
    std::vector<SvzSample> pool;
    std::map<juce::String, std::pair<int, int>> indexesOf;   // zone key -> 1-based left, right
    std::set<juce::String> usedNames;
    bool stereo = false;
    std::map<juce::String, Resampled> loaded;
    for (auto& z : instrument.zones)
    {
        auto& s = loaded[z.sample.getFullPathName()];
        if (s.audio.getNumSamples() == 0 && ! loadAt(z.sample, 48000.0, s))
            return juce::Result::fail("Could not read " + z.sample.getFullPathName());
        stereo = stereo || s.audio.getNumChannels() > 1;
    }
    auto addSample = [&](const Zone& z) -> std::pair<int, int>
    {
        const auto key = z.sample.getFullPathName() + "|" + juce::String(z.root) + "|" + juce::String(z.volumeDb)
                         + "|" + juce::String(z.loopStart) + "|" + juce::String(z.loopEnd);
        if (indexesOf.count(key) != 0)
            return indexesOf[key];
        const auto& s = loaded[z.sample.getFullPathName()];
        const int frames = s.audio.getNumSamples();
        const bool loop = z.hasLoop();
        const int loopStart = loop ? juce::jlimit(0, frames - 1, s.at(z.loopStart)) : 0;
        const int end = loop ? juce::jlimit(loopStart + 1, frames, s.at(z.loopEnd + 1)) : frames;
        std::pair<int, int> indexes;
        for (int ch = 0; ch < (stereo ? 2 : 1); ++ch)
        {
            const int source = juce::jmin(ch, s.audio.getNumChannels() - 1);
            SvzSample p;
            p.root = z.root;
            p.level = levelFromDb(z.volumeDb);
            p.loop = loop;
            p.loopStart = loopStart;
            p.end = end;
            // Stored up to the end, a looped sample with 16 frames of the loop's start after it
            for (int f = 0; f < end; ++f)
                p.pcm.push_back(toS16(s.audio.getSample(source, f)));
            if (loop)
                for (int f = 0; f < 16; ++f)
                    p.pcm.push_back(toS16(s.audio.getSample(source, juce::jmin(frames - 1, loopStart + f))));
            juce::uint32 parameters[8] = { 8, (juce::uint32) loopStart, (juce::uint32) end, loop ? 1u : 0u,
                                           (juce::uint32) p.root, (juce::uint32) p.level, 48000u, 0u };
            const auto hash = crc32(parameters, sizeof(parameters), crc32(p.pcm.data(), p.pcm.size() * 2));
            auto base = z.name.isNotEmpty() ? z.name : z.sample.getFileNameWithoutExtension();
            if (stereo)
                base << (ch == 0 ? "_L" : "_R");
            p.name = contentName(base, hash);
            for (juce::uint32 n = 1; usedNames.count(p.name) != 0; ++n)
                p.name = contentName(base, hash + n);
            usedNames.insert(p.name);
            pool.push_back(std::move(p));
            (ch == 0 ? indexes.first : indexes.second) = (int) pool.size();
        }
        if (! stereo)
            indexes.second = indexes.first;
        return indexesOf[key] = indexes;
    };

    // The velocity layers (zones by their velocity range): a partial each, or
    // a left and a right one for a stereo instrument
    std::map<std::pair<int, int>, std::vector<const Zone*>> byRange;
    for (auto& z : instrument.zones)
        byRange[{ z.velLow, z.velHigh }].push_back(&z);
    std::vector<std::vector<const Zone*>> layers;
    const size_t maxLayers = stereo ? 2 : 4;
    for (auto& [range, zones] : byRange)
    {
        if (layers.size() < maxLayers)
            layers.push_back(zones);
        else
            layers.back().insert(layers.back().end(), zones.begin(), zones.end());
    }

    struct Partial { std::array<int, 128> keys {}; int pan = 0, velLow = 1, velHigh = 127; juce::String tag; };
    std::vector<Partial> partials;
    for (size_t li = 0; li < layers.size(); ++li)
    {
        Partial left, right;
        for (auto* z : layers[li])
        {
            const auto indexes = addSample(*z);
            for (int key = juce::jmax(0, z->keyLow); key <= juce::jmin(127, z->keyHigh); ++key)
            {
                left.keys[(size_t) key] = indexes.first;
                right.keys[(size_t) key] = indexes.second;
            }
        }
        const int velLow = li == 0 ? 1 : juce::jlimit(1, 127, layers[li].front()->velLow);
        const int velHigh = li + 1 == layers.size() ? 127 : juce::jlimit(1, 127, layers[li].front()->velHigh);
        left.velLow = right.velLow = velLow;
        left.velHigh = right.velHigh = velHigh;
        if (stereo)
        {
            left.pan = -64; left.tag = "L" + juce::String((int) li);
            right.pan = 63; right.tag = "R" + juce::String((int) li);
            partials.push_back(left);
            partials.push_back(right);
        }
        else
        {
            left.tag = "P" + juce::String((int) li);
            partials.push_back(left);
        }
    }

    // The spacer sample which the device needs after the others
    {
        SvzSample spacer;
        spacer.pcm.assign(64, 0);
        spacer.level = 0;
        spacer.end = 64;
        juce::uint32 parameters[8] = { 8, 0, 64, 0, 60, 0, 48000u, 0 };
        spacer.name = contentName("Spacer", crc32(parameters, sizeof(parameters), crc32(spacer.pcm.data(), 128)));
        pool.push_back(std::move(spacer));
    }

    auto keyMapName = [&](const Partial& p)
    {
        juce::String content = p.tag + "\n";
        for (int key = 0; key < 128; ++key)
            content << key << ":" << (p.keys[(size_t) key] == 0 ? juce::String("-") : pool[(size_t) p.keys[(size_t) key] - 1].name) << "\n";
        return contentName(toneName, crc32(content.toRawUTF8(), content.getNumBytesAsUTF8()));
    };
    std::vector<juce::MemoryBlock> keyMaps;
    for (auto& p : partials)
    {
        juce::MemoryBlock record(1040, true);
        auto* r = (juce::uint8*) record.getData();
        putName(r, keyMapName(p), 16, 0);
        for (int key = 0; key < 128; ++key)
        {
            putLE16(r + 16 + key * 8, p.keys[(size_t) key]);
            r[16 + key * 8 + 2] = 0x7F;
            r[16 + key * 8 + 4] = 0x80;
        }
        keyMaps.push_back(std::move(record));
    }

    // The tone
    constexpr int stride = 0x7C, waveGroup = 0xDF, waveL = 0xE2, waveR = 0xE4, panAt = 0xCE, kbd = 0x0C;
    const bool multi = layers.size() >= 2;
    const bool stereoTemplate = stereo || multi;
    juce::MemoryBlock tone(stereoTemplate ? zcPataStereo : zcPataMulti, stereoTemplate ? zcPataStereoSize : zcPataMultiSize);
    auto* t = (juce::uint8*) tone.getData();
    putName(t, toneName, 16, ' ');
    const int count = (int) partials.size();
    if (multi)
    {
        auto copyBlock = [&](int from, int to, int length, int limit)
        {
            const int n = juce::jmin(length, limit - to);
            if (n > 0)
                std::memmove(t + to, t + from, (size_t) n);
        };
        auto clonePartial = [&](int src, int dst)
        {
            const int size = (int) tone.getSize();
            copyBlock(panAt + src * stride, panAt + dst * stride, stride, 0x2B8);
            copyBlock(0x2B8 + src * 0x18, 0x2B8 + dst * 0x18, 0x18, size);
            copyBlock(0x318 + src * 0x18, 0x318 + dst * 0x18, 0x18, size);
            copyBlock(0x37A + src * 0x10, 0x37A + dst * 0x10, 0x10, size);
        };
        if (count >= 3) clonePartial(0, 2);
        if (count >= 4) clonePartial(1, 3);
        for (int p = 0; p < 4; ++p)
        {
            if (p < count)
            {
                t[waveGroup + p * stride] = 3;
                putLE16(t + waveL + p * stride, p + 1);
                putLE16(t + waveR + p * stride, 0);
                t[panAt + p * stride] = (juce::uint8) (juce::int8) partials[(size_t) p].pan;
                t[0xA0 + p * kbd] = (juce::uint8) partials[(size_t) p].velLow;
                t[0xA1 + p * kbd] = (juce::uint8) partials[(size_t) p].velHigh;
            }
            else
            {
                t[waveGroup + p * stride] = 0;
                putLE16(t + waveL + p * stride, 0);
                putLE16(t + waveR + p * stride, 0);
                t[0xA0 + p * kbd] = 1;
                t[0xA1 + p * kbd] = 127;
            }
        }
    }
    else
    {
        putLE16(t + waveL, 1);
        if (stereo)
            putLE16(t + waveL + stride, 2);
        else
            putLE16(t + waveR, 1);
        for (int p = count; p < 4; ++p)
        {
            t[waveGroup + p * stride] = 0;
            putLE16(t + waveL + p * stride, 0);
            putLE16(t + waveR + p * stride, 0);
        }
    }
    for (int p = 0; p < 4; ++p)
        t[0xA4 + p * kbd] = (juce::uint8) (p == 3 ? 127 : p + 1 < count ? 1 : p < count ? 0 : 127);

    // The samples' parameters and data
    std::vector<juce::MemoryBlock> parameters, chunks;
    for (auto& p : pool)
    {
        juce::MemoryBlock record(zcUspa, zcUspaSize);
        auto* r = (juce::uint8*) record.getData();
        putName(r, p.name, 16, 0);
        r[0x14] = (juce::uint8) (p.loop ? 0 : 1);
        r[0x15] = (juce::uint8) (p.level & 0x7F);
        r[0x19] = (juce::uint8) (p.root & 0x7F);
        putLE32(r + 0x1C, 0);
        putLE32(r + 0x20, p.loop ? p.loopStart : 0);
        putLE32(r + 0x24, p.end);
        r[0x2C] = 2;
        parameters.push_back(std::move(record));

        juce::MemoryBlock chunk(zcSmpdHeader, zcSmpdHeaderSize);
        chunk.ensureSize(zcSmpdHeaderSize + p.pcm.size() * 2, true);
        auto* c = (juce::uint8*) chunk.getData();
        std::memcpy(c, "SMPd", 4);
        putLE32(c + 4, 2 * (juce::int64) p.end);
        c[8] = 1;
        c[9] = 16;
        putLE32(c + 0x0C, 48000);
        putName(c + 0x10, p.name, 16, 0);
        const int frames = (int) p.pcm.size();
        if (frames >= 182)
            for (int i = 0; i < 182; ++i)
            {
                const int lo = i * frames / 182, hi = juce::jmax(lo + 1, (i + 1) * frames / 182);
                juce::int64 sum = 0;
                for (int f = lo; f < hi; ++f)
                    sum += std::abs((int) p.pcm[(size_t) f]);
                putLE16(c + 0x60 + i * 2, (int) ((sum / (hi - lo)) & 0xFFFF));
            }
        for (int f = 0; f < frames; ++f)
            putLE16(c + zcSmpdHeaderSize + f * 2, (juce::uint16) p.pcm[(size_t) f]);
        chunks.push_back(std::move(chunk));
    }

    // USDa: a directory of the chunks, then the chunks
    juce::MemoryOutputStream usda;
    {
        const int count2 = (int) chunks.size();
        usda.writeInt(count2);
        usda.writeInt(0);
        usda.writeInt(16 + 16 * count2);
        usda.writeInt(0);
        int offset = 16 + 16 * count2;
        for (int i = 0; i < count2; ++i)
        {
            usda.writeInt(i);
            usda.writeInt(offset);
            usda.writeInt((int) chunks[(size_t) i].getSize());
            usda.writeInt((int) crc32(chunks[(size_t) i].getData(), chunks[(size_t) i].getSize()));
            offset += (int) chunks[(size_t) i].getSize();
        }
        for (auto& c : chunks)
            usda << c;
    }

    const char* tags[] = { "DIFa", "PATa", "USPa", "MSPa", "USDa" };
    std::vector<juce::MemoryBlock> bodies;
    bodies.push_back(svzBlock({ juce::MemoryBlock(zcDifa, zcDifaSize) }));
    bodies.push_back(svzBlock({ tone }));
    bodies.push_back(svzBlock(parameters));
    bodies.push_back(svzBlock(keyMaps));
    bodies.push_back(usda.getMemoryBlock());
    juce::MemoryOutputStream out;
    out.write(zcSvzHeader, 16);
    int offset = 0x10 + 5 * 16;
    for (int i = 0; i < 5; ++i)
    {
        out.write(tags[i], 4);
        out.write("ZCOR", 4);
        out.writeInt(offset);
        out.writeInt((int) bodies[(size_t) i].getSize());
        offset += (int) bodies[(size_t) i].getSize();
    }
    for (auto& b : bodies)
        out << b;
    return destination.replaceWithData(out.getData(), out.getDataSize()) ? juce::Result::ok() : failWriting(destination);
}

} // namespace sampleworks::instrument::writers
