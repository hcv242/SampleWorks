/*
  ==============================================================================

    InstrumentReadersExs.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Instruments of Logic's EXS24 and Sampler (.exs): a list of blocks (zones,
    groups, samples, parameters), big-endian from PowerPC Macs. The samples
    are files of their own, usually in a folder far from the instrument's.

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
    struct ExsZone
    {
        bool pitch = true, reverse = false, loopOn = false;
        int root = 60, tuneCents = 0, volumeDb = 0, pan = 0;
        int keyLow = 0, keyHigh = 127, velLow = 0, velHigh = 127;
        int start = 0, end = 0, loopStart = 0, loopEnd = 0, loopCrossfadeMs = 0, loopDirection = 0;
        int group = -1, sample = -1;
    };

    struct ExsGroup
    {
        enum Selected { always, byNote, byRoundRobin, byControl, byBend, byChannel, byArticulation, byTempo };

        juce::String name;
        int volumeDb = 0, pan = 0;
        int velLow = 0, velHigh = 127, keyLow = 0, keyHigh = 127;
        bool plays = true;               // when a key is pressed
        int selected = always;
        int selectNote = 0, controlLow = 0, articulation = 0;
        int previousInCycle = -1;        // the round robin group played before this one
        int roundRobin = 0;
    };

    struct ExsSample
    {
        juce::String path, name;
        int sampleRate = 0;
    };

    ExsZone readZone(Bytes in)
    {
        ExsZone z;
        const int options = in.u8();
        z.pitch = (options & 2) == 0;
        z.reverse = (options & 4) != 0;
        z.root = in.u8();
        z.tuneCents = in.s8();
        z.pan = in.s8();
        z.volumeDb = in.s8();
        in.skip(1);
        z.keyLow = in.u8();
        z.keyHigh = in.u8();
        in.skip(1);
        const int velLow = in.u8(), velHigh = in.u8();
        if ((options & 8) != 0)
        {
            z.velLow = velLow;
            z.velHigh = velHigh;
        }
        in.skip(1);
        z.start = in.s32();
        z.end = in.s32();
        z.loopStart = in.s32();
        z.loopEnd = in.s32();
        z.loopCrossfadeMs = in.s32();
        in.skip(1);
        z.loopOn = (in.u8() & 1) != 0;
        z.loopDirection = in.u8();
        in.skip(45);
        z.tuneCents += in.s8() * 100;
        in.skip(7);
        z.group = in.s32();
        z.sample = in.s32();
        return z;
    }

    ExsGroup readGroup(Bytes in, const juce::String& name)
    {
        ExsGroup g;
        g.name = name;
        g.volumeDb = in.s8();
        g.pan = in.s8();
        in.skip(1);
        const bool muted = (in.u8() & 16) != 0;
        in.skip(1);
        g.velLow = in.u8();
        g.velHigh = in.u8();
        in.skip(66);
        const bool onRelease = in.u8() != 0;
        g.plays = ! muted && ! onRelease;
        in.skip(1);
        g.selectNote = in.u8();
        if (in.left() >= 16)
        {
            in.skip(4);
            g.previousInCycle = in.s32();
            g.selected = in.u8();
            in.skip(1);
            g.controlLow = in.u8();
            in.skip(1);
            g.keyLow = in.u8();
            g.keyHigh = in.u8();
            in.skip(1);
            g.articulation = in.u8();
        }
        // 0: not limited
        if (g.velHigh == 0) g.velHigh = 127;
        if (g.keyHigh == 0) g.keyHigh = 127;
        return g;
    }

    /** The tuning of the whole instrument in cents, from the parameter block:
        100 numbers of one byte, then their values. */
    int readTuning(Bytes in)
    {
        const auto count = (size_t) in.u32();
        if (count > in.left() / 3)
            return 0;
        auto ids = in.part(count);
        int cents = 0;
        for (size_t i = 0; i < count; ++i)
        {
            const int id = ids.u8(), value = in.s16();
            if (id == 0x2D || id == 0x0E)   // transpose, coarse tune
                cents += value * 100;
            else if (id == 0x0F)
                cents += value;
        }
        return cents;
    }

    /** Where Logic keeps samples: a Samples folder near that of the instruments
        and, on a Mac, its own. */
    std::vector<juce::File> sampleFolders(const juce::File& instrumentFolder)
    {
        std::vector<juce::File> folders;
        auto f = instrumentFolder;
        for (int i = 0; i < 4 && f.getParentDirectory() != f; ++i, f = f.getParentDirectory())
            for (auto* name : { "Samples", "EXS Factory Samples" })
                folders.push_back(f.getChildFile(name));
       #if JUCE_MAC
        folders.push_back(juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("Audio Music Apps/Samples"));
        folders.push_back(juce::File("/Library/Application Support/Logic/EXS Factory Samples"));
        folders.push_back(juce::File("/Library/Application Support/GarageBand/Instrument Library/Sampler/Sampler Files"));
       #endif
        return folders;
    }

    /** Of the groups that something switches between, leaves those on which are
        when the instrument is loaded: the first note's or articulation's, and
        those a controller plays at 0. */
    void switchGroups(std::vector<ExsGroup>& groups)
    {
        int note = -1, articulation = -1;
        for (auto& g : groups)
        {
            if (! g.plays)
                continue;
            if (g.selected == ExsGroup::byNote)
            {
                if (note < 0) note = g.selectNote;
                g.plays = g.selectNote == note;
            }
            else if (g.selected == ExsGroup::byArticulation)
            {
                if (articulation < 0) articulation = g.articulation;
                g.plays = g.articulation == articulation;
            }
            else if (g.selected == ExsGroup::byControl)
                g.plays = g.controlLow == 0;
        }
    }

    /** Numbers the groups of each round robin: a group names the one before it
        (or, if that is not in one, its place: -1, 0, 1...). */
    void numberRoundRobins(std::vector<ExsGroup>& groups)
    {
        auto previous = [&](const ExsGroup& g) -> ExsGroup*
        {
            const auto index = (size_t) g.previousInCycle;
            return g.previousInCycle >= 0 && index < groups.size() && groups[index].selected == ExsGroup::byRoundRobin ? &groups[index] : nullptr;
        };
        for (auto& g : groups)
            if (g.selected == ExsGroup::byRoundRobin)
            {
                g.roundRobin = 1;
                for (auto* p = previous(g); p != nullptr && p != &g && g.roundRobin < (int) groups.size(); p = previous(*p))
                    ++g.roundRobin;
                if (g.previousInCycle >= 0 && previous(g) == nullptr)
                    g.roundRobin = g.previousInCycle + 2;
            }
    }
}

