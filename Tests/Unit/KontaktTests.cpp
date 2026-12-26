/*
  ==============================================================================

    KontaktTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    Writes Kontakt 1 and 2 instruments (little- and big-endian, a monolith, a
    multi) as ConvertWithMoss documents them, and reads them back: samples,
    mapping, levels, tuning, loops, groups and sample paths.

  ==============================================================================
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "Sampler/SamplerModel.h"
#include "Utils/InstrumentReaders.h"
#include <map>

using namespace sampleworks::instruments;

namespace
{
    using Settings = std::vector<std::pair<const char*, juce::String>>;

    juce::String values(const Settings& settings)
    {
        juce::String s;
        for (auto& [name, value] : settings)
            s << "<V name=\"" << name << "\" value=\"" << value << "\"/>";
        return s;
    }

    juce::String parameters(const Settings& settings) { return "<Parameters>" + values(settings) + "</Parameters>"; }

    struct Out
    {
        juce::MemoryOutputStream s;
        bool big = false;
        void u16(int v)    { big ? s.writeShortBigEndian((short) v) : s.writeShort((short) v); }
        void u32(juce::uint32 v) { big ? s.writeIntBigEndian((int) v) : s.writeInt((int) v); }
        void i64(juce::int64 v) { big ? s.writeInt64BigEndian(v) : s.writeInt64(v); }
        void zeros(int n)  { s.writeRepeatedByte(0, (size_t) n); }
        void zlib(const juce::String& xml)
        {
            juce::GZIPCompressorOutputStream z(s);
            z.write(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
        }
    };

    juce::MemoryBlock kontakt1(const juce::String& xml, bool big)
    {
        Out o;
        o.big = big;
        o.u32(0xB36EE55E);
        o.u32(0x24);
        o.u16(0x50);
        o.u16(2);
        o.zeros(8);
        o.u32(1);
        o.zeros(12);
        o.zlib(xml);
        return o.s.getMemoryBlock();
    }

    void header2(Out& o, bool monolith, int version = 0x100)
    {
        const auto start = o.s.getPosition();
        o.u32(0x7FA89012);
        o.u32(1000);
        o.u16(version);
        o.zeros((int) (start + 0x2A - o.s.getPosition()));
        o.u32(monolith ? 1 : 0);
        o.zeros((int) (start + 0xAA - o.s.getPosition()));
    }

    juce::MemoryBlock kontakt2(const juce::String& xml, bool big)
    {
        Out o;
        o.big = big;
        header2(o, false);
        o.zlib(xml);
        o.s.write("\xAE\xE1\x0E\xB0", 4);   // the sound info that follows is not read
        return o.s.getMemoryBlock();
    }

    /** A monolith of a directory, the samples and the instrument. */
    juce::MemoryBlock monolith(const juce::String& xml, const std::vector<std::pair<juce::String, juce::MemoryBlock>>& samples)
    {
        Out o;
        header2(o, true);
        o.u32(0x5E70AC54);
        o.zeros(10);
        o.u32((juce::uint32) samples.size() + 1);
        o.zeros(4);
        auto entry = [&](const juce::String& name, int type)
        {
            o.u16(8 + 2 * (name.length() + 1));
            o.u32(0);
            o.u16(type);
            for (int i = 0; i <= name.length(); ++i)
                o.u16((int) name[i]);
        };
        for (auto& [name, data] : samples)
            entry(name, 2);
        entry("Instrument.nki", 3);
        o.u32(0x2AE905FA);   // a wallpaper
        o.zeros(10);
        o.i64(5);
        o.zeros(5);
        for (auto& [name, data] : samples)
        {
            o.u32(0x16CCF80A);
            o.zeros(15);
            o.u32((juce::uint32) data.getSize());
            o.u32(7);
            o.zeros(4);
            o.s.write(data.getData(), data.getSize());
            o.zeros(7);
        }
        o.u32(0x4916E63C);
        o.zeros(27 - 4 + 170);
        o.zlib(xml);
        return o.s.getMemoryBlock();
    }
}

