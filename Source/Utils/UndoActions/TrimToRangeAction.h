/*
  ==============================================================================

    TrimToRangeAction.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Undoable trim to [start, start + length): the audio before and after is
    removed, and regions and markers move with the audio they point at
    (regions overlapping a cut edge are clipped to the kept audio; regions and
    markers entirely in the cut audio are removed). Used by the Loop Editor's
    sample start / end.

  ==============================================================================
*/

#pragma once

#include "../UndoableEdits.h"

class TrimToRangeAction : public UndoableEditBase
{
public:
    TrimToRangeAction(AudioBufferManager& bufferManager,
                      AudioEngine& audioEngine,
                      WaveformDisplay& waveformDisplay,
                      int64_t keepStart,
                      int64_t keepLength,
                      RegionManager* regionManager = nullptr,
                      RegionDisplay* regionDisplay = nullptr,
                      MarkerManager* markerManager = nullptr,
                      MarkerDisplay* markerDisplay = nullptr)
        : UndoableEditBase(bufferManager, audioEngine, waveformDisplay, regionManager, regionDisplay),
          m_keepStart(keepStart),
          m_keepLength(keepLength),
          m_markerManager(markerManager),
          m_markerDisplay(markerDisplay)
    {
        const int64_t total = m_bufferManager.getNumSamples();
        jassert(keepStart >= 0 && keepLength > 0 && keepStart + keepLength <= total);

        if (keepStart > 0)
            m_head = m_bufferManager.getAudioRange(0, keepStart);
        const int64_t tailStart = keepStart + keepLength;
        if (tailStart < total)
            m_tail = m_bufferManager.getAudioRange(tailStart, total - tailStart);

        m_savedTimeline = TimelineShift::capture(m_regionManager, m_markerManager);
        m_sizeInUnits = UndoMemory::unitsForBytes(
            (static_cast<size_t>(m_head.getNumChannels()) * static_cast<size_t>(m_head.getNumSamples())
             + static_cast<size_t>(m_tail.getNumChannels()) * static_cast<size_t>(m_tail.getNumSamples()))
            * sizeof(float));
    }

    bool perform() override
    {
        if (!m_bufferManager.trimToRange(m_keepStart, m_keepLength))
            return false;

        const int64_t keepEnd = m_keepStart + m_keepLength;

        if (m_regionManager != nullptr)
        {
            for (int i = m_regionManager->getNumRegions() - 1; i >= 0; --i)
            {
                Region* region = m_regionManager->getRegion(i);
                if (region == nullptr)
                    continue;
                const int64_t start = std::max(region->getStartSample(), m_keepStart);
                const int64_t end = std::min(region->getEndSample(), keepEnd);
                if (end <= start)
                {
                    m_regionManager->removeRegion(i);
                    continue;
                }
                // Moving left: set the start first so start <= end holds throughout.
                region->setStartSample(start - m_keepStart);
                region->setEndSample(end - m_keepStart);
            }
        }

        if (m_markerManager != nullptr)
        {
            for (int i = m_markerManager->getNumMarkers() - 1; i >= 0; --i)
            {
                Marker* marker = m_markerManager->getMarker(i);
                if (marker == nullptr)
                    continue;
                const int64_t pos = marker->getPosition();
                if (pos < m_keepStart || pos > keepEnd)
                    m_markerManager->removeMarker(i);
                else
                    marker->setPosition(pos - m_keepStart);
            }
        }

        updatePlaybackAndDisplay();
        refreshMarkerDisplay(m_markerDisplay);
        return true;
    }

    bool undo() override
    {
        bool ok = true;
        if (m_tail.getNumSamples() > 0)
            ok = m_bufferManager.insertAudio(m_bufferManager.getNumSamples(), m_tail) && ok;
        if (m_head.getNumSamples() > 0)
            ok = m_bufferManager.insertAudio(0, m_head) && ok;

        // Regions/markers that were removed come back too, so restore the
        // whole timeline rather than shifting it.
        if (m_regionManager != nullptr)
            m_regionManager->removeAllRegions();
        if (m_markerManager != nullptr)
            m_markerManager->removeAllMarkers();
        TimelineShift::restore(m_savedTimeline, m_regionManager, m_markerManager);

        updatePlaybackAndDisplay();
        refreshMarkerDisplay(m_markerDisplay);
        return ok;
    }

    int getSizeInUnits() override { return m_sizeInUnits; }

private:
    int64_t m_keepStart;
    int64_t m_keepLength;
    MarkerManager* m_markerManager;
    MarkerDisplay* m_markerDisplay;
    juce::AudioBuffer<float> m_head;
    juce::AudioBuffer<float> m_tail;
    TimelineShift::Snapshot m_savedTimeline;
    int m_sizeInUnits = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TrimToRangeAction)
};
