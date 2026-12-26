/*
  ==============================================================================

    InstrumentReadersKontakt5.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Instruments and multis of Kontakt 4.2 and up, and Native Instruments'
    compressed samples (.ncw). From 4.2 an instrument is a tree of binary
    chunks; from 5 it is in a container, itself a tree of nested items, or in
    a monolith: a small file system with the container and its samples.
    Protected libraries encrypt it.

    A C++ port of the corresponding parts of ConvertWithMoss by Jürgen
    Moßgraber (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0),
    conveyed here under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentReadersKontakt.h"

namespace sampleworks::instruments
{

using namespace more;
using namespace kontakt;

namespace
{
    constexpr size_t kMaxUnpacked = 1024u * 1024u * 1024u;
    constexpr int kMaxDepth = 64;   // of nested items

    //==============================================================================
    // Compression

    /** FastLZ (levels 1 and 2); an empty block if the data is not. */
    juce::MemoryBlock unpackFastLz(const juce::uint8* in, size_t size, size_t sizeUnpacked)
    {
        if (size == 0 || sizeUnpacked == 0 || sizeUnpacked > kMaxUnpacked || (in[0] >> 5) > 1)
            return {};
        const bool levelTwo = (in[0] >> 5) == 1;
        juce::MemoryBlock block(sizeUnpacked);
        auto* out = static_cast<juce::uint8*>(block.getData());
        size_t ip = 0, op = 0;
        auto next = [&]() -> size_t { return ip < size ? in[ip++] : 0; };
        for (bool first = true; ip < size; first = false)
        {
            const size_t control = first ? next() & 31 : next();
            if (control < 32)
            {
                const size_t length = control + 1;
                if (length > size - ip || length > sizeUnpacked - op)
                    return {};
                std::memcpy(out + op, in + ip, length);
                ip += length;
                op += length;
                continue;
            }
            size_t length = (control >> 5) + 2, distance = ((control & 31) << 8) + 1;
            if (length == 9)
                for (size_t more = 255; more == 255 && ip < size;)
                {
                    more = next();
                    length += more;
                    if (! levelTwo)
                        break;
                }
            const size_t low = next();
            distance += low;
            if (levelTwo && low == 255 && (control & 31) == 31)
            {
                distance = next() << 8;
                distance += next() + 8192;
            }
            if (distance > op || length > sizeUnpacked - op)
                return {};
            for (; length > 0; --length, ++op)
                out[op] = out[op - distance];
        }
        block.setSize(op);
        return block;
    }

    /** `count` packed two's complement numbers of `bits`. */
    void unpackBits(Bytes in, int bits, int* values, int count)
    {
        juce::uint64 held = 0;
        int have = 0;
        for (int i = 0; i < count; ++i)
        {
            for (; have < bits; have += 8)
                held |= (juce::uint64) in.u8() << have;
            const auto shift = 32 - bits;
            values[i] = (int) ((juce::uint32) held << shift) >> shift;
            held >>= bits;
            have -= bits;
        }
    }

    //==============================================================================
    // The preset: a tree of chunks

    struct Chunk
    {
        enum Id { bank = 0x03, group = 0x04, program = 0x28, programContainer = 0x29, voiceGroups = 0x32,
                  groupList = 0x33, zoneList = 0x34, programList = 0x36, slotList = 0x37, startCriteria = 0x38,
                  loops = 0x39, fileList = 0x3D, fileListEx = 0x4B };

        int id = -1, version = -1;
        Bytes data { nullptr, 0 };
        std::vector<Chunk> children;
    };

    Chunk readChunk(Bytes& in, int depth);

    /** A chunk's version, its private data (not needed), its data and children. */
    void readStructure(Bytes& in, Chunk& chunk, int depth)
    {
        if (in.u8() == 0)
        {
            chunk.data = in.part(in.left());
            return;
        }
        chunk.version = in.u16();
        in.skip(in.u32());
        chunk.data = in.part(in.u32());
        auto children = in.part(in.u32());
        while (children.left() > 0 && children.ok && depth < kMaxDepth)
            chunk.children.push_back(readChunk(children, depth + 1));
    }

    /** An array of structures; their ids are read (zones: the group's index) or `id`. */
    void readArray(Bytes& in, Chunk& chunk, std::optional<int> id, int depth)
    {
        const auto count = in.u32();
        for (juce::uint32 i = 0; i < count && in.left() > 0; ++i)
        {
            Chunk item;
            item.id = id ? *id : in.s32();
            readStructure(in, item, depth + 1);
            chunk.children.push_back(std::move(item));
        }
    }

    Chunk readChunk(Bytes& in, int depth)
    {
        Chunk chunk;
        chunk.id = in.u16();
        auto content = in.part(in.u32());
        switch (chunk.id)
        {
            case Chunk::groupList:   readArray(content, chunk, Chunk::group, depth); break;
            case Chunk::zoneList:    readArray(content, chunk, {}, depth); break;
            case Chunk::programList: readArray(content, chunk, Chunk::program, depth); break;
            case Chunk::bank:
            case Chunk::program:
            case Chunk::programContainer: readStructure(content, chunk, depth); break;
            case Chunk::slotList:   // of a multi: which of the 64 slots are used, then their instruments
                content.skip(8);
                while (content.left() > 0 && content.ok && depth < kMaxDepth)
                    chunk.children.push_back(readChunk(content, depth + 1));
                break;
            default: chunk.data = content; break;
        }
        return chunk;
    }

    void findAll(const std::vector<Chunk>& chunks, int id, std::vector<const Chunk*>& found)
    {
        for (auto& c : chunks)
            if (c.id == id)
                found.push_back(&c);
            else
                findAll(c.children, id, found);
    }

    juce::String sizedText(Bytes& in) { return in.text16(in.u32()); }

    struct SamplePath { juce::String path; bool inLibrary = false; };

    /** Some paths, each in segments. */
    std::vector<SamplePath> readPaths(Bytes& in, bool versionThree)
    {
        std::vector<SamplePath> paths;
        auto count = in.s32();
        if (versionThree)
        {
            in.skip(8);
            --count;   // (the last is empty)
        }
        for (int i = 0; i < count && in.ok; ++i)
        {
            SamplePath p;
            const auto segments = in.u32();
            for (juce::uint32 s = 0; s < segments && in.ok; ++s)
                switch (in.u8())
                {
                    case 0:
                    case 1:   // a drive letter
                    {
                        in.seek(in.pos - 1);
                        const auto drive = in.u8() == 0 ? in.text(2).trim() : sizedText(in);
                        p.path << (drive.isEmpty() ? "/" : drive + ":/");
                        break;
                    }
                    case 2: p.path << sizedText(in) << "/"; break;
                    case 3: p.path << "../"; break;
                    case 4:
                    case 9: p.path << sizedText(in); break;
                    case 6: break;
                    case 8:   // a library's file (.nkx), which holds the sample
                        p.path << sizedText(in) << "/";
                        p.inLibrary = true;
                        break;
                    default: in.ok = false; break;
                }
            paths.push_back(std::move(p));
            if (versionThree && in.left() > 0)
                in.skip(4 + 4 + 20);
        }
        return paths;
    }

    /** The paths of all samples, which the zones number. */
    std::vector<SamplePath> readFileList(const Chunk& chunk)
    {
        auto in = chunk.data;
        const int version = chunk.id == Chunk::fileListEx ? in.u16() : 0;
        if (version == 3)
            return readPaths(in, true);
        readPaths(in, false);   // other files
        return readPaths(in, false);
    }

    /** What starts a group: a key switch, or its turn in a round robin. */
    void readStartCriteria(Bytes in, Group& g)
    {
        const int count = in.u8();
        for (int i = 0; i < count && in.left() >= 34; ++i)
        {
            auto c = in.part(34);
            c.skip(1);
            if (c.u16() != 0x70)
                return;
            const auto mode = c.u32();
            c.skip(4);
            const int keyMin = c.u16(), keyMax = c.u16();
            c.skip(6);
            const int turn = c.u16();
            if (mode == 1 && g.switchLow < 0 && keyMin <= 127)
            {
                g.switchLow = keyMin;
                g.switchHigh = juce::jlimit(keyMin, 127, keyMax);
            }
            else if ((mode == 3 || mode == 4) && g.roundRobin == 0 && turn < 1000)
                g.roundRobin = turn + 1;
        }
    }

    void readLoop(Bytes in, Region& r)
    {
        const int used = in.u16();   // of 8 loops
        for (int i = 0; i < 8; ++i)
        {
            if ((used & (1 << i)) == 0)
                continue;
            if (in.u16() != 0x60)
                return;
            const int mode = in.s32(), start = in.s32(), length = in.s32();
            in.skip(4);
            const bool alternating = in.u8() != 0;
            in.skip(4);
            const int crossfade = in.s32();
            in.skip(juce::jmin((size_t) 1, in.left()));
            if (! in.ok || (mode != 1 && mode != 2) || start < 0 || length < 2)
                continue;
            r.loopStart = start;
            r.loopEnd = start + length - 1;
            r.loopType = alternating ? 1 : 0;
            r.loopCrossfade = juce::jmax(0, crossfade);
            return;   // the first loop: a zone has one here
        }
    }

    bool readProgram(const Chunk& chunk, const std::vector<SamplePath>& paths, bool withName, Collector& collector)
    {
        auto in = chunk.data;
        const auto name = sizedText(in);
        in.skip(8);
        Program p;
        p.transpose = in.s8();
        p.volume = in.f32();
        p.pan = in.f32();
        p.tune = in.f32();
        in.skip(2);   // the velocities
        p.lowKey = in.u8();
        p.highKey = in.u8();
        p.switchKey = in.s16();
        in.skip(16);
        bool solo = in.u8() != 0;

        std::vector<const Chunk*> groups, zones;
        findAll(chunk.children, Chunk::group, groups);
        std::vector<bool> soloed;
        for (auto* c : groups)
        {
            if (c->version > 0x9C)
                return false;
            auto g = c->data;
            Group group;
            group.name = (withName ? name + " / " : juce::String()) + sizedText(g);
            group.volume = g.f32();
            group.pan = g.f32();
            group.tune = g.f32();
            group.keyTracking = g.u8() != 0;
            group.reverse = g.u8() != 0;
            const bool onRelease = g.u8() != 0;
            g.skip(1 + 4 + 2 + 4 + 4);
            const bool muted = g.u8() != 0;
            soloed.push_back(g.u8() != 0);
            group.plays = ! onRelease && ! muted;
            for (auto& child : c->children)
                if (child.id == Chunk::startCriteria)
                    readStartCriteria(child.data, group);
            if (onRelease)
                soloed.back() = false;
            p.groups[(int) p.groups.size()] = group;
        }
        // (without the program's solo switch, the groups' are left over)
        if (solo && std::find(soloed.begin(), soloed.end(), true) != soloed.end())
            for (auto& [index, g] : p.groups)
                g.plays = soloed[(size_t) index];
        Collector::applyKeySwitches(p);

        for (auto& list : chunk.children)
            if (list.id == Chunk::zoneList)
                for (auto& c : list.children)
                {
                    if (c.version > 0x9C)
                        return false;
                    Region r;
                    Zone z;
                    z.group = c.id;
                    if (Collector::playing(p, z) == nullptr)
                        continue;
                    auto d = c.data;
                    r.start = d.s32();
                    const int cut = d.s32();
                    d.skip(4);
                    z.velLow = d.u16();
                    z.velHigh = d.u16();
                    z.keyLow = d.u16();
                    z.keyHigh = d.u16();
                    d.skip(8);   // crossfades with the neighbours
                    z.root = d.u16();
                    z.volume = d.f32();
                    z.pan = d.f32();
                    z.tune = d.f32();
                    if (c.version >= 0x9A)
                        d.skip(6);
                    const int sample = d.s32();
                    if (! d.ok || sample < 0 || sample >= (int) paths.size())
                        continue;   // empty
                    const auto& path = paths[(size_t) sample];
                    if (path.inLibrary && collector.monolith.empty())
                    {
                        collector.inLibrary = true;
                        continue;
                    }
                    collector.setSample(r, path.path);
                    r.cutFromEnd = juce::jmax(0, cut);
                    r.loopFromFile = false;
                    for (auto& child : c.children)
                        if (child.id == Chunk::loops)
                            readLoop(child.data, r);
                    collector.add(p, z, std::move(r));
                }
        return true;
    }

    //==============================================================================
    // The container

    /** Reads a block that starts with its size (64 bits, itself included). */
    Bytes sizedBlock(Bytes& in)
    {
        const auto size = in.u64();
        return in.part(size >= 8 ? (size_t) (size - 8) : in.size + 1);
    }

    struct Container
    {
        juce::MemoryBlock preset;
        bool encrypted = false;
    };

    void readItem(Bytes in, Container& result, int depth);

    /** An item's data: each in the one before it. */
    void readItemData(Bytes in, Container& result, int depth)
    {
        in.skip(4);
        const auto type = in.u32();
        in.skip(4);
        if (type != 1 && in.ok && depth < kMaxDepth)
            readItemData(sizedBlock(in), result, depth + 1);
        if (! in.ok)
            return;
        if (type == 109 && result.preset.isEmpty())   // the preset
        {
            in.skip(12);
            const auto size = in.u32();
            in.skip(4);
            const auto data = in.part(size);
            result.preset = juce::MemoryBlock(data.data, data.size);
        }
        else if (type == 115)   // more items, compressed
        {
            in.skip(4);
            if (in.u8() == 0)
                return readItem(in, result, depth + 1);
            const auto sizeUnpacked = in.u32();
            const auto packed = in.part(in.u32());
            const auto data = unpackFastLz(packed.data, packed.size, sizeUnpacked);
            if (data.getSize() != sizeUnpacked || data.getSize() < 24 || std::memcmp(static_cast<const char*>(data.getData()) + 12, "hsin", 4) != 0)
                result.encrypted = true;
            else
                readItem(Bytes(data), result, depth + 1);
        }
    }

    void readItem(Bytes from, Container& result, int depth)
    {
        auto in = sizedBlock(from);
        in.skip(16 + 16);
        readItemData(sizedBlock(in), result, depth + 1);
        in.skip(4);
        const auto count = in.u32();
        for (juce::uint32 i = 0; i < count && in.ok && depth < kMaxDepth; ++i)
        {
            in.skip(12);
            const auto start = in.pos;
            const auto size = (size_t) juce::jmin(in.u64(), (juce::uint64) in.size);
            in.seek(start);
            readItem(in.part(size), result, depth + 1);
        }
    }

    juce::Result readContainer(Bytes in, Collector& collector)
    {
        Container container;
        readItem(in, container, 0);
        if (container.preset.isEmpty())
            return juce::Result::fail(container.encrypted ? kProtected : kDamaged);
        return readPreset(container.preset, collector);
    }

    /** A monolith: a header, a table of contents and the files in that order.
        Returns the instrument; the samples go to the collector. */
    juce::MemoryBlock readMonolith(juce::FileInputStream& stream, Collector& collector)
    {
        juce::MemoryBlock head;
        stream.setPosition(0);
        stream.readIntoMemoryBlock(head, 904);
        Bytes in(head);
        in.seek(272);
        const auto count = in.u64();
        in.skip(8);
        if (! in.ok || count > 1000000 || in.text(16) != "/\\ NI FC TOC /\\")
            return {};
        std::map<juce::uint64, std::pair<juce::String, juce::int64>> files;   // by number: the name and where it ends
        juce::MemoryBlock table;
        stream.readIntoMemoryBlock(table, (juce::pointer_sized_int) (count * 640));
        Bytes entries(table);
        for (juce::uint64 i = 0; i < count; ++i)
        {
            const auto number = entries.u64();
            entries.skip(16);
            const auto name = entries.text16(300);
            entries.skip(8);
            files[number] = { name, (juce::int64) entries.u64() };
        }
        const auto start = (juce::int64) (904 + count * 640 + 8 + 16 + 16 + 592);
        juce::int64 from = 0;
        juce::MemoryBlock instrument;
        for (auto& [number, f] : files)
        {
            const auto& [name, end] = f;
            if (! entries.ok || end < from || end > stream.getTotalLength() - start)
                return {};
            juce::MemoryBlock data;
            const bool isInstrument = name.endsWithIgnoreCase(".nki") || name.endsWithIgnoreCase(".nkm");
            if (isInstrument || name.endsWithIgnoreCase(".wav") || name.endsWithIgnoreCase(".ncw") || name.endsWithIgnoreCase(".aif") || name.endsWithIgnoreCase(".aiff"))
            {
                stream.setPosition(start + from);
                stream.readIntoMemoryBlock(data, (juce::pointer_sized_int) (end - from));
                if (! isInstrument)
                    collector.monolith[name.toLowerCase()] = std::make_shared<juce::MemoryBlock>(std::move(data));
                else if (instrument.isEmpty())
                    instrument = std::move(data);
            }
            from = end;
        }
        return instrument;
    }
}

