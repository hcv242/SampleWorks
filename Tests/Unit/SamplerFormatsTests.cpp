/*
  ==============================================================================

    SamplerFormatsTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    Writes instruments of Logic, Kontakt 4.2 and up, the Akai MPCs, Korg,
    Kurzweil, Roland and Ensoniq samplers as ConvertWithMoss documents them,
    and reads them back: samples, mapping, levels, tuning and loops.

  ==============================================================================
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "Sampler/SamplerModel.h"
#include "Utils/InstrumentReaders.h"
#include <map>

using namespace sampleworks::instruments;

namespace
{
    /** A file made by setting parts of it. */
    struct Bin
    {
        explicit Bin(bool isBig = false) : big(isBig) {}
        std::vector<juce::uint8> d;
        size_t pos = 0;
        bool big;

        Bin& at(size_t p) { pos = p; return *this; }
        Bin& u8(int v) { if (d.size() <= pos) d.resize(pos + 1); d[pos++] = (juce::uint8) v; return *this; }
        Bin& number(juce::uint64 v, int n) { for (int i = 0; i < n; ++i) u8((int) (v >> (8 * (big ? n - 1 - i : i))) & 0xFF); return *this; }
        Bin& u16(int v) { return number((juce::uint64) (juce::int64) v, 2); }
        Bin& u32(juce::int64 v) { return number((juce::uint64) v, 4); }
        Bin& f32(float v) { juce::uint32 i; std::memcpy(&i, &v, 4); return u32(i); }
        Bin& text(const juce::String& s, int n = 0, char pad = 0)
        {
            const int length = (int) s.getNumBytesAsUTF8();
            for (int i = 0; i < juce::jmax(n, length); ++i)
                u8(i < length ? s.toRawUTF8()[i] : pad);
            return *this;
        }
        Bin& zeros(int n) { for (int i = 0; i < n; ++i) u8(0); return *this; }
        Bin& bin(const Bin& b) { for (auto v : b.d) u8(v); return *this; }
        Bin& size(size_t n) { if (d.size() < n) d.resize(n); return *this; }
        /** Samples of a wave. */
        Bin& wave(int n, float scale) { for (int i = 0; i < n; ++i) u16(juce::roundToInt(valueAt(i, scale) * 32768.0f)); return *this; }

        static float valueAt(int n, float scale) { return scale * std::sin((float) n * 0.05f); }
        juce::MemoryBlock block() const { return { d.data(), d.size() }; }
    };

    /** A Kontakt 6 instrument of four samples, written by ConvertWithMoss. */
    const char* const kKontakt6 =
        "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";

    juce::MemoryBlock fromBase64(const char* text)
    {
        juce::MemoryOutputStream out;
        juce::Base64::convertFromBase64(out, text);
        return out.getMemoryBlock();
    }
}

class SamplerFormatsTests : public juce::UnitTest
{
public:
    SamplerFormatsTests() : juce::UnitTest("Sampler formats import", "Integration") {}

    juce::File dir;
    using Samples = std::vector<ExtractedSample>;

    juce::File write(const juce::String& label, const juce::MemoryBlock& data)
    {
        const auto file = dir.getChildFile(label);
        file.getParentDirectory().createDirectory();
        file.replaceWithData(data.getData(), data.getSize());
        return file;
    }
    juce::File write(const juce::String& label, const Bin& b) { return write(label, b.block()); }
    juce::File write(const juce::String& label, const juce::String& text) { return write(label, juce::MemoryBlock(text.toRawUTF8(), text.getNumBytesAsUTF8())); }

    void writeWav(const juce::String& label, float scale, int length = 1000)
    {
        ExtractedSample s;
        s.audio.setSize(1, length);
        for (int n = 0; n < length; ++n)
            s.audio.setSample(0, n, Bin::valueAt(n, scale));
        const auto file = dir.getChildFile(label);
        file.getParentDirectory().createDirectory();
        expect(writeSampleAsWav(s, file).wasOk());
    }

    Samples read(const juce::File& file, ProgramChoice* choice = nullptr)
    {
        Samples got;
        const auto r = readInstrument(file, [&](ExtractedSample& s) { got.push_back(std::move(s)); return true; }, nullptr, choice);
        expect(r.wasOk(), file.getFileName() + ": " + r.getErrorMessage());
        return got;
    }

    juce::String failure(const juce::File& file)
    {
        const auto r = readInstrument(file, [](ExtractedSample&) { return true; });
        expect(r.failed(), file.getFileName());
        return r.getErrorMessage();
    }

    /** Cut short or with bytes changed, it fails or reads less, but does not crash. */
    void damage(const juce::File& file)
    {
        juce::MemoryBlock whole;
        file.loadFileAsData(whole);
        const auto bad = file.getSiblingFile("Bad" + file.getFileExtension());
        auto random = getRandom();
        for (int i = 0; i < 60; ++i)
        {
            auto data = whole;
            if (i < 20)
                data.setSize(whole.getSize() * (size_t) i / 20);
            else
                for (int n = 0; n < 8; ++n)
                    data[random.nextInt((int) juce::jmin((size_t) (i < 40 ? 600 : 200000), data.getSize()))] = (char) (random.nextBool() ? 0xFF : random.nextInt(256));
            bad.replaceWithData(data.getData(), data.getSize());
            readInstrument(bad, [](ExtractedSample&) { return true; });
        }
        bad.deleteFile();
        expect(true);
    }

    void expectZone(const ZoneMapping& z, int keyLow, int keyHigh, int velLow, int velHigh, int root, int cents)
    {
        expectEquals(z.keyLow, keyLow);
        expectEquals(z.keyHigh, keyHigh);
        expectEquals(z.velLow, velLow);
        expectEquals(z.velHigh, velHigh);
        expectEquals(z.root, root);
        expectEquals(z.tuneCents, cents);
    }

