/*
  ==============================================================================

    SamplerComponents.h
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The panel's parts: knobs and selectors bound to parameters (each shows
    its value in its units, and takes typed values), read-out fields for a
    zone's settings, the sample view (start, end, loop and its crossfade),
    the zone map over the keyboard, and the envelope and LFO displays.

  ==============================================================================
*/

#pragma once

#include "SamplerLook.h"
#include "SamplerModel.h"
#include "SamplerParams.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace sampler
{

//==============================================================================
/** A knob bound to a parameter: name engraved above, value read-out below
    (click it to type a value; double-click the knob for the default). */
class ParamKnob : public juce::Component, private juce::Slider::Listener
{
public:
    ParamKnob(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label, bool bipolar = false);
    ~ParamKnob() override;

    /** Every knob is the same size: the dial, and the cell a knob takes in a grid
        (the dial, its name and its value). */
    static constexpr int dial = 44, cellWidth = 78, cellHeight = 72;

    void setLabel(const juce::String& label) { m_label = label; repaint(); }
    /** For angles (phase): one full turn, 0 at the top, so the pointer shows the angle itself. */
    void setFullCircle() { m_slider.setRotaryParameters(0.0f, juce::MathConstants<float>::twoPi, true); }
    void refreshValue() { repaint(); }
    /** Where modulation has the knob now, in the parameter's units (NaN: nowhere).
        Shown while a key is held: a dot at the rim, joined to the knob's own value by an arc. */
    void setModulatedValue(float value);

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void enablementChanged() override { repaint(); }   // the name and value grey out with it
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;

private:
    juce::RangedAudioParameter* m_param = nullptr;
    juce::String m_label;
    juce::Slider m_slider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> m_attachment;
    std::unique_ptr<juce::TextEditor> m_editor;
    juce::Rectangle<int> m_valueArea, m_labelArea;
    float m_modulated = -1.0f;   // the modulated value along the dial (0..1), -1: none

    void sliderValueChanged(juce::Slider*) override { repaint(m_valueArea); }
    void showEditor();
};

/** A selector bound to a choice parameter, its name engraved above. Given groups
    (all the parameter's choices, in order), its menu has a submenu for each. */
class ParamChoice : public juce::Component
{
public:
    ParamChoice(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label,
                const std::vector<ChoiceGroup>& groups = {});
    void paint(juce::Graphics&) override;
    void resized() override;
    juce::ComboBox& box() { return m_box; }

private:
    juce::String m_label;
    juce::ComboBox m_box;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> m_attachment;
};

/** An LED switch bound to a boolean parameter. */
class ParamToggle : public juce::ToggleButton
{
public:
    ParamToggle(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label);

private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> m_attachment;
};

/** A read-out for one of a zone's settings: drag up/down to change it,
    double-click to type. */
class ValueField : public juce::Component, public juce::SettableTooltipClient
{
public:
    ValueField(const juce::String& label);

    std::function<juce::String()> getText;
    std::function<void(int steps, bool fine)> onDrag;      // steps: + up, - down
    std::function<void(const juce::String&)> onTyped;
    std::function<void()> onClick;                        // instead of dragging (switch-like fields)

    void refresh() { repaint(); }
    void paint(juce::Graphics&) override;
    void enablementChanged() override { repaint(); }   // the name and value grey out with it
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::String m_label;
    int m_dragSteps = 0;
    bool m_dragged = false;
    std::unique_ptr<juce::TextEditor> m_editor;
};

/** A ValueField bound to a parameter (whole steps, like semitones): drag
    up/down or scroll to change it, double-click to type, alt-click for the default. */
class ParamField : public ValueField
{
public:
    ParamField(juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& label);

    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;

private:
    juce::RangedAudioParameter* m_param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> m_attachment;
    bool m_gesture = false;
    float value() const { return m_param->convertFrom0to1(m_param->getValue()); }
};

//==============================================================================
/** The selected zone's sample: drag S/E (start/end), the loop's points, the
    loop itself (inside it) and its crossfade (the handle left of the loop
    end). Pinch or scroll up and down to zoom at the pointer; swipe sideways,
    shift+wheel or drag the bar under the waveform to move along the sample.
    A wavetable's sample has no start, end or loop: click its frames to select
    them (drag or shift-click for several), double-click one to play it. */
class WaveView : public juce::Component, private juce::Timer
{
public:
    WaveView();

    void setZone(const Zone* zone, int zoneIndex);
    /** Dragging a loop point keeps the loop's length (moves the other point). */
    void setLengthLock(bool lock) { m_lengthLock = lock; }
    /** Wavetable zones: where Position is (0..1), shown as the frame it plays. */
    void setWavePosition(float position) { if (std::abs(position - m_wavePosition) > 1.0e-4f) { m_wavePosition = position; if (m_waveFrame > 0) repaint(); } }
    /** Seam view: the end of the loop (as played, crossfade in) joined to its
        start, zoomed in, with the seam's error. */
    void setSeamView(bool seam) { m_seam = seam; m_peaks.clear(); repaint(); }
    bool isSeamView() const { return m_seam; }
    std::function<void(const LoopEdit::State&)> onLoopChanged;

    /** The samples selected (drag over the waveform; empty: none; in a wavetable:
        whole frames). Cleared when another zone or sample is shown. */
    using Range = juce::Range<juce::int64>;
    Range selection() const { return m_selection; }
    void setSelection(Range range);
    /** The wavetable frames selected. */
    juce::Range<int> selectedCycles() const;
    void setSelectedCycles(juce::Range<int> cycles);
    /** A wavetable frame was double-clicked. */
    std::function<void(int)> onCyclePlay;
    /** The frames in view. */
    juce::Range<double> view() const { return { m_viewStart, m_viewStart + m_viewLength }; }
    void setView(juce::Range<double> frames);
    void showAll() { setView({ 0.0, (double) m_loop.totalSamples }); }
    /** Zooms in (above 1) or out, around the middle; in the seam view, around the seam. */
    void zoom(double factor) { zoomAt(factor, waveArea().getCentreX()); }
    /** Back to the whole sample; in the seam view, to a pixel a frame. */
    void resetZoom();
    bool isZoomed() const { return m_viewLength < (double) m_loop.totalSamples; }
    /** The zoom, the frames in view or the sample changed. */
    std::function<void()> onViewChanged;
    /** Right-click: the frame under the mouse. */
    std::function<void(juce::int64)> onContextMenu;
    /** The playheads of the sounding voices (zone index, position). */
    std::function<std::vector<std::pair<int, float>>()> getPlayheads;

    void paint(juce::Graphics&) override;
    void resized() override { m_peaks.clear(); }
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent& e, float scaleFactor) override { zoomAt(scaleFactor, e.position.x); }

private:
    enum class Handle { None, Scroll, Start, End, LoopStart, LoopEnd, LoopBody, Crossfade, SelectionStart, SelectionEnd, Select };
    static constexpr float kStrip = 16.0f;   // above the waveform: the markers' flags, and the bar that moves the loop
    static constexpr float kScrollBar = 9.0f;   // below it: the part of the sample in view
    std::shared_ptr<const SampleData> m_sample;
    std::shared_ptr<const juce::AudioBuffer<float>> m_crossfade;
    LoopEdit::State m_loop;
    int m_waveFrame = 0, m_waveFrames = 0;   // a wavetable zone: its frame size and count
    int m_hoverCycle = -1, m_cycleAnchor = 0;   // the wavetable frame under the mouse; where the selection began
    int cycleAt(float x) const;
    void selectCyclesTo(int cycle);             // from the anchor
    float m_wavePosition = 0.0f;
    bool m_lengthLock = false, m_seam = false;
    double m_seamFramesPerPixel = 1.0;
    void paintSeam(juce::Graphics& g);
    int m_zoneIndex = -1;
    double m_viewStart = 0.0, m_viewLength = 1.0;   // frames shown
    Handle m_drag = Handle::None, m_hover = Handle::None;
    float m_scrollGrab = 0.0f;                      // where on the scroll bar's thumb it is held
    juce::int64 m_dragOrigin = 0;                   // where it began (selecting: the end that stays)
    Range m_selection;
    LoopEdit::State m_dragStartLoop;
    std::vector<std::pair<float, float>> m_peaks;    // min/max a pixel column
    std::vector<std::pair<int, float>> m_playheads;

    juce::Rectangle<float> waveArea() const;
    juce::Rectangle<float> scrollTrack() const;
    juce::Rectangle<float> scrollThumb() const;
    void zoomAt(double factor, float anchorX);
    float frameToX(double frame) const;
    double xToFrame(float x) const;
    Handle handleAt(juce::Point<float> p) const;
    void buildPeaks();
    void timerCallback() override;
};

