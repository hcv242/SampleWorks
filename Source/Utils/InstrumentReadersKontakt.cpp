/*
  ==============================================================================

    InstrumentReadersKontakt.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Native Instruments Kontakt instruments (.nki) and multis (.nkm). Up to
    4.1 they are an XML document (NiSS_... elements in Kontakt 1, K2_... from
    Kontakt 2) compressed with zlib behind a short header; the samples are
    files of their own or, in a monolith, inside the file. Mac versions wrote
    big-endian files. Later files: InstrumentReadersKontakt5.cpp.

    A C++ port of the corresponding parts of ConvertWithMoss by Jürgen
    Moßgraber (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0),
    conveyed here under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentReadersKontakt.h"
#include <set>

namespace sampleworks::instruments
{

using namespace more;
using namespace kontakt;

namespace
{
    using juce::int64;
    using juce::uint32;

    //==============================================================================
    // The file around the XML

    class Reader
    {
    public:
        Reader(juce::InputStream& s, bool isBigEndian) : in(s), big(isBigEndian) {}

        int u16()    { return (juce::uint16) (big ? in.readShortBigEndian() : in.readShort()); }
        uint32 u32() { return (uint32) (big ? in.readIntBigEndian() : in.readInt()); }
        int64 i64()  { return big ? in.readInt64BigEndian() : in.readInt64(); }
        int64 position() { return in.getPosition(); }
        int64 left()     { return in.getTotalLength() - in.getPosition(); }
        /** False when that is beyond the end of the file. */
        bool seek(int64 to) { return to >= 0 && to <= in.getTotalLength() && in.setPosition(to); }
        bool skip(int64 n)  { return n >= 0 && seek(position() + n); }

        juce::InputStream& in;
        const bool big;
    };

    /** A sample's or folder's name in a monolith directory: UTF-16 up to a null. */
    juce::String wideString(Reader& r, int bytes)
    {
        juce::String s;
        bool ended = false;
        for (int i = 0; i + 1 < bytes; i += 2)
        {
            const auto c = (juce::juce_wchar) r.u16();
            ended = ended || c == 0;
            if (! ended)
                s << c;
        }
        if (bytes % 2 != 0)
            r.skip(1);
        return s;
    }

    /** Reads the blocks of a Kontakt 2 monolith up to its instrument (leaving the
        stream there): directories of names, then the samples in the same order. */
    bool readMonolith(Reader& r, Collector& collector)
    {
        enum EntryType { end, directory, sample, instrument, wallpaper };
        struct Entry { EntryType type; juce::String name; int64 pointer; };
        std::map<int64, std::vector<Entry>> directories;   // by position
        std::vector<std::shared_ptr<juce::MemoryBlock>> data;

        while (r.left() >= 4)
        {
            const auto position = r.position();
            switch (r.u32())
            {
                case 0x5E70AC54:   // a directory
                {
                    if (! r.skip(10))
                        return false;
                    const auto count = r.u32();
                    if (! r.skip(4))
                        return false;
                    auto& entries = directories[position];
                    for (uint32 i = 0; i < count; ++i)
                    {
                        const int length = r.u16();
                        const auto pointer = (int64) r.u32();
                        int type = r.u16();
                        if (length < 8 || length - 8 > r.left() || type > wallpaper)
                            return false;
                        const auto name = wideString(r, length - 8);
                        // (Awave Studio writes its samples as instruments)
                        if (type == instrument && (name.endsWithIgnoreCase(".wav") || name.endsWithIgnoreCase(".aif")))
                            type = sample;
                        entries.push_back({ (EntryType) type, name, pointer });
                    }
                    break;
                }

                case 0x2AE905FA:   // a wallpaper
                    if (! r.skip(10) || ! r.skip(r.i64()))
                        return false;
                    break;

                case 0x16CCF80A:   // a sample file
                {
                    if (! r.skip(15))
                        return false;
                    const auto length = (int64) r.u32();
                    const auto overview = (int64) r.u32();   // of the waveform; impulse responses have none
                    if (! r.skip(4) || length > r.left())
                        return false;
                    if (overview == 0)
                        r.skip(length);
                    else
                    {
                        auto block = std::make_shared<juce::MemoryBlock>((size_t) length);
                        if (r.in.read(block->getData(), block->getSize()) != length)
                            return false;
                        data.push_back(std::move(block));
                    }
                    if (! r.skip(overview))
                        return false;
                    break;
                }

                case 0x0040179F:   // a waveform overview on its own
                {
                    if (! r.skip(4))
                        return false;
                    const auto bits = (int64) r.u32(), channels = (int64) r.u32(), points = (int64) r.u32();
                    if (bits > 64 || channels > 64 || ! r.skip(16 + points * channels * 2 * (bits / 8)))
                        return false;
                    break;
                }

                case 0x4916E63C:   // the instrument, a file as they are without samples
                {
                    // Impulse responses are in a folder of their own, and were left out above
                    std::set<int64> impulseResponses;
                    for (auto& [at, entries] : directories)
                        for (auto& e : entries)
                            if (e.type == directory && e.name == "IR Samples")
                                impulseResponses.insert(e.pointer);
                    size_t next = 0;
                    for (auto& [at, entries] : directories)
                        if (impulseResponses.count(at) == 0)
                            for (auto& e : entries)
                                if (e.type == sample && next < data.size())
                                    collector.monolith[e.name.toLowerCase()] = data[next++];
                    return r.seek(position + 27);
                }

                default:
                    return false;
            }
        }
        return false;
    }

    /** Reads the file into `xml`; a file of 4.2 has none, but goes to the
        collector. */
    juce::Result readKontaktFile(const juce::File& source, Collector& collector, juce::String& xml)
    {
        juce::FileInputStream stream(source);
        if (! stream.openedOk())
            return juce::Result::fail("Could not read " + source.getFileName() + ".");
        juce::uint8 head[16] = {};
        if (stream.read(head, 16) != 16)
            return juce::Result::fail("This is not a Kontakt file.");
        if (std::memcmp(head + 12, "hsin", 4) == 0 || std::memcmp(head, "/\\ NI FC", 8) == 0)
            return readContainerFile(source, collector);

        // The magic number (instrument or multi) tells the version and the byte order
        const auto magic = juce::ByteOrder::bigEndianInt(head);
        const bool one = magic == 0x5EE56EB3 || magic == 0x5AE5D6A4, oneBig = magic == 0xB36EE55E || magic == 0xA4D6E55A;
        const bool two = magic == 0x1290A87F || magic == 0x01EF85AB, twoBig = magic == 0x7FA89012 || magic == 0xAB85EF01;
        if (! (one || oneBig || two || twoBig))
            return juce::Result::fail("This is not a Kontakt file.");

        Reader r(stream, oneBig || twoBig);
        r.seek(4);
        if (one || oneBig || r.u32() == 0x24)   // (Kontakt 1.5 has the magic number of 2)
            r.seek(0x24);
        else
        {
            r.seek(0x2A);
            if (r.u32() != 1)
                r.seek(0);
            else if (! r.seek(0xAA) || ! readMonolith(r, collector))
                return juce::Result::fail(kDamaged);

            const auto start = r.position();
            r.skip(4);
            const auto size = (int64) r.u32();
            if (r.u16() == 0x110)   // 4.2: no XML any more
            {
                r.seek(start + 186);
                const auto sizeUnpacked = r.u32();
                if (! r.skip(32) || size > r.left())
                    return juce::Result::fail(kDamaged);
                juce::MemoryBlock data((size_t) size);
                stream.read(data.getData(), data.getSize());
                return readCompressedPreset(static_cast<const juce::uint8*>(data.getData()), data.getSize(), sizeUnpacked, collector);
            }
            if (! r.seek(start + 0xAA))
                return juce::Result::fail(kDamaged);
        }

        juce::GZIPDecompressorInputStream unzip(&stream, false, juce::GZIPDecompressorInputStream::zlibFormat);
        juce::MemoryBlock text;
        unzip.readIntoMemoryBlock(text, 512 * 1024 * 1024);
        xml = juce::String::createStringFromData(text.getData(), (int) text.getSize());
        return xml.isEmpty() ? juce::Result::fail(kDamaged) : juce::Result::ok();
    }

    //==============================================================================
    // Sample paths

    struct SamplePath
    {
        juce::String path;          // with forward slashes
        bool inLibrary = false;     // in a protected library (.nks)
    };

    /** A sample's path: as it is, or as Kontakt encodes it: '@', then v (volume)
        and d (folder), each with a 3-digit length and the name, b (one folder
        up), m (a library), and F or f, some numbers and the file name; other
        than ASCII characters are %xxxx. */
    std::optional<SamplePath> decodePath(const juce::String& text)
    {
        SamplePath result;
        if (! text.startsWithChar('@'))
        {
            result.path = text.replaceCharacter('\\', '/');
            if (! result.path.containsChar('/'))
                result.path = result.path.replaceCharacter(':', '/');   // an old Mac path
            return result;
        }

        juce::String path;
        const int length = text.length();
        for (int i = 1; i < length;)
        {
            const auto id = text[i++];
            if (id == 'b')
                path << "../";
            else if (id == 'v' || id == 'd' || id == 'm')
            {
                const auto digits = text.substring(i, i + 3);
                const int size = digits.getIntValue();
                if (digits.length() != 3 || ! digits.containsOnly("0123456789") || i + 3 + size > length)
                    return {};
                const auto name = text.substring(i + 3, i + 3 + size);
                i += 3 + size;
                if (id == 'm')
                    result.inLibrary = true;
                else
                    path << (id == 'v' && ! name.containsChar(':') ? "/" : "") << name << "/";
            }
            else if (id == 'F' || id == 'f')
            {
                path << text.substring(i + (id == 'f' ? 6 : 11));
                for (int p = 0; p < path.length(); ++p)
                {
                    const auto hex = path[p] == '%' ? path.substring(p + 1, p + 5) : juce::String();
                    if (hex.length() == 4 && hex.containsOnly("0123456789abcdefABCDEF"))
                        path = path.substring(0, p) + juce::String::charToString((juce::juce_wchar) hex.getHexValue32())
                               + path.substring(p + 5);
                }
                result.path = path;
                return result;
            }
            else
                return {};
        }
        return {};
    }

    //==============================================================================
    // The XML

    /** The <V name="..." value="..."/> settings of an element. */
    class Values
    {
    public:
        explicit Values(const juce::XmlElement* e)
        {
            if (e != nullptr)
                for (auto* v : e->getChildWithTagNameIterator("V"))
                    values[v->getStringAttribute("name")] = v->getStringAttribute("value");
        }

        juce::String text(const char* name) const
        {
            const auto it = values.find(name);
            return it != values.end() ? it->second : juce::String();
        }
        double number(const char* name, double fallback) const
        {
            const auto v = text(name);
            return v.isNotEmpty() ? v.getDoubleValue() : fallback;
        }
        int integer(const char* name, int fallback) const { return juce::roundToInt(number(name, fallback)); }
        bool yes(const char* name) const                  { return text(name) == "yes"; }

    private:
        std::map<juce::String, juce::String> values;
    };

    void findAll(const juce::XmlElement& top, const juce::String& tag, std::vector<const juce::XmlElement*>& found)
    {
        if (top.hasTagName(tag))
            found.push_back(&top);
        else
            for (auto* child : top.getChildIterator())
                findAll(*child, tag, found);
    }

    class ProgramReader
    {
    public:
        explicit ProgramReader(Collector& c) : collector(c) {}

        void read(const juce::XmlElement& program, const juce::String& groupPrefix)
        {
            const bool isTwo = program.hasTagName("K2_Program");
            const Values settings(program.getChildByName("Parameters"));
            // Tunings are frequency ratios; Kontakt 3 and up: a program's and group's in octaves
            const bool octaves = isTwo && program.getDoubleAttribute("version") >= 0.8;
            auto ratio = [&](double tune) { return octaves ? std::pow(2.0, tune) : tune; };
            const double neutral = octaves ? 0.0 : 1.0;
            // Pan is 0..1 in Kontakt 1, -1..1 in 2
            auto pan = [&](const Values& v, const char* name) { return isTwo ? v.number(name, 0.0) : v.number(name, 0.5) * 2.0 - 1.0; };

            Program p;
            p.volume = settings.number(isTwo ? "volume" : "masterVolume", 1.0);
            p.tune = ratio(settings.number(isTwo ? "tune" : "masterTune", neutral));
            p.pan = pan(settings, isTwo ? "pan" : "masterPan");
            p.transpose = settings.integer("transpose", 0);
            p.lowKey = settings.integer("lowKey", 0);
            p.highKey = settings.integer("highKey", 127);
            p.switchKey = settings.integer("defaultKeyKeySwitch", -1);

            if (auto* list = program.getChildByName("Groups"))
                for (auto* e : list->getChildWithTagNameIterator(isTwo ? "K2_Group" : "NiSS_Group"))
                {
                    const Values v(e->getChildByName("Parameters"));
                    Group g;
                    g.name = groupPrefix + e->getStringAttribute("name");
                    g.volume = v.number("volume", 1.0);
                    g.pan = pan(v, "pan");
                    g.tune = ratio(v.number("tune", neutral));
                    g.keyTracking = v.text("keyTracking") != "no";
                    g.reverse = v.yes("reverse");
                    g.plays = ! (v.yes("releaseTrigger") || v.yes(isTwo ? "muted" : "m_bMuted"));
                    if (auto* start = e->getChildByName("GroupStart"))
                        for (auto* c : start->getChildWithTagNameIterator("StartCriteria"))
                        {
                            const Values criteria(c);
                            const auto mode = criteria.text("mode");
                            if (criteria.yes("sequencerOnly"))
                                g.plays = false;
                            else if (mode == "on_key" && g.switchLow < 0)
                            {
                                g.switchLow = criteria.integer("key_min", -1);
                                g.switchHigh = juce::jmax(g.switchLow, criteria.integer("key_max", -1));
                            }
                            else if (mode.startsWith("cycle") && g.roundRobin == 0)
                                g.roundRobin = juce::jmax(0, criteria.integer("cycleClass", -1) + 1);
                        }
                    p.groups[e->getIntAttribute("index", -1)] = g;
                }
            Collector::applyKeySwitches(p);

            if (auto* list = program.getChildByName("Zones"))
                for (auto* e : list->getChildWithTagNameIterator(isTwo ? "K2_Zone" : "NiSS_Zone"))
                {
                    Zone z;
                    z.group = e->getIntAttribute("groupIdx", -1);
                    Region r;
                    if (Collector::playing(p, z) == nullptr || ! readSample(Values(e->getChildByName("Sample")), r))
                        continue;

                    const Values v(e->getChildByName("Parameters"));
                    r.start = v.integer("sampleStart", 0);
                    const int end = v.integer("sampleEnd", 0);   // 0: the sample's; below 0: before it
                    if (end > 0)
                        r.end = end;
                    else
                        r.cutFromEnd = -end;
                    readLoop(e->getChildByName("Loops"), r);
                    z.velLow = v.integer("lowVelocity", 1);
                    z.velHigh = v.integer("highVelocity", 127);
                    z.keyLow = v.integer("lowKey", 0);
                    z.keyHigh = v.integer("highKey", 127);
                    z.root = v.integer("rootKey", 60);
                    z.volume = v.number("zoneVolume", 1.0);
                    z.pan = pan(v, "zonePan");
                    z.tune = v.number("zoneTune", 1.0);
                    collector.add(p, z, std::move(r));
                }
        }

    private:
        bool readSample(const Values& sample, Region& r)
        {
            for (auto* name : { "file_ex2", "file", "file_ex" })
            {
                const auto text = sample.text(name);
                const auto path = text.isNotEmpty() ? decodePath(text) : std::nullopt;
                if (! path)
                    continue;
                if (path->inLibrary)
                {
                    collector.inLibrary = true;
                    return false;
                }
                collector.setSample(r, path->path);
                return true;
            }
            return false;
        }

        static void readLoop(const juce::XmlElement* loops, Region& r)
        {
            if (loops == nullptr)
                return;
            for (auto* e : loops->getChildWithTagNameIterator("Loop"))
            {
                r.loopFromFile = false;
                const Values v(e);
                const int start = v.integer("loopStart", -1), length = v.integer("loopLength", 0);
                if (v.text("mode") == "oneshot" || start < 0 || length < 2)
                    continue;
                r.loopStart = start;
                r.loopEnd = start + length - 1;
                r.loopType = v.yes("alternatingLoop") ? 1 : 0;
                r.loopCrossfade = juce::jmax(0, v.integer("xfadeLength", 0));
                return;   // the first loop: a zone has one here
            }
        }

        Collector& collector;
    };
}

