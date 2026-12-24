/*
  ==============================================================================

    SamplerEditor.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    One panel: the program bar, the sample (start, end, loop) with the
    zone's settings, the zones over the keyboard, the filters, the tabbed
    envelopes and LFOs, and the master section.

  ==============================================================================
*/

#pragma once

#include "SamplerProcessor.h"
#include "SamplerComponents.h"
#include "../DSP/LoopRecipe.h"
#include <optional>

namespace sampler
{

class SamplerEditor : public juce::AudioProcessorEditor,
                      public juce::FileDragAndDropTarget,
                      private juce::ChangeListener,
                      private juce::Timer
{
public:
    explicit SamplerEditor(SamplerProcessor&);
    ~SamplerEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    // Every control sits on one canvas laid out at a fixed width (kWidth) and
    // drawn scaled to the window: resizing the window scales the whole panel
    struct Canvas : juce::Component
    {
        std::function<void(juce::Graphics&)> onPaint;
        void paint(juce::Graphics& g) override { if (onPaint) onPaint(g); }
    };

    // The name at the top left: click it for the colour schemes
    struct BrandMark : juce::Button
    {
        BrandMark() : juce::Button("Sampler") {}
        void paintButton(juce::Graphics&, bool highlighted, bool down) override;
    };

    SamplerProcessor& m_processor;
    Canvas m_canvas;
    BrandMark m_brand;
    SamplerLook m_look;
    int m_selectedZone = 0;
    std::shared_ptr<const Program> m_program;
    juce::String m_message;

    // Program bar
    juce::TextButton m_prevProgram { juce::String::fromUTF8("\xe2\x97\x80") }, m_nextProgram { juce::String::fromUTF8("\xe2\x96\xb6") };
    juce::TextButton m_programButton, m_load { "Load" }, m_addSamples { "Add Samples" }, m_clear { "Clear" }, m_export { "Export" };
    juce::TextButton m_keysButton { "Keyzones" };   // shows or hides the keyzones (zone map and keyboard)

    // Sample and zone
    WaveView m_wave;
    juce::TextButton m_prevZone { juce::String::fromUTF8("\xe2\x97\x80") }, m_nextZone { juce::String::fromUTF8("\xe2\x96\xb6") };
    juce::TextButton m_prevFile { juce::String::fromUTF8("\xe2\x80\xb9") }, m_nextFile { juce::String::fromUTF8("\xe2\x80\xba") };   // the file before / after the loaded one
    juce::TextButton m_zoomOut { juce::String::fromUTF8("\xe2\x88\x92") }, m_zoomIn { "+" }, m_zoomAll { "All" };   // the sample view's zoom
    juce::TextButton m_findLoop { "Auto Loop" }, m_deleteZone { "Delete" }, m_cutLoop { "Cut" }, m_resetLoop { "Reset" }, m_seam { "Seam" };
    std::vector<std::unique_ptr<ValueField>> m_fields;
    ValueField *m_root = nullptr, *m_tune = nullptr, *m_keyLow = nullptr, *m_keyHigh = nullptr, *m_velLow = nullptr,
               *m_velHigh = nullptr, *m_volume = nullptr, *m_pan = nullptr, *m_rr = nullptr, *m_loopOn = nullptr,
               *m_loopMode = nullptr, *m_crossfade = nullptr, *m_stretch = nullptr, *m_formant = nullptr, *m_bpm = nullptr, *m_wavetable = nullptr,
               *m_curve = nullptr, *m_lengthLock = nullptr;
    bool m_lockLength = false;

    // The modulation matrix, shown in the zone box in place of the zone's settings
    // by the Matrix button in its title strip: each slot's source, destination and amount
    juce::TextButton m_zoneButton { "ZONE" }, m_matrixButton { "MATRIX" };   // the zone box's two tabs
    struct MatrixRow
    {
        std::unique_ptr<ParamChoice> source, dest;
        std::unique_ptr<ParamField> amount;
    };
    std::array<MatrixRow, kMatrixSlots> m_matrix;
    void setMatrixShown(bool shown);

    // Auto Loop: the loops found, best first; pressing again steps through them
    std::vector<LoopCandidate> m_candidates;
    int m_candidateIndex = -1;
    LoopEdit::State m_candidatesFor;
    const SampleData* m_candidatesSample = nullptr;
    WaveView::Range m_candidatesIn;    // the selection they were looked for in (empty: none)

    // Keys
    ZoomKeyboard m_keyboard;
    ZoneMap m_zoneMap;

    // Filters
    std::array<std::unique_ptr<ParamChoice>, 2> m_filterType;
    std::array<std::array<std::unique_ptr<ParamKnob>, 6>, 2> m_filterKnobs;
    ParamChoice m_routing, m_drivePosition;
    ParamKnob m_balance;

    // Modulation tabs
    static constexpr int kNumEnvs = 4;
    enum Tab { AmpTab, FilterTab, PitchTab, PositionTab, Lfo1Tab, Lfo2Tab, Lfo3Tab, FmTab };
    std::array<juce::TextButton, kNumEnvs + kNumLfos + 1> m_tabs;   // the envelopes' (in their card), the LFOs' and FM (in theirs)
    int m_envTab = AmpTab, m_lfoTab = Lfo1Tab;
    std::array<std::unique_ptr<EnvelopeView>, kNumEnvs> m_envViews;
    std::array<std::array<std::unique_ptr<ParamKnob>, 4>, kNumEnvs> m_envKnobs;
    ParamKnob m_pitchAmount, m_positionAmount;
    struct LfoControls
    {
        std::unique_ptr<LfoView> view;
        std::unique_ptr<ParamChoice> shape, dest, division;
        std::unique_ptr<ParamKnob> rate, phase, amount;
        std::unique_ptr<ParamToggle> sync, songPos, retrigger;
    };
    std::array<LfoControls, kNumLfos> m_lfos;
    // FM (a tab in the LFO card): its picture, ratio, fine, amount, feedback, and the envelope on its depth
    FmView m_fmView;
    ParamKnob m_fmRatio, m_fmFine, m_fmAmount, m_fmFeedback;
    ParamChoice m_fmEnv;

    // Master
    std::vector<std::unique_ptr<ParamKnob>> m_master;
    ParamToggle m_speedSync, m_legato;
    ParamField m_bendUp, m_bendDown;      // Play: the pitch wheel's range up and down
    juce::Rectangle<int> m_bendLabel;
    ParamChoice m_stretchMode, m_unisonMode;
    ParamKnob m_unisonVoices, m_unisonDetune, m_unisonSpread, m_position, m_grainSize, m_startPhase;
    ParamChoice m_positionMode;

    // Output and theme
    LevelMeter m_meter;

    // Layout areas (for painting the cards)
    juce::Rectangle<int> m_barArea, m_programPill, m_sampleArea, m_zoneArea, m_keysArea, m_routingArea, m_masterArea, m_outputArea, m_unisonArea, m_stretchArea;
    std::array<juce::Rectangle<int>, 2> m_filterAreas;
    juce::Rectangle<int> m_envArea, m_lfoArea;
    void applyAccents();
    void paintCanvas(juce::Graphics&);
    void layout(juce::Rectangle<int> bounds);
    void setKeysShown(bool shown);
    void showThemeMenu();
    void setTheme(palette::Theme);
    void applySizeLimits();
    int logicalHeight() const;
    float m_scale = 1.0f;

    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    /** The knobs' live modulation, from the engine (ModKnob's order), a few times
        faster than the rest of the panel refreshes. */
    std::array<ParamKnob*, ModKnob::Count> m_modKnobs {};
    juce::TimedCallback m_modTimer { [this] { showModulation(); } };
    void showModulation();

    void refresh();
    void refreshZoneFields();
    void showTab(int tab);
    void showProgramMenu();
    void selectProgram(int slot);
    void loadFiles(const juce::StringArray& files, int key);
    void chooseFiles(bool add);
    void stepFile(int direction);
    const Zone* selectedZone() const;
    void editZone(const std::function<void(Zone&)>& change);
    /** Changes the program's zones (a copy), then selects the zone given. */
    void editZones(const std::function<void(std::vector<Zone>&)>& change, int select);
    void showZoneMenu(int zone, const std::vector<int>& stacked, int key, int vel);
    /** The waveform's right-click menu: the frame clicked. */
    void showSampleMenu(juce::int64 frame);
    /** ...a wavetable's: its selected frames. */
    void showCycleMenu();
    /** Moves Position to a wavetable frame. */
    void playCycle(int cycle);
    void updateZoomButtons();
    /** Edits the selected zone's sample, keeping the view; the edit returns what to select. */
    void editSample(const std::function<WaveView::Range(Zone&)>& edit);
    std::optional<Zone> m_zoneClipboard;   // Copy Settings: what Paste Settings applies
    void findLoop();
    ValueField* addField(const juce::String& label);
    void setMessage(const juce::String& message);
    int currentSlot() const { return m_processor.getCurrentProgram(); }

    std::unique_ptr<juce::FileChooser> m_chooser;
    void exportProgram();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SamplerEditor)
};

} // namespace sampler
