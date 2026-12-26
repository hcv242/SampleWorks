/*
  ==============================================================================

    InstrumentReadersDisks.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Banks and disks of samplers of the 1980s and 1990s, each with many
    programs: Kurzweil K2000, K2500 and K2600 files, and images of the disks
    of the Roland S-770, S-750 and S-760 and of the Ensoniq EPS, EPS-16 Plus
    and ASR-10. Of a disk only the samples of the programs read are loaded.

    A C++ port of the corresponding parts of ConvertWithMoss by Jürgen
    Moßgraber (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0),
    conveyed here under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentReadersMore.h"
#include <set>
#include <utility>

namespace sampleworks::instruments
{

using namespace more;

namespace
{
    double toDb(double gain) { return gain > 0.0 ? juce::Decibels::gainToDecibels(gain, -96.0) : -96.0; }

    void operator<< (juce::MemoryBlock& to, const juce::MemoryBlock& from) { to.append(from.getData(), from.getSize()); }

    /** A program of a bank: its name, and what lists its regions. */
    struct Source
    {
        juce::String name;
        std::function<void(std::vector<Region>&)> read;
    };

    /** Those without samples can't be chosen: so all are listed, but for a disk
        from which that would read much too much (`readsAudio`). */
    juce::Result emitPrograms(const std::vector<Source>& programs, bool readsAudio, ProgramChoice* choice, const SampleSink& sink,
                              const ProgressCallback& progress, const juce::String& formatName, const juce::String& ifEmpty)
    {
        juce::StringArray names;
        if (readsAudio && choice != nullptr && ! programs.empty())
        {
            for (auto& p : programs)
                names.add(p.name);
            std::vector<Region> regions;
            programs[(size_t) chosenPrograms(choice, names).getStart()].read(regions);
            return emitRegions(regions, sink, progress, formatName);
        }

        std::vector<std::vector<Region>> found;
        for (auto& p : programs)
        {
            std::vector<Region> regions;
            p.read(regions);
            if (regions.empty())
                continue;
            names.add(p.name);
            found.push_back(std::move(regions));
        }
        if (found.empty())
            return juce::Result::fail(ifEmpty);
        const auto wanted = chosenPrograms(choice, names);
        std::vector<Region> all;
        for (int i = wanted.getStart(); i < wanted.getEnd(); ++i)
            for (auto& r : found[(size_t) i])
            {
                if (wanted.getLength() > 1)
                    r.zone.group = names[i];
                all.push_back(std::move(r));
            }
        return emitRegions(all, sink, progress, formatName);
    }

    /** A file read in parts, which its samples keep open. */
    class Image
    {
    public:
        explicit Image(const juce::File& file) : in(file) {}
        bool opened() const { return in.openedOk(); }
        juce::int64 size() { return in.getTotalLength(); }

        /** `n` bytes from `pos`: fewer at the end. */
        juce::MemoryBlock read(juce::int64 pos, juce::int64 n)
        {
            juce::MemoryBlock block;
            n = juce::jmin(n, size() - pos);
            if (pos >= 0 && n > 0 && in.setPosition(pos))
                in.readIntoMemoryBlock(block, (juce::pointer_sized_int) n);
            return block;
        }

    private:
        juce::FileInputStream in;
    };

    //==============================================================================
    // Kurzweil

    struct KurzweilHeader
    {
        int root = 60;
        bool looped = false, inFile = false;
        double volumeDb = 0.0;
        juce::int64 start = 0, loopStart = 0, end = 0;   // samples in the file's data; end inclusive
        double sampleRate = 44100.0;
        juce::int64 frames() const { return end - start + 1; }
    };

    struct KurzweilSample
    {
        juce::String name;
        bool stereo = false;                     // the headers are pairs: left, right
        std::vector<KurzweilHeader> headers;
    };

    struct KurzweilKeymap
    {
        struct Entry
        {
            int tuneCents = 0, sample = 0, header = 0;   // header from 1; 0: silent
            bool operator== (const Entry& o) const { return tuneCents == o.tuneCents && sample == o.sample && header == o.header; }
        };
        static constexpr int kLevels = 8;        // of velocity, ppp to fff

        juce::String name;
        int basePitch = 0, centsPerEntry = 100;
        std::vector<std::vector<Entry>> tables;
        int tableOfLevel[kLevels] = {};
        int keyOf(int entry) const { return 12 + juce::roundToInt((basePitch + entry * (double) centsPerEntry) / 100.0); }
    };

    struct KurzweilLayer
    {
        int keymap = 0, transpose = 0;
        int keyLow = 0, keyHigh = 127, velLow = 1, velHigh = 127;
    };

    struct KurzweilBank
    {
        juce::MemoryBlock content;
        juce::int64 dataStart = 0;
        std::map<int, KurzweilSample> samples;
        std::map<int, KurzweilKeymap> keymaps;
        std::vector<std::pair<juce::String, std::vector<KurzweilLayer>>> programs;
    };

    KurzweilSample readKurzweilSample(Bytes in)
    {
        KurzweilSample s;
        in.skip(2);
        const int count = in.s16() + 1;
        in.skip(2);
        s.stereo = (in.u8() & 1) != 0;
        in.skip(5);
        for (int i = 0; i < count && in.left() >= 32; ++i)
        {
            KurzweilHeader h;
            h.root = in.u8();
            const int flags = in.u8();
            h.looped = (flags & 0x80) == 0;
            h.inFile = (flags & 0x40) != 0;      // (else in the instrument's ROM)
            h.volumeDb = in.s8() / 2.0;
            in.skip(5);
            h.start = in.s32();
            in.skip(4);
            h.loopStart = in.s32();
            h.end = in.s32();
            in.skip(4);
            const int nanoseconds = in.s32();
            if (nanoseconds > 0)
                h.sampleRate = 1.0e9 / nanoseconds;
            for (double usual : { 8000.0, 11025.0, 16000.0, 22050.0, 24000.0, 32000.0, 44100.0, 48000.0, 96000.0 })
                if (std::abs(h.sampleRate - usual) <= 2.5)
                    h.sampleRate = usual;
            s.headers.push_back(h);
        }
        return s;
    }

    KurzweilKeymap readKurzweilKeymap(Bytes in)
    {
        enum { tuning16 = 0x10, tuning8 = 8, volume = 4, sampleId = 2, subSample = 1 };
        KurzweilKeymap k;
        const int sample = in.s16(), method = in.s16();
        k.basePitch = in.s16();
        k.centsPerEntry = in.s16();
        if (k.centsPerEntry <= 0)
            k.centsPerEntry = 100;
        const int entries = in.s16() + 1;
        in.skip(2);
        // Where the table of each level is, from the field itself
        int offsets[KurzweilKeymap::kLevels], last = 0;
        for (int i = 0; i < KurzweilKeymap::kLevels; ++i)
        {
            offsets[i] = in.s16() - (KurzweilKeymap::kLevels - i) * 2;
            last = juce::jmax(last, offsets[i]);
        }
        const int entrySize = ((method & tuning16) != 0 ? 2 : (method & tuning8) != 0 ? 1 : 0) + ((method & volume) != 0 ? 1 : 0)
                              + ((method & sampleId) != 0 ? 2 : 0) + ((method & subSample) != 0 ? 1 : 0);
        if (entries <= 0 || entrySize == 0)
            return k;
        const int tableSize = entries * entrySize;
        for (int t = 0; t <= last / tableSize && in.left() >= (size_t) tableSize; ++t)
        {
            std::vector<KurzweilKeymap::Entry> table((size_t) entries);
            for (auto& e : table)
            {
                if ((method & tuning16) != 0)
                    e.tuneCents = in.s16();
                else if ((method & tuning8) != 0)
                    e.tuneCents = in.s8();
                if ((method & volume) != 0)
                    in.skip(1);                  // (its unit is unknown)
                e.sample = (method & sampleId) != 0 ? in.s16() : sample;
                e.header = (method & subSample) != 0 ? in.u8() : 1;
            }
            k.tables.push_back(std::move(table));
        }
        for (int i = 0; i < KurzweilKeymap::kLevels; ++i)
            k.tableOfLevel[i] = offsets[i] >= 0 ? offsets[i] / tableSize : -1;
        return k;
    }

    std::vector<KurzweilLayer> readKurzweilLayers(Bytes in)
    {
        // Segments: a tag, and data whose length it implies
        const auto lengthOf = [](int tag) -> size_t
        {
            if (tag == 8 || tag == 9) return 15;     // program, layer
            if (tag == 15) return 7;                 // effects
            switch (tag & 0xF8)
            {
                case 16: case 104: return 7;         // ASRs and LFOs; KDFX
                case 24: return 3;                   // functions
                case 32: case 80: return 15;         // envelopes; DSP pages
                case 64: case 120: return 31;        // calibration; KB3
                default: return 0;
            }
        };
        std::vector<KurzweilLayer> layers;
        while (in.left() > 0)
        {
            const int tag = in.u8();
            if (tag == 0)
                break;
            const auto s = in.part(lengthOf(tag));
            if (! in.ok)
                break;
            if (tag == 9)
            {
                KurzweilLayer l;
                l.keyLow = s.data[3] & 0x7F;
                l.keyHigh = s.data[4] & 0x7F;
                l.velLow = juce::jmax(1, ((s.data[5] >> 3) & 7) * 16);
                l.velHigh = (7 - (s.data[5] & 7)) * 16 + 15;
                layers.push_back(l);
            }
            else if (tag == 64 && ! layers.empty())
            {
                auto& l = layers.back();
                l.transpose = (juce::int8) s.data[1];
                l.keymap = (s.data[7] << 8) | s.data[8];
                if (l.keymap == 0)
                    l.keymap = (s.data[11] << 8) | s.data[12];
            }
        }
        return layers;
    }

    bool readKurzweilBank(KurzweilBank& bank)
    {
        Bytes in(bank.content, true);
        if (in.text(4) != "PRAM")
            return false;
        bank.dataStart = in.u32();
        in.seek(32);
        while (in.left() >= 4)
        {
            const int size = -in.s32() - 4;   // stored negative; the last is 0
            if (size < 6)
                break;
            auto object = in.part((size_t) size);
            if (! in.ok)
                return false;
            const int hash = object.u16();
            object.skip(2);
            const auto dataStart = (size_t) object.u16() + 4;
            if (dataStart < 6)
                continue;
            const auto name = object.text(juce::jmin(dataStart - 6, object.left())).trim();
            object.seek(dataStart);
            const auto data = object.part(object.left());
            const bool isLong = (hash & 0x8000) != 0;   // (types from 32 have ids of 10 bits)
            const int type = isLong ? hash >> 10 : hash >> 8, id = isLong ? hash & 1023 : hash & 255;
            if (type == 36)
                bank.programs.push_back({ name, readKurzweilLayers(data) });
            else if (type == 37)
            {
                bank.keymaps[id] = readKurzweilKeymap(data);
                bank.keymaps[id].name = name;
            }
            else if (type == 38)
            {
                bank.samples[id] = readKurzweilSample(data);
                bank.samples[id].name = name;
            }
        }
        return true;
    }

    /** The header a keymap's entry plays (of a pair the left one), if its
        samples are in the file. */
    const KurzweilHeader* headerOf(const KurzweilBank& bank, const KurzweilSample& s, int& index)
    {
        if (s.stereo)
            index &= ~1;
        const auto usable = [&](int i)
        {
            if (i < 0 || i >= (int) s.headers.size())
                return false;
            const auto& h = s.headers[(size_t) i];
            return h.inFile && h.start >= 0 && h.end > h.start && bank.dataStart + 2 * (h.end + 1) <= (juce::int64) bank.content.getSize();
        };
        return usable(index) && (! s.stereo || usable(index + 1)) ? &s.headers[(size_t) index] : nullptr;
    }

    Region kurzweilRegion(const std::shared_ptr<KurzweilBank>& bank, int id, int index, const KurzweilHeader& h)
    {
        const auto& s = bank->samples.at(id);
        Region r;
        r.name = s.name;
        if (s.headers.size() > (s.stereo ? 2u : 1u))
            r.name << " " << juce::MidiMessage::getMidiNoteName(h.root, true, true, 3);
        r.dataKey = juce::String(id) + "/" + juce::String(index);
        r.load = [bank, &s, index](ExtractedSample& out)
        {
            const auto channel = [&](int i)
            {
                const auto& header = s.headers[(size_t) i];
                return pcm16(static_cast<const juce::uint8*>(bank->content.getData()) + bank->dataStart + 2 * header.start,
                             (size_t) header.frames(), 1, true);
            };
            out.sampleRate = s.headers[(size_t) index].sampleRate;
            out.audio = channel(index);
            if (s.stereo)
            {
                const auto right = channel(index + 1);
                const int frames = juce::jmin(out.audio.getNumSamples(), right.getNumSamples());
                out.audio.setSize(2, frames, true);
                out.audio.copyFrom(1, 0, right, 0, 0, frames);
            }
            return true;
        };
        r.loopFromFile = false;
        if (h.looped && h.loopStart < h.end)
        {
            r.loopStart = (int) juce::jmax((juce::int64) 0, h.loopStart - h.start);
            r.loopEnd = (int) h.frames() - 1;
        }
        r.zone.root = juce::jlimit(0, 127, h.root);
        r.zone.volumeDb = h.volumeDb;
        return r;
    }

    void addKurzweilLayer(const std::shared_ptr<KurzweilBank>& bank, const KurzweilLayer& layer, std::vector<Region>& regions)
    {
        const auto found = bank->keymaps.find(layer.keymap);
        if (found == bank->keymaps.end())
            return;
        const auto& keymap = found->second;
        const auto firstRegion = regions.size();
        for (int level = 0, next; level < KurzweilKeymap::kLevels; level = next)
        {
            const int number = keymap.tableOfLevel[level];
            for (next = level + 1; next < KurzweilKeymap::kLevels && keymap.tableOfLevel[next] == number; ++next) {}
            const int velLow = juce::jmax(1, level * 16, layer.velLow), velHigh = juce::jmin(next * 16 - 1, layer.velHigh);
            if (number < 0 || number >= (int) keymap.tables.size() || velLow > velHigh)
                continue;

            // Neighbouring keys which play the same are a zone
            const auto& table = keymap.tables[(size_t) number];
            for (size_t i = 0, end; i < table.size(); i = end)
            {
                for (end = i + 1; end < table.size() && table[end] == table[i]; ++end) {}
                const auto& e = table[i];
                const auto sample = bank->samples.find(e.sample);
                if (e.header == 0 || sample == bank->samples.end())
                    continue;
                int index = e.header - 1;
                const auto* h = headerOf(*bank, sample->second, index);
                const int keyLow = juce::jmax(0, keymap.keyOf((int) i), layer.keyLow);
                const int keyHigh = juce::jmin(127, keymap.keyOf((int) end - 1), layer.keyHigh);
                if (h == nullptr || keyLow > keyHigh)
                    continue;
                auto r = kurzweilRegion(bank, e.sample, index, *h);
                auto& z = r.zone;
                z.keyLow = keyLow;
                z.keyHigh = keyHigh;
                z.velLow = velLow;
                z.velHigh = velHigh;
                z.tuneCents = e.tuneCents + layer.transpose * 100;
                z.group = keymap.name;

                // The same as a lower level's: it goes on
                const auto below = std::find_if(regions.begin() + (std::ptrdiff_t) firstRegion, regions.end(), [&](const Region& b)
                {
                    return b.dataKey == r.dataKey && b.zone.velHigh + 1 == velLow && b.zone.keyLow == keyLow
                           && b.zone.keyHigh == keyHigh && b.zone.tuneCents == z.tuneCents;
                });
                if (below != regions.end())
                    below->zone.velHigh = velHigh;
                else
                    regions.push_back(std::move(r));
            }
        }
    }

    /** A sample no keymap plays: its recordings spread by their roots. */
    void addKurzweilSample(const std::shared_ptr<KurzweilBank>& bank, int id, std::vector<Region>& regions)
    {
        const auto& s = bank->samples.at(id);
        std::vector<Region> found;
        for (int i = 0; i < (int) s.headers.size(); i += s.stereo ? 2 : 1)
            if (const auto* h = headerOf(*bank, s, i))
                found.push_back(kurzweilRegion(bank, id, i, *h));
        std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.zone.root < b.zone.root; });
        for (size_t i = 0; i < found.size(); ++i)
        {
            auto& z = found[i].zone;
            z.keyLow = i == 0 ? 0 : juce::jmin(z.root, (found[i - 1].zone.root + z.root) / 2 + 1);
            z.keyHigh = i + 1 == found.size() ? 127 : juce::jmax(z.root, (z.root + found[i + 1].zone.root) / 2);
            z.group = s.name;
        }
        std::move(found.begin(), found.end(), std::back_inserter(regions));
    }

    //==============================================================================
    // Roland S-7xx

    constexpr juce::int64 kRolandFloppySize = 1474560;
    constexpr int kRolandBlock = 0x2400;

    /** Where a disk has what: floppies hold less, more tightly. */
    struct RolandLayout
    {
        juce::int64 patches, partials, samples, audio;
        int numPatches, numPartials, numSamples, patchSize;
    };

    struct RolandDisk
    {
        explicit RolandDisk(const juce::File& file) : image(file) {}
        Image image;
        RolandLayout layout {};
        bool isFloppy = false;
        juce::MemoryBlock fat, patchNames, sampleNames;        // (not on floppies)
        juce::MemoryBlock patches, partials, samples;
        std::vector<std::unique_ptr<Image>> moreFloppies;      // of a set

        Bytes partial(int i) const { return at(partials, i * 128, 128); }
        Bytes sample(int i) const { return at(samples, i * 48 + (isFloppy ? i / 10 * 32 : 0), 48); }   // (10 to a sector)

        static Bytes at(const juce::MemoryBlock& block, int pos, int size)
        {
            Bytes in(block);
            in.seek((size_t) pos);
            return in.part((size_t) size);
        }

        /** The samples of number `i`. */
        juce::MemoryBlock audioOf(int i)
        {
            juce::MemoryBlock audio;
            if (isFloppy)
            {
                auto in = sample(i);
                in.skip(40);
                const int top = in.u16(), length = in.u16();
                // Each disk of a set counts as 256 blocks
                for (int b = top; b < top + length; ++b)
                {
                    auto& disk = b < 256 || b / 256 > (int) moreFloppies.size() ? image : *moreFloppies[(size_t) (b / 256 - 1)];
                    audio << disk.read(layout.audio + (juce::int64) (b % 256) * kRolandBlock, kRolandBlock);
                }
                return audio;
            }
            auto entry = at(sampleNames, i * 32, 32);
            entry.skip(28);
            int block = entry.u16();
            const int count = entry.u16();
            for (int n = 0; n < count && block >= 2 && block <= 0xFFF5; ++n)
            {
                audio << image.read(layout.audio + (juce::int64) (block - 2) * kRolandBlock, kRolandBlock);
                block = at(fat, block * 2, 2).u16();
            }
            return audio;
        }
    };

    /** The other floppies of the set `file` is the first of: images beside it. */
    void findRolandFloppies(RolandDisk& disk, const juce::File& file, int count, const juce::MemoryBlock& diskName)
    {
        for (int i = 1; i <= count; ++i)
            for (const auto& entry : juce::RangedDirectoryIterator(file.getParentDirectory(), false, "*", juce::File::findFiles))
            {
                if (entry.getFileSize() < 0x1F800 || entry.getFileSize() > kRolandFloppySize || entry.getFile() == file)
                    continue;
                auto other = std::make_unique<Image>(entry.getFile());
                const auto head = other->read(0, 0x200);
                if (head.getSize() == 0x200 && std::memcmp(static_cast<const char*>(head.getData()) + 4, "S770", 4) == 0
                    && (juce::uint8) head[0x100] == i && (juce::uint8) head[0x101] == count
                    && std::memcmp(static_cast<const char*>(head.getData()) + 0x180, diskName.getData(), 16) == 0)
                {
                    disk.moreFloppies.push_back(std::move(other));
                    break;
                }
            }
    }

    /** The parts of a patch or partial which add up: tuning, level and panning. */
    struct RolandMix
    {
        double cents = 0.0, gain = 1.0, pan = 0.0;
    };

    void addRolandPartial(const std::shared_ptr<RolandDisk>& disk, int number, int keyLow, int keyHigh, RolandMix mix, std::vector<Region>& regions)
    {
        if (number < 0 || number >= disk->layout.numPartials)
            return;
        auto in = disk->partial(number);
        in.seek(29);
        mix.gain *= in.u8() / 127.0;
        mix.gain *= in.u8() / 127.0;
        in.seek(44);
        mix.pan += in.s8() / 32.0;
        mix.cents += in.s8() * 100;
        mix.cents += in.s8();
        for (int slot = 0; slot < 4; ++slot)
        {
            in.seek((size_t) (16 + slot * 16));
            const int index = in.s16(), keyFollow = in.s8(), level = in.u8(), pan = in.s8();
            const double cents = mix.cents + in.s8() * 100;
            const int fine = in.s8(), velLow = in.u8();
            in.skip(1);
            const int velHigh = in.u8();
            if (! in.ok || index < 0 || index >= disk->layout.numSamples || velLow > velHigh || velHigh == 0)
                continue;

            auto s = disk->sample(index);
            Region r;
            r.name = s.text(16).trim();
            const auto point = [&s] { return (int) (s.u32() >> 8); };   // (the rest is a fraction)
            r.start = point();
            const int loopStart = point(), loopEnd = point();
            s.skip(4);
            const int releaseEnd = point();
            const int mode = s.u8();
            s.skip(7);
            const int rate = s.u8() & 0x0F, root = s.u8();
            if (! s.ok || juce::jmax(loopEnd, releaseEnd) <= r.start)
                continue;
            enum { forward, forwardAndRelease, once, forwardThenOnce, alternating, reverseOnce, reverse };
            r.end = (juce::int64) juce::jmax(loopEnd, releaseEnd) + 1;
            r.reverse = mode == reverseOnce || mode == reverse;
            r.loopFromFile = false;
            if (mode != once && mode != reverseOnce)
            {
                r.loopStart = loopStart;
                r.loopEnd = loopEnd;
                r.loopType = mode == alternating ? 1 : 0;
            }
            r.dataKey = juce::String(index);
            r.load = [disk, index, rate](ExtractedSample& out)
            {
                static constexpr double rates[] = { 48000, 44100, 24000, 22050, 30000, 15000 };   // (the last two: older models')
                out.sampleRate = rates[rate % 6];
                const auto audio = disk->audioOf(index);
                out.audio = pcm16(static_cast<const juce::uint8*>(audio.getData()), audio.getSize() / 2, 1, false);
                return true;
            };

            auto& z = r.zone;
            z.keyLow = keyLow;
            z.keyHigh = keyHigh;
            z.velLow = velLow;
            z.velHigh = velHigh;
            z.root = juce::jlimit(0, 127, root);
            z.tuneCents = juce::roundToInt(cents + fine);
            z.volumeDb = toDb(mix.gain * level / 127.0);
            z.pan = mix.pan + (pan <= 32 ? pan / 32.0 : 0.0);           // (above: random, or by the key)
            z.group = "Layer " + juce::String(slot + 1);
            if (keyFollow == 0)
                addUntracked(regions, r);
            else
                regions.push_back(std::move(r));
        }
    }

    void addRolandPatch(const std::shared_ptr<RolandDisk>& disk, int number, std::vector<Region>& regions)
    {
        constexpr int kFirstKey = 21, kKeys = 88;
        auto in = RolandDisk::at(disk->patches, number * disk->layout.patchSize, disk->layout.patchSize);
        in.seek(17);
        RolandMix mix;
        mix.gain = in.u8() / 127.0;
        mix.pan = in.s8() / 32.0;
        mix.gain *= in.u8() / 127.0;
        in.seek(24);
        const int octaves = in.s8();
        mix.cents = (octaves * 12 + in.s8()) * 100;
        mix.cents += in.s8();

        int partials[kKeys];
        in.seek(disk->isFloppy ? 32 : 0x100);
        for (auto& p : partials)
        {
            p = disk->isFloppy ? in.u8() : in.u16();
            if (p == (disk->isFloppy ? 0xFF : 0xFFFF))
                p = -1;
        }
        for (int k = 0, end; k < kKeys; k = end)
        {
            for (end = k + 1; end < kKeys && partials[end] == partials[k]; ++end) {}
            const int low = kFirstKey + k - octaves * 12, high = kFirstKey + end - 1 - octaves * 12;
            if (high >= 0 && low <= 127)
                addRolandPartial(disk, partials[k], juce::jmax(0, low), juce::jmin(127, high), mix, regions);
        }
    }

    //==============================================================================
    // Ensoniq EPS / ASR

    /** The blocks of a disk image, some of which may have been left out. */
    class EnsoniqDisk
    {
    public:
        static constexpr int kBlock = 512;

        EnsoniqDisk(const juce::File& file) : image(file) {}

        juce::String open()
        {
            const auto head = image.read(0, kBlock * 5);
            const auto* d = static_cast<const juce::uint8*>(head.getData());
            const auto has = [&](size_t pos, std::initializer_list<int> bytes)
            {
                for (int b : bytes)
                    if (pos >= head.getSize() || d[pos++] != b)
                        return false;
                return true;
            };
            if (has(0, { 'T', 'D', 'D', 'F', 'I', 1 }))
            {
                // .gkh: tags of 10 bytes, one of which says where the image is
                Bytes in(head);
                in.skip(6);
                for (int count = in.u16(); count > 0 && in.left() >= 10; --count)
                {
                    const int type = in.u8();
                    in.skip(5);
                    const auto offset = in.u32();
                    if (type == 0x0B)
                        start = offset;
                }
            }
            else if (has(0, { 13, 10 }) && has(47, { 13, 10, 26 }))
            {
                // .efe: one file
                Bytes in(head, true);
                in.skip(2);
                const auto text = in.text(45);
                in.seek(0x34);
                const int blocks = in.u16();
                if (! text.substring(28).trim().startsWith("Instr"))
                    return "This Ensoniq file holds no instrument.";
                start = kBlock;
                files.push_back({ text.substring(16, 28).trim(), 0, blocks, blocks });
                return {};
            }
            else if (has(0, { 13, 10 }) && has(78, { 13, 10 }))
            {
                // .ede and .eda: a map of the blocks left out, being empty
                const bool isEde = has(157, { 13, 10, 26 });
                if (! isEde && ! has(93, { 13, 10, 26 }))
                    return "This is not an Ensoniq disk.";
                const size_t map = isEde ? 160 : 96, size = isEde ? 200 : 400;
                if (d[509] != 0)
                    return "Compressed Ensoniq disk images can't be read.";
                start = kBlock;
                skipped.assign(size * 8 + 1, 0);
                for (size_t i = 0; i < size * 8; ++i)
                    skipped[i + 1] = skipped[i] + ((d[map + i / 8] >> (7 - i % 8)) & 1);
            }
            const auto id = read(1, 1);
            if (id.getSize() < (size_t) kBlock || id[38] != 'I' || id[39] != 'D')
                return "This is not an Ensoniq disk.";
            readFolder(read(3, 2), 0);
            return {};
        }

        struct File
        {
            juce::String name;
            int first = 0, blocks = 0, together = 0;
        };
        std::vector<File> files;   // the instruments

        juce::MemoryBlock read(const File& f)
        {
            auto data = read(f.first, juce::jmin(f.blocks, f.together));
            for (int block = f.first + f.together - 1, n = f.together; n < f.blocks; ++n)
            {
                block = nextOf(block);
                if (block < 5)     // 1: the end, 2: bad
                    break;
                data << read(block, 1);
            }
            return data;
        }

    private:
        juce::MemoryBlock read(int block, int count)
        {
            if (skipped.empty())
                return image.read(start + (juce::int64) block * kBlock, (juce::int64) count * kBlock);
            juce::MemoryBlock data;
            for (int b = block; b < block + count; ++b)
            {
                const auto i = (size_t) juce::jlimit(0, (int) skipped.size() - 1, b);
                if (i + 1 < skipped.size() && skipped[i + 1] != skipped[i])
                    data << juce::MemoryBlock((size_t) kBlock, true);
                else
                    data << image.read(start + (juce::int64) (b - skipped[i]) * kBlock, kBlock);
            }
            return data;
        }

        int nextOf(int block)
        {
            constexpr int kPerBlock = 170;   // of the table of the blocks that follow each
            const int part = block / kPerBlock;
            auto it = table.find(part);
            if (it == table.end())
                it = table.emplace(part, read(5 + part, 1)).first;
            Bytes in(it->second);
            in.skip((size_t) (block % kPerBlock) * 3);
            const int high = in.u8(), middle = in.u8();
            return (high << 16) | (middle << 8) | in.u8();
        }

        void readFolder(const juce::MemoryBlock& data, int depth)
        {
            enum { unused = 0, folder = 2, instrument = 3 };
            Bytes entries(data, true);
            while (entries.left() >= 26)
            {
                auto in = entries.part(26);
                in.skip(1);
                const int type = in.u8();
                File f;
                f.name = in.text(12).trim();
                f.blocks = in.u16();
                f.together = in.u16();
                f.first = in.s32();
                if (f.first <= 4)
                    continue;
                if (type == instrument)
                    files.push_back(f);
                else if (type == folder && depth < 8 && files.size() < 10000)
                    readFolder(read(f), depth + 1);
            }
        }

        Image image;
        juce::int64 start = 0;
        std::vector<int> skipped;    // how many of the blocks before each were left out
        std::map<int, juce::MemoryBlock> table;
    };

    /** Of an instrument's file, big-endian 16-bit words: bytes are the upper
        half of one, and longer numbers are spread over several. */
    struct EnsoniqInstrument
    {
        juce::MemoryBlock data;
        bool isWhole = false;   // (or just its header)
        juce::String name;

        int byte(int pos) const { return pos >= 0 && pos < (int) data.getSize() ? (juce::uint8) data[pos] : 0; }
        int signedByte(int pos) const { return (juce::int8) byte(pos); }
        juce::String text(int pos) const
        {
            juce::String s;
            for (int i = 0; i < 12; ++i)
                if (const int c = byte(pos + i * 2); c >= 32 && c < 127)
                    s << (juce::juce_wchar) c;
            return s.trim();
        }
        int blockSize(int pos) const
        {
            const int low = ((byte(pos) << 8) | byte(pos + 1)) >> 4, high = ((byte(pos + 2) << 8) | byte(pos + 3)) >> 4;
            return (high << 12) | low;
        }
        int offset(int pos) const
        {
            const int last = byte(pos + 3);
            return ((last >> 4) << 20) | (byte(pos) << 12) | (byte(pos + 2) << 4) | (last & 15);
        }
        int samplePosition(int pos) const
        {
            return (int) ((((juce::uint32) byte(pos) << 24) | (juce::uint32) (byte(pos + 2) << 16) | (juce::uint32) (byte(pos + 4) << 8)
                           | (juce::uint32) byte(pos + 6)) >> 9);
        }

        int layer(int number) const { return offset(100 + number * 4); }
        int wave(int number) const { return number > 0 && number < 128 ? offset(132 + number * 4) : 0; }
        bool isEps() const { return byte(60) == 0 && byte(61) == 0; }
    };

    /** Of the layers of `mask`, those which play when a key is pressed. */
    void addEnsoniqLayers(const std::shared_ptr<EnsoniqInstrument>& in, int mask, const juce::String& key, std::vector<Region>& regions)
    {
        constexpr int kFirstKey = 21, kKeys = 88, kWaveHeader = 0x120;
        mask &= in->byte(52);
        for (int l = 0; l < 8; ++l)
        {
            const int layer = in->layer(l);
            if (((mask >> l) & 1) == 0 || layer == 0)
                continue;
            const auto waveOf = [&](int k) { return in->byte(layer + 48 + k * 2); };
            for (int k = 0, end; k < kKeys; k = end)
            {
                for (end = k + 1; end < kKeys && waveOf(end) == waveOf(k); ++end) {}
                const int number = waveOf(k), wave = in->wave(number);
                if (wave == 0)
                    continue;
                // A copy has its own settings, but plays the other's recording
                const int copied = in->byte(wave + 34);
                const int source = copied != 0 ? in->wave(copied) : wave;
                const int size = source != 0 ? in->blockSize(source) - kWaveHeader : 0;

                Region r;
                auto& z = r.zone;
                z.keyLow = juce::jmax(kFirstKey + k, in->byte(wave + 274), in->byte(62));
                z.keyHigh = juce::jmin(kFirstKey + end - 1, in->byte(wave + 276), in->byte(64));
                if (size < 4 || z.keyLow > z.keyHigh)
                    continue;
                z.velLow = in->byte(layer + 40);
                z.velHigh = in->byte(layer + 42);
                z.root = juce::jmin(127, in->byte(wave + 170));
                z.tuneCents = in->signedByte(66) * 100 + juce::roundToInt(in->signedByte(wave + 182) * 100 / 128.0);
                z.volumeDb = toDb(juce::jmin(127, in->byte(wave + 208)) / 127.0);
                if (in->byte(layer + 39) != 0)                          // stereo: two layers
                    z.pan = l % 2 == 0 ? -1.0 : 1.0;
                else if (in->isEps())
                    z.pan = juce::isPositiveAndBelow(in->byte(wave + 220) - 1, 8) ? (in->byte(wave + 220) - 1) / 3.5 - 1.0 : 0.0;
                else
                    z.pan = in->signedByte(wave + 221) / 127.0;
                z.group = in->text(layer + 10);
                if (z.group.isEmpty())
                    z.group = "Layer " + juce::String(l + 1);

                enum { forward, backward, loop, alternating, loopAndRelease };
                const int mode = in->byte(wave + 238);
                r.start = in->samplePosition(wave + 240);
                r.end = (juce::int64) in->samplePosition(wave + 248) + 1;
                r.reverse = mode == backward;
                r.loopFromFile = false;
                if (mode >= loop)
                {
                    r.loopStart = in->samplePosition(wave + 256);
                    r.loopEnd = in->samplePosition(wave + 264);
                    r.loopType = mode == alternating ? 1 : 0;
                }
                r.name = in->text(wave + 10);
                if (r.name.isEmpty() || r.name == "UNNAMED WS")
                    r.name = in->name;
                r.name << " " << juce::MidiMessage::getMidiNoteName(z.root, true, true, 3);
                r.dataKey = key + "/" + juce::String(source);
                const int rate = in->byte(source + 272);
                r.load = [in, source, size, rate](ExtractedSample& out)
                {
                    const auto from = source + kWaveHeader;
                    const auto bytes = juce::jmin(size, (int) in->data.getSize() - from);
                    if (bytes < 4)
                        return false;
                    out.sampleRate = rate == 0 ? 48000.0 : rate == 1 ? 44100.0 : 625000.0 / rate;
                    out.audio = pcm16(static_cast<const juce::uint8*>(in->data.getData()) + from, (size_t) bytes / 2, 1, true);
                    return true;
                };
                regions.push_back(std::move(r));
            }
        }
    }
}