juce::Result kontakt::readPreset(const juce::MemoryBlock& data, Collector& collector)
{
    std::vector<Chunk> chunks;
    for (Bytes in(data); in.left() > 0 && in.ok;)
        chunks.push_back(readChunk(in, 0));

    std::vector<SamplePath> paths;
    for (auto& c : chunks)
        if (c.id == Chunk::fileList || (c.id == Chunk::fileListEx && paths.empty()))
            paths = readFileList(c);
    std::vector<const Chunk*> programs;
    findAll(chunks, Chunk::program, programs);
    if (programs.empty())
        return juce::Result::fail(kDamaged);
    for (auto* program : programs)
        if (! readProgram(*program, paths, programs.size() > 1, collector))
            return juce::Result::fail("This file was saved by a later version of Kontakt than can be opened.");
    return juce::Result::ok();
}

juce::Result kontakt::readCompressedPreset(const juce::uint8* data, size_t size, size_t sizeUnpacked, Collector& collector)
{
    const auto preset = unpackFastLz(data, size, sizeUnpacked);
    return preset.isEmpty() ? juce::Result::fail(kDamaged) : readPreset(preset, collector);
}

juce::Result kontakt::readContainerFile(const juce::File& file, Collector& collector)
{
    juce::FileInputStream stream(file);
    char magic[8] = {};
    if (! stream.openedOk() || stream.read(magic, 8) != 8)
        return juce::Result::fail("Could not read " + file.getFileName() + ".");
    juce::MemoryBlock data;
    if (std::memcmp(magic, "/\\ NI FC", 8) == 0)
        data = readMonolith(stream, collector);
    else
    {
        stream.setPosition(0);
        stream.readIntoMemoryBlock(data);
    }
    if (data.isEmpty())
        return juce::Result::fail(kDamaged);
    return readContainer(Bytes(data), collector);
}

