/*
  ==============================================================================

    SamplerProcessor.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The plugin: 128 programs (MIDI Program Change picks one), each a
    multisample whose audio is saved in the plugin's state, and the
    parameters (all automatable).

  ==============================================================================
*/

#pragma once

#include "SamplerEngine.h"
#include "SamplerParams.h"
#include "SamplerSampleEdit.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace sampler
{

class SamplerProcessor : public juce::AudioProcessor,
                         public juce::ChangeBroadcaster,
                         private juce::Timer
{
public:
    /** The output's peak since the UI last read it (left, right). */
    std::array<std::atomic<float>, 2> outputPeak {};

    SamplerProcessor();
    ~SamplerProcessor() override;

    //==========================================================================
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override { m_engine.clearKnobValues(); }   // no more blocks: nothing moves the knobs
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Sampler"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 128; }
    int getCurrentProgram() override { return m_engine.currentProgram.load(); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    //==========================================================================
    juce::AudioProcessorValueTreeState& getParameters() { return m_parameters; }
    SamplerEngine& getEngine() { return m_engine; }
    /** The on-screen keyboard's notes, merged into the MIDI input. */
    juce::MidiKeyboardState keyboardState;
    /** The editor's view, kept with the plugin's state: the keyzones shown or
        hidden, and the panel's scale (1 = 1240 pixels wide). */
    std::atomic<bool> showKeyzones { false };
    std::atomic<float> editorScale { 1.0f };

    /** The sample audio copied, shared with the other Samplers in the host. */
    juce::SharedResourcePointer<SampleClip> sampleClipboard;

    /** The program in a slot (nullptr when empty). Message thread. */
    std::shared_ptr<const Program> getProgram(int slot) const;
    /** Replaces a slot's program (an edit, a load, or nullptr to clear it). */
    void setProgram(int slot, std::shared_ptr<const Program> program);

    /** Loads a file into a slot on a background thread; done is called on
        the message thread with the result. */
    /** index: which program of a file that holds many (wrapping around). */
    void loadFile(const juce::File& file, int slot, std::function<void(juce::Result)> done, int index = 0);
    /** Adds audio files to a slot's program as zones. */
    void addFiles(const juce::Array<juce::File>& files, int slot, std::function<void(juce::Result)> done);
    /** Swaps one zone's sample for an audio file, keeping the zone's keys,
        velocities, root and settings; the other zones are left as they are. */
    void replaceZoneSample(const juce::File& file, int slot, int zone, std::function<void(juce::Result)> done);

    bool isLoading() const { return m_loading.load(); }
    float getLoadProgress() const { return m_loadProgress.load(); }

private:
    std::shared_ptr<ParamContext> m_context;
    juce::AudioProcessorValueTreeState m_parameters;
    SamplerEngine m_engine;

    // The programs: edited on the message thread, handed to the audio thread
    std::shared_ptr<const Bank> m_bank;          // message thread
    std::shared_ptr<const Bank> m_pendingBank;   // under m_bankLock
    juce::SpinLock m_bankLock;
    std::vector<std::shared_ptr<const void>> m_retired;   // freed here once the audio thread lets go

    // Parameter pointers
    struct Raw;
    std::unique_ptr<Raw> m_raw;
    int m_lastReportedProgram = 0;

    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);   // message thread
    juce::ThreadPool m_loader { 1 };
    std::atomic<bool> m_loading { false };
    std::atomic<float> m_loadProgress { 0.0f };

    void publishBank(std::shared_ptr<const Bank> bank);
    void readParameters(EngineParams& p) const;
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SamplerProcessor)
};

} // namespace sampler
