/*
  ==============================================================================

    InstrumentReadersBinary.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Readers of Reason NN-XT, Polyend Tracker, Roland SP-404MK2, MC-707/MC-101
    and ZEN-Core instruments: C++ ports of the mapping parts of the
    corresponding detectors of ConvertWithMoss by Jürgen Moßgraber
    (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0), conveyed here
    under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentReadersMore.h"
#include <map>

namespace sampleworks::instruments
{

using namespace more;

namespace
{
    juce::uint32 le32(const juce::uint8* p) { return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8) | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24); }
    juce::uint32 be32(const juce::uint8* p) { return (juce::uint32) p[3] | ((juce::uint32) p[2] << 8) | ((juce::uint32) p[1] << 16) | ((juce::uint32) p[0] << 24); }
    int le16(const juce::uint8* p) { return p[0] | (p[1] << 8); }
    int be16(const juce::uint8* p) { return p[1] | (p[0] << 8); }

    /** 16-bit PCM (interleaved or one channel after the other) as a sample. */
    std::shared_ptr<ExtractedSample> pcm16(const juce::uint8* data, int frames, int channels, double rate,
                                           bool bigEndian, bool planar, const juce::String& name)
    {
        auto s = std::make_shared<ExtractedSample>();
        s->name = name;
        s->sampleRate = rate;
        s->bitsPerSample = 16;
        s->audio.setSize(channels, juce::jmax(1, frames));
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < frames; ++i)
            {
                const auto* p = data + 2 * (planar ? (size_t) ch * (size_t) frames + (size_t) i : (size_t) i * (size_t) channels + (size_t) ch);
                s->audio.setSample(ch, i, (float) (juce::int16) (bigEndian ? be16(p) : le16(p)) / 32768.0f);
            }
        return s;
    }

    double levelToDb(int level) { return 20.0 * std::log10(juce::jmax(level, 1) / 127.0); }
}

//==============================================================================
// Reason NN-XT (.sxt): an IFF FORM PTCH with the sample references and the
// zones (big endian)

namespace
{
    struct SxtReader
    {
        const juce::uint8* p;
        size_t size, pos = 0;
        bool ok = true;

        bool need(size_t n) { if (pos + n > size) ok = false; return ok; }
        int byte() { return need(1) ? p[pos++] : 0; }
        juce::uint32 u32() { if (! need(4)) return 0; auto v = be32(p + pos); pos += 4; return v; }
        int s16() { if (! need(2)) return 0; auto v = (juce::int16) be16(p + pos); pos += 2; return v; }
        void skip(size_t n) { if (need(n)) pos += n; }
        int version()
        {
            if (byte() != 0xBC) { ok = false; return 0; }
            const int major = byte(), minor = byte(), revision = byte();
            byte();
            return major * 1000000 + minor * 1000 + revision;
        }
        juce::String string(bool utf8)
        {
            const auto length = u32();
            if (length == 0xFFFFFFFFu)
            {
                version();
                const auto bytes = u32();
                if (! need(bytes)) return {};
                juce::String s = juce::String::fromUTF8((const char*) p + pos, (int) bytes);
                pos += bytes;
                return s;
            }
            if (! need(length)) return {};
            juce::String s;
            if (utf8)
                s = juce::String::fromUTF8((const char*) p + pos, (int) length);
            else
                for (juce::uint32 i = 0; i < length; ++i)
                    s << (juce::juce_wchar) p[pos + i];   // ISO-8859-1
            pos += length;
            return s;
        }
        juce::String subPaths(juce::String prefix, bool utf8)
        {
            const auto count = u32();
            for (juce::uint32 i = 0; i < count && ok; ++i)
                prefix << "/" << string(utf8);
            return prefix;
        }
    };

    struct SxtChunk { juce::String id; const juce::uint8* data; size_t size; };

    bool sxtChunks(const juce::uint8* data, size_t size, std::vector<SxtChunk>& out)
    {
        size_t pos = 0;
        while (pos + 8 <= size)
        {
            juce::String id((const char*) data + pos, 4);
            auto length = (size_t) be32(data + pos + 4);
            size_t start = pos + 8;
            if (id == "FORM" || id == "LIST" || id == "CAT ")
            {
                if (start + 4 > size) return false;
                id = juce::String((const char*) data + start, 4);
                start += 4;
                length -= 4;
            }
            if (start + length > size)
                return false;
            out.push_back({ id, data + start, length });
            pos = start + length + (length % 2);
        }
        return true;
    }
}

