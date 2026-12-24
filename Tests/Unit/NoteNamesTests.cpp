/*
  ==============================================================================

    NoteNamesTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    A sample's root note, from its file name (C3 = 60) or its metadata.

  ==============================================================================
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "Utils/InstrumentReaders.h"
#include "Utils/NoteNames.h"

class NoteNamesTests : public juce::UnitTest
{
public:
    NoteNamesTests() : juce::UnitTest("NoteNames", "RegionManager") {}

    void runTest() override
    {
        beginTest("The note in a file name");
        const std::pair<const char*, int> cases[] = {
            { "VOX-C1", 36 }, { "VOX-C2", 48 }, { "VOX-C3", 60 }, { "VOX-C4", 72 }, { "VOX-C5", 84 }, { "VOX-C6", 96 },
            { "Piano F#3 soft", 66 }, { "Pad_Db2", 49 }, { "Bass Cs2", 49 }, { "Bb2", 58 }, { "vox-c1", 36 },
            { "Cb3", 59 }, { "ChoirA3", 69 }, { "C-2", 0 }, { "Sub-C#-1", 13 }, { "G8", 127 }, { "A1 Bass E2", 52 },
            { "VOX-C1-2", 36 },
            { "Kick", -1 }, { "ABC3", -1 }, { "SP-B12", -1 }, { "Loop 120bpm Am", -1 }, { "A8", -1 }, { "1C3", -1 }, { "", -1 }
        };
        for (const auto& [name, note] : cases)
            expectEquals(sampleworks::noteFromFileName(name), note, name);

        beginTest("The root note in a WAV's metadata");
        using Wav = juce::WavAudioFormat;
        expectEquals(rootOfWavWith({}), -1);
        expectEquals(rootOfWavWith({ { "MidiUnityNote", "55" }, { "NumSampleLoops", "0" } }), 55);
        expectEquals(rootOfWavWith({ { "MidiUnityNote", "0" }, { "NumSampleLoops", "0" } }), -1);   // left unset
        // ACID beside an unset smpl (JUCE's writer always adds one)
        expectEquals(rootOfWavWith({ { "MidiUnityNote", "0" }, { Wav::acidRootSet, "1" }, { Wav::acidRootNote, "50" }, { Wav::acidBeats, "4" } }), 50);
        expectEquals(rootOfWavWith({ { "MidiUnityNote", "0" }, { Wav::acidBeats, "4" } }), -1);

        beginTest("The root note of an Apple Loop");
        juce::StringPairArray apple;
        apple.set(juce::AiffAudioFormat::appleRootNote, "57");
        expectEquals(sampleworks::instruments::rootNoteFromMetadata(apple), -1);
        apple.set(juce::AiffAudioFormat::appleRootSet, "1");
        expectEquals(sampleworks::instruments::rootNoteFromMetadata(apple), 57);
    }

private:
    /** Writes a WAV with this metadata, reads it back: its root note. */
    int rootOfWavWith(const std::unordered_map<juce::String, juce::String>& metadata)
    {
        juce::MemoryBlock block;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream>(block, false);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions().withSampleRate(44100.0).withNumChannels(1)
                                                      .withBitsPerSample(16).withMetadataValues(metadata));
        expect(writer != nullptr);
        if (writer == nullptr)
            return -2;
        juce::AudioBuffer<float> audio(1, 64);
        audio.clear();
        writer->writeFromAudioSampleBuffer(audio, 0, 64);
        writer.reset();
        sampleworks::instruments::ExtractedSample s;
        expect(sampleworks::instruments::loadAudioData(block, s));
        return s.rootNote;
    }
};

static NoteNamesTests noteNamesTests;
