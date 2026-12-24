/*
  ==============================================================================

    KickTuneDialog.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The kick tuner's window, ported from Hugo Caldeira Vinagre's KickTune
    0.6.0: the hit's pitch track over a spectrogram, with points to drag, a
    global tune, a target note and preserve-transient. The analysis and the
    rendering are in DSP/KickTune.

  ==============================================================================
*/

#pragma once

#include "../DSP/KickTune.h"

#include <juce_gui_extra/juce_gui_extra.h>
#include <functional>

class AudioEngine;

class KickTuneDialog : public juce::Component,
                       private juce::Timer
{
public:
    /** The longest range the tuner takes, in seconds: it is made for one hit. */
    static constexpr double kMaxSeconds = 10.0;

    /**
     * @param audio             The hit to tune (copied).
     * @param sampleRate        Its sample rate.
     * @param fileStartSeconds  Where it starts in the file, for the playhead.
     * @param audioEngine       For the preview; may be null.
     * @param documentLifeline  A component of the document: once it is gone,
     *                          the engine is not touched any more.
     */
    KickTuneDialog(const juce::AudioBuffer<float>& audio, double sampleRate, double fileStartSeconds,
                   AudioEngine* audioEngine = nullptr, juce::Component* documentLifeline = nullptr);
    ~KickTuneDialog() override;

    /** Called by Apply with the tuned audio, unless nothing was changed. */
    std::function<void(const juce::AudioBuffer<float>& tuned)> onApply;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    /** The global tune, in semitones, that brings @p midi to the nearest note
        of @p pitchClass (0 = C .. 11 = B; -1 = the nearest semitone). */
    static double semitonesToNote(double midi, int pitchClass);

private:
    class PitchEditor;

    void edited();
    void updateInfo();
    void tuneToTarget();
    bool isUnchanged() const;
    juce::AudioBuffer<float> renderTuned() const;

    bool engineUsable() const noexcept;
    void startPreview();
    void stopPreview();
    void playActiveBuffer();
    void timerCallback() override;   // debounced preview re-render
    void apply();
    void close(int result);

    juce::AudioBuffer<float> m_audio, m_tuned;
    double m_sampleRate, m_fileStartSeconds;
    std::vector<KickTune::PitchFrame> m_frames;
    int m_transientEnd = 0;

    AudioEngine* m_audioEngine;
    juce::Component::SafePointer<juce::Component> m_documentLifeline;
    bool m_previewing = false;

    std::unique_ptr<PitchEditor> m_editor;
    juce::TextButton m_addPoint { "+ Point" }, m_deletePoint { "Delete Point" }, m_smooth { "Smooth" },
                     m_undo { "Undo" }, m_redo { "Redo" }, m_flatten { "Flatten Range" };
    juce::ToggleButton m_draw { "Draw Envelope" }, m_spectrogram { "Spectrogram" },
                       m_keepTransient { "Preserve Transient" };
    juce::Label m_info, m_tuneLabel, m_targetLabel;
    juce::Slider m_tune;
    juce::ComboBox m_target;
    juce::TextButton m_preview { "Preview" }, m_cancel { "Cancel" }, m_apply { "Apply" };
    juce::ToggleButton m_bypass { "Bypass" }, m_loop { "Loop" };

    struct PreviewWatcher : juce::Timer
    {
        std::function<void()> onTick;
        void timerCallback() override { if (onTick) onTick(); }
    } m_previewWatcher;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KickTuneDialog)
};