//==============================================================================
/** The keyboard under the zones, and the range of keys both of them show.
    Pinch (or scroll up and down) to zoom at the pointer, swipe sideways (or
    shift+wheel) to scroll; it starts with all 128 keys in view. */
class ZoomKeyboard : public juce::Component
{
public:
    explicit ZoomKeyboard(juce::MidiKeyboardState& state);

    std::function<void()> onViewChanged;

    /** A key's span in this component, as seen between the black keys: a white
        key stops where a black one covers it, so each key ends where the next starts. */
    float keyLeft(int key) const;
    float keyRight(int key) const { return key < 127 ? keyLeft(key + 1) : (float) m_keys.getRight(); }

    void zoom(float factor, float anchorX);
    void wheel(const juce::MouseWheelDetails& w, bool shiftDown, float anchorX);

    void resized() override { updateView(); }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { wheel(w, e.mods.isShiftDown(), e.position.x); }
    void mouseMagnify(const juce::MouseEvent& e, float scaleFactor) override { zoom(scaleFactor, e.position.x); }

private:
    /** As wide as all its keys, moved behind this component's edges to scroll. */
    struct Keys : juce::MidiKeyboardComponent
    {
        using juce::MidiKeyboardComponent::MidiKeyboardComponent;
        // To the parent, not to JUCE's own scrolling
        void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { juce::Component::mouseWheelMove(e, w); }
    };
    Keys m_keys;
    float m_zoom = 1.0f;     // 1: all the keys
    float m_start = 0.0f;    // pixels scrolled off the left

