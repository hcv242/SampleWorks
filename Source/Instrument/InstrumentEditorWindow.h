/*
  ==============================================================================

    InstrumentEditorWindow.h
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

class SamplerEngine;

/**
 * The Instrument Editor: a zone map (keys across, velocity up; zones overlap
 * to layer), a keyboard strip under it which plays the instrument (as does
 * any MIDI input), and the properties of the selected zone. Zones are moved
 * by dragging and resized by dragging their edges. Save As writes any
 * savable format.
 */
class InstrumentEditorWindow final : public juce::DocumentWindow
{
public:
    struct Callbacks
    {
        /** Show a sample in the main editor. */
        std::function<void(const juce::File&)> openSample;
        /** The audio files open in the main window (for "Add Open Files"). */
        std::function<juce::Array<juce::File>()> openFiles;
    };

    /** Opens (or brings to front) the one Instrument Editor with `instrument`. */
    static void show(const Instrument& instrument, juce::AudioDeviceManager& deviceManager, Callbacks callbacks);

    /** Opens the editor with whatever instrument it had (an empty one at first). */
    static void showCurrent(juce::AudioDeviceManager& deviceManager, Callbacks callbacks);

    static void closeIfOpen();

    void closeButtonPressed() override;

private:
    InstrumentEditorWindow(juce::AudioDeviceManager& deviceManager, Callbacks callbacks);
    ~InstrumentEditorWindow() override;

    class Content;
    Content* m_content = nullptr;
    static InstrumentEditorWindow* s_instance;
};

} // namespace sampleworks::instrument
