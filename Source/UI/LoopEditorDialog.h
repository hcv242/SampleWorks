/*
  ==============================================================================

    LoopEditorDialog.h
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
#include "../DSP/LoopEditModel.h"
#include "../DSP/LoopRecipe.h"
#include <memory>
#include <vector>

/**
 * Loop Editor: sets a sample's sustain loop (saved in the WAV smpl chunk),
 * its crossfade, and the sample start / end, modelled on the loop editor of
 * Extreme Sample Converter.
 *
 *   +--------------------------------------------------------------+
 *   | Information: rate, time, size, root, tune, loop and sample   |
 *   | points, crossfade, seam (changed values in red; double-click  |
 *   | a point to type it)                                           |
 *   +--------------------------------------------------------------+
 *   | Waveform: START / LOOP / END flags to drag, loop shaded       |
 *   +==================== split bar (drag) ========================+
 *   | Seam view: the audio before the loop end | the loop start,    |
 *   | i.e. exactly what is heard where the loop wraps. Drag either  |
 *   | half to slide that loop point; zoom 1:200 ... 100:1, sample   |
 *   | points from 6:1. Faint traces: the audio before the loop      |
 *   | start / after the loop end, for matching the phase.           |
 *   +--------------------------------------------------------------+
 *   | XFade [drag]  curve  [Length Lock] [Loop]        zoom < >     |
 *   | Play  Auto Find  Cut to Loop End     Reset  Export  Cancel Apply |
 *   +--------------------------------------------------------------+
 *
 * One loop shared by all channels (no separate left / right loops).
 * Play auditions the edit sample-accurately (attack, then the loop with its
 * crossfade, repeating) and keeps playing while points are moved.
 *
 * The dialog edits a copy of the audio. Apply hands the result to the owner,
 * which performs it as one undo step; Export hands over the edited audio.
 *
 * Shortcuts: Space play/stop, Enter play, 0 stop, Z / X zoom in / out,
 * + / - waveform height, L loop on/off, Left / Right move the loop end
 * (with Cmd/Ctrl: the loop start; with Shift: 100 samples), E export.
 */
class LoopEditorDialog : public juce::Component,
                         private juce::Timer
{
public:
    struct Info
    {
        juce::String name;            // Shown in the seam view
        double sampleRate = 44100.0;
        int bitDepth = 24;            // For the size readout
        juce::String rootNote;        // e.g. "C4 (60)"; empty: none in the file
        juce::String tune;            // e.g. "+0 ct"
    };

    LoopEditorDialog(juce::AudioBuffer<float> source, const Info& info,
                     const LoopEdit::State& initialState);
    ~LoopEditorDialog() override;

    //==========================================================================
    // Owner callbacks

    /** Play @p buffer (the audition), looped; it starts at file position
        @p fileOffsetSeconds, playback begins @p startAtSeconds into it. */
    std::function<void(const juce::AudioBuffer<float>& buffer, double sampleRate,
                       double fileOffsetSeconds, double startAtSeconds)> onPlay;
    std::function<void()> onStop;
    std::function<bool()> isEnginePlaying;
    /** Engine position in seconds (it includes the file offset given to onPlay). */
    std::function<double()> getEnginePosition;

    /** Apply: @p crossfade (may be empty) replaces [loopEnd - n, loopEnd). */
    std::function<void(const LoopEdit::State& state,
                       const juce::AudioBuffer<float>& crossfade)> onApply;
    /** Export: the edited audio (sample start..end, crossfade written in). */
    std::function<void(const juce::AudioBuffer<float>& edited,
                       const LoopEdit::State& state)> onExport;
    /** Close the window (Cancel, or after Apply). */
    std::function<void()> onClose;

    //==========================================================================
    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    /** Stops the audition and closes without applying (Cancel, close button, Esc). */
    void cancel();

    // For tests / automation.
    const LoopEdit::State& getState() const { return m_state; }
    void setState(const LoopEdit::State& s);
    bool isPlaying() const { return m_playing; }
    int getZoomStep() const { return m_zoomStep; }

private:
    class InfoPanel;
    class Overview;
    class SplitBar;
    class SeamView;
    class XFadeField;

    void timerCallback() override;

    // Edits (all go through here so the views and the audition follow).
    void stateChanged();
    void togglePlay();
    void startPlaying(double startAtSamples);
    void stopPlaying();
    void restartAtSamePoint();
    void setZoomStep(int step);
    void autoFind();
    void reset();
    void doExport();
    void doApply();
    void updateButtons();

    float sampleAt(int channel, juce::int64 index) const;      // the source, 0 outside
    float heardAt(int channel, juce::int64 index) const;       // with the crossfade
    juce::int64 playbackFilePosition() const;                  // -1 when not playing

    juce::AudioBuffer<float> m_source;
    Info m_info;
    LoopEdit::State m_initial;
    LoopEdit::State m_state;
    juce::AudioBuffer<float> m_fade;         // renderCrossfade(m_source, m_state)
    juce::int64 m_fadeStart = 0;             // file position of m_fade[0]
    float m_seamDb = 0.0f;

    bool m_lengthLock = false;
    int m_zoomStep = LoopEdit::defaultZoomStep();
    float m_overviewGain = 1.0f;
    float m_split = 0.45f;                   // overview share of the views' height

    // Audition
    bool m_playing = false;
    LoopEdit::State m_playState;             // what the playing buffer was made from
    juce::AudioBuffer<float> m_previewBuffer;
    double m_playOffsetSeconds = 0.0;
    juce::uint32 m_lastRestartMs = 0;

    // Auto Find
    std::vector<LoopCandidate> m_candidates;
    int m_candidateIndex = -1;
    LoopEdit::State m_candidatesFor;         // state the candidates were found for

    std::unique_ptr<InfoPanel> m_infoPanel;
    std::unique_ptr<Overview> m_overview;
    std::unique_ptr<SplitBar> m_splitBar;
    std::unique_ptr<SeamView> m_seamView;
    std::unique_ptr<XFadeField> m_xfadeField;

    juce::Label m_xfadeLabel;
    juce::ComboBox m_curveCombo;
    juce::ToggleButton m_lengthLockButton { "Length Lock" };
    juce::ToggleButton m_loopButton { "Loop" };
    juce::Label m_zoomTitle;
    juce::TextButton m_zoomLabel;            // click: back to 1:1
    juce::TextButton m_zoomOutButton { "<" };
    juce::TextButton m_zoomInButton { ">" };

    juce::TextButton m_playButton { "Play" };
    juce::TextButton m_autoFindButton { "Auto Find" };
    juce::TextButton m_cutButton { "Cut to Loop End" };
    juce::TextButton m_resetButton { "Reset" };
    juce::TextButton m_exportButton { "Export..." };
    juce::TextButton m_cancelButton { "Cancel" };
    juce::TextButton m_applyButton { "Apply" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LoopEditorDialog)
};