//==============================================================================
// Shared with the later format

void kontakt::Collector::applyKeySwitches(Program& program)
{
    auto isOn = [&](const Group& g) { return program.switchKey >= g.switchLow && program.switchKey <= g.switchHigh; };
    auto& groups = program.groups;
    if (std::none_of(groups.begin(), groups.end(), [&](auto& g) { return g.second.switchLow >= 0 && isOn(g.second); }))
        for (auto& [index, g] : groups)
            if (g.plays && g.switchLow >= 0)
            {
                program.switchKey = g.switchLow;
                break;
            }
    for (auto& [index, g] : groups)
        if (g.switchLow >= 0 && ! isOn(g))
            g.plays = false;
}

const kontakt::Group* kontakt::Collector::playing(const Program& program, const Zone& zone)
{
    const auto it = program.groups.find(zone.group);
    return it != program.groups.end() && it->second.plays ? &it->second : nullptr;
}

void kontakt::Collector::setSample(Region& region, const juce::String& path)
{
    if (monolith.empty())
    {
        region.file = finder.find(path);
        return;
    }
    const auto name = path.fromLastOccurrenceOf("/", false, false);
    const auto it = monolith.find(name.toLowerCase());
    region.data = it != monolith.end() ? it->second : std::make_shared<juce::MemoryBlock>();
    region.dataKey = name;
    region.name = name.upToLastOccurrenceOf(".", false, false);
}

