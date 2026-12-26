/*
  ==============================================================================

    InstrumentReadersMpc.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Akai MPC programs. The current MPCs save keygroup and drum programs as XML,
    or (from version 3 of their software) as JSON, which their tracks (.xty)
    and projects (.xpj) hold as well. The older .pgm files are binary: those
    of the MPC500, 1000 and 2500, and those of the MPC2000, 2000XL and 3000,
    whose sounds are .snd files. The samples are files beside the program.

    A C++ port of the corresponding parts of ConvertWithMoss by Jürgen
    Moßgraber (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0),
    conveyed here under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentReadersMore.h"
#include <limits>

namespace sampleworks::instruments
{

using namespace more;

namespace
{
    constexpr int kPads = 64;            // of the older MPCs
    constexpr int kDefaultFirstNote = 36;

    double toDb(double gain) { return gain > 0.0 ? juce::Decibels::gainToDecibels(gain, -96.0) : -96.0; }

    /** What both forms of the current MPCs' programs say of a layer. */
    struct MpcLayer
    {
        juce::String sample;                // its file, without folder
        int root = 0;                       // MIDI note + 1; 0: the file's
        bool tracked = true, reverse = false;
        double semitones = 0.0, volumeDb = 0.0, pan = 0.0;
        int velLow = 0, velHigh = 127;
        int start = 0, end = 0;             // 0: to the end
        bool loop = false;
        int loopStart = 0, loopEnd = 0, loopCrossfade = 0;
    };

    /** ...and of a keygroup or pad. */
    struct MpcKeygroup
    {
        enum ZonePlay { cycle, byVelocity, random };
        enum Trigger { oneShot, onRelease, whileHeld };

        juce::String name;
        int keyLow = 0, keyHigh = 127;
        double semitones = 0.0;
        int zonePlay = byVelocity;
        int trigger = whileHeld;
        std::vector<MpcLayer> layers;
    };

    /** `.WAV` samples are named without it. */
    juce::String withWav(const juce::String& name)
    {
        return name.isEmpty() || juce::File::createFileWithoutCheckingPath("/" + name).hasFileExtension("wav;aif;aiff;snd;flac;mp3")
                   ? name : name + ".WAV";
    }

    void addKeygroup(const MpcKeygroup& keygroup, SampleFinder& finder, const juce::String& folder, std::vector<Region>& regions)
    {
        if (keygroup.trigger == MpcKeygroup::onRelease || keygroup.keyLow > keygroup.keyHigh)
            return;
        const bool inTurn = keygroup.zonePlay != MpcKeygroup::byVelocity && keygroup.layers.size() > 1;
        int turn = 0;
        for (auto& l : keygroup.layers)
        {
            Region r;
            r.file = finder.find(folder + l.sample);
            r.start = l.start;
            r.end = l.end > l.start ? l.end : -1;
            r.reverse = l.reverse;
            r.loopFromFile = false;
            if (l.loop && keygroup.trigger != MpcKeygroup::oneShot)
            {
                r.loopStart = l.loopStart;
                r.loopEnd = (l.loopEnd > 0 ? l.loopEnd : std::numeric_limits<int>::max()) - 1;
                r.loopCrossfade = l.loopCrossfade;
            }

            auto& z = r.zone;
            z.keyLow = keygroup.keyLow;
            z.keyHigh = keygroup.keyHigh;
            z.velLow = l.velLow;
            z.velHigh = l.velHigh;
            z.root = l.root - 1;
            z.tuneCents = juce::roundToInt((keygroup.semitones + l.semitones) * 100.0);
            z.volumeDb = l.volumeDb;
            z.pan = l.pan;
            z.group = keygroup.name;
            z.roundRobin = inTurn ? ++turn : 0;
            if (l.tracked)
                regions.push_back(std::move(r));
            else
                addUntracked(regions, r);
        }
    }

    //==============================================================================
    // XML

    juce::String text(const juce::XmlElement& e, const char* child, const char* fallback = "")
    {
        const auto* c = e.getChildByName(child);
        return c != nullptr ? c->getAllSubText().trim() : juce::String(fallback);
    }
    int number(const juce::XmlElement& e, const char* child, int fallback = 0)
    {
        const auto t = text(e, child);
        return t.isEmpty() ? fallback : t.getIntValue();
    }
    double decimal(const juce::XmlElement& e, const char* child, double fallback = 0.0)
    {
        const auto t = text(e, child);
        return t.isEmpty() ? fallback : t.getDoubleValue();
    }
    bool isTrue(const juce::XmlElement& e, const char* child, bool fallback)
    {
        const auto t = text(e, child);
        return t.isEmpty() ? fallback : t.equalsIgnoreCase("true");
    }

    /** The volume of an XML layer, 0 to 1: -12 to +6 dB above 0.353. */
    double volumeOfXml(double v)
    {
        constexpr double low = 0.353;
        return v >= low ? (v - low) * 18.0 / (1.0 - low) - 12.0 : juce::jmax(-96.0, toDb(v / low) - 12.0);
    }

    std::optional<MpcLayer> readXmlLayer(const juce::XmlElement& e, bool ignoresNote, bool isDrum)
    {
        MpcLayer l;
        l.sample = text(e, "SampleName");
        if (l.sample.isEmpty())
            l.sample = juce::File::createFileWithoutCheckingPath("/" + text(e, "SampleFile").replaceCharacter('\\', '/')).getFileName();
        if (l.sample.isEmpty() || ! isTrue(e, "Active", true))
            return {};
        l.sample = withWav(l.sample);

        l.volumeDb = volumeOfXml(decimal(e, "Volume", 0.784333));
        l.pan = decimal(e, "Pan", 0.5) * 2.0 - 1.0;
        l.semitones = e.getChildByName("Pitch") != nullptr ? decimal(e, "Pitch")
                                                           : decimal(e, "TuneCoarse") + decimal(e, "TuneFine") / 100.0;
        l.root = number(e, "RootNote");
        l.tracked = ! isDrum && ! ignoresNote && isTrue(e, "KeyTrack", true);
        l.velLow = number(e, "VelStart");
        l.velHigh = number(e, "VelEnd", 127);

        l.start = number(e, "SliceStart");
        l.end = number(e, "SliceEnd");
        const int loop = number(e, "SliceLoop");   // 0 none, 1 forward, 3 reversed
        l.loop = loop > 0;
        l.loopStart = number(e, "SliceLoopStart");
        l.loopEnd = l.end;
        l.loopCrossfade = number(e, "SliceLoopCrossFadeLength");
        l.reverse = loop == 3 || number(e, "Direction") == 1;
        return l;
    }

    std::vector<MpcKeygroup> readXml(const juce::XmlElement& root, juce::String& error)
    {
        const auto* program = root.getChildByName("Program");
        const auto type = program != nullptr ? program->getStringAttribute("type") : juce::String();
        const bool isDrum = type == "Drum";
        if (! isDrum && type != "Keygroup")
        {
            error = type.isEmpty() ? "This is not an Akai MPC program." : "This MPC program plays no samples (it is of type " + type + ").";
            return {};
        }

        std::map<int, int> notes;   // of the pads
        if (const auto* map = program->getChildByName("PadNoteMap"))
            for (const auto* pad : map->getChildWithTagNameIterator("PadNote"))
                notes[pad->getIntAttribute("number")] = number(*pad, "Note", -1);

        const int count = isDrum ? 128 : number(*program, "KeygroupNumKeygroups", 128);
        std::vector<MpcKeygroup> keygroups;
        const auto* instruments = program->getChildByName("Instruments");
        if (instruments == nullptr)
            return {};
        for (const auto* e : instruments->getChildWithTagNameIterator("Instrument"))
        {
            const int index = e->getIntAttribute("number", 1);
            const auto* layers = e->getChildByName("Layers");
            if (index > count || layers == nullptr)
                continue;
            MpcKeygroup k;
            k.name = (isDrum ? "Pad " : "Keygroup ") + juce::String(index);
            k.keyLow = number(*e, "LowNote");
            k.keyHigh = number(*e, "HighNote", 127);
            if (isDrum)
            {
                const auto note = notes.find(index);
                k.keyLow = k.keyHigh = note != notes.end() ? note->second : kDefaultFirstNote + index - 1;
                if (k.keyLow < 0 || k.keyLow > 127)
                    continue;
            }
            k.semitones = decimal(*e, "TuneCoarse") + decimal(*e, "TuneFine") / 100.0;
            k.zonePlay = number(*e, "ZonePlay", MpcKeygroup::byVelocity);
            k.trigger = e->getChildByName("TriggerMode") != nullptr ? number(*e, "TriggerMode")
                        : isTrue(*e, "OneShot", false) ? MpcKeygroup::oneShot : MpcKeygroup::whileHeld;
            for (const auto* layer : layers->getChildWithTagNameIterator("Layer"))
                if (auto l = readXmlLayer(*layer, isTrue(*e, "IgnoreBaseNote", false), isDrum))
                    k.layers.push_back(*l);
            keygroups.push_back(std::move(k));
        }
        return keygroups;
    }

    //==============================================================================
    // JSON

    /** The numbers of a list, which is either an array or an object of
        value0, value1... */
    juce::Array<juce::var> listOf(const juce::var& v)
    {
        if (const auto* a = v.getArray())
            return *a;
        juce::Array<juce::var> list;
        if (const auto* o = v.getDynamicObject())
        {
            for (int i = 0; o->hasProperty("value" + juce::String(i)); ++i)
                list.add(o->getProperty("value" + juce::String(i)));
            if (list.isEmpty())
                for (auto& p : o->getProperties())
                    list.add(p.value);
        }
        return list;
    }

    std::optional<MpcLayer> readJsonLayer(const juce::var& e, const std::map<juce::String, juce::var>& samples, bool ignoresNote, bool isDrum)
    {
        const auto file = e.getProperty("sampleFile", {}).toString().replaceCharacter('\\', '/');
        MpcLayer l;
        l.sample = file.isNotEmpty() ? file.fromLastOccurrenceOf("/", false, false) : e.getProperty("sampleName", {}).toString();
        if (l.sample.isEmpty() || ! (bool) e.getProperty("active", true))
            return {};
        l.sample = withWav(l.sample);

        l.root = e.getProperty("rootNote", 0);
        l.semitones = (double) e.getProperty("coarseTune", 0) + (double) e.getProperty("fineTune", 0) / 100.0;
        if (const auto s = samples.find(e.getProperty("sampleName", {}).toString()); s != samples.end())
        {
            const auto metadata = s->second.getProperty("metadata", {});
            if (l.root == 0)
                l.root = metadata.getProperty("rootNote", 0);
            l.semitones += (double) metadata.getProperty("tune", 0);
        }
        l.volumeDb = toDb(e.getProperty("volume", {}).getProperty("gainCoefficient", 1.0));
        l.pan = (double) e.getProperty("pan", 0.5) * 2.0 - 1.0;
        l.tracked = ! isDrum && ! ignoresNote && (bool) e.getProperty("keyTrackEnable", true);
        l.velLow = e.getProperty("velocityStart", 0);
        l.velHigh = e.getProperty("velocityEnd", 127);

        const auto slice = e.getProperty("sliceInfo", {});
        l.start = slice.getProperty("Start", e.getProperty("sampleStart", 0));
        l.end = slice.getProperty("End", e.getProperty("sampleEnd", 0));
        l.reverse = (int) e.getProperty("direction", 0) > 0;
        const bool own = e.getProperty("layerLoopModeOverridesSliceLoopMode", false);
        const int loop = own ? e.getProperty("loopMode", 0) : slice.getProperty("LoopMode", 0);
        l.loop = loop > 0;
        l.reverse = l.reverse || loop == 3;
        l.loopStart = own ? e.getProperty("loopStart", 0) : slice.getProperty("LoopStart", 0);
        l.loopEnd = own ? (int) e.getProperty("loopEnd", 0) : 0;
        if (l.loopEnd <= l.loopStart)
            l.loopEnd = l.end;
        l.loopCrossfade = own ? e.getProperty("loopCrossfadeLength", 0) : slice.getProperty("LoopCrossfadeLength", 0);
        return l;
    }

    std::vector<MpcKeygroup> readJsonProgram(const juce::var& program, const std::map<juce::String, juce::var>& samples)
    {
        const int type = program.getProperty("type", -1);
        const bool isDrum = type == 0;
        if (! isDrum && type != 1)
            return {};
        const auto keygroup = program.getProperty("keygroup", {});
        const double transpose = (double) program.getProperty("transpose", 0) + (isDrum ? 0.0 : (double) keygroup.getProperty("transpose", 0));
        const int count = isDrum ? 128 : (int) keygroup.getProperty("numKeygroups", 128);
        const auto notes = program.getProperty("padNoteMap", {}).getProperty("noteForPad", {});

        std::vector<MpcKeygroup> keygroups;
        const auto instruments = listOf(program.getProperty("drum", {}).getProperty("instruments", {}));
        for (int i = 0; i < juce::jmin(count, instruments.size()); ++i)
        {
            const auto& e = instruments.getReference(i);
            MpcKeygroup k;
            k.name = (isDrum ? "Pad " : "Keygroup ") + juce::String(i + 1);
            k.keyLow = e.getProperty("lowNote", 0);
            k.keyHigh = e.getProperty("highNote", 127);
            if (isDrum)
                k.keyLow = k.keyHigh = notes.isArray() ? (int) notes[i]
                                                       : (int) notes.getProperty(juce::Identifier("value" + juce::String(i)), kDefaultFirstNote + i);
            if (k.keyLow < 0 || k.keyLow > 127)
                continue;
            k.semitones = transpose + (double) e.getProperty("coarseTune", 0) + (double) e.getProperty("fineTune", 0) / 100.0;
            k.zonePlay = e.getProperty("zonePlayTime", MpcKeygroup::byVelocity);
            k.trigger = e.getProperty("triggerMode", (bool) e.getProperty("oneShot", false) ? MpcKeygroup::oneShot : MpcKeygroup::whileHeld);
            for (auto& layer : listOf(e.getProperty("layersv", {})))
                if (auto l = readJsonLayer(layer, samples, e.getProperty("ignoreBaseNote", false), isDrum))
                    k.layers.push_back(*l);
            keygroups.push_back(std::move(k));
        }
        return keygroups;
    }

    struct MpcProgram
    {
        juce::String name;
        std::vector<MpcKeygroup> keygroups;
    };

    /** The programs of a JSON file: five lines (what the file is), then the data. */
    std::vector<MpcProgram> readJson(const juce::String& content, juce::String& folder, juce::String& error)
    {
        auto body = content;
        juce::String kind;
        for (int line = 0; line < 5; ++line)
        {
            const auto text = body.upToFirstOccurrenceOf("\n", false, false).trim();
            if (line == 0 && text != "ACVS")
            {
                error = "This is not an Akai MPC program.";
                return {};
            }
            if (line == 2)
                kind = text;
            body = body.fromFirstOccurrenceOf("\n", false, false);
        }
        const auto data = juce::JSON::parse(body).getProperty("data", {});
        if (! data.isObject())
        {
            error = "The Akai MPC program is damaged.";
            return {};
        }

        juce::Array<juce::var> programs;
        if (kind == "SerialisableProjectData")
        {
            folder = "ProjectData";
            for (auto& track : listOf(data.getProperty("tracks", {})))
                programs.add(track.getProperty("program", {}));
        }
        else
        {
            const bool isTrack = kind == "SerialisableTrackData";
            folder = isTrack ? "TrackData" : "ProgramData";
            programs.add(isTrack ? data.getProperty("program", {}) : data);
        }

        std::map<juce::String, juce::var> samples;
        for (auto& s : listOf(data.getProperty("samples", {})))
            samples[s.getProperty("name", {}).toString()] = s;

        std::vector<MpcProgram> found;
        for (auto& p : programs)
        {
            auto keygroups = readJsonProgram(p, samples);
            if (std::any_of(keygroups.begin(), keygroups.end(), [](auto& k) { return ! k.layers.empty(); }))
                found.push_back({ p.getProperty("name", {}).toString(), std::move(keygroups) });
        }
        return found;
    }

    //==============================================================================
    // MPC500, 1000, 2500

    juce::Result readPgm1000(Bytes in, const juce::File& folder, std::vector<Region>& regions)
    {
        constexpr size_t kPadSize = 0xA4, kNotes = 0x2918;
        SampleFinder finder(folder);
        for (int p = 0; p < kPads; ++p)
        {
            const size_t pad = 0x18 + (size_t) p * kPadSize;
            in.seek(pad + 0x8F);
            const int level = in.u8(), pan = in.u8();
            in.seek(kNotes + (size_t) p);
            const int note = in.u8();
            if (! in.ok)
                return juce::Result::fail("The Akai MPC program is damaged.");
            if (note > 127)
                continue;
            for (int s = 0; s < 4; ++s)
            {
                in.seek(pad + (size_t) s * 24);
                const auto name = in.text(16).trim();
                in.skip(1);
                const int sampleLevel = in.u8();
                Region r;
                auto& z = r.zone;
                z.velLow = in.u8();
                z.velHigh = in.u8();
                z.tuneCents = in.s16();
                if (name.isEmpty() || z.velLow > z.velHigh)
                    continue;
                r.file = finder.find(withWav(name));
                r.loopFromFile = in.u8() == 1;   // (else played once)
                z.keyLow = z.keyHigh = z.root = note;
                z.volumeDb = toDb((level + sampleLevel) / 200.0);
                z.pan = (pan - 50) / 50.0;
                z.group = "Pad " + juce::String::charToString((juce::juce_wchar) ('A' + p / 16)) + juce::String(p % 16 + 1).paddedLeft('0', 2);
                regions.push_back(std::move(r));
            }
        }
        return juce::Result::ok();
    }

    //==============================================================================
    // MPC2000, 2000XL, 3000

    struct Snd
    {
        int tuneTenths = 0;     // of a semitone
        juce::int64 start = 0, end = 0;
        int loopStart = -1;
        ExtractedSample audio;
    };

    /** A sound of the MPC2000 (1, 4) or MPC3000 (1, 2). */
    bool readSnd(const juce::File& file, Snd& snd)
    {
        juce::MemoryBlock content;
        if (! file.loadFileAsData(content))
            return false;
        Bytes in(content);
        const int magic = in.u8(), version = in.u8();
        if (magic != 1 || (version != 4 && version != 2))
            return false;
        in.skip(16 + 1 + 1);
        snd.tuneTenths = in.s8();
        const int channels = in.u8() != 0 ? 2 : 1;
        snd.start = in.u32();
        in.skip(4);
        snd.end = in.u32();
        const auto loopLength = (juce::int64) in.u32();
        const bool loops = in.u8() != 0;
        in.skip(1);
        const int rate = version == 4 ? in.u16() : 0;
        in.seek(version == 4 ? 42 : 38);
        const size_t frames = in.left() / 2 / (size_t) channels;
        if (! in.ok || frames == 0)
            return false;

        // The left channel, then the right
        snd.audio.audio.setSize(channels, (int) frames);
        for (int ch = 0; ch < channels; ++ch)
            snd.audio.audio.copyFrom(ch, 0, pcm16(in.here() + (size_t) ch * frames * 2, frames, 1, false), 0, 0, (int) frames);
        snd.audio.sampleRate = rate > 0 ? rate : 44100.0;
        snd.end = juce::jmin(snd.end, (juce::int64) frames);
        if (loops && loopLength > 1 && loopLength <= snd.end)
            snd.loopStart = (int) (snd.end - loopLength);
        return true;
    }

    juce::Result readPgm2000(Bytes in, bool is3000, const juce::File& folder, std::vector<Region>& regions)
    {
        constexpr int kFirstNote = 35;   // each entry is of a note: 35 to 98
        in.skip(2);
        const int count = in.u16();
        juce::StringArray names;
        for (int i = 0; i < (is3000 ? kPads : count) && in.ok; ++i)
        {
            const auto name = in.text(16).trim();
            in.skip(1);
            if (i < count)
                names.add(name);
        }
        in.skip(is3000 ? 1600 : 2);
        in.skip(16 + 1 + 9 + 1);         // program name, slider, channel
        in.skip(is3000 ? 35 : 5);

        struct Pad
        {
            int sample = 0xFF, mode = 0, switch1 = 0, note1 = 0, switch2 = 0, note2 = 0, tune = 0, level = 100, pan = 50;
        };
        std::vector<Pad> pads((size_t) kPads);
        for (auto& p : pads)
        {
            auto e = in.part(is3000 ? 24 : 25);
            p.sample = e.u8();
            p.mode = e.u8();
            p.switch1 = e.u8();
            p.note1 = e.u8() - kFirstNote;
            p.switch2 = e.u8();
            p.note2 = e.u8() - kFirstNote;
            e.skip(3);
            p.tune = e.s16();
        }
        for (auto& p : pads)
        {
            auto e = in.part(is3000 ? 4 : 6);
            e.skip(is3000 ? 0 : 2);
            p.level = e.u8();
            p.pan = e.u8();
        }
        if (! in.ok)
            return juce::Result::fail("The Akai MPC program is damaged.");

        std::map<juce::String, std::shared_ptr<Snd>> sounds;
        SampleFinder finder(folder);
        const auto add = [&](int note, int entry, int velLow, int velHigh)
        {
            if (entry < 0 || entry >= kPads || velLow > velHigh)
                return;
            const auto& p = pads[(size_t) entry];
            const auto name = names[p.sample];
            if (name.isEmpty())
                return;
            Region r;
            auto& z = r.zone;
            auto& snd = sounds[name];
            const auto file = finder.find(name + ".SND");
            if (snd == nullptr)
            {
                snd = std::make_shared<Snd>();
                readSnd(file, *snd);
            }
            if (snd->audio.audio.getNumSamples() > 0)
            {
                r.audio = std::shared_ptr<ExtractedSample>(snd, &snd->audio);
                r.dataKey = name;
                r.start = snd->start;
                r.end = snd->end;
                r.loopStart = snd->loopStart;
                r.loopEnd = (int) snd->end - 1;
            }
            else
                r.file = file.existsAsFile() ? file : finder.find(name + ".WAV");
            r.name = name;
            z.keyLow = z.keyHigh = z.root = note;
            z.velLow = velLow;
            z.velHigh = velHigh;
            z.tuneCents = (p.tune + snd->tuneTenths) * 10;
            z.volumeDb = toDb(p.level / 100.0);
            z.pan = (p.pan - 50) / 50.0;
            z.group = "Note " + juce::String(note);
            regions.push_back(std::move(r));
        };
        for (int i = 0; i < kPads; ++i)
        {
            enum { off, together, bySpeed, byDecay };
            const auto& p = pads[(size_t) i];
            const int note = kFirstNote + i;
            if (p.sample >= names.size())
                continue;
            if (p.mode == off || p.mode > byDecay)
                add(note, i, 1, 127);
            else if (p.mode == together)
            {
                add(note, i, 1, 127);
                add(note, p.note1, 1, 127);
                add(note, p.note2, 1, 127);
            }
            else   // (a switch by the decay is much like one by the velocity)
            {
                const bool second = p.note1 >= 0 && p.note1 < kPads, third = p.note2 >= 0 && p.note2 < kPads;
                add(note, i, 1, second ? p.switch1 - 1 : third ? p.switch2 - 1 : 127);
                add(note, p.note1, juce::jmax(1, p.switch1), third ? p.switch2 - 1 : 127);
                add(note, p.note2, juce::jmax(1, p.switch2), 127);
            }
        }
        return juce::Result::ok();
    }
}

