/*
  ==============================================================================

    SrJv80Tests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    Builds a synthetic SR-JV80 wave ROM (no Roland data) following the
    documented layout, scrambles it, and reads it back: samples, root keys,
    loops, multisample groups and the differential PCM.

  ==============================================================================
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "Utils/InstrumentReaders.h"
#include <cmath>

using namespace sampleworks::instruments;

class SrJv80Tests : public juce::UnitTest
{
public:
    SrJv80Tests() : juce::UnitTest("SR-JV80 wave ROM", "Integration") {}

    void runTest() override
    {
        beginTest("Scrambling round-trips");
        {
            std::vector<juce::uint8> plain(0x200000);
            juce::Random rng(42);
            for (auto& b : plain) b = (juce::uint8) rng.nextInt(256);
            auto rom = scrambleSrJv80(plain.data(), plain.size());
            expect(rom != plain);
            expect(descrambleSrJv80(rom.data(), rom.size()) == plain);
        }

        beginTest("Samples, roots, loops, groups and PCM");
        {
            const int size = 0x100000;
            std::vector<juce::uint8> img(size, 0);
            std::memcpy(img.data(), "Roland JV80 ", 12);
            std::memcpy(img.data() + 0x20, "SYNTH1", 6);
            struct S { int start, loop, len, root; };
            // roots 48, 60, 72 rise: one multisample; 60 again starts a second
            const S s[] = { { 0x10000, 0x10100, 0x400, 48 }, { 0x20000, 0x20200, 0x400, 60 },
                            { 0x30000, 0x30000, 0x400, 72 }, { 0x40000, 0x40400 - 1, 0x400, 60 } };
            const int count = 4, table = 0x100;
            img[0x60] = 0; img[0x61] = count;
            img[0x80] = 0; img[0x81] = 0; img[0x82] = (juce::uint8) (table >> 8); img[0x83] = (juce::uint8) table;
            auto put24 = [&](int at, int v) { img[(size_t) at] = (juce::uint8) (v >> 16); img[(size_t) at + 1] = (juce::uint8) (v >> 8); img[(size_t) at + 2] = (juce::uint8) v; };

            // Encode a sine as deltas: exponent 3 in every nibble, deltas in steps of 8
            std::vector<std::vector<float>> expected(count);
            for (int i = 0; i < count; ++i)
            {
                const auto e = table + i * 0x12;
                put24(e + 1, s[i].start); put24(e + 4, s[i].loop); put24(e + 7, s[i].start + s[i].len - 1);
                img[(size_t) e + 0x0D] = (juce::uint8) s[i].root;
                int value = 0;
                for (int n = 0; n < s[i].len; ++n)
                {
                    const int a = s[i].start + n;
                    img[(size_t) (a >> 5)] = 0x33;
                    const int target = (int) std::lround(std::sin(n * 0.05 * (i + 1)) * 100000.0);
                    const int delta = juce::jlimit(-128, 127, (target - value) / 8);
                    img[(size_t) a] = (juce::uint8) (juce::int8) delta;
                    value += delta * 8;
                    expected[(size_t) i].push_back((float) value / (float) (1 << 18));
                }
            }

            auto rom = scrambleSrJv80(img.data(), img.size());
            auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("SrJv80Test").getNonexistentSibling();
            dir.createDirectory();
            auto file = dir.getChildFile("board.bin");
            file.replaceWithData(rom.data(), rom.size());
            expect(isSrJv80Rom(file));

            std::vector<ExtractedSample> got;
            auto r = readInstrument(file, [&](ExtractedSample& x) { got.push_back(std::move(x)); return true; });
            expect(r.wasOk(), r.getErrorMessage());
            expectEquals((int) got.size(), count);
            if ((int) got.size() == count)
            {
                expectEquals(got[0].name, juce::String("SYNTH1 0001"));
                expectEquals(got[0].sampleRate, 32000.0);
                for (int i = 0; i < count; ++i)
                {
                    expectEquals(got[(size_t) i].rootNote, s[i].root);
                    expectEquals(got[(size_t) i].audio.getNumSamples(), s[i].len);
                    float err = 0;
                    for (int n = 0; n < s[i].len; ++n)
                        err = std::max(err, std::abs(got[(size_t) i].audio.getSample(0, n) - expected[(size_t) i][(size_t) n]));
                    expect(err < 1e-6f, "PCM of sample " + juce::String(i));
                }
                expectEquals(got[0].loopStart, 0x100);
                expectEquals(got[0].loopEnd, 0x3FF);
                expectEquals(got[3].loopStart, -1);     // a loop start on the end sample: no loop
                expectEquals(got[2].loopStart, 0);
                expectEquals(got[0].zones[0].group, juce::String("Wave 001"));
                expectEquals(got[2].zones[0].group, juce::String("Wave 001"));
                expectEquals(got[3].zones[0].group, juce::String("Wave 002"));
                expectEquals(got[0].zones[0].keyLow, 0);   expectEquals(got[0].zones[0].keyHigh, 54);
                expectEquals(got[1].zones[0].keyLow, 55);  expectEquals(got[1].zones[0].keyHigh, 66);
                expectEquals(got[2].zones[0].keyLow, 67);  expectEquals(got[2].zones[0].keyHigh, 127);
                expectEquals(got[3].zones[0].keyLow, 0);   expectEquals(got[3].zones[0].keyHigh, 127);
            }

            // An already descrambled dump reads the same
            auto plainFile = dir.getChildFile("plain.rom");
            plainFile.replaceWithData(img.data(), img.size());
            int n = 0;
            r = readInstrument(plainFile, [&](ExtractedSample&) { ++n; return true; });
            expect(r.wasOk()); expectEquals(n, count);

            // Random data is refused
            std::vector<juce::uint8> junk(size, 0xA5);
            auto junkFile = dir.getChildFile("junk.bin");
            junkFile.replaceWithData(junk.data(), junk.size());
            expect(readInstrument(junkFile, [](ExtractedSample&) { return true; }).failed());
            dir.deleteRecursively();
        }
    }
};

static SrJv80Tests srJv80Tests;
