/*
  ==============================================================================

    SamplerEngine.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "InstrumentModel.h"

#include <array>
#include <map>
#include <memory>

namespace sampleworks::instrument
{

/**
 * Plays an Instrument: every zone whose key and velocity range contain a
 * note starts a voice (overlapping zones layer); round-robin zones take
 * turns per key. Voices pitch the sample from the zone's root and tuning,
 * loop it (forward or alternating) while sounding, and fade out on release.
 *
 * Notes come from the MIDI inputs (all of them, enabled while the engine is
 * attached) and from noteOn/noteOff (the on-screen keyboard). The engine adds
 * itself to the application's AudioDeviceManager as an output callback.
 */
class SamplerEngine final : public juce::AudioIODeviceCallback,
                            public juce::MidiInputCallback
{
public:
    explicit SamplerEngine(juce::AudioDeviceManager& deviceManager);
    ~SamplerEngine() override;

    /** Loads the zones' samples (message thread) and starts using them. */
    void setInstrument(const Instrument& instrument);

    void noteOn(int note, int velocity);
    void noteOff(int note);
    void allNotesOff();

    /** Inactive: MIDI is ignored and nothing sounds (the editor is not shown). */
    void setActive(bool active) { m_active = active; }

    /** Notes currently held (on-screen keyboard and MIDI), for display. */
    bool isNoteDown(int note) const { return note >= 0 && note < 128 && m_noteDown[(size_t) note].load() > 0; }

    /** Called (on the message thread, asynchronously) when MIDI changes the held notes. */
    std::function<void()> onNotesChanged;

    // AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext(const float* const* inputs, int numInputs,
                                          float* const* outputs, int numOutputs, int numSamples,
                                          const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    // (m_monoScratch is sized here so the audio thread does not allocate)
    void audioDeviceStopped() override {}

    // MidiInputCallback
    void handleIncomingMidiMessage(juce::MidiInput* source, const juce::MidiMessage& message) override;

private:
    struct LoadedZone
    {
        Zone zone;
        std::shared_ptr<const juce::AudioBuffer<float>> audio;
        double sampleRate = 44100.0;
    };
    struct Snapshot
    {
        std::vector<LoadedZone> zones;
        int roundRobinLength = 0;
    };
    struct Voice
    {
        bool active = false;
        int note = -1;
        std::shared_ptr<const Snapshot> snapshot;   // keeps the audio alive while playing
        const LoadedZone* zone = nullptr;
        double position = 0.0, increment = 1.0;
        bool forward = true;
        float gainL = 1.0f, gainR = 1.0f;
        float envelope = 0.0f, envelopeStep = 0.0f;
        bool releasing = false;
        juce::uint64 age = 0;
    };

    void startNote(int note, int velocity);
    void stopNote(int note);
    void render(float* left, float* right, int numSamples);

    juce::AudioDeviceManager& m_deviceManager;
    juce::StringArray m_enabledMidiInputs;   // inputs this engine switched on

    juce::SpinLock m_snapshotLock;
    std::shared_ptr<const Snapshot> m_snapshot;
    std::map<juce::String, std::pair<std::shared_ptr<const juce::AudioBuffer<float>>, double>> m_cache;

    // Note events from the message thread / MIDI threads, consumed by the audio thread
    juce::SpinLock m_eventLock;
    std::vector<std::pair<int, int>> m_events;   // note, velocity (0 = off)

    std::array<Voice, 64> m_voices;
    std::array<int, 128> m_roundRobinCounter {};
    std::array<std::atomic<int>, 128> m_noteDown {};
    juce::uint64 m_voiceCounter = 0;
    double m_deviceRate = 44100.0;
    std::atomic<bool> m_active { true };
    std::vector<float> m_monoScratch;
};

} // namespace sampleworks::instrument
