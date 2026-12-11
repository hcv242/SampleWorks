/*
  ==============================================================================

    MemorySourceLoopTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    The in-memory player loops exactly: within a block, at the loop end, from
    the loop start, after playing the audio before the loop once; and the
    whole buffer without a gap when no range is set.

  ==============================================================================
*/

#include <juce_audio_basics/juce_audio_basics.h>
#include "Audio/AudioEngine.h"
#include "Audio/AudioEngineMemorySource.h"
#include <cmath>

class MemorySourceLoopTests : public juce::UnitTest
{
public:
    MemorySourceLoopTests() : juce::UnitTest("MemorySourceLoop", "AudioEngine") {}

    void runTest() override
    {
        const double rate = 44100.0;
        juce::AudioBuffer<float> ramp(1, 10000);
        for (int i = 0; i < ramp.getNumSamples(); ++i)
            ramp.setSample(0, i, (float) i);

        beginTest("Loop range: the attack once, then the loop, exact to the sample");
        {
            AudioEngine::MemoryAudioSource src;
            src.setBuffer(ramp, rate, false);
            src.setLooping(true);
            src.setLoopRange(1000.0 / rate, 1700.0 / rate);   // seconds from samples: rounded
            src.setNextReadPosition(900);
            expectEquals(render(src, 3000, 512), 0, "every sample in sequence");
        }

        beginTest("Loop shorter than a block wraps several times in it");
        {
            AudioEngine::MemoryAudioSource src;
            src.setBuffer(ramp, rate, false);
            src.setLooping(true);
            src.setLoopRange(2000.0 / rate, 2100.0 / rate);
            src.setNextReadPosition(2000);
            juce::AudioBuffer<float> out(1, 512);
            juce::AudioSourceChannelInfo info(out);
            src.getNextAudioBlock(info);
            int bad = 0;
            for (int i = 0; i < 512; ++i)
                bad += std::abs(out.getSample(0, i) - (float) (2000 + i % 100)) > 0.01f ? 1 : 0;
            expectEquals(bad, 0);
        }

        beginTest("Whole-buffer loop has no gap at the end");
        {
            AudioEngine::MemoryAudioSource src;
            src.setBuffer(ramp, rate, false);
            src.setLooping(true);
            src.setNextReadPosition(9900);
            juce::AudioBuffer<float> out(1, 256);
            juce::AudioSourceChannelInfo info(out);
            src.getNextAudioBlock(info);
            expectEquals(out.getSample(0, 99), 9999.0f);
            expectEquals(out.getSample(0, 100), 0.0f);
            expectEquals(out.getSample(0, 101), 1.0f);
            expectEquals((int) src.getNextReadPosition(), 156);
        }

        beginTest("Not looping: stops at the end of the buffer");
        {
            AudioEngine::MemoryAudioSource src;
            src.setBuffer(ramp, rate, false);
            src.setLooping(false);
            src.setLoopRange(1000.0 / rate, 1700.0 / rate);   // ignored when not looping
            src.setNextReadPosition(1600);
            juce::AudioBuffer<float> out(1, 256);
            juce::AudioSourceChannelInfo info(out);
            src.getNextAudioBlock(info);
            expectEquals(out.getSample(0, 150), 1750.0f, "plays past the loop end");
        }
    }

private:
    // Renders numSamples in blocks; returns the index of the first wrong sample + 1 (0 = all right).
    int render(AudioEngine::MemoryAudioSource& src, int numSamples, int block)
    {
        juce::AudioBuffer<float> out(1, block);
        for (int k = 0; k < numSamples; k += block)
        {
            out.clear();
            juce::AudioSourceChannelInfo info(out);
            src.getNextAudioBlock(info);
            for (int i = 0; i < block && k + i < numSamples; ++i)
            {
                const int n = k + i;
                const float want = (float) (n < 100 ? 900 + n : 1000 + (n - 100) % 700);
                if (std::abs(out.getSample(0, i) - want) > 0.01f)
                    return n + 1;
            }
        }
        return 0;
    }
};

static MemorySourceLoopTests memorySourceLoopTests;