juce::Result readKurzweil(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice)
{
    auto bank = std::make_shared<KurzweilBank>();
    if (! file.loadFileAsData(bank->content))
        return juce::Result::fail("Could not read " + file.getFileName() + ".");
    if (! readKurzweilBank(*bank))
        return juce::Result::fail("This is not a Kurzweil K2000, K2500 or K2600 file.");

    // The programs; then what none of them plays: keymaps, and samples
    std::vector<Source> programs;
    std::set<int> keymaps, samples;
    for (auto& [name, layers] : bank->programs)
    {
        for (auto& l : layers)
            keymaps.insert(l.keymap);
        programs.push_back({ name, [&bank, &layers = layers](auto& regions)
        {
            for (auto& l : layers)
                addKurzweilLayer(bank, l, regions);
        } });
    }
    for (auto& [id, keymap] : bank->keymaps)
    {
        for (auto& table : keymap.tables)
            for (auto& e : table)
                samples.insert(e.sample);
        if (keymaps.count(id) == 0)
            programs.push_back({ keymap.name, [&bank, id = id](auto& regions)
            {
                KurzweilLayer whole;
                whole.keymap = id;
                addKurzweilLayer(bank, whole, regions);
            } });
    }
    for (auto& [id, sample] : bank->samples)
        if (samples.count(id) == 0)
            programs.push_back({ sample.name, [&bank, id = id](auto& regions) { addKurzweilSample(bank, id, regions); } });
    return emitPrograms(programs, false, choice, sink, progress, "Kurzweil",
                        "The Kurzweil file holds no samples: its programs play those of the instrument's ROM or of other files.");
}

