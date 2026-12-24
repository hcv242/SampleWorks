/*
  ==============================================================================

    AIFFRoundTripTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2026 ZQ SFX

    Integration tests for AIFF (.aif/.aiff) open + save support. AIFF is
    lossless PCM, so round-trips are checked sample-by-sample within
    quantization tolerance. JUCE's AIFF writer supports 8/16/24-bit only;
    a 32-bit(-float) request must be written as 24-bit, not fail.
    Compressed AIFF-C (.aifc) is read only, through libsndfile.

  ==============================================================================
*/

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "Audio/AudioFileManager.h"
#include "TestAudioFiles.h"

namespace
{
juce::File makeTempFile(const juce::String& name)
{
    return juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("SampleWorksAIFFTests")
        .getChildFile(name);
}

// Reports the bit depth a reader sees for the given file, or -1 on failure.
int readBitDepth(const juce::File& file)
{
    juce::AudioFormatManager manager;
    manager.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader(manager.createReaderFor(file));
    return reader != nullptr ? static_cast<int>(reader->bitsPerSample) : -1;
}
} // namespace

//==============================================================================
class AIFFRoundTripTests : public juce::UnitTest
{
public:
    AIFFRoundTripTests() : juce::UnitTest("AIFF Round Trip", "Integration") {}

    void runTest() override
    {
        testGates();
        testLosslessRoundTrip(16, 2.0f / 32767.0f);
        testLosslessRoundTrip(24, 2.0f / 8388607.0f);
        testLosslessRoundTrip(8, 2.0f / 127.0f);
        test32FloatClamp();
        testAifSpelling();
       #if SAMPLEWORKS_HAVE_SNDFILE
        testCompressedAifcLoads();
       #endif
    }

private:
    void testGates()
    {
        beginTest("AIFF gates: openable and writable on all platforms");

        const auto wildcard = AudioFileManager::getSupportedExtensions();
        expect(wildcard.contains("*.aif"),  "wildcard has *.aif: " + wildcard);
        expect(wildcard.contains("*.aiff"), "wildcard has *.aiff: " + wildcard);

        const juce::File base("/nonexistent/dir");
        expect(AudioFileManager::isSupportedAudioFile(base.getChildFile("a.aif")));
        expect(AudioFileManager::isSupportedAudioFile(base.getChildFile("a.aiff")));
        expect(AudioFileManager::isSupportedAudioFile(base.getChildFile("A.AIFF")),
               "extension check is case-insensitive");
       #if SAMPLEWORKS_HAVE_SNDFILE
        expect(AudioFileManager::isSupportedAudioFile(base.getChildFile("a.aifc")),
               "AIFF-C opens through libsndfile");
       #else
        expect(! AudioFileManager::isSupportedAudioFile(base.getChildFile("a.aifc")),
               "AIFF-C is not advertised without libsndfile");
       #endif

        expect(AudioFileManager::canWriteFormat(".aif"));
        expect(AudioFileManager::canWriteFormat("aiff"));
        expect(! AudioFileManager::canWriteFormat("aifc"), "AIFF-C is read only");
    }

    void testLosslessRoundTrip(int bitDepth, float tolerance)
    {
        beginTest("AIFF " + juce::String(bitDepth) + "-bit save/load round trip");

        const double sampleRate = 48000.0;
        auto original = TestAudio::createSineWave(440.0, 0.5f, sampleRate, 1.0, 2);

        auto file = makeTempFile("roundtrip_" + juce::String(bitDepth) + ".aiff");
        file.getParentDirectory().createDirectory();
        file.deleteFile();

        AudioFileManager mgr;
        expect(mgr.saveAudioFile(file, original, sampleRate, bitDepth, 0),
               "save succeeds: " + mgr.getLastError());

        expect(mgr.isValidAudioFile(file), "file validates: " + mgr.getLastError());
        expectEquals(readBitDepth(file), bitDepth, "file has requested bit depth");

        juce::AudioBuffer<float> decoded;
        expect(mgr.loadIntoBuffer(file, decoded), "load succeeds: " + mgr.getLastError());
        expectEquals(decoded.getNumChannels(), original.getNumChannels());
        expectEquals(decoded.getNumSamples(), original.getNumSamples(),
                     "AIFF is PCM: sample count is exact");

        // Sample-by-sample within quantization error of the write depth.
        float maxDiff = 0.0f;
        for (int ch = 0; ch < original.getNumChannels(); ++ch)
        {
            const float* a = original.getReadPointer(ch);
            const float* b = decoded.getReadPointer(ch);
            for (int i = 0; i < original.getNumSamples(); ++i)
                maxDiff = juce::jmax(maxDiff, std::abs(a[i] - b[i]));
        }
        expect(maxDiff <= tolerance,
               "max sample error " + juce::String(maxDiff, 8)
                   + " within quantization tolerance " + juce::String(tolerance, 8));
    }