//==============================================================================
// NCW: blocks of 512 samples a channel, as differences or with fewer bits

bool isNcw(const void* data, size_t size)
{
    return size >= 120 && std::memcmp(data, "\x01\xA8\x9E\xD6", 4) == 0;
}

bool readNcw(const void* data, size_t size, ExtractedSample& sample)
{
    constexpr int blockLength = 512;
    if (! isNcw(data, size))
        return false;
    Bytes in(data, size);
    in.skip(8);
    const int channels = in.u16(), bits = in.u16();
    sample.sampleRate = in.u32();
    const auto length = (size_t) in.u32();
    const auto offsets = (size_t) in.u32(), blocks = (size_t) in.u32();
    // A block takes at least 16 bytes a channel
    if (channels < 1 || channels > 64 || bits < 8 || bits > 32 || bits % 8 != 0 || blocks > size || offsets > blocks
        || length / blockLength > size / 16 || sample.sampleRate <= 0.0)
        return false;
    sample.bitsPerSample = bits;
    sample.audio.setSize(channels, (int) length);
    const float scale = 1.0f / (float) (1u << (bits - 1));

    std::vector<int> values((size_t) channels * blockLength);
    for (size_t start = 0, index = 0; start < length; start += blockLength, ++index)
    {
        in.seek(offsets + index * 4);
        in.seek(blocks + in.u32());
        bool midSide = false, isFloat = false;
        for (int ch = 0; ch < channels; ++ch)
        {
            auto* v = values.data() + ch * blockLength;
            if (in.u32() != 0x3E9A0C16)
                return false;
            const int base = in.s32(), packing = in.s16(), flags = in.u16();
            in.skip(4);
            const int width = packing == 0 ? bits : std::abs(packing);   // 0: as they are
            if (flags > 3 || width > 32)
                return false;
            midSide = midSide || (flags & 1) != 0;
            isFloat = isFloat || (flags & 2) != 0;
            unpackBits(in.part((size_t) (blockLength * width / 8)), width, v, blockLength);
            if (packing > 0)
            {
                auto value = (juce::uint32) base;
                for (int i = 0; i < blockLength; ++i)
                    value += (juce::uint32) std::exchange(v[i], (int) value);
            }
        }
        if (! in.ok)
            return false;

        const int count = (int) juce::jmin((size_t) blockLength, length - start);
        for (int ch = 0; ch < channels; ++ch)
        {
            const auto* v = values.data() + ch * blockLength;
            auto* out = sample.audio.getWritePointer(ch, (int) start);
            for (int i = 0; i < count; ++i)
                if (isFloat)
                    std::memcpy(out + i, v + i, 4);
                else
                    out[i] = (float) v[i] * scale;
        }
        if (midSide && channels == 2)
        {
            auto* left = sample.audio.getWritePointer(0, (int) start);
            auto* right = sample.audio.getWritePointer(1, (int) start);
            for (int i = 0; i < count; ++i)
            {
                const float mid = left[i], side = right[i];
                left[i] = mid + side;
                right[i] = mid - side;
            }
        }
    }
    return true;
}

} // namespace sampleworks::instruments
