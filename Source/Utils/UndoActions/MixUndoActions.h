/*
  ==============================================================================

    MixUndoActions.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include "../UndoableEdits.h"

/**
 * Undoable mix (Edit > Merge): adds audio on top of what is already there,
 * from a position on. The audio already in the file does not move, so regions
 * and markers keep their positions; the file only grows when the added audio
 * runs past its end.
 *
 * Levels are summed as they are. The edit buffer is float, so a sum above
 * 0 dBFS is kept and can still be turned down before saving.
 */
class MixAction : public UndoableEditBase
{
public:
    /**
     * @param startSample Where the added audio starts (0 to the file's length).
     * @param audioToMix  Same channel count as the document.
     */
    MixAction(AudioBufferManager& bufferManager,
              AudioEngine& audioEngine,
              WaveformDisplay& waveformDisplay,
              int64_t startSample,
              const juce::AudioBuffer<float>& audioToMix,
              RegionManager* regionManager = nullptr,
              RegionDisplay* regionDisplay = nullptr,
              MarkerDisplay* markerDisplay = nullptr)
        : UndoableEditBase(bufferManager, audioEngine, waveformDisplay, regionManager, regionDisplay),
          m_startSample(startSample),
          m_markerDisplay(markerDisplay)
    {
        jassert(m_bufferManager.hasAudioData());
        jassert(startSample >= 0 && startSample <= m_bufferManager.getNumSamples());
        jassert(audioToMix.getNumChannels() == m_bufferManager.getNumChannels());
        jassert(audioToMix.getNumSamples() > 0);

        const int overlap = static_cast<int>(juce::jmin<int64_t>(
            audioToMix.getNumSamples(), m_bufferManager.getNumSamples() - startSample));
        if (overlap > 0)
            m_originalAudio = m_bufferManager.getAudioRange(startSample, overlap);

        m_mixedAudio.makeCopyOf(audioToMix);
        for (int ch = 0; ch < juce::jmin(m_mixedAudio.getNumChannels(), m_originalAudio.getNumChannels()); ++ch)
            m_mixedAudio.addFrom(ch, 0, m_originalAudio, ch, 0, m_originalAudio.getNumSamples());

        const auto bytesOf = [](const juce::AudioBuffer<float>& b)
        {
            return static_cast<size_t>(b.getNumChannels()) * static_cast<size_t>(b.getNumSamples()) * sizeof(float);
        };
        m_sizeInUnits = UndoMemory::unitsForBytes(bytesOf(m_originalAudio) + bytesOf(m_mixedAudio));
    }

    bool perform() override
    {
        // At the very end of the file there is nothing to mix with: append.
        const bool success = m_originalAudio.getNumSamples() > 0
            ? m_bufferManager.replaceRange(m_startSample, m_originalAudio.getNumSamples(), m_mixedAudio)
            : m_bufferManager.insertAudio(m_startSample, m_mixedAudio);
        if (success)
            refresh();
        return success;
    }

    bool undo() override
    {
        const bool success = m_originalAudio.getNumSamples() > 0
            ? m_bufferManager.replaceRange(m_startSample, m_mixedAudio.getNumSamples(), m_originalAudio)
            : m_bufferManager.deleteRange(m_startSample, m_mixedAudio.getNumSamples());
        if (success)
            refresh();
        return success;
    }

    int getSizeInUnits() override { return m_sizeInUnits; }

private:
    void refresh()
    {
        if (m_mixedAudio.getNumSamples() == m_originalAudio.getNumSamples())
            updatePlaybackAndDisplayPreservingPlayback();
        else
            updatePlaybackAndDisplay();
        refreshMarkerDisplay(m_markerDisplay);
    }

    int64_t m_startSample;
    juce::AudioBuffer<float> m_originalAudio;  // What was there (empty when appending)
    juce::AudioBuffer<float> m_mixedAudio;     // That plus the added audio
    MarkerDisplay* m_markerDisplay;            // Optional
    int m_sizeInUnits = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MixAction)
};