juce::Result readNnxt(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    file.loadFileAsData(content);
    std::vector<SxtChunk> top;
    if (! sxtChunks((const juce::uint8*) content.getData(), content.getSize(), top) || top.empty() || top[0].id != "PTCH")
        return juce::Result::fail("This is not a Reason NN-XT patch.");
    std::vector<SxtChunk> chunks;
    sxtChunks(top[0].data, top[0].size, chunks);

    std::vector<juce::File> samples;
    std::vector<Region> regions;
    for (auto& c : chunks)
    {
        if (c.id == "REFS")
        {
            std::vector<SxtChunk> refs;
            sxtChunks(c.data, c.size, refs);
            for (auto& ref : refs)
            {
                SxtReader in { ref.data, ref.size };
                const int version = in.version();
                const bool utf8 = version == 1003000;
                juce::String relative, database, absolute;
                auto readPaths = [&]()
                {
                    const int relativeVersion = in.version();
                    if (in.byte() > 0)
                    {
                        const auto up = in.u32();
                        juce::String prefix = up == 0 ? "." : "";
                        for (juce::uint32 i = 0; i < up; ++i)
                            prefix << (i > 0 ? "/" : "") << "..";
                        relative = in.subPaths(prefix, utf8);
                        if (relativeVersion >= 1005000) in.skip(1);
                    }
                    const int databaseVersion = in.version();
                    if (in.byte() > 0)
                    {
                        in.string(utf8);
                        database = in.subPaths({}, utf8);
                        if (databaseVersion >= 1005000) in.skip(1);
                    }
                    const int absoluteVersion = in.version();
                    if (in.byte() > 0)
                    {
                        const auto volume = in.string(utf8);
                        in.skip(1);
                        absolute = in.subPaths(volume.isNotEmpty() ? volume + ":/" : juce::String(), utf8);
                        in.byte();
                        if (absoluteVersion >= 1008000) { in.byte(); in.skip(in.u32()); }
                        if (absoluteVersion >= 1009000) in.skip(1);
                    }
                };
                readPaths();
                in.string(utf8);
                in.string(utf8);
                in.string(utf8);
                in.byte();
                in.string(utf8);
                juce::String physical;
                if (version >= 1003000)
                {
                    physical = in.string(utf8);
                    readPaths();
                }
                auto name = relative.isNotEmpty() ? relative : physical.isNotEmpty() ? physical : absolute.isNotEmpty() ? absolute : database;
                samples.push_back(findSampleFile(file.getParentDirectory(), name.startsWith("./") ? name.substring(2) : name, 2));
            }
        }
        else if (c.id == "BODY")
        {
            SxtReader in { c.data, c.size };
            if (in.version() != 1000000)
                return juce::Result::fail("The NN-XT patch has an unknown version.");
            const int groupsVersion = in.version();
            const auto groupCount = in.u32();
            for (juce::uint32 i = 0; i < groupCount && in.ok; ++i)
            {
                in.skip(groupsVersion >= 3000000 ? 4 : 3);
                in.u32();
            }
            if (in.version() != 2002000)
                return juce::Result::fail("The NN-XT patch has an unknown zone version.");
            const auto zoneCount = in.u32();
            std::vector<Region> zones;
            for (juce::uint32 i = 0; i < zoneCount && in.ok; ++i)
            {
                Region r;
                const auto group = in.u32();
                auto& z = r.zone;
                z.keyLow = in.byte(); z.keyHigh = in.byte();
                z.velLow = in.byte(); z.velHigh = in.byte();
                z.root = in.byte();
                const int sampleTune = in.s16();
                r.start = in.u32();
                const auto end = in.u32();
                const auto loopStart = in.u32();
                const auto loopEnd = in.u32();
                in.u32();   // sample size
                const int playMode = in.byte();
                in.byte(); in.byte(); in.byte();
                z.roundRobin = in.byte() > 0 ? 1 : 0;   // alternate: numbered below
                in.skip(11 * 4 + 12 + 1);               // modulation, velocity, wheel and controller switches, LFO1 key sync
                in.skip(4 + 1 + 4 + 1 + 1 + 4 * 3 + 1); // LFO 1
                in.skip(4 + 4 + 1 + 4 + 4);             // LFO 2
                in.skip(4 + 1 + 4 + 1 + 4 + 1 + 4 * 6); // mod envelope
                in.byte();                              // pitch wheel range
                const int octave = (juce::int8) in.byte();
                const int semitone = in.s16();
                const int cent = in.s16();
                in.u32();                               // key to pitch
                in.skip(1 + 4 + 4 + 1 + 4);             // filter
                in.skip(4 + 1 + 4 + 1 + 4 + 1 + 4 * 4); // amp envelope (to the key to decay)
                const int gain = (juce::int32) in.u32();
                const int pan = (juce::int32) in.u32();
                in.byte();
                in.u32();
                z.tuneCents = octave * 1200 + semitone * 100 + cent + sampleTune;
                z.volumeDb = 20.0 * std::log10(std::pow(juce::jmax(1.0e-6, (gain + 1440) / 1440.0), 3.0));
                z.pan = pan / 1000.0;
                z.group = "Group " + juce::String((int) group + 1);
                if (end > r.start)
                    r.end = end;
                r.loopFromFile = false;
                if (playMode >= 1 && playMode <= 3 && loopEnd > loopStart)
                {
                    r.loopStart = (int) loopStart;
                    r.loopEnd = (int) loopEnd;
                    r.loopType = playMode == 2 ? 1 : 0;
                }
                zones.push_back(std::move(r));
            }
            // The zones' samples
            for (auto& r : zones)
            {
                if (! in.ok || in.byte() <= 0)
                    continue;
                if (in.version() != 4001000)
                    break;
                in.skip(1);
                const auto index = in.u32();
                if (index < samples.size())
                {
                    r.file = samples[index];
                    regions.push_back(r);
                }
            }
        }
    }

    // Zones of the same ranges with "alternate" set take turns
    std::map<juce::String, int> position;
    for (auto& r : regions)
        if (r.zone.roundRobin > 0)
            r.zone.roundRobin = ++position[juce::String(r.zone.keyLow) + "/" + juce::String(r.zone.keyHigh) + "/"
                                           + juce::String(r.zone.velLow) + "/" + juce::String(r.zone.velHigh)];
    return emitRegions(regions, sink, progress, "NN-XT");
}

