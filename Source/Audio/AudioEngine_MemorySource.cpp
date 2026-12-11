/*
  ==============================================================================

    AudioEngine_MemorySource.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    MemoryAudioSource: the lock-light in-memory AudioSource that feeds the
    transport from an AudioBuffer. Extracted from AudioEngine.cpp to stay
    under the Sec 7.5 file-size cap.

  ==============================================================================
*/

#include "AudioEngine.h"
#include <algorithm>
#include "AudioEngineMemorySource.h"

//==============================================================================
// MemoryAudioSource Implementation

AudioEngine::MemoryAudioSource::MemoryAudioSource()
    : m_buffer(std::make_shared<const juce::AudioBuffer<float>>()),
      m_sampleRate(44100.0),
      m_readPosition(0),
      m_isLooping(false)
{
}

AudioEngine::MemoryAudioSource::~MemoryAudioSource()
{
}

void AudioEngine::MemoryAudioSource::setBuffer(const juce::AudioBuffer<float>& buffer, double sampleRate, bool preservePosition)
{
    // IMPORTANT: Must be called from message thread only
    // This method allocates memory and should never be called from audio thread
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());

    // Capture current position BEFORE the deep copy.
    juce::int64 savedPosition = preservePosition ? m_readPosition.load() : 0;

    // H20 FIX: do the expensive deep copy OFF-lock. The audio thread keeps
    // playing the previous buffer snapshot during this copy and never blocks.
    auto newBuffer = std::make_shared<juce::AudioBuffer<float>>();
    newBuffer->makeCopyOf(buffer);
    const juce::int64 newLength = newBuffer->getNumSamples();

    juce::int64 newPosition = preservePosition ? juce::jmin(savedPosition, newLength) : 0;

    // Swap in the new buffer under a brief lock (pointer swap only). Use
    // swap, not move-assign: assignment would release the OLD buffer inside
    // the lock, and a multi-hundred-MB deallocation would stall any audio
    // callback blocked on m_lock. After the swap, newBuffer holds the old
    // buffer and frees it below, outside the locked scope. (M1)
    BufferPtr incoming = std::move(newBuffer);
    {
        juce::ScopedLock sl(m_lock);
        std::swap(m_buffer, incoming);
        m_sampleRate = sampleRate;
    }
    // 'incoming' now owns the OLD buffer and releases it here, off-lock.

    // Publish the new length and position for lock-free readers (L1).
    m_bufferLength.store(newLength);
    m_readPosition.store(newPosition);
}

void AudioEngine::MemoryAudioSource::clear()
{
    auto emptyBuffer = std::make_shared<juce::AudioBuffer<float>>();
    BufferPtr previous;
    {
        juce::ScopedLock sl(m_lock);
        previous = std::move(m_buffer);
        m_buffer = std::move(emptyBuffer);
    }
    // 'previous' releases the old buffer here, outside the lock (M1).
    m_bufferLength.store(0);
    m_readPosition.store(0);
}

void AudioEngine::MemoryAudioSource::prepareToPlay(int /*samplesPerBlockExpected*/, double /*sampleRate*/)
{
    // Nothing special needed for preparation
}

void AudioEngine::MemoryAudioSource::releaseResources()
{
    // Nothing to release
}

