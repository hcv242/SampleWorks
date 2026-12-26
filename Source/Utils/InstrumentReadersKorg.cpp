/*
  ==============================================================================

    InstrumentReadersKorg.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Korg multisamples: those of the Trinity, Triton, M3 and Kronos (.kmp, with
    a .ksf file for each sample, and .ksc lists of them), one layer with a
    file for each side when in stereo; and those of Korg's Sample Builder for
    the wavestate and modwave (.korgmultisample), which name audio files.

    A C++ port of the corresponding parts of ConvertWithMoss by Jürgen
    Moßgraber (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0),
    conveyed here under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentReadersMore.h"

namespace sampleworks::instruments
{

using namespace more;

namespace
{
    //==============================================================================
    // KMP, KSF, KSC

    /** Reads a chunk's tag and contents (big-endian). */
    Bytes nextChunk(Bytes& in, juce::String& tag)
    {
        tag = in.text(4);
        return in.part(in.u32());
    }

    juce::String withoutSide(const juce::String& name) { return name.dropLastCharacters(2).trimEnd(); }

    /** A name of up to `n` characters; the side of a stereo one, "-L" or "-R",
        is at the end of the padding. */
    juce::String readName(Bytes& in, size_t n)
    {
        const auto name = in.text(n).trim();
        return name.endsWith("-L") || name.endsWith("-R") ? withoutSide(name) + name.getLastCharacters(2) : name;
    }

    struct Ksf
    {
        ExtractedSample sample;
        int start = 0;
        bool boosted = false, reverse = false;
        juce::String problem;
    };

    /** 8-bit samples of unknown sign: signed if that makes the smoother wave. */
    void read8Bit(const juce::uint8* data, int frames, float* out)
    {
        juce::int64 roughSigned = 0, roughUnsigned = 0;
        for (int i = 1; i < frames; ++i)
        {
            roughSigned += std::abs((juce::int8) data[i] - (juce::int8) data[i - 1]);
            roughUnsigned += std::abs(data[i] - data[i - 1]);
        }
        for (int i = 0; i < frames; ++i)
            out[i] = (roughSigned <= roughUnsigned ? (juce::int8) data[i] : data[i] - 128) / 128.0f;
    }

    std::shared_ptr<Ksf> readKsf(const std::vector<juce::File>& folders, const juce::String& name, int depth = 0)
    {
        auto ksf = std::make_shared<Ksf>();
        juce::MemoryBlock content;
        juce::File file;
        for (auto& f : folders)
            if (file = f.getChildFile(name); file.existsAsFile())
                break;
        if (! file.existsAsFile() || ! file.loadFileAsData(content))
        {
            ksf->problem = "The sample " + name + " is missing.";
            return ksf;
        }

        Bytes in(content, true);
        auto& s = ksf->sample;
        int loopStart = -1, loopEnd = 0;
        while (in.left() >= 8)
        {
            juce::String tag;
            auto chunk = nextChunk(in, tag);
            if (tag == "SMP1")
            {
                s.name = readName(chunk, 16);
                ksf->start = (int) (chunk.u32() & 0xFFFFFF);   // (the first byte is a bank)
                chunk.skip(4);
                loopStart = chunk.s32();
                loopEnd = chunk.s32();                         // exclusive
            }
            else if (tag == "SMD1")
            {
                s.sampleRate = chunk.u32();
                const int attributes = chunk.u8();
                chunk.skip(1);
                const int channels = chunk.u8(), bits = chunk.u8();
                const auto frames = (int) juce::jmin((size_t) chunk.u32(), chunk.left() / (size_t) juce::jmax(1, channels * bits / 8));
                if ((attributes & 0x10) != 0)
                {
                    ksf->problem = "Compressed Korg samples can't be read.";
                    return ksf;
                }
                ksf->boosted = (attributes & 1) != 0;
                ksf->reverse = (attributes & 0x40) != 0;
                if ((attributes & 0x80) != 0)
                    loopStart = -1;
                if (channels < 1 || channels > 2 || (bits != 8 && bits != 16) || s.sampleRate < 1000.0)
                    break;
                s.bitsPerSample = bits;
                if (bits == 16)
                    s.audio = pcm16(chunk.here(), (size_t) frames, channels, true);
                else if (channels == 1)
                {
                    s.audio.setSize(1, frames);
                    read8Bit(chunk.here(), frames, s.audio.getWritePointer(0));
                }
            }
            else if (tag == "NAME")
                s.name = readName(chunk, 24);
            else if (tag == "SMF1" && depth < 8)               // the sample is in another file
                return readKsf(folders, chunk.text(12).trim(), depth + 1);
            else if (tag == "SPD1" || tag == "SDD1")
            {
                ksf->problem = "Korg samples divided among several disks can't be read.";
                return ksf;
            }
        }
        if (loopStart >= 0 && loopEnd > loopStart)
        {
            s.loopStart = loopStart;
            s.loopEnd = loopEnd - 1;
        }
        if (s.audio.getNumSamples() == 0)
            ksf->problem = "The sample " + name + " is damaged.";
        return ksf;
    }

    struct Kmp
    {
        juce::String name;
        std::vector<Region> regions;
        juce::String problem;
    };

    Kmp readKmp(const juce::File& file)
    {
        Kmp kmp;
        juce::MemoryBlock content;
        file.loadFileAsData(content);
        Bytes in(content, true);
        int count = 0, keyLow = 0;
        const std::vector<juce::File> folders { file.getParentDirectory(), file.getSiblingFile(file.getFileNameWithoutExtension()) };
        while (in.left() >= 8)
        {
            juce::String tag;
            auto chunk = nextChunk(in, tag);
            if (tag == "MSP1")
            {
                kmp.name = readName(chunk, 16);
                count = chunk.u8();
            }
            else if (tag == "NAME")
                kmp.name = readName(chunk, 24);
            else if (tag == "RLP1")
                for (int i = 0; i < count && chunk.left() >= 18; ++i)
                {
                    const int key = chunk.u8();
                    Region r;
                    auto& z = r.zone;
                    z.root = key & 0x7F;
                    z.keyLow = keyLow;
                    z.keyHigh = juce::jmin(127, chunk.u8());
                    z.tuneCents = chunk.s8();
                    z.volumeDb = juce::jlimit(-99, 99, chunk.s8()) / 99.0 * 6.0;
                    chunk.skip(2);
                    const auto name = chunk.text(12).trim();
                    keyLow = z.keyHigh + 1;
                    if (name.startsWith("SKIPPED") || name.isEmpty() || z.keyLow > z.keyHigh)
                        continue;
                    if (name.startsWith("INTERNAL"))
                    {
                        kmp.problem = "It plays samples of the keyboard's own memory.";
                        continue;
                    }
                    const auto ksf = readKsf(folders, name);
                    if (ksf->problem.isNotEmpty())
                    {
                        kmp.problem = ksf->problem;
                        continue;
                    }
                    if (ksf->boosted)
                        z.volumeDb += 12.0;
                    r.audio = std::shared_ptr<ExtractedSample>(ksf, &ksf->sample);
                    r.dataKey = file.getFullPathName() + "|" + name;
                    r.name = ksf->sample.name;
                    r.start = ksf->start;
                    r.reverse = ksf->reverse;
                    if ((key & 0x80) != 0)
                        addUntracked(kmp.regions, r);
                    else
                        kmp.regions.push_back(std::move(r));
                }
        }
        if (kmp.name.isEmpty())
            kmp.name = file.getFileNameWithoutExtension();
        for (auto& r : kmp.regions)
            r.zone.group = kmp.name;
        return kmp;
    }

    /** Joins the right side to the left one, or pans them if they differ. */
    void addRightSide(Kmp& left, Kmp& right)
    {
        const auto same = [](const Region& l, const Region& r)
        {
            return l.zone.keyLow == r.zone.keyLow && l.zone.keyHigh == r.zone.keyHigh && l.zone.root == r.zone.root
                   && l.zone.tuneCents == r.zone.tuneCents && l.zone.volumeDb == r.zone.volumeDb && l.start == r.start && l.reverse == r.reverse
                   && l.audio->sampleRate == r.audio->sampleRate && l.audio->loopStart == r.audio->loopStart && l.audio->loopEnd == r.audio->loopEnd
                   && l.audio->audio.getNumSamples() == r.audio->audio.getNumSamples()
                   && l.audio->audio.getNumChannels() == 1 && r.audio->audio.getNumChannels() == 1;
        };
        left.name = withoutSide(left.name);
        const bool joined = std::equal(left.regions.begin(), left.regions.end(), right.regions.begin(), right.regions.end(), same);
        std::map<juce::String, std::shared_ptr<ExtractedSample>> stereo;
        for (size_t i = 0; i < left.regions.size(); ++i)
        {
            auto& l = left.regions[i];
            if (! joined)
            {
                l.zone.pan = -1.0;
                continue;
            }
            auto& s = stereo[l.dataKey];
            if (s == nullptr)
            {
                s = std::make_shared<ExtractedSample>(*l.audio);
                s->audio.setSize(2, s->audio.getNumSamples(), true);
                s->audio.copyFrom(1, 0, right.regions[i].audio->audio, 0, 0, s->audio.getNumSamples());
            }
            l.audio = s;
            l.name = withoutSide(l.name);
        }
        if (! joined)
            for (auto& r : right.regions)
            {
                r.zone.pan = 1.0;
                left.regions.push_back(std::move(r));
            }
        for (auto& r : left.regions)
            r.zone.group = left.name;
    }

    /** The multisamples of a .ksc list, those of two sides as one. */
    std::vector<Kmp> readKsc(const juce::File& file, juce::String& missing)
    {
        std::vector<Kmp> all;
        SampleFinder finder(file.getParentDirectory());
        juce::StringArray lines;
        file.readLines(lines);
        for (auto& line : lines)
        {
            const auto name = line.trim().replaceCharacter('\\', '/');
            if (name.startsWithChar('#') || ! name.endsWithIgnoreCase(".kmp"))
                continue;
            const auto path = finder.find(name);
            if (! path.existsAsFile())
            {
                missing = name;
                continue;
            }
            auto kmp = readKmp(path);
            if (! all.empty() && kmp.name.endsWith("-R") && all.back().name.endsWith("-L")
                && withoutSide(kmp.name) == withoutSide(all.back().name))
                addRightSide(all.back(), kmp);
            else
                all.push_back(std::move(kmp));
        }
        return all;
    }

    //==============================================================================
    // Korg's Sample Builder: messages of numbered fields (protocol buffers)

    struct Field
    {
        int id = 0;
        juce::uint64 value = 0;   // a number, or
        Bytes data { nullptr, 0 };   // a text or message

        float asFloat() const { const auto v = (juce::uint32) value; float f; std::memcpy(&f, &v, 4); return f; }
        juce::String text() const { return Bytes(data).text(data.size); }
    };

    juce::uint64 readVarint(Bytes& in)
    {
        juce::uint64 v = 0;
        for (int shift = 0; shift < 64; shift += 7)
        {
            const auto b = (juce::uint64) in.u8();
            v |= (b & 0x7F) << shift;
            if ((b & 0x80) == 0)
                break;
        }
        return v;
    }

    std::vector<Field> readFields(Bytes in)
    {
        enum { varint, fixed64, delimited, fixed32 = 5 };
        std::vector<Field> fields;
        while (in.left() > 0)
        {
            const auto tag = readVarint(in);
            Field f;
            f.id = (int) (tag >> 3);
            switch (tag & 7)
            {
                case varint:    f.value = readVarint(in); break;
                case fixed64:   f.value = in.u64(); break;
                case delimited: f.data = in.part((size_t) readVarint(in)); break;
                case fixed32:   f.value = in.u32(); break;
                default:        return fields;
            }
            if (! in.ok)
                break;
            fields.push_back(f);
        }
        return fields;
    }

    Region readKorgZone(Bytes message, SampleFinder& finder, bool& tracked)
    {
        Region r;
        r.loopFromFile = false;
        auto& z = r.zone;
        z.keyHigh = 0;
        z.root = 0;
        int loopStart = 0;
        juce::int64 end = 0;
        bool oneShot = false;
        float level[2] = {};
        for (auto& f : readFields(message))
            switch (f.id)
            {
                case 1:
                    for (auto& s : readFields(f.data))
                        switch (s.id)
                        {
                            case 1:  r.file = finder.find(s.text().replaceCharacter('\\', '/')); break;
                            case 2:  r.start = (juce::int64) s.value; break;
                            case 3:  loopStart = (int) s.value; break;
                            case 4:  end = (juce::int64) s.value; break;
                            case 9:  oneShot = s.value != 0; break;
                            case 10: z.volumeDb += s.value != 0 ? 12.0 : 0.0; break;
                            default: break;
                        }
                    break;
                case 2: z.keyLow = (int) f.value; break;
                case 3: z.keyHigh = (int) f.value; break;
                case 4: z.root = (int) f.value; break;
                case 5: tracked = f.value == 0; break;
                case 6: z.tuneCents = juce::roundToInt(f.asFloat()); break;
                case 7: case 8: level[f.id - 7] = f.asFloat(); break;
                default: break;
            }
        z.volumeDb += (level[0] + level[1]) / 200.0 * 12.0;   // (each -100 to 100 %)
        if (end > r.start)
        {
            r.end = end + 1;
            if (! oneShot)
            {
                r.loopStart = loopStart;
                r.loopEnd = (int) end;
            }
        }
        return r;
    }
}