//==============================================================================
// Polyend Tracker instrument (.pti): one 16-bit 44.1 kHz sample, sliced or not

juce::Result readPolyend(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    file.loadFileAsData(content);
    auto* d = (const juce::uint8*) content.getData();
    constexpr int audioStart = 16 + 372;
    if (content.getSize() < (size_t) audioStart + 4 || d[0] != 'T' || d[1] != 'I')
        return juce::Result::fail("This is not a Polyend Tracker instrument.");
    const int audioBytes = (int) content.getSize() - audioStart - 4;
    const auto declared = (juce::int64) le32(d + 60);
    const int channels = std::abs(audioBytes - declared * 4) < std::abs(audioBytes - declared * 2) ? 2 : 1;
    const int frames = audioBytes / (channels * 2);
    if (frames <= 0)
        return juce::Result::fail("The Polyend instrument has no audio.");
    auto audio = pcm16(d + audioStart, frames, channels, 44100.0, false, true, file.getFileNameWithoutExtension());
    auto toFrame = [frames](int point) { return juce::jlimit(0, frames, (int) std::round(point / 65535.0 * frames)); };

    ZoneMapping base;
    const int volume = d[272];
    base.volumeDb = volume > 0 ? 20.0 * std::log10(juce::jlimit(0, 100, volume) / 50.0) : -96.0;
    base.pan = juce::jlimit(-1.0, 1.0, (juce::jlimit(0, 100, (int) (juce::int16) le16(d + 276)) - 50.0) / 50.0);
    base.tuneCents = (juce::int8) d[270] * 100 + (juce::int8) d[271];

    std::vector<Region> regions;
    const int playmode = d[76];
    const int slices = d[376];
    if ((playmode == 4 || playmode == 5) && slices > 0)
    {
        for (int i = 0; i < slices; ++i)
        {
            Region r;
            r.audio = audio;
            r.dataKey = "pti";
            r.start = toFrame(le16(d + 280 + i * 2));
            r.end = i + 1 < slices ? toFrame(le16(d + 280 + (i + 1) * 2)) : frames;
            if (r.end <= r.start)
                continue;
            r.name = file.getFileNameWithoutExtension() + " " + juce::String(i + 1);
            r.zone = base;
            r.zone.keyLow = r.zone.keyHigh = r.zone.root = juce::jlimit(0, 127, 60 + i);
            r.loopFromFile = false;
            regions.push_back(std::move(r));
        }
    }
    else
    {
        Region r;
        r.audio = audio;
        r.dataKey = "pti";
        r.name = file.getFileNameWithoutExtension();
        r.zone = base;
        r.zone.root = 60;
        r.start = toFrame(le16(d + 78));
        r.end = toFrame(le16(d + 84));
        if (r.end <= r.start)
            r.end = -1;
        r.loopFromFile = false;
        if (playmode >= 1 && playmode <= 3)
        {
            r.loopStart = toFrame(le16(d + 80));
            r.loopEnd = toFrame(le16(d + 82));
            r.loopType = playmode == 3 ? 1 : 0;
            if (r.loopEnd <= r.loopStart)
                r.loopStart = r.loopEnd = -1;
            else
                r.loopEnd -= 1;   // a loop end is inclusive here
        }
        regions.push_back(std::move(r));
    }
    return emitRegions(regions, sink, progress, "Polyend");
}

//==============================================================================
// Roland SP-404MK2: a project (PADCONF.BIN with the SMPL folder) or one .SMP

namespace
{
    std::shared_ptr<ExtractedSample> readSmp(const juce::File& file, int& frames, int& channels)
    {
        juce::MemoryBlock smp;
        file.loadFileAsData(smp);
        auto* d = (const juce::uint8*) smp.getData();
        if (smp.getSize() < 512 || std::memcmp(d, "RFWV", 4) != 0)
            return nullptr;
        const auto rate = (int) be32(d + 8);
        channels = (int) be32(d + 12);
        if (channels < 1 || channels > 2 || be32(d + 16) != 16)
            return nullptr;
        frames = (int) ((smp.getSize() - 512) / (size_t) (channels * 2));
        if (frames <= 0)
            return nullptr;
        return pcm16(d + 512, frames, channels, rate > 0 ? rate : 48000, true, false, file.getFileNameWithoutExtension());
    }
}