juce::Result readExs(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    if (! file.loadFileAsData(content))
        return juce::Result::fail("Could not read " + file.getFileName() + ".");

    std::vector<ExsZone> zones;
    std::vector<ExsGroup> groups;
    std::vector<ExsSample> samples;
    int tuning = 0;

    // The blocks: byte order, version (1, 0), type, size, index, flags, a magic word, the name
    Bytes in(content);
    for (bool first = true; in.left() >= 84; first = false)
    {
        in.big = in.u8() == 0;
        const int version1 = in.u8(), version2 = in.u8(), type = in.u8();
        auto size = (size_t) in.u32();
        if ((type & 0x80) != 0)
            size &= 0x7FFF;   // (a variant of the big-endian files marks it so)
        in.skip(8);
        const auto magic = juce::String::fromUTF8(reinterpret_cast<const char*>(in.here()), 4);
        in.skip(4);
        const bool known = in.big ? magic == "SOBT" || magic == "SOBJ" : magic == "TBOS" || magic == "JBOS";
        if (! known || (version1 != 1 && version2 != 0))
            return juce::Result::fail(first ? "This is not a Logic EXS24 instrument." : "The EXS24 instrument is damaged.");
        const auto name = in.text(64);
        auto block = in.part(size);
        if (! in.ok)
            return juce::Result::fail("The EXS24 instrument is damaged.");

        switch (type & 0x0F)
        {
            case 1: zones.push_back(readZone(block)); break;
            case 2: groups.push_back(readGroup(block, name)); break;
            case 3:
            {
                ExsSample s;
                block.skip(8);
                s.sampleRate = block.s32();
                block.skip(12 + 4 + 4 + 4 + 4 + 40);
                s.path = block.text(256);
                s.name = block.left() > 0 ? block.text(juce::jmin((size_t) 256, block.left())) : juce::String();
                if (s.name.isEmpty())
                    s.name = name;
                samples.push_back(s);
                break;
            }
            case 4: tuning = readTuning(block); break;
            default: break;
        }
    }
    if (samples.empty() && ! zones.empty())
        return juce::Result::fail("The EXS24 instrument names no samples.");

    // Zones without samples are empty; if all are, they go by their order
    if (std::none_of(zones.begin(), zones.end(), [](auto& z) { return z.sample >= 0; }))
        for (size_t i = 0; i < zones.size(); ++i)
            zones[i].sample = (int) i;

    switchGroups(groups);
    numberRoundRobins(groups);

    const auto folder = file.getParentDirectory();
    SampleFinder finder(folder, sampleFolders(folder));
    std::vector<Region> regions;
    for (auto& zone : zones)
    {
        if (zone.sample < 0 || zone.sample >= (int) samples.size())
            continue;
        const ExsGroup none;
        const auto& g = zone.group >= 0 && zone.group < (int) groups.size() ? groups[(size_t) zone.group] : none;
        if (! g.plays)
            continue;

        Region r;
        auto& z = r.zone;
        z.keyLow = juce::jmax(zone.keyLow, g.keyLow);
        z.keyHigh = juce::jmin(zone.keyHigh, g.keyHigh);
        z.velLow = juce::jmax(zone.velLow, g.velLow);
        z.velHigh = juce::jmin(zone.velHigh, g.velHigh);
        if (z.keyLow > z.keyHigh || z.velLow > z.velHigh)
            continue;
        z.root = juce::jlimit(0, 127, zone.root);
        z.tuneCents = tuning + (zone.pitch ? zone.tuneCents : 0);
        z.volumeDb = juce::jmax(-96, zone.volumeDb + g.volumeDb);
        z.pan = (zone.pan + g.pan) / 50.0;
        z.group = g.name;
        z.roundRobin = g.roundRobin;

        const auto& sample = samples[(size_t) zone.sample];
        r.file = finder.find(sample.path.isEmpty() ? sample.name : sample.path.trimCharactersAtEnd("/") + "/" + sample.name);
        r.start = zone.start;
        r.end = zone.end > zone.start ? zone.end : -1;
        r.reverse = zone.reverse;
        r.loopFromFile = false;
        if (zone.loopOn && zone.loopEnd > zone.loopStart)
        {
            r.loopStart = zone.loopStart;
            r.loopEnd = zone.loopEnd - 1;
            r.loopType = zone.loopDirection == 0 ? 0 : zone.loopDirection == 1 ? 2 : 1;
            r.loopCrossfade = juce::jmax(0, juce::roundToInt(zone.loopCrossfadeMs / 1000.0 * sample.sampleRate));
        }
        if (zone.pitch)
            regions.push_back(std::move(r));
        else
            addUntracked(regions, r);
    }
    return emitRegions(regions, sink, progress, "EXS24");
}

} // namespace sampleworks::instruments