bool isRolandS700Disk(const juce::File& file)
{
    juce::FileInputStream in(file);
    char head[8] = {};
    return in.openedOk() && in.read(head, 8) == 8 && head[0] == 0 && std::memcmp(head + 4, "S770", 4) == 0;
}

juce::Result readRolandS700(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice)
{
    auto disk = std::make_shared<RolandDisk>(file);
    if (! disk->image.opened())
        return juce::Result::fail("Could not read " + file.getFileName() + ".");
    const auto head = disk->image.read(0, 0x200);
    if (head.getSize() < 0x200 || std::memcmp(static_cast<const char*>(head.getData()) + 4, "S770", 4) != 0)
        return juce::Result::fail("This is not a disk of a Roland S-770, S-750 or S-760.");

    auto& d = *disk;
    d.isFloppy = d.image.size() <= kRolandFloppySize;
    if (d.isFloppy)
    {
        Bytes in(head);
        in.seek(0x100);
        const int number = in.u8(), others = in.u8();
        if (number != 0)
            return juce::Result::fail("This is disk " + juce::String(number + 1) + " of a set: open the first one, with the others in the same folder.");
        in.seek(0x10A);
        const int patches = juce::jmin(128, in.u16()), partials = juce::jmin(256, in.u16()), samples = juce::jmin(512, in.u16());
        d.layout = { 0x8E00, 0x10E00, 0x18E00, 0x1F800, patches, partials, samples, 0x100 };
        findRolandFloppies(d, file, others, juce::MemoryBlock(static_cast<const char*>(head.getData()) + 0x180, 16));
        if ((int) d.moreFloppies.size() < others)
            return juce::Result::fail("Disks of the set are missing: it has " + juce::String(others + 1) + ", which must be in the same folder.");
    }
    else
    {
        d.layout = { 0x155800, 0x1D5800, 0x255800, 0x2B5800, 1024, 4096, 8192, 0x200 };
        d.fat = d.image.read(0x80800, 0x20000);
        d.patchNames = d.image.read(0xA5800, 1024 * 32);
        d.sampleNames = d.image.read(0xCD800, 8192 * 32);
    }
    d.patches = d.image.read(d.layout.patches, (juce::int64) d.layout.numPatches * d.layout.patchSize);
    d.partials = d.image.read(d.layout.partials, d.layout.numPartials * 128);
    d.samples = d.image.read(d.layout.samples, d.layout.audio - d.layout.samples);

    std::vector<Source> programs;
    for (int i = 0; i < d.layout.numPatches; ++i)
    {
        const int first = d.isFloppy ? 1 : RolandDisk::at(d.patchNames, i * 32, 1).u8();
        const auto name = RolandDisk::at(d.patches, i * d.layout.patchSize, 16).text(16).trim();
        if (first != 0 && first != 0xFE && first != 0xFF && name.isNotEmpty())   // (free, deleted)
            programs.push_back({ name, [&disk, i](auto& regions) { addRolandPatch(disk, i, regions); } });
    }
    return emitPrograms(programs, false, choice, sink, progress, "Roland S-7xx", "The Roland disk holds no patches with samples.");
}