juce::Result readSp404(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    std::vector<Region> regions;
    if (file.hasFileExtension("smp"))
    {
        int frames = 0, channels = 0;
        auto audio = readSmp(file, frames, channels);
        if (audio == nullptr)
            return juce::Result::fail("This is not an SP-404MK2 sample.");
        Region r;
        r.audio = audio;
        r.dataKey = file.getFullPathName();
        r.name = file.getFileNameWithoutExtension();
        r.zone.root = 60;
        r.loopFromFile = false;
        regions.push_back(std::move(r));
        return emitRegions(regions, sink, progress, "SP-404MK2");
    }

    juce::MemoryBlock content;
    file.loadFileAsData(content);
    auto* d = (const juce::uint8*) content.getData();
    const int headerSize = content.getSize() == 31488 ? 0x80 : content.getSize() == 52000 ? 0xA0 : -1;
    if (headerSize < 0 || std::memcmp(d, "RFPD", 4) != 0)
        return juce::Result::fail("This is not an SP-404MK2 project (PADCONF.BIN).");
    const int nameStart = headerSize + 160 * 172;
    const auto smplFolder = file.getSiblingFile("SMPL");
    for (int bank = 0; bank < 10; ++bank)
        for (int pad = 0; pad < 16; ++pad)
        {
            const int index = bank * 16 + pad;
            juce::String name;
            for (int i = 0; i < 23 && d[nameStart + index * 24 + i] != 0; ++i)
                name << (juce::juce_wchar) d[nameStart + index * 24 + i];
            name = name.trim();
            if (name.isEmpty())
                continue;
            const auto smp = smplFolder.getChildFile(juce::String::formatted("BANK%d-%02d.SMP", bank + 1, pad + 1));
            int frames = 0, channels = 0;
            auto audio = readSmp(smp, frames, channels);
            if (audio == nullptr)
                continue;
            const auto* rec = d + headerSize + index * 172;
            const int bytesPerFrame = channels * 2;
            auto toFrame = [&](int offset) { return juce::jlimit(0, frames, (int) (((juce::int64) be32(rec + offset) - 512) / bytesPerFrame)); };
            Region r;
            r.audio = audio;
            r.dataKey = smp.getFullPathName();
            r.name = name;
            const int key = 36 + pad;
            r.zone.keyLow = r.zone.keyHigh = r.zone.root = key;
            r.zone.group = "Bank " + juce::String::charToString((juce::juce_wchar) ('A' + bank));
            r.start = toFrame(0x04);
            int stop = toFrame(0x08);
            if (stop <= r.start)
                stop = frames;
            r.end = stop;
            r.zone.volumeDb = levelToDb(juce::jlimit(1, 127, (int) be32(rec + 0x0C)));
            r.zone.pan = juce::jlimit(-1.0, 1.0, ((int) be32(rec + 0x48) - 0x40) / 63.0);
            if (be32(rec + 0x44) == 0)
                r.zone.tuneCents = (juce::int32) be32(rec + 0x34) * 100 + (juce::int32) be32(rec + 0x38);
            r.loopFromFile = false;
            if (be32(rec + 0x30) != 0)
            {
                const int loopStart = toFrame(0x2C);
                r.loopStart = loopStart >= r.start && loopStart < stop ? loopStart : (int) r.start;
                r.loopEnd = stop - 1;
                r.loopType = ((juce::int32) be32(rec + 0x3C) & 2) != 0 ? 1 : 0;
            }
            regions.push_back(std::move(r));
        }
    return emitRegions(regions, sink, progress, "SP-404MK2");
}

//==============================================================================
// Roland MC-707 / MC-101 project (.mpj): the user samples, the tones which
// play them (a sample or a multisample map) and the kits