void AudioEngine::MemoryAudioSource::getNextAudioBlock(const juce::AudioSourceChannelInfo& bufferToFill)
{
    bufferToFill.clearActiveBufferRegion();

    // M-H1 FIX: try-lock and read the buffer through a RAW pointer inside the
    // locked scope -- no blocking, and no shared_ptr refcount traffic on the
    // audio thread. setBuffer()/clear() do their expensive deep copy and old-
    // buffer free OFF-lock and only swap the pointer under m_lock, so holding
    // m_lock across this bounded per-block copy is safe (the message thread
    // waits at most one block for the swap). On the rare contended block
    // (a writer mid pointer-swap) we emit the already-cleared silence and
    // return -- the audio thread NEVER blocks (§6.4). The previous code held a
    // blocking ScopedLock and copied the shared_ptr (a refcount bump/decrement).
    const juce::ScopedTryLock stl(m_lock);
    if (! stl.isLocked())
        return;

    if (m_buffer == nullptr)
        return;

    const juce::AudioBuffer<float>& src = *m_buffer;
    if (src.getNumSamples() == 0)
    {
        return;
    }

    // Fill the block; when looping, carry on from the loop start (the loop
    // range, else the buffer start) inside the same block, so the loop wraps
    // at its exact last sample and the resampler downstream sees one
    // continuous stream. (It used to stop the block short at the end and wrap
    // only on the next block, leaving a gap of silence at every loop.)
    const juce::int64 length = src.getNumSamples();
    const bool looping = m_isLooping.load();
    const juce::int64 rangeStart = m_loopStartSample.load();
    const juce::int64 rangeEnd = m_loopEndSample.load();
    const bool useRange = looping && rangeStart >= 0 && rangeEnd > rangeStart && rangeEnd <= length;
    const juce::int64 playEnd = useRange ? rangeEnd : length;
    const juce::int64 wrapTo = useRange ? rangeStart : 0;
    const int sourceChannels = src.getNumChannels();
    const int outputChannels = bufferToFill.buffer->getNumChannels();
    juce::int64 position = m_readPosition.load();
    int written = 0;

    while (written < bufferToFill.numSamples)
    {
        // Wrap at the loop end. Audio before the loop start (a note's attack)
        // plays through on the way in; after the first pass only the loop
        // repeats.
        if (position >= playEnd)
        {
            if (! looping)
            {
                if (position >= length)
                    break;
            }
            else
            {
                position = wrapTo;
            }
        }

        const juce::int64 stopAt = looping ? playEnd : length;
        const int numSamples = static_cast<int>(std::min<juce::int64>(
            bufferToFill.numSamples - written, stopAt - position));
        const int destStart = bufferToFill.startSample + written;

        if (sourceChannels == 1 && outputChannels == 2)
        {
            // Mono plays centred: the one channel on both L and R.
            bufferToFill.buffer->copyFrom(0, destStart, src, 0, static_cast<int>(position), numSamples);
            bufferToFill.buffer->copyFrom(1, destStart, src, 0, static_cast<int>(position), numSamples);
        }
        else
        {
            for (int ch = 0; ch < juce::jmin(sourceChannels, outputChannels); ++ch)
                bufferToFill.buffer->copyFrom(ch, destStart, src, ch, static_cast<int>(position), numSamples);
        }

        position += numSamples;
        written += numSamples;
    }

    m_readPosition.store(position);
}

void AudioEngine::MemoryAudioSource::setLoopRange(double startSeconds, double endSeconds)
{
    if (m_sampleRate <= 0.0 || startSeconds < 0.0 || endSeconds <= startSeconds)
    {
        m_loopStartSample.store(-1);
        m_loopEndSample.store(-1);
        return;
    }
    // Round, not truncate: 900 / 44100 * 44100 is 899.99999...
    m_loopStartSample.store(static_cast<juce::int64>(std::llround(startSeconds * m_sampleRate)));
    m_loopEndSample.store(static_cast<juce::int64>(std::llround(endSeconds * m_sampleRate)));
}

void AudioEngine::MemoryAudioSource::setNextReadPosition(juce::int64 newPosition)
{
    // L1 FIX: read length from the atomic mirror instead of touching m_buffer
    // without the lock. Consistent with the H20 atomic swap.
    juce::int64 clampedPosition = juce::jlimit<juce::int64>(0, m_bufferLength.load(), newPosition);
    m_readPosition.store(clampedPosition);
}

juce::int64 AudioEngine::MemoryAudioSource::getNextReadPosition() const
{
    return m_readPosition.load();
}

juce::int64 AudioEngine::MemoryAudioSource::getTotalLength() const
{
    return m_bufferLength.load();
}

bool AudioEngine::MemoryAudioSource::isLooping() const
{
    return m_isLooping;
}

void AudioEngine::MemoryAudioSource::setLooping(bool shouldLoop)
{
    m_isLooping = shouldLoop;
}