    void updateView();
};

/** The zones over the keyboard: across, the keys; up, the velocities.
    Click a zone to select it; drag it to move, its edges to resize.
    Zones stacked on top of each other: click the selected one again (without
    dragging) to select the next one under the mouse; right-click for the
    zone's commands, with the stacked zones listed to pick from.
    Zooms and scrolls with the keyboard. */
class ZoneMap : public juce::Component, public juce::FileDragAndDropTarget, public juce::SettableTooltipClient
{
public:
    explicit ZoneMap(ZoomKeyboard& keyboard);

    void setProgram(std::shared_ptr<const Program> program, int selected);
    std::function<void(int)> onSelect;
    std::function<void(int, const Zone&)> onZoneChanged;
    std::function<void(const juce::StringArray&, int key)> onFilesDropped;
    std::function<std::vector<int>()> getSoundingZones;
    /** Right-click: the zone clicked (-1: none), the zones under the mouse
        (smallest first), and the key and velocity there. */
    std::function<void(int zone, const std::vector<int>& stacked, int key, int vel)> onZoneMenu;

    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent&, float scaleFactor) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { m_dropHover = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { m_dropHover = false; repaint(); }
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    float keyLeft(int key) const;
    float keyRight(int key) const;
    int keyAt(float x) const;

private:
    enum class Edge { None, Body, Left, Right, Top, Bottom };
    ZoomKeyboard& m_keyboard;
    std::shared_ptr<const Program> m_program;
    int m_selected = -1;
    Edge m_edge = Edge::None;
    Zone m_dragZone;
    int m_dragKey = 0, m_dragVel = 0;
    bool m_dropHover = false;
    bool m_cycleOnUp = false;        // a click on the selected zone: on release, select the next one under it
    std::vector<int> m_stack;        // the zones under the last click (smallest first), for the "2/3" badge

    juce::Rectangle<float> zoneRect(const Zone& z) const;
    std::vector<int> zonesAt(juce::Point<float> p) const;
    void select(int zone);
    int velocityAt(float y) const;
    Edge edgeAt(const Zone& z, juce::Point<float> p) const;
};

//==============================================================================
/** An envelope's shape from its parameters. Drag a segment (attack, decay,
    release) up or down to bend it: logarithmic, linear, exponential;
    double-click it for its default curve. */
class EnvelopeView : public juce::Component, private juce::Timer
{
public:
    EnvelopeView(juce::AudioProcessorValueTreeState& state, const juce::String& prefix);
    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;

private:
    std::atomic<float> *m_attack, *m_decay, *m_sustain, *m_release;
    std::array<juce::RangedAudioParameter*, 3> m_curves {};   // attack, decay, release
    float m_last[7] {};
    int m_hover = -1, m_dragging = -1;
    float m_dragStartCurve = 0.0f;

    struct Layout { juce::Rectangle<float> area; float x0, x1, x2, x3, x4; };
    Layout layout() const;
    int segmentAt(float x) const;
    float curve(int segment) const;
    void timerCallback() override;
};

/** An LFO's wave, with its current value lit. */
class LfoView : public juce::Component, private juce::Timer
{
public:
    LfoView(juce::AudioProcessorValueTreeState& state, int index, std::function<float()> value);
    void paint(juce::Graphics&) override;

private:
    std::atomic<float> *m_shape, *m_phase;
    std::function<float()> m_value;
    float m_current = 0.0f;
    void timerCallback() override;
};

//==============================================================================
/** FM: one cycle of a sine carrier as the modulator bends it (Ratio, Amount, Feedback). */
class FmView : public juce::Component, private juce::Timer
{
public:
    explicit FmView(juce::AudioProcessorValueTreeState& state);
    void paint(juce::Graphics&) override;

private:
    std::atomic<float> *m_amount, *m_ratio, *m_feedback;
    std::array<float, 3> m_last { -1.0f, -1.0f, -1.0f };
    void timerCallback() override;
};

//==============================================================================
/** The output level: two slim bars (left, right) with the peak above in dB;
    click to clear the held peaks. */
class LevelMeter : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit LevelMeter(std::array<std::atomic<float>, 2>& peaks);
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override { m_held = { 0.0f, 0.0f }; repaint(); }

private:
    std::array<std::atomic<float>, 2>& m_peaks;
    std::array<float, 2> m_level {}, m_held {};
    void timerCallback() override;
};

} // namespace sampler