    void test32FloatClamp()
    {
        beginTest("AIFF 32-bit request is written as 24-bit, not rejected");

        const double sampleRate = 44100.0;
        auto original = TestAudio::createSineWave(440.0, 0.5f, sampleRate, 0.5, 1);

        auto file = makeTempFile("clamp_32.aiff");
        file.getParentDirectory().createDirectory();
        file.deleteFile();

        AudioFileManager mgr;
        expect(mgr.saveAudioFile(file, original, sampleRate, 32, 0),
               "32-bit request succeeds via clamp: " + mgr.getLastError());
        expectEquals(readBitDepth(file), 24, "written file is 24-bit");
    }

    void testAifSpelling()
    {
        beginTest("Short .aif spelling round trip");

        const double sampleRate = 44100.0;
        auto original = TestAudio::createSineWave(440.0, 0.5f, sampleRate, 0.5, 2);

        auto file = makeTempFile("spelling.aif");
        file.getParentDirectory().createDirectory();
        file.deleteFile();

        AudioFileManager mgr;
        expect(mgr.saveAudioFile(file, original, sampleRate, 16, 0),
               ".aif save succeeds: " + mgr.getLastError());

        juce::AudioBuffer<float> decoded;
        expect(mgr.loadIntoBuffer(file, decoded), ".aif load succeeds: " + mgr.getLastError());
        expectEquals(decoded.getNumSamples(), original.getNumSamples());
    }

   #if SAMPLEWORKS_HAVE_SNDFILE
    void testCompressedAifcLoads()
    {
        beginTest("Compressed AIFF-C (mu-law) loads with the right samples");

        // G.711 mu-law codes and the 16-bit values they stand for.
        const juce::uint8 codes[] = { 0xff, 0x80, 0x00, 0x8f, 0x0f, 0xf0 };
        const int values[]        = { 0, 32124, -32124, 16764, -16764, 120 };
        const int numCodes = juce::numElementsInArray(codes);
        const int numFrames = 6000;   // longer than one 4096-frame read

        // Written by hand so the test does not rely on libsndfile's own writer.
        juce::MemoryOutputStream body;
        body.write("AIFC", 4);

        body.write("FVER", 4);
        body.writeIntBigEndian(4);
        body.writeIntBigEndian(static_cast<int>(0xA2805140));

        const juce::uint8 rate44100[10] = { 0x40, 0x0e, 0xac, 0x44, 0, 0, 0, 0, 0, 0 };
        body.write("COMM", 4);
        body.writeIntBigEndian(24);
        body.writeShortBigEndian(1);           // channels
        body.writeIntBigEndian(numFrames);
        body.writeShortBigEndian(16);          // bits before compression
        body.write(rate44100, sizeof(rate44100));
        body.write("ulaw", 4);
        body.writeShortBigEndian(0);           // empty compression name

        body.write("SSND", 4);
        body.writeIntBigEndian(8 + numFrames);
        body.writeIntBigEndian(0);             // offset
        body.writeIntBigEndian(0);             // block size
        for (int i = 0; i < numFrames; ++i)
            body.writeByte(static_cast<char>(codes[i % numCodes]));

        juce::MemoryOutputStream form;
        form.write("FORM", 4);
        form.writeIntBigEndian(static_cast<int>(body.getDataSize()));
        form.write(body.getData(), body.getDataSize());

        auto file = makeTempFile("compressed.aifc");
        file.getParentDirectory().createDirectory();
        expect(file.replaceWithData(form.getData(), form.getDataSize()), "write test file");

        AudioFileManager mgr;
        juce::AudioBuffer<float> decoded;
        expect(mgr.loadIntoBuffer(file, decoded), "load succeeds: " + mgr.getLastError());
        expectEquals(decoded.getNumChannels(), 1);
        expectEquals(decoded.getNumSamples(), numFrames);

        float maxDiff = 0.0f;
        for (int i = 0; i < decoded.getNumSamples(); ++i)
            maxDiff = juce::jmax(maxDiff, std::abs(decoded.getSample(0, i)
                                                   - static_cast<float>(values[i % numCodes]) / 32768.0f));
        expect(decoded.getNumChannels() == 1 && maxDiff < 1.0e-4f,
               "max sample error " + juce::String(maxDiff, 6));
    }
   #endif
};

static AIFFRoundTripTests aiffRoundTripTests;
