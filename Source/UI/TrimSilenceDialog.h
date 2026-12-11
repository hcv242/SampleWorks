/*
  ==============================================================================

    TrimSilenceDialog.h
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
#include "../DSP/HeadTailRecipe.h"
#include "PreviewStopWatcher.h"

class AudioEngine;

/**
 * Trim Silence: cut the silence before and after the sound in the whole file.
 *
 *   [ waveform: the parts that will be cut are dimmed ]
 *   Removes 0.214 s at the start and 1.300 s at the end.
 *   Silence threshold   [-------o----]  -50 dB
 *   Keep before sound   [-o----------]    5 ms
 *   Keep after sound    [---o--------]  100 ms
 *   [x] Fade the kept edges (prevents clicks)
 *   Preview                           Cancel  Apply
 *
 * Runs HeadTailEngine with a fixed recipe built from these four settings
 * (makeRecipe). One undo step, applied by the owner (onApply).
 */
class TrimSilenceDialog : public juce::Component,
                          private juce::Timer
{
public:
    struct Settings
    {
        float thresholdDb = -50.0f;
        float keepBeforeMs = 5.0f;
        float keepAfterMs = 100.0f;
        bool fadeEdges = true;
    };

    /** The engine recipe for @p s: detect the sound (peak level), keep the
        margins around it, and fade those margins when asked. */
    static HeadTailRecipe makeRecipe(const Settings& s);

    /** makeRecipe(), with each fade no longer than the margin actually kept
        in @p buffer (a sound starting 2 ms into the file gets at most a 2 ms
        fade-in), so the fades never reach into the sound. */
    static HeadTailRecipe makeRecipeFor(const Settings& s, const juce::AudioBuffer<float>& buffer,
                                        double sampleRate);

    /** True if a processed preview buffer with this shape can be played. */
    static bool previewIsPlayable(int numSamples, int numChannels) noexcept;

    TrimSilenceDialog(const juce::AudioBuffer<float>& audioBuffer,
                      double sampleRate,
                      AudioEngine* audioEngine = nullptr,
                      juce::Component* documentLifeline = nullptr);
    ~TrimSilenceDialog() override;

    std::function<void(const HeadTailRecipe&)> onApply;
    std::function<void()> onCancel;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    Settings getSettings() const;

private:
    class WaveformView;

    void settingsChanged();
    void updateResult();
    void startPreview();
    void stopPreview();
    bool engineUsable() const noexcept;
    void renderProcessed();
    void timerCallback() override;
    void addRow(juce::Label& label, const juce::String& text, juce::Slider& slider,
                double min, double max, double step, double value, const juce::String& suffix,
                double skewMidpoint = 0.0);

    double m_sampleRate;
    AudioEngine* m_audioEngine = nullptr;
    juce::Component::SafePointer<juce::Component> m_documentLifeline;
    juce::AudioBuffer<float> m_originalBuffer;
    juce::AudioBuffer<float> m_processedBuffer;
    bool m_previewActive = false;

    std::unique_ptr<WaveformView> m_waveform;
    juce::Label m_resultLabel;

    juce::Label m_thresholdLabel;
    juce::Slider m_thresholdSlider;
    juce::Label m_beforeLabel;
    juce::Slider m_beforeSlider;
    juce::Label m_afterLabel;
    juce::Slider m_afterSlider;
    juce::ToggleButton m_fadeToggle { "Fade the kept edges (prevents clicks)" };

    juce::TextButton m_previewButton { "Preview" };
    juce::TextButton m_cancelButton { "Cancel" };
    juce::TextButton m_applyButton { "Apply" };

    static constexpr int kPreviewDebounceMs = 200;

    // Last member: destroyed (and stopped) first.
    PreviewStopWatcher m_previewStopWatcher;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TrimSilenceDialog)
};