juce::Result readKorg(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice)
{
    if (! file.existsAsFile())
        return juce::Result::fail("Could not read " + file.getFileName() + ".");
    std::vector<Kmp> all;
    if (file.hasFileExtension("ksc"))
    {
        juce::String missing;
        all = readKsc(file, missing);
        if (all.empty())
            return juce::Result::fail(missing.isEmpty() ? juce::String("The Korg list names no multisamples (.kmp).")
                                                        : "The Korg multisample " + missing + " is missing.");
    }
    else
        all.push_back(readKmp(file));

    juce::String problem;
    for (auto& kmp : all)
        if (kmp.problem.isNotEmpty())
            problem = kmp.problem;
    all.erase(std::remove_if(all.begin(), all.end(), [](auto& k) { return k.regions.empty(); }), all.end());
    if (all.empty())
        return juce::Result::fail(problem.isEmpty() ? juce::String("This is not a Korg multisample.") : "The Korg multisample can't be read. " + problem);

    juce::StringArray names;
    for (auto& kmp : all)
        names.add(kmp.name);
    const auto wanted = chosenPrograms(file.hasFileExtension("ksc") ? choice : nullptr, names);
    std::vector<Region> regions;
    for (int i = wanted.getStart(); i < wanted.getEnd(); ++i)
        for (auto& r : all[(size_t) i].regions)
            regions.push_back(std::move(r));
    return emitRegions(regions, sink, progress, "Korg");
}

juce::Result readKorgMultisample(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    if (! file.loadFileAsData(content))
        return juce::Result::fail("Could not read " + file.getFileName() + ".");

    // "Korg", then three messages, each after its size: what the file is, who
    // wrote it, and the multisample
    Bytes in(content);
    if (in.text(4) != "Korg")
        return juce::Result::fail("This is not a Korg multisample.");
    in.skip(in.u32());
    in.skip(in.u32());
    const auto message = in.part(in.u32());
    if (! in.ok)
        return juce::Result::fail("The Korg multisample is damaged.");

    SampleFinder finder(file.getParentDirectory());
    std::vector<Region> regions;
    for (auto& f : readFields(message))
        if (f.id == 5)
        {
            bool tracked = true;
            auto r = readKorgZone(f.data, finder, tracked);
            if (r.file == juce::File())
                continue;
            if (tracked)
                regions.push_back(std::move(r));
            else
                addUntracked(regions, r);
        }
    return emitRegions(regions, sink, progress, "Korg multisample");
}

} // namespace sampleworks::instruments