void kontakt::Collector::add(const Program& program, const Zone& zone, Region region)
{
    const auto* group = playing(program, zone);
    if (group == nullptr)
        return;
    region.reverse = group->reverse;
    auto& z = region.zone;
    z.group = group->name;
    z.roundRobin = group->roundRobin;
    z.velLow = zone.velLow;
    z.velHigh = zone.velHigh;
    // Kontakt's volume halves every 6 dB
    const double gain = zone.volume * group->volume * program.volume;
    z.volumeDb = gain > 0.0 ? juce::jmax(-150.0, 6.0 * std::log2(gain)) : -150.0;
    z.pan = zone.pan + group->pan + program.pan;
    const double tune = zone.tune * group->tune * program.tune;
    z.tuneCents = tune > 0.0 ? juce::roundToInt(1200.0 * std::log2(tune)) : 0;
    z.keyLow = juce::jmax(0, program.lowKey, zone.keyLow - program.transpose);
    z.keyHigh = juce::jmin(127, program.highKey, zone.keyHigh - program.transpose);
    if (z.keyLow > z.keyHigh)
        return;
    if (! group->keyTracking)
        return addUntracked(regions, region);
    const int root = zone.root - program.transpose;
    z.root = juce::jlimit(0, 127, root);
    z.tuneCents += (z.root - root) * 100;
    regions.push_back(std::move(region));
}

juce::Result readKontakt(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    Collector collector(file.getParentDirectory());
    juce::String xml;
    if (const auto result = readKontaktFile(file, collector, xml); result.failed())
        return result;
    if (xml.isNotEmpty())
    {
        const auto top = parseXml(xml);
        if (top == nullptr)
            return juce::Result::fail(kDamaged);
        std::vector<const juce::XmlElement*> programs;
        findAll(*top, "NiSS_Program", programs);
        findAll(*top, "K2_Program", programs);

        // A multi's instruments one after the other, their names before the groups'
        ProgramReader reader(collector);
        for (auto* program : programs)
            reader.read(*program, programs.size() > 1 ? program->getStringAttribute("name") + " / " : juce::String());
    }
    if (collector.regions.empty() && collector.inLibrary)
        return juce::Result::fail(kProtected);
    return emitRegions(collector.regions, sink, progress, "Kontakt");
}

} // namespace sampleworks::instruments