juce::Result readMc707(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    file.loadFileAsData(content);
    auto* d = (const juce::uint8*) content.getData();
    const auto size = content.getSize();
    if (size < 0x80 || std::memcmp(d + 2, "PRJ5", 4) != 0)
        return juce::Result::fail("This is not a Roland MC-707/MC-101 project.");
    std::map<juce::String, std::pair<size_t, size_t>> sections;
    for (int i = 0; i < 7; ++i)
    {
        const auto* e = d + 0x10 + i * 16;
        const auto offset = (size_t) le32(e + 8), length = (size_t) le32(e + 12);
        if (offset < 0x80 || offset + length > size)
            return juce::Result::fail("The MC-707/MC-101 project is damaged.");
        sections[juce::String((const char*) e, 4)] = { offset, length };
    }
    if (sections.count("USRa") == 0 || sections.count("USDa") == 0)
        return juce::Result::fail("The MC-707/MC-101 project has no user sections.");
    const auto usr = sections["USRa"].first;
    const auto prj = sections.count("PRJa") != 0 ? sections["PRJa"].first : 0;
    auto readName = [&](size_t offset)
    {
        juce::String s;
        for (size_t i = 0; i < 16 && offset + i < size && d[offset + i] != 0; ++i)
            s << (juce::juce_wchar) d[offset + i];
        return s.trim();
    };

    // The sample pool: parameters, then the SMPd chunks of the used slots in order
    struct Sample { juce::String name; int level = 127, root = 60, start = 0, loopStart = 0, end = 0; bool loop = false; std::shared_ptr<ExtractedSample> audio; };
    std::map<int, Sample> samples;
    std::vector<int> used;
    for (int slot = 0; slot < 500; ++slot)
    {
        const auto offset = usr + 0x10 + 0x176800 + (size_t) slot * 84;
        const auto name = readName(offset);
        if (name.isEmpty())
            continue;
        Sample s;
        s.name = name;
        s.level = d[offset + 0x41] & 0x7F;
        s.loop = d[offset + 0x44] != 0;
        s.root = d[offset + 0x45] & 0x7F;
        s.start = (int) le32(d + offset + 0x48);
        s.loopStart = (int) le32(d + offset + 0x4C);
        s.end = (int) le32(d + offset + 0x50);
        samples[slot] = s;
        used.push_back(slot);
    }
    const auto [usdaOffset, usdaSize] = sections["USDa"];
    const auto usdaEnd = usdaOffset + usdaSize;
    auto chunk = usdaOffset + 0x10 + 0x20;
    for (size_t i = 0; i < used.size() && chunk + 0x30 <= usdaEnd; ++i)
    {
        if (std::memcmp(d + chunk, "SMPd", 4) != 0)
            break;
        const auto headerSize = (size_t) le16(d + chunk + 4);
        const auto dataSize = (size_t) le32(d + chunk + 8);
        const auto channelBytes = (size_t) le32(d + chunk + 0x0C);
        const int channels = (le32(d + chunk + 0x20) & 0x8000) == 0 ? 1 : 2;
        const auto pcmOffset = chunk + headerSize + 64;
        if (pcmOffset + channelBytes * (size_t) channels <= usdaEnd && channelBytes >= 2)
        {
            auto& s = samples[used[i]];
            // A stereo sample is stored channel after channel
            s.audio = pcm16(d + pcmOffset, (int) (channelBytes / 2), channels, 44100.0, false, true, s.name);
        }
        chunk += headerSize + dataSize;
    }

    auto addZone = [&](std::vector<Region>& out, const Sample& s, int keyLow, int keyHigh, int root, int level, const juce::String& group)
    {
        if (s.audio == nullptr)
            return;
        Region r;
        r.audio = s.audio;
        r.dataKey = "mpj " + s.name;
        r.name = s.name;
        const int frames = s.audio->audio.getNumSamples();
        r.start = s.start;
        r.end = juce::jmin(s.end + 1, frames);
        r.zone.keyLow = keyLow;
        r.zone.keyHigh = keyHigh;
        r.zone.root = root;
        r.zone.volumeDb = levelToDb(level);
        r.zone.group = group;
        r.loopFromFile = false;
        if (s.loop && s.end + 1 > s.loopStart)
        {
            r.loopStart = s.loopStart;
            r.loopEnd = juce::jmin(s.end + 1, frames) - 1;
        }
        out.push_back(std::move(r));
    };

    // The first user tone (or clip tone) or kit which plays user samples
    std::vector<Region> regions;
    auto readTone = [&](size_t offset)
    {
        const auto name = readName(offset);
        for (int partial = 0; partial < 4; ++partial)
        {
            const auto kbd = offset + 0x98 + (size_t) partial * 0x0C;
            if (d[kbd] == 0)
                continue;
            int keyLow = d[kbd + 4], keyHigh = d[kbd + 5];
            if (keyHigh < keyLow || keyHigh > 127) { keyLow = 0; keyHigh = 127; }
            const auto osc = offset + 0xC8 + (size_t) partial * 0x7C;
            const int waveGroup = (juce::int8) d[osc + 0x17];
            const int waveNumber = le16(d + osc + 0x1A);
            const auto before = regions.size();
            if (waveGroup == 2 && samples.count(waveNumber - 1) != 0)
            {
                const auto& s = samples[waveNumber - 1];
                addZone(regions, s, keyLow, keyHigh, s.root, s.level, name);
            }
            else if (waveGroup == 3 && waveNumber >= 1 && waveNumber <= 128)
            {
                // A multisample map: runs of keys with the same sample
                const auto map = usr + 0x10 + 0x180C10 + (size_t) (waveNumber - 1) * (16 + 128 * 4);
                int runStart = -1, runSample = -1, runLevel = 0;
                for (int key = 0; key <= 128; ++key)
                {
                    int slot = -1, level = 0;
                    if (key < 128)
                    {
                        const int number = le16(d + map + 16 + key * 4);
                        if (number > 0 && samples.count(number - 1) != 0)
                        {
                            slot = number - 1;
                            level = d[map + 16 + key * 4 + 2] & 0x7F;
                        }
                    }
                    if (slot != runSample || level != runLevel)
                    {
                        if (runSample >= 0)
                        {
                            const int lo = juce::jmax(runStart, keyLow), hi = juce::jmin(key - 1, keyHigh);
                            if (lo <= hi)
                                addZone(regions, samples[runSample], lo, hi, samples[runSample].root, runLevel, name);
                        }
                        runStart = key;
                        runSample = slot;
                        runLevel = level;
                    }
                }
            }
            // The partial's velocity range, tuning and pan
            const int velLow = d[kbd + 8], velHigh = d[kbd + 9];
            const int coarse = (juce::int8) d[osc + 2], fine = (juce::int8) d[osc + 3];
            const int pan = (juce::int8) d[osc + 6];
            const int level = le16(d + osc);
            for (auto i = before; i < regions.size(); ++i)
            {
                auto& z = regions[i].zone;
                if (velLow >= 1 && velHigh >= velLow && velHigh <= 127) { z.velLow = velLow; z.velHigh = velHigh; }
                z.tuneCents = coarse * 100 + fine;
                z.pan = juce::jlimit(-1.0, 1.0, pan / 64.0);
                z.volumeDb += levelToDb(level);
            }
        }
    };
    for (int slot = 0; slot < 64 && regions.empty(); ++slot)
        readTone(usr + 0x10 + (size_t) slot * 1632);
    for (int slot = 0; slot < 102 && regions.empty() && prj != 0; ++slot)
        readTone(prj + 0x31EBB0 + (size_t) slot * 1632);

    // Else a kit: 88 keys from A0 (21)
    auto readKit = [&](size_t kitOffset, size_t keysOffset)
    {
        const auto name = readName(kitOffset);
        int runStart = -1, runSample = -1, runPitch = 0, runLevel = 0;
        for (int keyIndex = 0; keyIndex <= 88; ++keyIndex)
        {
            const int key = 21 + keyIndex;
            int slot = -1, pitch = 0, level = 0;
            if (keyIndex < 88)
            {
                const auto k = keysOffset + (size_t) keyIndex * 216;
                if (d[k + 0x1C] == 1 && d[k + 0x1D] == 2)
                {
                    const int wave = (int) le32(d + k + 0x20);
                    if (samples.count(wave - 1) != 0)
                    {
                        slot = wave - 1;
                        pitch = d[k + 0x12] & 0x7F;
                        level = d[k + 0x11] & 0x7F;
                    }
                }
            }
            const bool continues = slot >= 0 && slot == runSample && pitch == runPitch + key - runStart && level == runLevel;
            if (! continues)
            {
                if (runSample >= 0)
                    addZone(regions, samples[runSample], runStart, key - 1, juce::jlimit(0, 127, runStart - (runPitch - 0x3C)), runLevel, name);
                runStart = key;
                runSample = slot;
                runPitch = pitch;
                runLevel = level;
            }
        }
    };
    for (int slot = 0; slot < 64 && regions.empty(); ++slot)
        readKit(usr + 0x10 + 0x19800 + (size_t) slot * 3328, usr + 0x10 + 0x4D800 + (size_t) slot * 88 * 216);
    for (int slot = 0; slot < 136 && regions.empty() && prj != 0; ++slot)
        readKit(prj + 0x3475F0 + (size_t) slot * 3328, prj + 0x3B5DF0 + (size_t) slot * 88 * 216);

    // Else just the samples, by their root keys
    if (regions.empty())
        for (auto& [slot, s] : samples)
            addZone(regions, s, s.root, s.root, s.root, s.level, {});
    if (regions.empty())
        return juce::Result::fail("The MC-707/MC-101 project has no user samples.");
    return emitRegions(regions, sink, progress, "MC-707");
}