class KontaktTests : public juce::UnitTest
{
public:
    KontaktTests() : juce::UnitTest("Kontakt 1 and 2 import", "Integration") {}

    juce::File dir;

    static float sampleValue(int n, float scale) { return scale * std::sin((float) n * 0.05f); }

    void writeWav(const juce::File& file, float scale, int length = 1000)
    {
        file.getParentDirectory().createDirectory();
        ExtractedSample s;
        s.audio.setSize(1, length);
        for (int n = 0; n < length; ++n)
            s.audio.setSample(0, n, sampleValue(n, scale));
        expect(writeSampleAsWav(s, file).wasOk());
    }

    std::map<juce::String, ExtractedSample> read(const juce::MemoryBlock& data, const juce::String& name = "Test.nki")
    {
        const auto file = dir.getChildFile(name);
        file.replaceWithData(data.getData(), data.getSize());
        std::map<juce::String, ExtractedSample> got;
        const auto r = readInstrument(file, [&](ExtractedSample& s) { got[s.name] = std::move(s); return true; });
        expect(r.wasOk(), r.getErrorMessage());
        return got;
    }

    juce::String failure(const juce::MemoryBlock& data)
    {
        const auto file = dir.getChildFile("Bad.nki");
        file.replaceWithData(data.getData(), data.getSize());
        const auto r = readInstrument(file, [](ExtractedSample&) { return true; });
        expect(r.failed());
        return r.getErrorMessage();
    }

    static juce::String element(const juce::String& tag, const juce::String& attributes, const juce::String& content)
    {
        return "<" + tag + " " + attributes + ">" + content + "</" + tag + ">";
    }

    static juce::String loop(int start, int length, const juce::String& mode, bool alternating, int crossfade)
    {
        return "<Loops>" + element("Loop", "index=\"0\"", values({ { "loopStart", juce::String(start) }, { "loopLength", juce::String(length) },
                                                                   { "mode", mode }, { "alternatingLoop", alternating ? "yes" : "no" },
                                                                   { "loopTuning", "1" }, { "xfadeLength", juce::String(crossfade) } })) + "</Loops>";
    }

    static juce::String zone(int version, int group, const juce::String& path, const Settings& settings, const juce::String& loops = "<Loops/>")
    {
        return element(version == 1 ? "NiSS_Zone" : "K2_Zone", "index=\"0\" groupIdx=\"" + juce::String(group) + "\"",
                       parameters(settings) + loops
                       + "<Sample>" + values({ { version == 1 ? "file" : "file_ex2", path } }) + "</Sample>");
    }

    static juce::String group(int version, int index, const juce::String& name, const Settings& settings, const Settings& start = {})
    {
        return element(version == 1 ? "NiSS_Group" : "K2_Group", "index=\"" + juce::String(index) + "\" name=\"" + name + "\"",
                       parameters(settings) + "<GroupStart>" + element("StartCriteria", "index=\"0\"", values(start)) + "</GroupStart>");
    }

    static juce::String program1(const juce::String& groups, const juce::String& zones, const Settings& settings, const juce::String& name = "P")
    {
        return element("NiSS_Program", "index=\"0\" name=\"" + name + "\" version=\"0.50\"",
                       parameters(settings) + "<Groups>" + groups + "</Groups><Zones>" + zones + "</Zones>");
    }

    static juce::String program2(const juce::String& groups, const juce::String& zones, const Settings& settings, const juce::String& version = "0.60")
    {
        return element("K2_Container", "index=\"0\"", "<Programs>" + element("K2_Program", "index=\"0\" name=\"P\" version=\"" + version + "\"",
                       parameters(settings) + "<Groups>" + groups + "</Groups><Zones>" + zones + "</Zones>") + "</Programs>");
    }