bool isEnsoniqDisk(const juce::File& file)
{
    juce::FileInputStream in(file);
    char id[2] = {}, folder[2] = {};
    return in.openedOk() && in.setPosition(550) && in.read(id, 2) == 2 && in.setPosition(2558) && in.read(folder, 2) == 2
           && id[0] == 'I' && id[1] == 'D' && folder[0] == 'D' && folder[1] == 'R';
}

juce::Result readEnsoniq(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice)
{
    EnsoniqDisk disk(file);
    if (const auto error = disk.open(); error.isNotEmpty())
        return juce::Result::fail(error);

    // Each instrument has four patches: which of its layers play
    std::vector<Source> programs;
    for (auto& f : disk.files)
    {
        auto in = std::make_shared<EnsoniqInstrument>();
        in->data = disk.read({ f.name, f.first, juce::jmin(2, f.blocks), f.together });   // (its header)
        in->name = in->text(10);
        if (in->name.isEmpty())
            in->name = f.name;
        int layers = 0;
        for (int l = 0; l < 8; ++l)
            layers |= in->layer(l) != 0 ? 1 << l : 0;
        std::vector<int> masks;
        for (int p = 0; p < 4; ++p)
            if (const int mask = in->byte(44 + p * 2) & layers & in->byte(52); mask != 0 && std::find(masks.begin(), masks.end(), mask) == masks.end())
                masks.push_back(mask);
        for (size_t p = 0; p < masks.size(); ++p)
            programs.push_back({ masks.size() > 1 ? in->name + " P" + juce::String((int) p + 1) : in->name,
                                 [&disk, &f, in, mask = masks[p]](auto& regions)
                                 {
                                     if (! std::exchange(in->isWhole, true))
                                         in->data = disk.read(f);
                                     addEnsoniqLayers(in, mask, juce::String(f.first), regions);
                                 } });
    }
    return emitPrograms(programs, true, choice, sink, progress, "Ensoniq", "The Ensoniq disk holds no instruments with samples.");
}

} // namespace sampleworks::instruments