//==============================================================================
// Roland ZEN-Core (.svz, e.g. FANTOM, Jupiter-X, MC-707): the samples (USPa,
// USDa), the key maps (MSPa) and the tones (PATa)

namespace
{
    struct SvzSection { size_t offset = 0; juce::uint32 count = 0, unit = 0; size_t dataStart = 0; };

    void svzDescramble(juce::uint8* data, size_t size)
    {
        static juce::uint8 even[256], odd[256];
        static bool made = false;
        if (! made)
        {
            const int bitsEven[] = { 1, 3, 5, 6, 2, 4, 0, 7 }, bitsOdd[] = { 3, 4, 7, 1, 0, 6, 5, 2 };
            for (int stored = 0; stored < 256; ++stored)
            {
                int a = 0, b = 0;
                for (int bit = 0; bit < 8; ++bit)
                {
                    a |= ((stored >> bitsEven[bit]) & 1) << bit;
                    b |= ((stored >> bitsOdd[bit]) & 1) << bit;
                }
                even[stored] = (juce::uint8) (a * 0xDD);
                odd[stored] = (juce::uint8) (b * 0xDD);
            }
            made = true;
        }
        for (size_t i = 0; i < size; ++i)
            data[i] = ((i & 1) == 0 ? even : odd)[data[i]];
    }
}