juce::Result readMpc(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice)
{
    juce::MemoryBlock content;
    if (! file.loadFileAsData(content))
        return juce::Result::fail("Could not read " + file.getFileName() + ".");
    const auto folder = file.getParentDirectory();
    std::vector<Region> regions;

    if (file.hasFileExtension("pgm"))
    {
        Bytes in(content);
        const int magic = in.u8(), version = in.u8();
        in.skip(2);
        const bool is1000 = in.text(16).startsWith("MPC1000 PGM 1.0");
        if (! is1000 && (magic != 7 || (version != 4 && version != 0)))
            return juce::Result::fail("This is not an Akai MPC program.");
        const auto result = is1000 ? readPgm1000(Bytes(content), folder, regions)
                                   : readPgm2000(Bytes(content), version == 0, folder, regions);
        if (result.failed())
            return result;
        return emitRegions(regions, sink, progress, "Akai MPC");
    }

    if (content.getSize() > 2 && content[0] == 0x1F && (juce::uint8) content[1] == 0x8B)
    {
        juce::MemoryInputStream packed(content, false);
        juce::GZIPDecompressorInputStream unzip(&packed, false, juce::GZIPDecompressorInputStream::gzipFormat);
        juce::MemoryBlock unpacked;
        unzip.readIntoMemoryBlock(unpacked);
        content = std::move(unpacked);
    }
    const auto text = juce::String::createStringFromData(content.getData(), (int) content.getSize());

    juce::String error, sampleFolder;
    std::vector<MpcProgram> programs;
    if (text.trimStart().startsWithChar('<'))
    {
        const auto xml = parseXml(text);
        if (xml == nullptr || ! xml->hasTagName("MPCVObject"))
            return juce::Result::fail("This is not an Akai MPC program.");
        programs.push_back({ file.getFileNameWithoutExtension(), readXml(*xml, error) });
    }
    else
        programs = readJson(text, sampleFolder, error);
    if (error.isNotEmpty())
        return juce::Result::fail(error);

    juce::StringArray names;
    for (auto& p : programs)
        names.add(p.name);
    const auto wanted = chosenPrograms(names.size() > 1 ? choice : nullptr, names);
    SampleFinder finder(folder);
    if (sampleFolder.isNotEmpty())
        sampleFolder = file.getFileNameWithoutExtension() + "_[" + sampleFolder + "]/";
    for (int i = wanted.getStart(); i < wanted.getEnd(); ++i)
    {
        const auto first = regions.size();
        for (auto& k : programs[(size_t) i].keygroups)
            addKeygroup(k, finder, sampleFolder, regions);
        if (wanted.getLength() > 1)
            for (auto r = first; r < regions.size(); ++r)
                regions[r].zone.group = names[i];
    }
    return emitRegions(regions, sink, progress, "Akai MPC");
}

} // namespace sampleworks::instruments