    void runTest() override
    {
        dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("SampleWorksKontaktTests").getNonexistentSibling();
        beginTest("Samples to refer to");
        writeWav(dir.getChildFile("Samples/Low.wav"), 0.5f);
        writeWav(dir.getChildFile("Samples/High.wav"), 0.25f);

        for (const bool big : { false, true })
        {
            beginTest(juce::String("Kontakt 1, ") + (big ? "big-endian" : "little-endian"));
            const auto xml = "<?xml version=\"1.0\"?>" + program1(
                group(1, 0, "Main", { { "volume", "0.5" }, { "pan", "0.75" }, { "tune", "1.0" }, { "keyTracking", "yes" }, { "reverse", "no" } })
                + group(1, 1, "Release", { { "releaseTrigger", "yes" } }),
                zone(1, 0, "Samples\\Low.wav", { { "sampleStart", "100" }, { "sampleEnd", "900" }, { "lowKey", "10" }, { "highKey", "59" },
                                                 { "lowVelocity", "1" }, { "highVelocity", "100" }, { "rootKey", "48" }, { "zoneVolume", "0.5" },
                                                 { "zonePan", "0.25" }, { "zoneTune", "1.0594630943592953" } },
                     loop(300, 400, "until_end", false, 50))
                + zone(1, 0, "C:\\Old\\Disk\\Samples\\High.wav", { { "lowKey", "60" }, { "highKey", "127" }, { "rootKey", "72" } },
                       loop(200, 300, "until_release", true, 0))
                + zone(1, 1, "Samples\\High.wav", { { "rootKey", "72" } }),
                { { "masterVolume", "2" }, { "masterPan", "0.5" }, { "masterTune", "1" }, { "lowKey", "0" }, { "highKey", "120" } });
            auto got = read(kontakt1(xml, big));
            expectEquals((int) got.size(), 2);
            const auto low = std::find_if(got.begin(), got.end(), [](auto& g) { return g.first.startsWith("Low"); });
            if (low == got.end() || got.count("High") == 0)
            {
                expect(false, "samples missing");
                continue;
            }
            const auto& a = low->second;
            expectEquals(a.audio.getNumSamples(), 800);
            expectWithinAbsoluteError(a.audio.getSample(0, 10), sampleValue(110, 0.5f), 1.0e-3f);
            expectEquals(a.loopStart, 200);
            expectEquals(a.loopEnd, 599);
            expectEquals(a.loopCrossfade, 50);
            expectEquals(a.loopType, 0);
            const auto& z = a.zones.front();
            expectEquals(z.keyLow, 10);
            expectEquals(z.keyHigh, 59);
            expectEquals(z.velHigh, 100);
            expectEquals(z.root, 48);
            expectEquals(z.tuneCents, 100);
            expectWithinAbsoluteError(z.volumeDb, -6.0, 1.0e-6);   // 0.5 x 0.5 x 2
            expectWithinAbsoluteError(z.pan, 0.0, 1.0e-6);         // -0.5 + 0.5
            expectEquals(z.group, juce::String("Main"));

            const auto& b = got["High"];
            expectEquals((int) b.zones.size(), 1);                 // not the release group's
            expectEquals(b.loopType, 1);
            expectEquals(b.loopStart, 200);
            expectEquals(b.loopEnd, 499);
            expectEquals(b.zones.front().keyHigh, 120);            // the instrument's range
        }

        for (const bool big : { false, true })
        {
            beginTest(juce::String("Kontakt 2, ") + (big ? "big-endian" : "little-endian"));
            const auto xml = program2(
                group(2, 0, "One", { { "volume", "1" }, { "pan", "0.25" }, { "tune", "1" }, { "keyTracking", "yes" } },
                      { { "mode", "cycle_round_robin" }, { "cycleClass", "0" } })
                + group(2, 1, "Two", { { "reverse", "yes" }, { "keyTracking", "no" } },
                        { { "mode", "cycle_round_robin" }, { "cycleClass", "1" } }),
                zone(2, 0, "@d007SamplesF-0001007000Low.wav", { { "lowKey", "40" }, { "highKey", "50" }, { "rootKey", "45" }, { "zonePan", "0.25" } },
                     loop(0, 0, "oneshot", false, 0))
                + zone(2, 1, "@v010Macintosh d005Users" "d008Sam%0070F-0001008000High.wav", { { "lowKey", "36" }, { "highKey", "38" }, { "rootKey", "60" }, { "sampleEnd", "-100" } },
                       loop(100, 200, "until_end", false, 0)),
                { { "volume", "1" }, { "pan", "0" }, { "tune", "1" }, { "transpose", "2" } });
            auto got = read(kontakt2(xml, big));
            expectEquals((int) got.size(), 2);
            const auto high = std::find_if(got.begin(), got.end(), [](auto& g) { return g.first.startsWith("High"); });
            if (high == got.end() || got.count("Low") == 0)
            {
                expect(false, "samples missing");
                continue;
            }
            const auto& a = got["Low"];
            expectEquals(a.loopStart, -1);
            const auto& z = a.zones.front();
            expectEquals(z.keyLow, 38);        // transposed up 2: a key plays what the one 2 above did
            expectEquals(z.root, 43);
            expectEquals(z.roundRobin, 1);
            expectWithinAbsoluteError(z.pan, 0.5, 1.0e-6);

            const auto& b = high->second;
            expectEquals(b.audio.getNumSamples(), 900);
            expectWithinAbsoluteError(b.audio.getSample(0, 0), sampleValue(899, 0.25f), 1.0e-3f);   // backwards
            expectEquals(b.loopStart, 600);
            expectEquals(b.loopEnd, 799);
            expectEquals((int) b.zones.size(), 3);   // no key tracking: a zone per key
            for (size_t i = 0; i < b.zones.size(); ++i)
            {
                expectEquals(b.zones[i].keyLow, 34 + (int) i);
                expectEquals(b.zones[i].keyHigh, 34 + (int) i);
                expectEquals(b.zones[i].root, 34 + (int) i);
                expectEquals(b.zones[i].roundRobin, 2);
            }
        }

        beginTest("Key switches: the groups on at load; Kontakt 3's tuning in octaves");
        {
            const auto xml = program2(
                group(2, 0, "Sustain", { { "tune", "0.5" } }, { { "mode", "on_key" }, { "key_min", "24" }, { "key_max", "24" } })
                + group(2, 1, "Staccato", {}, { { "mode", "on_key" }, { "key_min", "25" }, { "key_max", "25" } })
                + group(2, 2, "Noise", {}),
                zone(2, 0, "Samples/Low.wav", { { "rootKey", "50" } }) + zone(2, 1, "Samples/High.wav", { { "rootKey", "51" } })
                + zone(2, 2, "Samples/Low.wav", { { "rootKey", "52" } }), { { "defaultKeyKeySwitch", "25" } }, "0.80");
            auto got = read(kontakt2(xml, false));
            expectEquals((int) got.size(), 2);
            expectEquals((int) got["Low"].zones.size(), 1);
            expectEquals(got["Low"].zones.front().root, 52);
            expectEquals(got["High"].zones.front().root, 51);

            got = read(kontakt2(xml.replace("value=\"25\"/></Parameters><Groups>", "value=\"-1\"/></Parameters><Groups>"), false));
            expectEquals((int) got.size(), 1);   // none set: the first
            expectEquals((int) got["Low"].zones.size(), 2);
            expectEquals(got["Low"].zones.front().tuneCents, 600);
        }

        beginTest("Kontakt 2 monolith");
        {
            juce::MemoryBlock low, high;
            dir.getChildFile("Samples/Low.wav").loadFileAsData(low);
            dir.getChildFile("Samples/High.wav").loadFileAsData(high);
            const auto xml = program2(group(2, 0, "G", {}),
                                      zone(2, 0, "@F-0001006000B 2.wav", { { "rootKey", "61" } }) + zone(2, 0, "@F-0001006000A 1.wav", { { "rootKey", "62" } }), {});
            auto got = read(monolith(xml, { { "A 1.wav", low }, { "B 2.wav", high } }));
            expectEquals((int) got.size(), 2);
            expectEquals(got["A 1"].zones.empty() ? -1 : got["A 1"].zones.front().root, 62);
            expectEquals(got["B 2"].zones.empty() ? -1 : got["B 2"].zones.front().root, 61);
            if (got["A 1"].audio.getNumSamples() > 10)
                expectWithinAbsoluteError(got["A 1"].audio.getSample(0, 10), sampleValue(10, 0.5f), 1.0e-3f);

            // Cut short anywhere, it fails or reads less, but does not crash
            const auto whole = monolith(xml, { { "A 1.wav", low }, { "B 2.wav", high } });
            for (size_t size = 0; size < whole.getSize(); size += 37)
            {
                const auto file = dir.getChildFile("Cut.nki");
                file.replaceWithData(whole.getData(), size);
                readInstrument(file, [](ExtractedSample&) { return true; });
            }
        }

        beginTest("A multi's instruments, and a program in the Sampler");
        {
            const auto xml = "<NiSS_Bank name=\"B\">"
                + program1(group(1, 0, "G", {}), zone(1, 0, "Samples\\Low.wav", { { "rootKey", "48" }, { "highKey", "59" } }, loop(300, 400, "until_end", false, 50)), {}, "Bass")
                + program1(group(1, 0, "G", {}), zone(1, 0, "Samples\\High.wav", { { "rootKey", "72" }, { "lowKey", "60" } }), {}, "Lead")
                + "</NiSS_Bank>";
            auto data = kontakt1(xml, false);
            const juce::uint8 multi[] = { 0x5A, 0xE5, 0xD6, 0xA4 };
            data.copyFrom(multi, 0, 4);
            auto got = read(data, "Test.nkm");
            expectEquals(got["Low"].zones.empty() ? juce::String() : got["Low"].zones.front().group, juce::String("Bass / G"));
            expectEquals(got["High"].zones.empty() ? juce::String() : got["High"].zones.front().group, juce::String("Lead / G"));

            sampler::Program program;
            expect(sampler::canLoad(dir.getChildFile("Test.nkm")));
            expect(sampler::loadProgram(dir.getChildFile("Test.nkm"), program).wasOk());
            expectEquals((int) program.zones.size(), 2);
            if (! program.zones.empty())
            {
                expect(program.zones.front().hasLoop());
                expectEquals((int) program.zones.front().loop.crossfade, 50);
                expect(program.zones.front().crossfade != nullptr);
            }
        }

        beginTest("What cannot be read says why");
        {
            Out cut;
            header2(cut, false, 0x110);
            cut.zeros(100);
            expect(failure(cut.s.getMemoryBlock()).contains("damaged"));
            juce::MemoryBlock five(64, true);
            five.copyFrom("hsin", 12, 4);
            expect(failure(five).contains("damaged"));
            expect(failure(juce::MemoryBlock("You found kitten! Way to go, robot.", 35)).contains("not a Kontakt file"));
            const auto library = program2(group(2, 0, "G", {}), zone(2, 0, "@m007Lib.nksF-0001005000A.wav", {}), {});
            expect(failure(kontakt2(library, false)).contains("protected"));
            const auto missing = program2(group(2, 0, "G", {}), zone(2, 0, "@d003AbcF-0001008000Gone.wav", {}), {});
            expect(failure(kontakt2(missing, false)).contains("Gone.wav"));
        }
        dir.deleteRecursively();
    }
};

static KontaktTests kontaktTests;