juce::Result readZenCore(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    file.loadFileAsData(content);
    auto* d = (const juce::uint8*) content.getData();
    const auto size = content.getSize();
    size_t tocEnd = 0;
    if (size > 0x20 && std::memcmp(d, "SVZa", 4) == 0)
        tocEnd = le32(d + 0x18);
    else if (size > 7 && std::memcmp(d + 2, "SVD5", 4) == 0)
        tocEnd = (size_t) le16(d) + 1;
    else
        return juce::Result::fail("This is not a ZEN-Core (SVZ/SVD) file.");
    std::map<juce::String, SvzSection> sections;
    for (size_t off = 0x10; off + 16 <= tocEnd && off + 16 <= size && d[off] != 0; off += 16)
    {
        SvzSection s;
        s.offset = le32(d + off + 8);
        if (s.offset == 0 || s.offset + 16 > size)
            continue;
        s.count = le32(d + s.offset);
        s.unit = le32(d + s.offset + 4);
        const auto dataOffset = le32(d + s.offset + 8);
        s.dataStart = s.offset + (dataOffset > 0 ? dataOffset : 16);
        sections[juce::String((const char*) d + off, 4).trim()] = s;
    }
    if (sections.count("USPa") == 0 || sections.count("USDa") == 0)
        return juce::Result::fail("The ZEN-Core file has no user samples.");

    // The samples
    struct Sample { juce::String name; int loopMode = 0, level = 127, root = 60, start = 0, loopStart = 0, end = 0; std::shared_ptr<ExtractedSample> audio; };
    std::vector<Sample> samples;
    const auto& usp = sections["USPa"];
    const auto usdStart = sections["USDa"].offset;
    for (juce::uint32 i = 0; i < usp.count; ++i)
    {
        const auto rec = usp.dataStart + (size_t) i * usp.unit;
        if (rec + usp.unit > size)
            break;
        Sample s;
        for (size_t c = 0; c < 16 && d[rec + c] != 0; ++c)
            s.name << (juce::juce_wchar) d[rec + c];
        s.name = s.name.trim();
        s.loopMode = d[rec + 0x14];
        s.level = d[rec + 0x15];
        s.root = d[rec + 0x19];
        s.start = (int) le32(d + rec + 0x1C);
        s.loopStart = (int) le32(d + rec + 0x20);
        s.end = (int) le32(d + rec + 0x24);
        const auto entry = usdStart + 16 + (size_t) i * 16;
        if (entry + 16 <= size)
        {
            const auto chunkStart = usdStart + le32(d + entry + 4);
            const auto chunkSize = (size_t) le32(d + entry + 8);
            if (chunkSize > 0x20 && chunkStart + chunkSize <= size)
            {
                // An embedded WAV (plain or scrambled), else 16-bit PCM after the header
                juce::MemoryBlock wave(d + chunkStart + 0x20, chunkSize - 0x20);
                auto* w = (juce::uint8*) wave.getData();
                bool isWave = std::memcmp(w, "RIFF", 4) == 0 && std::memcmp(w + 8, "WAVE", 4) == 0;
                if (! isWave)
                {
                    juce::uint8 head[12];
                    std::memcpy(head, w, 12);
                    svzDescramble(head, 12);
                    if (std::memcmp(head, "RIFF", 4) == 0 && std::memcmp(head + 8, "WAVE", 4) == 0)
                    {
                        svzDescramble(w, wave.getSize());
                        isWave = true;
                    }
                }
                if (isWave)
                {
                    auto audio = std::make_shared<ExtractedSample>();
                    if (loadAudioData(wave, *audio))
                        s.audio = audio;
                }
                else
                {
                    const int channels = d[chunkStart + 8];
                    const auto pcmSize = chunkSize - 0x1CC;
                    if (chunkSize > 0x1CC && channels >= 1 && channels <= 2 && pcmSize % (size_t) (channels * 2) == 0)
                    {
                        auto rate = (int) le32(d + chunkStart + 0x0C);
                        if (rate < 8000 || rate > 192000)
                            rate = 48000;
                        s.audio = pcm16(d + chunkStart + 0x1CC, (int) (pcmSize / (size_t) (channels * 2)), channels, rate, false, false, s.name);
                    }
                }
            }
        }
        samples.push_back(s);
    }

    // The key maps
    std::vector<std::array<int, 128>> keyMaps;
    if (sections.count("MSPa") != 0)
    {
        const auto& msp = sections["MSPa"];
        for (juce::uint32 i = 0; i < msp.count; ++i)
        {
            std::array<int, 128> map {};
            const auto rec = msp.dataStart + (size_t) i * msp.unit;
            if (rec + 16 + 128 * 8 > size)
                break;
            for (int key = 0; key < 128; ++key)
                map[(size_t) key] = le16(d + rec + 16 + key * 8);
            keyMaps.push_back(map);
        }
    }

    std::vector<Region> regions;
    auto addZone = [&](int sampleNumber, int keyLow, int keyHigh, double pan, int velLow, int velHigh, const juce::String& group)
    {
        if (sampleNumber < 1 || sampleNumber > (int) samples.size() || samples[(size_t) sampleNumber - 1].audio == nullptr)
            return;
        const auto& s = samples[(size_t) sampleNumber - 1];
        Region r;
        r.audio = s.audio;
        r.dataKey = "svz " + juce::String(sampleNumber);
        r.name = s.name;
        r.start = s.start;
        if (s.end > 0)
            r.end = s.end;
        r.zone.keyLow = keyLow;
        r.zone.keyHigh = keyHigh;
        r.zone.root = s.root;
        r.zone.volumeDb = levelToDb(s.level);
        r.zone.pan = pan;
        r.zone.velLow = velLow;
        r.zone.velHigh = velHigh;
        r.zone.group = group;
        r.loopFromFile = false;
        if (s.loopMode != 1 && s.end > s.loopStart)
        {
            r.loopStart = s.loopStart;
            r.loopEnd = s.end - 1;
        }
        regions.push_back(std::move(r));
    };
    auto addKeyMap = [&](const std::array<int, 128>& map, int keyLow, int keyHigh, double pan, int velLow, int velHigh, const juce::String& group)
    {
        int runStart = -1, runIndex = -1;
        for (int key = 0; key <= 128; ++key)
        {
            const int index = key < 128 && map[(size_t) key] != 0 ? map[(size_t) key] : -1;
            if (index != runIndex)
            {
                if (runIndex > 0)
                {
                    const int lo = juce::jmax(runStart, keyLow), hi = juce::jmin(key - 1, keyHigh);
                    if (lo <= hi)
                        addZone(runIndex, lo, hi, pan, velLow, velHigh, group);
                }
                runStart = key;
                runIndex = index;
            }
        }
    };

    // The first tone's partials (each a key map, mono or a stereo pair)
    if (sections.count("PATa") != 0 && sections["PATa"].count > 0 && ! keyMaps.empty())
    {
        const auto& pat = sections["PATa"];
        const auto r = pat.dataStart;
        juce::String toneName;
        for (size_t c = 0; c < 16 && d[r + c] != 0; ++c)
            toneName << (juce::juce_wchar) d[r + c];
        for (int p = 0; p < 4; ++p)
        {
            const auto osc = (size_t) p * 0x7C, kbd = r + 0x98 + (size_t) p * 0x0C;
            if (d[r + 0xDF + osc] == 0 || d[kbd] == 0)
                continue;
            const int waveLeft = le16(d + r + 0xE2 + osc), waveRight = le16(d + r + 0xE4 + osc);
            const int pan = (juce::int8) d[r + 0xCE + osc];
            int keyLow = d[kbd + 4], keyHigh = d[kbd + 5];
            if (keyLow > keyHigh || keyHigh > 127) { keyLow = 0; keyHigh = 127; }
            int velLow = d[r + 0xA0 + (size_t) p * 0x0C], velHigh = d[r + 0xA1 + (size_t) p * 0x0C];
            if (velLow < 1 || velHigh < velLow || velHigh > 127) { velLow = 1; velHigh = 127; }
            const bool pair = waveRight > 0 && waveRight != waveLeft;
            const auto group = "Partial " + juce::String(p + 1);
            if (waveLeft >= 1 && waveLeft <= (int) keyMaps.size())
                addKeyMap(keyMaps[(size_t) waveLeft - 1], keyLow, keyHigh, juce::jlimit(-1.0, 1.0, pair ? (pan - 64) / 64.0 : pan / 64.0), velLow, velHigh, group);
            if (pair && waveRight <= (int) keyMaps.size())
                addKeyMap(keyMaps[(size_t) waveRight - 1], keyLow, keyHigh, juce::jlimit(-1.0, 1.0, (pan + 64) / 64.0), velLow, velHigh, group);
        }
    }
    if (regions.empty() && ! keyMaps.empty())
        addKeyMap(keyMaps[0], 0, 127, 0.0, 1, 127, {});
    if (regions.empty())
        for (int i = 0; i < (int) samples.size(); ++i)
            addZone(i + 1, samples[(size_t) i].root, samples[(size_t) i].root, 0.0, 1, 127, {});
    if (regions.empty())
        return juce::Result::fail("The ZEN-Core file has no user samples.");
    return emitRegions(regions, sink, progress, "ZEN-Core");
}

} // namespace sampleworks::instruments