    void expectLoop(const ExtractedSample& s, int start, int end, int type = 0)
    {
        expectEquals(s.loopStart, start);
        expectEquals(s.loopEnd, end);
        expectEquals(s.loopType, type);
    }

    void expectWave(const ExtractedSample& s, int length, float scale, int from = 0, int channel = 0)
    {
        expectEquals(s.audio.getNumSamples(), length);
        if (s.audio.getNumSamples() > 20 && channel < s.audio.getNumChannels())
            expectWithinAbsoluteError(s.audio.getSample(channel, 20), Bin::valueAt(from + 20, scale), 1.0e-3f);
        else
            expect(false, "no samples");
    }

    bool has(const Samples& got, size_t count)
    {
        expectEquals((int) got.size(), (int) count);
        bool ok = got.size() == count;
        for (auto& s : got)
            ok = ok && ! s.zones.empty();
        expect(ok);
        return ok;
    }

    //==============================================================================
    void testExs(bool big)
    {
        beginTest(juce::String("Logic EXS24, ") + (big ? "big-endian" : "little-endian"));
        writeWav("Sampler Instruments/../Samples/Deep/One.wav", 0.5f);
        writeWav("Samples/Deep/Two.wav", 0.25f);
        Bin f(big);
        const auto block = [&](int type, const juce::String& label, Bin& data, size_t size)
        {
            data.size(size);
            f.u8(big ? 0 : 1).u8(1).u8(0).u8(type).u32((juce::int64) size).zeros(8).text(big ? "SOBT" : "TBOS").text(label, 64).bin(data);
        };
        const auto zone = [&](int options, int root, int low, int high, int group, int sample, bool loops)
        {
            Bin z(big);
            z.u8(options).u8(root).u8(-10).u8(25).u8(-3).u8(0).u8(low).u8(high).u8(0).u8(10).u8(90).u8(0);
            z.u32(100).u32(900).u32(300).u32(500).u32(0).u8(0).u8(loops ? 1 : 0).u8(0);
            z.at(80).u8(1).at(88).u32(group).u32(sample);
            block(1, "Zone", z, 96);
        };
        const auto group = [&](const juce::String& label, int previous, int selected, bool release)
        {
            Bin g(big);
            g.u8(-3).u8(0).u8(0).u8(0).u8(0).u8(0).u8(0).at(73).u8(release ? 1 : 0).at(80).u32(previous).u8(selected).size(92);
            block(2, label, g, 92);
        };
        const auto sample = [&](const juce::String& label)
        {
            Bin s(big);
            s.at(8).u32(44100).at(80).text("/Volumes/Old/Samples/Deep", 256).text(label, 256);
            block(3, label, s, 592);
        };
        zone(8, 60, 48, 72, 0, 0, true);
        zone(2, 60, 30, 31, 1, 1, false);
        zone(0, 60, 40, 41, 2, 1, false);
        group("Main", -1, 0, false);
        group("First", -1, 2, false);
        group("Release", -1, 0, true);
        sample("One.wav");
        sample("Two.wav");

        const auto file = write("Sampler Instruments/Test.exs", f);
        const auto got = read(file);
        if (has(got, 2))
        {
            expectWave(got[0], 800, 0.5f, 100);
            expectLoop(got[0], 200, 399);
            expectZone(got[0].zones[0], 48, 72, 10, 90, 60, 90);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.0, 1.0e-6);
            expectWithinAbsoluteError(got[0].zones[0].pan, 0.5, 1.0e-6);
            expectEquals((int) got[1].zones.size(), 2);     // untracked: one a key
            expectEquals(got[1].zones[1].root, 31);
            expectEquals(got[1].zones[1].roundRobin, 1);
        }
        damage(file);
    }

    //==============================================================================
    void testKontakt()
    {
        beginTest("Kontakt 6 instrument and monolith");
        const auto nki = fromBase64(kKontakt6);
        const juce::String low = juce::String::fromUTF8("Low \xc3\xa9.wav");
        const std::vector<juce::String> names { low, "Mid#1.wav", "Hit A.wav", "Hit B.wav" };
        for (size_t i = 0; i < names.size(); ++i)
            writeWav("K6/Test Samples/" + names[i], 0.1f * (float) (i + 1), 20000);
        const auto file = write("K6/Test.nki", nki);
        const auto check = [&](const Samples& got)
        {
            if (! has(got, 4))
                return;
            expectWave(got[0], 20000, 0.1f);
            expectLoop(got[0], 4000, 15999);
            expectEquals(got[0].loopCrossfade, 441);
            expectZone(got[0].zones[0], 20, 59, 1, 90, 45, 25);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.0, 1.0e-2);
            expectWave(got[1], 17500, 0.2f, 500);
            expectLoop(got[1], 5500, 9499, 1);
            expectEquals(got[2].zones[0].roundRobin, 1);
            expectEquals(got[3].zones[0].roundRobin, 2);
        };
        check(read(file));
        damage(file);

        Bin m;
        m.text("/\\ NI FC MTD  /\\").at(272).u32(5).u32(0).zeros(8).text("/\\ NI FC TOC  /\\", 0).size(904);
        const auto tocAt = (size_t) 288;
        m.at(tocAt).text("/\\ NI FC TOC /\\", 16);
        m.at(904);
        std::vector<juce::MemoryBlock> files;
        for (auto& n : names)
        {
            juce::MemoryBlock b;
            dir.getChildFile("K6/Test Samples/" + n).loadFileAsData(b);
            files.push_back(b);
        }
        files.push_back(nki);
        juce::int64 end = 0;
        for (size_t i = 0; i < files.size(); ++i)
        {
            const auto start = m.pos;
            const auto label = i < names.size() ? names[i] : juce::String("Test.nki");
            m.u32((juce::int64) i + 1).u32(0).zeros(16);
            for (int c = 0; c < label.length(); ++c)
                m.u16((int) label[c]);
            end += (juce::int64) files[i].getSize();
            m.at(start + 24 + 600 + 8).u32(end).u32(0);
        }
        m.zeros(8 + 16 + 16 + 592);
        juce::MemoryBlock whole = m.block();
        for (auto& b : files)
            whole.append(b.getData(), b.getSize());
        const auto monolith = write("Mono/Test.nki", whole);
        check(read(monolith));
        damage(monolith);

        beginTest("Kontakt 4.2 instrument");
        const auto text16 = [](Bin& b, const juce::String& s)
        {
            b.u32(s.length());
            for (int i = 0; i < s.length(); ++i)
                b.u16((int) s[i]);
        };
        const auto structure = [](const Bin& data, const Bin& children, int version)
        {
            Bin s;
            return s.u8(1).u16(version).u32(0).u32((juce::int64) data.d.size()).bin(data).u32((juce::int64) children.d.size()).bin(children);
        };
        const auto chunk = [](int id, const Bin& content) { return Bin().u16(id).u32((juce::int64) content.d.size()).bin(content); };

        Bin group;
        text16(group, "Strings");
        group.f32(0.5f).f32(0.0f).f32(1.0f).u8(1).u8(0).u8(0).zeros(15).u8(0).u8(0).zeros(40);
        Bin loops;
        loops.u16(1).u16(0x60).u32(1).u32(200).u32(300).u32(0).u8(1).f32(1.0f).u32(20).u8(0);
        Bin zone;
        zone.u32(0).u32(100).u32(0).u16(1).u16(100).u16(36).u16(60).zeros(8).u16(48).f32(1.0f).f32(-0.5f).f32(1.0f).u32(0).zeros(20);
        Bin program;
        text16(program, "P");
        program.zeros(8).u8(0).f32(1.0f).f32(0.0f).f32(1.0f).u8(1).u8(127).u8(0).u8(127).u16(-1).zeros(16).u8(0).zeros(20);
        const auto children = Bin().bin(chunk(0x33, Bin().u32(1).bin(structure(group, Bin(), 0x90))))
                                   .bin(chunk(0x34, Bin().u32(1).u32(0).bin(structure(zone, chunk(0x39, loops), 0x93))));
        Bin paths;
        paths.u32(0).u32(1).u32(2).u8(2);
        text16(paths, "Samples 4");
        paths.u8(4);
        text16(paths, "Pad.wav");
        const auto preset = Bin().bin(chunk(0x28, structure(program, children, 0x80))).bin(chunk(0x3D, paths));
        // FastLZ, with nothing compressed: runs of up to 32 bytes
        Bin packed;
        for (size_t i = 0; i < preset.d.size(); i += 32)
        {
            const auto n = juce::jmin((size_t) 32, preset.d.size() - i);
            packed.u8((int) n - 1);
            for (size_t k = 0; k < n; ++k)
                packed.u8(preset.d[i + k]);
        }
        Bin k4;
        k4.u32(0x7FA89012).u32((juce::int64) packed.d.size()).u16(0x110).at(186).u32((juce::int64) preset.d.size()).at(222).bin(packed);
        writeWav("Samples 4/Pad.wav", 0.5f);
        const auto four = write("Four.nki", k4);
        const auto got = read(four);
        if (has(got, 1))
        {
            expectWave(got[0], 900, 0.5f);
            expectLoop(got[0], 200, 499, 1);
            expectEquals(got[0].loopCrossfade, 20);
            expectZone(got[0].zones[0], 36, 60, 1, 100, 48, 0);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.02, 0.03);
            expectWithinAbsoluteError(got[0].zones[0].pan, -0.5, 1.0e-6);
            expectEquals(got[0].zones[0].group, juce::String("Strings"));
        }
        damage(four);

        beginTest("NCW samples: differences, fewer bits, as they are; mid and side");
        std::vector<int> left, right;
        for (int i = 0; i < 1100; ++i)
        {
            left.push_back(juce::roundToInt(Bin::valueAt(i, 0.4f) * 32768.0f));
            right.push_back(juce::roundToInt(Bin::valueAt(i, 0.003f) * 32768.0f));
        }
        Bin ncw;
        ncw.u32(0xD69EA801).u32(0x131).u16(2).u16(16).u32(48000).u32(1100).u32(120).u32(120 + 4 * 4).at(120);
        Bin blocks;
        for (int b = 0; b < 3; ++b)
        {
            ncw.u32((juce::int64) blocks.d.size());
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto value = [&](int i) { const auto& v = ch == 0 ? left : right; i += b * 512; return i < (int) v.size() ? v[(size_t) i] : 0; };
                const int width = b == 0 ? 12 : b == 1 && ch == 1 ? 9 : 16;
                const int packing = b == 0 ? width : width == 16 ? 0 : -width;
                blocks.u32(0x3E9A0C16).u32(value(0)).u16(packing).u16(b == 2 ? 1 : 0).u32(0);
                juce::uint64 held = 0;
                int have = 0;
                for (int i = 0; i < 512; ++i)
                {
                    const int v = packing > 0 ? (i < 511 ? value(i + 1) - value(i) : 0) : value(i);
                    held |= (juce::uint64) (v & ((1 << width) - 1)) << have;
                    for (have += width; have >= 8; have -= 8, held >>= 8)
                        blocks.u8((int) (held & 0xFF));
                }
            }
        }
        ncw.u32((juce::int64) blocks.d.size()).bin(blocks);
        const auto ncwFile = write("Sample.ncw", ncw);
        ExtractedSample s;
        expect(loadAudioFile(ncwFile, s));
        sampler::Program zones;
        expect(sampler::canLoad(ncwFile) && sampler::loadProgram(ncwFile, zones).wasOk());
        expectEquals((int) zones.zones.size(), 1);
        expectEquals(s.audio.getNumChannels(), 2);
        expectEquals(s.sampleRate, 48000.0);
        if (s.audio.getNumSamples() == 1100)
            for (int i : { 0, 1, 300, 511, 512, 800, 1023, 1024, 1099 })
            {
                const float l = (float) left[(size_t) i] / 32768.0f, r = (float) right[(size_t) i] / 32768.0f;
                expectWithinAbsoluteError(s.audio.getSample(0, i), i < 1024 ? l : l + r, 1.0e-6f);
                expectWithinAbsoluteError(s.audio.getSample(1, i), i < 1024 ? r : l - r, 1.0e-6f);
            }
        else
            expect(false, "length");
        for (size_t size = 0; size < ncw.d.size(); size += 97)
        {
            ExtractedSample cut;
            readNcw(ncw.d.data(), size, cut);
        }
    }

    //==============================================================================
    void testMpc()
    {
        beginTest("Akai MPC keygroups and drums (XML)");
        writeWav("Mpc/Bass.WAV", 0.5f);
        writeWav("Mpc/Kick.WAV", 0.25f);
        const auto layer = [](const juce::String& label, const juce::String& more)
        {
            return "<Layer number=\"1\"><Active>True</Active><Volume>0.353</Volume><Pan>1.0</Pan><SampleName>" + label + "</SampleName>" + more + "</Layer>";
        };
        const auto program = [](const juce::String& type, const juce::String& instruments)
        {
            return "<?xml version=\"1.0\" encoding=\"UTF-8\"?><MPCVObject><Version/><Program type=\"" + type + "\"><KeygroupNumKeygroups>1</KeygroupNumKeygroups>"
                   "<PadNoteMap><PadNote number=\"1\"><Note>37</Note></PadNote></PadNoteMap><Instruments>" + instruments + "</Instruments></Program></MPCVObject>";
        };
        const auto keygroup = "<LowNote>40</LowNote><HighNote>50</HighNote><ZonePlay>0</ZonePlay><TriggerMode>2</TriggerMode><Layers>"
            + layer("Bass", "<RootNote>46</RootNote><TuneCoarse>1</TuneCoarse><TuneFine>-20</TuneFine><VelStart>5</VelStart><VelEnd>99</VelEnd>"
                            "<SliceStart>100</SliceStart><SliceEnd>900</SliceEnd><SliceLoop>1</SliceLoop><SliceLoopStart>300</SliceLoopStart>")
            + layer("Kick", "<RootNote>46</RootNote>") + "</Layers>";
        const auto file = write("Mpc/Keys.xpm", program("Keygroup", "<Instrument number=\"1\">" + keygroup + "</Instrument><Instrument number=\"2\">" + keygroup + "</Instrument>"));
        auto got = read(file);
        if (has(got, 2))
        {
            expectWave(got[0], 800, 0.5f, 100);
            expectLoop(got[0], 200, 799);
            expectEquals((int) got[0].zones.size(), 1);   // (only one keygroup is in use)
            expectZone(got[0].zones[0], 40, 50, 5, 99, 45, 80);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -12.0, 1.0e-6);
            expectWithinAbsoluteError(got[0].zones[0].pan, 1.0, 1.0e-6);
            expectEquals(got[0].zones[0].roundRobin, 1);
            expectEquals(got[1].zones[0].roundRobin, 2);
        }
        damage(file);
        got = read(write("Mpc/Drums.xpm", program("Drum", "<Instrument number=\"1\"><TriggerMode>0</TriggerMode><Layers>" + layer("Kick", "<SliceLoop>1</SliceLoop>") + "</Layers></Instrument>")));
        if (has(got, 1))
        {
            expectZone(got[0].zones[0], 37, 37, 1, 127, 37, 0);
            expectEquals(got[0].loopStart, -1);
        }
        expect(failure(write("Mpc/Midi.xpm", program("MIDI", {}))).contains("no samples"));

        beginTest("Akai MPC project (JSON, compressed)");
        const juce::String json = R"({ "data": { "samples": [ { "name": "Bass", "metadata": { "rootNote": 49, "tune": 0.5 } } ], "tracks": [
            { "program": { "type": 5, "name": "Midi" } },
            { "program": { "type": 1, "name": "One", "transpose": 2, "keygroup": { "numKeygroups": 1 }, "drum": { "instruments": [
                { "lowNote": 30, "highNote": 60, "layersv": { "value0": { "sampleName": "Bass", "sampleFile": "Bass.WAV", "active": true, "pan": 0.5,
                  "volume": { "gainCoefficient": 0.5 }, "velocityStart": 1, "velocityEnd": 80,
                  "sliceInfo": { "Start": 0, "End": 1000, "LoopMode": 1, "LoopStart": 400, "LoopCrossfadeLength": 7 } } } } ] } } },
            { "program": { "type": 0, "name": "Two", "padNoteMap": { "noteForPad": { "value0": 50 } }, "drum": { "instruments": [
                { "layersv": [ { "sampleName": "Kick", "sampleFile": "Kick.WAV" } ] } ] } } } ] } })";
        const auto project = "ACVS\n3.4.0\nSerialisableProjectData\njson\nLinux\n" + json;
        writeWav("Mpc/Song_[ProjectData]/Bass.WAV", 0.5f);
        writeWav("Mpc/Song_[ProjectData]/Kick.WAV", 0.25f);
        juce::MemoryOutputStream packed;
        {
            juce::GZIPCompressorOutputStream zip(packed, 9, juce::GZIPCompressorOutputStream::windowBitsGZIP);
            zip.write(project.toRawUTF8(), project.getNumBytesAsUTF8());
        }
        const auto song = write("Mpc/Song.xpj", packed.getMemoryBlock());
        ProgramChoice choice;
        got = read(song, &choice);
        expectEquals(choice.count, 2);
        expectEquals(choice.name, juce::String("One"));
        if (has(got, 1))
        {
            expectZone(got[0].zones[0], 30, 60, 1, 80, 48, 250);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.02, 0.01);
            expectLoop(got[0], 400, 999);
            expectEquals(got[0].loopCrossfade, 7);
        }
        choice.wanted = -1;
        got = read(song, &choice);
        expectEquals(choice.index, 1);
        if (has(got, 1))
            expectZone(got[0].zones[0], 50, 50, 1, 127, 50, 0);
        expectEquals((int) read(song).size(), 2);

        beginTest("Akai MPC1000 program");
        Bin p1;
        p1.u32(0x2A04).text("MPC1000 PGM 1.00");
        p1.at(0x18).text("Kick", 16).u8(0).u8(100).u8(1).u8(64).u16(-50).u8(0);
        p1.at(0x18 + 24).text("Bass", 16).u8(0).u8(50).u8(65).u8(127).u16(0).u8(1);
        p1.at(0x18 + 0x8F).u8(100).u8(100);
        p1.size(0x2A04).at(0x2918).u8(36);
        const auto pgm = write("Mpc/Kit.pgm", p1);
        got = read(pgm);
        if (has(got, 2))
        {
            expectZone(got[0].zones[0], 36, 36, 1, 64, 36, -50);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, 0.0, 1.0e-6);
            expectWithinAbsoluteError(got[0].zones[0].pan, 1.0, 1.0e-6);
            expectWithinAbsoluteError(got[1].zones[0].volumeDb, -2.5, 0.01);
        }
        damage(pgm);

        beginTest("Akai MPC2000 program and sounds");
        const auto snd = [&](const juce::String& label, bool stereo, int tune, bool loops)
        {
            Bin s;
            s.u8(1).u8(4).text(label, 16, ' ').u8(0).u8(100).u8(tune).u8(stereo ? 1 : 0).u32(100).u32(900).u32(900).u32(500).u8(loops ? 1 : 0).u8(4).u16(22050);
            s.at(42).wave(1000, 0.5f);
            if (stereo)
                s.wave(1000, 0.25f);
            write("Mpc2000/" + label + ".SND", s);
        };
        snd("SNARE", true, 5, true);
        snd("HAT", false, 0, false);
        Bin p2;
        p2.u8(7).u8(4).u16(2).text("SNARE", 16, ' ').u8(0).text("HAT", 16, ' ').u8(0).u8(0x1E).u8(0).text("KIT", 16, ' ').u8(0).zeros(9 + 1 + 5);
        for (int i = 0; i < 64; ++i)
        {
            const auto start = p2.pos;
            p2.u8(i == 0 ? 0 : i == 1 ? 1 : 0xFF).u8(i == 0 ? 2 : 0).u8(80).u8(36).u8(100).u8(34).zeros(3).u16(i == 0 ? -10 : 0);
            p2.at(start).zeros(0);
            p2.size(start + 25).at(start + 25);
        }
        for (int i = 0; i < 64; ++i)
            p2.u8(0).u8(0).u8(i == 0 ? 50 : 100).u8(50).u8(0).u8(0);
        p2.zeros(4);
        for (int i = 0; i < 64; ++i)
            p2.u8(35 + i);
        const auto kit = write("Mpc2000/KIT.PGM", p2);
        got = read(kit);
        if (has(got, 2))
        {
            expectEquals(got[0].audio.getNumChannels(), 2);
            expectEquals(got[0].sampleRate, 22050.0);
            expectWave(got[0], 800, 0.5f, 100);
            expectWave(got[0], 800, 0.25f, 100, 1);
            expectLoop(got[0], 300, 799);
            expectZone(got[0].zones[0], 35, 35, 1, 79, 35, -50);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.02, 0.01);
            expectEquals((int) got[1].zones.size(), 2);
            expectZone(got[1].zones[0], 35, 35, 80, 127, 35, 0);   // the other pad's, struck harder
            expectZone(got[1].zones[1], 36, 36, 1, 127, 36, 0);
        }
        damage(kit);
    }

    //==============================================================================
    void testKorg()
    {
        beginTest("Korg multisamples (KMP, KSF, KSC)");
        const auto ksf = [&](const juce::String& file, const juce::String& label, float scale, int attributes)
        {
            Bin s(true);
            s.text("SMP1").u32(32).text(label, 16, ' ').u32(0).u32(200).u32(200).u32(800);
            s.text("SMD1").u32(12 + 2000).u32(48000).u8(attributes).u8(0).u8(1).u8(16).u32(1000).wave(1000, scale);
            write("Korg/BANK/" + file, s);
        };
        const auto kmp = [&](const juce::String& file, const juce::String& label, const std::vector<juce::String>& samples)
        {
            Bin k(true);
            k.text("MSP1").u32(18).text(label, 16, ' ').u8((int) samples.size()).u8(1);
            k.text("RLP1").u32((juce::int64) samples.size() * 18);
            for (size_t i = 0; i < samples.size(); ++i)
                k.u8(48 + (int) i * 12).u8(i + 1 == samples.size() ? 127 : 59).u8(-7).u8(-99).u8(64).u8(0).text(samples[i], 12);
            return write("Korg/BANK/" + file, k);
        };
        ksf("L0.KSF", "Piano C3      -L", 0.5f, 0);
        ksf("R0.KSF", "Piano C3      -R", 0.25f, 0);
        ksf("L1.KSF", "Piano C4      -L", 0.4f, 0x81);
        ksf("R1.KSF", "Piano C4      -R", 0.2f, 0x81);
        const auto side = kmp("PIANO_L.KMP", "Piano         -L", { "L0.KSF", "L1.KSF" });
        kmp("PIANO_R.KMP", "Piano         -R", { "R0.KSF", "R1.KSF" });
        kmp("OTHER.KMP", "Other", { "SKIPPEDSAMPL", "L1.KSF" });
        const auto list = write("Korg/BANK.KSC", juce::String("#KORG Script Version 1.0\r\nPIANO_L.KMP\r\nPIANO_R.KMP\r\nOTHER.KMP\r\n"));
        ProgramChoice choice;
        auto got = read(list, &choice);
        expectEquals(choice.count, 2);
        expectEquals(choice.name, juce::String("Piano"));
        if (has(got, 2))
        {
            expectEquals(got[0].audio.getNumChannels(), 2);
            expectEquals(got[0].name, juce::String("Piano C3"));
            expectWave(got[0], 1000, 0.5f);
            expectWave(got[0], 1000, 0.25f, 0, 1);
            expectLoop(got[0], 200, 799);
            expectZone(got[0].zones[0], 0, 59, 1, 127, 48, -7);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.0, 1.0e-6);
            expectZone(got[1].zones[0], 60, 127, 1, 127, 60, -7);
            expectWithinAbsoluteError(got[1].zones[0].volumeDb, 6.0, 1.0e-6);   // boosted by 12
            expectEquals(got[1].loopStart, -1);
        }
        choice.wanted = 1;
        got = read(list, &choice);
        if (has(got, 1))
            expectZone(got[0].zones[0], 60, 127, 1, 127, 60, -7);
        expectEquals((int) read(side).size(), 2);
        damage(side);

        beginTest("Korg wavestate and modwave multisample");
        writeWav("Korg/Vox.wav", 0.5f);
        Bin sample;
        sample.u8(0x0A).u8(7).text("Vox.wav").u8(0x10).u8(100).u8(0x18).u8(0xAC).u8(2).u8(0x20).u8(0x83).u8(7);   // start 100, loop 300 to 899
        Bin zone;
        zone.u8(0x0A).u8((int) sample.d.size()).bin(sample).u8(0x10).u8(48).u8(0x18).u8(72).u8(0x20).u8(60).u8(0x35).f32(25.0f).u8(0x3D).f32(-50.0f).u8(0x45).f32(-50.0f);
        Bin message;
        message.u8(0x0A).u8(3).text("Vox").u8(0x2A).u8((int) zone.d.size()).bin(zone);
        Bin whole;
        whole.text("Korg").u32(2).zeros(2).u32(3).zeros(3).u32((juce::int64) message.d.size()).bin(message);
        const auto vox = write("Korg/Vox.korgmultisample", whole);
        got = read(vox);
        if (has(got, 1))
        {
            expectWave(got[0], 800, 0.5f, 100);
            expectLoop(got[0], 200, 799);
            expectZone(got[0].zones[0], 48, 72, 1, 127, 60, 25);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.0, 1.0e-6);
        }
        damage(vox);
    }

    //==============================================================================
    void testKurzweil()
    {
        beginTest("Kurzweil programs, stepped through in the Sampler");
        Bin objects(true);
        const auto object = [&](int type, int id, const juce::String& label, const Bin& data)
        {
            Bin o(true);
            const int padded = label.length() / 2 * 2 + 2;
            o.u16((type << 10) | id).u16(0).u16(2 + padded).text(label, padded).bin(data);
            while (o.d.size() % 4 != 0)
                o.u8(0);
            objects.u32(-(juce::int64) o.d.size() - 4).bin(o);
        };
        const auto program = [&](int id, const juce::String& label, int keymap, int velocities)
        {
            Bin p(true);
            p.u8(8).u8(2).u8(1).zeros(13);
            p.u8(9).zeros(3).u8(30).u8(90).u8(velocities).zeros(9);
            p.u8(64).u8(0x7F).u8(-12).zeros(9).u16(keymap).zeros(18);
            object(36, id, label, p.u16(0));
        };
        program(200, "Piano", 200, 0);
        program(201, "Quiet", 200, 4);        // up to mf
        program(202, "ROM", 5, 0);            // not in the file: not listed
        Bin keymap(true);
        keymap.u16(200).u16(0x13).u16(0).u16(100).u16(127).u16(5);
        for (int level = 0; level < 8; ++level)
            keymap.u16((8 - level) * 2);
        for (int i = 0; i < 128; ++i)
            keymap.u16(i < 48 ? 0 : 25).u16(200).u8(i < 48 ? 1 : 3);
        object(37, 200, "Map", keymap);
        Bin sample(true);
        sample.u16(1).u16(3).u16(8).u8(1).u8(0).u32(0);
        for (int h = 0; h < 4; ++h)
            sample.u8(48 + h / 2 * 12).u8(h < 2 ? 0x70 : 0xF0).u8(-12).u8(0).u32(0).u32(h * 1000).u32(0).u32(h * 1000 + 300).u32(h * 1000 + 999).u32(0).u32(22676);
        object(38, 200, "Grand", sample);

        Bin f(true);
        f.text("PRAM").u32((juce::int64) (32 + objects.d.size() + 4)).at(32).bin(objects).u32(0).wave(1000, 0.5f).wave(1000, 0.25f).wave(1000, 0.4f).wave(1000, 0.2f);
        const auto file = write("Bank.krz", f);
        ProgramChoice choice;
        const auto got = read(file, &choice);
        expectEquals(choice.count, 2);
        if (has(got, 2))
        {
            expectEquals(got[0].audio.getNumChannels(), 2);
            expectEquals(got[0].sampleRate, 44100.0);
            expectWave(got[0], 1000, 0.5f);
            expectWave(got[0], 1000, 0.25f, 0, 1);
            expectLoop(got[0], 300, 999);
            expectZone(got[0].zones[0], 30, 59, 1, 127, 48, -1200);
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -6.0, 1.0e-6);
            expectWave(got[1], 1000, 0.4f);
            expectEquals(got[1].loopStart, -1);
            expectZone(got[1].zones[0], 60, 90, 1, 127, 60, -1175);
        }
        damage(file);

        sampler::Program loaded;
        expect(sampler::canLoad(file));
        expect(sampler::loadProgram(file, loaded).wasOk());
        expectEquals(loaded.name, juce::String("Bank Piano"));
        expectEquals(loaded.sourceCount, 2);
        expect(sampler::loadProgram(file, loaded, nullptr, -1).wasOk());
        expectEquals(loaded.name, juce::String("Bank Quiet"));
        expectEquals(loaded.sourceIndex, 1);
        expectEquals((int) loaded.zones.size(), 2);
        if (! loaded.zones.empty())
            expectEquals(loaded.zones[0].velHigh, 63);
    }

    //==============================================================================
    void testRoland()
    {
        beginTest("Roland S-7xx floppies, a set of two");
        const auto header = [](int number)
        {
            Bin f;
            f.at(4).text("S770 MR25A").at(0x100).u8(number).u8(1).at(0x108).u16(0).u16(1).u16(1).u16(2).at(0x180).text("SET", 16, ' ').size(0x1F800);
            return f;
        };
        auto f = header(0);
        f.at(0x8E00).text("PNO:Grand", 16, ' ').u8(0).u8(127).u8(0).u8(127).zeros(4).u8(1).u8(0).u8(10);
        f.at(0x8E00 + 32);
        for (int k = 0; k < 88; ++k)
            f.u8(k >= 27 && k < 40 ? 0 : 0xFF);                              // keys 48 to 60
        f.at(0x10E00).text("Partial", 16, ' ').at(0x10E00 + 28).u8(0).u8(127).u8(127).at(0x10E00 + 44).u8(16).u8(0).u8(0);
        for (int slot = 0; slot < 4; ++slot)
        {
            f.at((size_t) (0x10E00 + 16 + slot * 16));
            if (slot < 2)
                f.u16(slot).u8(8).u8(64).u8(0).u8(0).u8(-5).u8(slot == 0 ? 1 : 100).u8(0).u8(slot == 0 ? 99 : 127).u8(0);
            else
                f.u16(-1).u8(8).u8(127).u8(0).u8(0).u8(0).u8(1).u8(0).u8(127).u8(0);
        }
        for (int s = 0; s < 2; ++s)
            f.at((size_t) (0x18E00 + s * 48)).text(s == 0 ? "Soft" : "Hard", 16, ' ').u32(100 << 8).u32(300 << 8).u32(899 << 8).u32(0).u32(0)
             .u8(s == 0 ? 0 : 2).u8(1).u8(0).u8(0).u16(s * 256).u16(1).u8(s == 0 ? 1 : 3).u8(60).zeros(2);
        f.at(0x1F800).wave(1000, 0.5f).size(0x1F800 + 0x2400 * 4);
        auto second = header(1);
        second.at(0x1F800).wave(1000, 0.25f).size(0x1F800 + 0x2400 * 4);
        const auto file = write("Roland/Disk 1.img", f);
        expect(failure(file).contains("missing"));
        const auto file2 = write("Roland/Disk 2.img", second);
        ProgramChoice choice;
        const auto got = read(file, &choice);
        expectEquals(choice.count, 1);
        expectEquals(choice.name, juce::String("PNO:Grand"));
        if (has(got, 2))
        {
            expectEquals(got[0].name, juce::String("Soft"));
            expectWave(got[0], 800, 0.5f, 100);
            expectLoop(got[0], 200, 799);
            expectZone(got[0].zones[0], 36, 48, 1, 99, 60, 1205);     // an octave up
            expectWithinAbsoluteError(got[0].zones[0].volumeDb, -5.95, 0.01);
            expectWithinAbsoluteError(got[0].zones[0].pan, 0.5, 1.0e-6);
            expectWave(got[1], 800, 0.25f, 100);
            expectEquals(got[1].sampleRate, 22050.0);
            expectEquals(got[1].loopStart, -1);
            expectZone(got[1].zones[0], 36, 48, 100, 127, 60, 1205);
        }
        expect(failure(file2).contains("open the first one"));
        damage(file);
    }

    //==============================================================================
    void testEnsoniq()
    {
        beginTest("Ensoniq disks and instruments");
        constexpr size_t block = 512;
        // The instrument: two layers of one recording and its copy, two patches
        Bin in(true);
        const auto label = [&in](const juce::String& s) { for (int i = 0; i < 12; ++i) in.u8(i < s.length() ? (int) s[i] : ' ').u8(0); };
        const auto size = [&in](int n) { in.u16((n & 0xFFF) << 4).u16((n >> 12) << 4); };
        const auto offset = [&in](size_t pos, int n) { in.at(pos).u8(n >> 12).u8(0).u8(n >> 4).u8((n >> 20 << 4) | (n & 15)); };
        const auto place = [&in](size_t pos, int n) { const auto v = (juce::uint32) n << 9; in.at(pos); for (int s = 24; s >= 0; s -= 8) in.u8((int) (v >> s) & 0xFF).u8(0); };
        in.at(10);
        label("ORGAN");
        in.at(44).u8(1).at(46).u8(3).at(48).u8(1).at(52).u8(0xFF).at(62).u8(21).at(64).u8(108).at(66).u8(-12);
        constexpr int layer1 = 700, layer2 = 1000, wave1 = 1300, wave2 = wave1 + 0x120 + 2000;
        offset(100, layer1);
        offset(104, layer2);
        offset(132 + 4, wave1);
        offset(132 + 8, wave2);
        for (int l = 0; l < 2; ++l)
        {
            const auto at = (size_t) (l == 0 ? layer1 : layer2);
            in.at(at);
            size(48 + 88 * 2);
            in.at(at + 10);
            label(l == 0 ? "LOWER" : "UPPER");
            in.at(at + 40).u8(l == 0 ? 0 : 64).at(at + 42).u8(127);
            for (int k = 0; k < 88; ++k)
                in.at(at + 48 + (size_t) k * 2).u8(k >= 27 && k <= 39 ? l + 1 : 0);
        }
        for (int w = 0; w < 2; ++w)
        {
            const auto at = (size_t) (w == 0 ? wave1 : wave2);
            in.at(at);
            size(w == 0 ? 0x120 + 2000 : 0x120);
            in.at(at + 10);
            label("PIPE");
            in.at(at + 34).u8(w == 0 ? 0 : 1).at(at + 170).u8(60).at(at + 182).u8(64).at(at + 208).u8(127).at(at + 220).u8(w == 0 ? 1 : 8)
              .at(at + 238).u8(w == 0 ? 2 : 0).at(at + 272).u8(20).at(at + 274).u8(50).at(at + 276).u8(55);
            place(at + 240, 100);
            place(at + 248, 899);
            place(at + 256, 300);
            place(at + 264, 899);
            in.size(at + 0x120);
        }
        in.at((size_t) wave1 + 0x120).wave(1000, 0.5f);
        while (in.d.size() % block != 0)
            in.at(in.d.size()).u8(0);
        const auto blocks = in.d.size() / block;

        Bin f(true);
        f.size(block * 40);
        f.at(block).u8(0).u8(0x80).u8(1).at(block + 10).u32(512).at(block + 38).text("ID").at(block * 2 + 28).text("OS");
        const auto entry = [&f](size_t at, int type, const juce::String& n, int count, int together, int first)
        {
            f.at(at).u8(0).u8(type).text(n, 12, ' ').u16(count).u16(together).u32(first);
        };
        entry(block * 3, 1, "OS", 1, 1, 30);
        entry(block * 3 + 26, 2, "SOUNDS", 2, 2, 8);
        f.at(block * 5 - 2).text("DR").at(block * 10 - 2).text("DR");
        entry(block * 8, 3, "ORGAN FILE", (int) blocks, 2, 12);
        // Its first two blocks are together, the others apart
        size_t last = 13;
        for (size_t b = 0; b < blocks; ++b)
        {
            const auto to = b < 2 ? 12 + b : 14 + b * 2;
            f.at(to * block);
            for (size_t i = 0; i < block; ++i)
                f.u8(in.d[b * block + i]);
            if (b >= 2)
                f.at(block * 5 + last * 3).number(to, 3);
            f.at(block * 5 + to * 3).number(1, 3);
            last = b >= 2 ? to : 13;
        }
        const auto file = write("Ensoniq.img", f);
        const auto check = [&](const juce::File& from)
        {
            ProgramChoice choice;
            auto got = read(from, &choice);
            expectEquals(choice.count, 2);
            expectEquals(choice.name, juce::String("ORGAN P1"));
            if (has(got, 1))
            {
                expectWave(got[0], 800, 0.5f, 100);
                expectEquals(got[0].sampleRate, 31250.0);
                expectLoop(got[0], 200, 799);
                expectZone(got[0].zones[0], 50, 55, 1, 127, 60, -1150);
                expectWithinAbsoluteError(got[0].zones[0].pan, -1.0, 1.0e-6);
                expectEquals(got[0].zones[0].group, juce::String("LOWER"));
            }
            choice.wanted = 1;
            got = read(from, &choice);
            if (has(got, 2))
            {
                expectEquals(got[1].loopStart, -1);
                expectZone(got[1].zones[0], 50, 55, 64, 127, 60, -1150);
                expectWave(got[1], 800, 0.5f, 100);
            }
        };
        check(file);
        damage(file);

        Bin efe(true);
        efe.text("\r\n").text("Eps File:", 16, ' ').text("ORGAN", 12, ' ').text("Instr", 17, ' ').text("\r\n").u8(26).at(0x34).u16((int) blocks).u16((int) blocks).size(block).at(block).bin(in);
        const auto single = write("Organ.efe", efe);
        check(single);
        damage(single);

        // An image with the empty blocks left out
        Bin ede(true);
        ede.text("\r\n").at(78).text("\r\n").at(157).text("\r\n").u8(26);
        ede.size(block);
        ede.at(510).u16(3).at(block);
        for (size_t b = 0; b < 40; ++b)
            if (std::all_of(f.d.begin() + (std::ptrdiff_t) (b * block), f.d.begin() + (std::ptrdiff_t) ((b + 1) * block), [](auto v) { return v == 0; }))
                ede.d[160 + b / 8] |= (juce::uint8) (0x80 >> (b % 8));
            else
                for (size_t i = 0; i < block; ++i)
                    ede.u8(f.d[b * block + i]);
        check(write("Ensoniq.ede", ede));
    }

    void runTest() override
    {
        dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("SampleWorksSamplerFormatsTests").getNonexistentSibling();
        dir.createDirectory();
        testExs(false);
        testExs(true);
        testKontakt();
        testMpc();
        testKorg();
        testKurzweil();
        testRoland();
        testEnsoniq();
        dir.deleteRecursively();
    }
};

static SamplerFormatsTests samplerFormatsTests;
