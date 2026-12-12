/*
  ==============================================================================

    InstrumentEditorPanel.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "InstrumentModel.h"

namespace sampleworks::instrument
{

/**
 * The Instrument Editor, shown in the main window in place of the wave
 * editor: a zone map (keys across, velocity up; zones overlap to layer), a
 * keyboard strip under it which plays the instrument (as does any MIDI
 * input), and the properties of the selected zone. Zones are moved by
 * dragging and resized by dragging their edges. Save As writes any savable
 * format.
 */
class InstrumentEditorPanel final : public juce::Component
{
public:
    struct Callbacks
    {
        /** Show a sample in the wave editor. */
        std::function<void(const juce::File&)> openSample;
        /** The audio files open in the wave editor (for "Add Open Files"). */
        std::function<juce::Array<juce::File>()> openFiles;
        /** Back to the wave editor. */
        std::function<void()> close;
    };

    InstrumentEditorPanel(juce::AudioDeviceManager& deviceManager, Callbacks callbacks);
    ~InstrumentEditorPanel() override;

    void setInstrument(const Instrument& instrument);
    const Instrument& getInstrument() const;

    /** Changed since it was opened or last saved (zones, names, mapping). */
    bool isModified() const;

    /** Shows the Save As menu (formats, then where). */
    void showSaveMenu();

    /** The sampler plays (keyboard and MIDI) only while the panel is shown. */
    void setActive(bool active);

    void resized() override;

private:
    class Content;
    std::unique_ptr<Content> m_content;
};

} // namespace sampleworks::instrument
