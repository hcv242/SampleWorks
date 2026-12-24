/*
  ==============================================================================

    TimePitchDialog.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2026 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "TimePitchDialog.h"
#include "../DSP/TimePitchEngine.h"
#include "../DSP/RepitchEngine.h"
#include "../Audio/AudioEngine.h"
#include "ThemeManager.h"
#include "../DSP/PercussionPitch.h"
#include "../Utils/NoteNames.h"
#include "UIConstants.h"

#include <cmath>

namespace ui = sampleworks::ui;

namespace
{
    // "G#1 +14 ct"
    juce::String describeNote(double note)
    {
        const int nearest = juce::roundToInt(note);
        const int cents = juce::roundToInt((note - nearest) * 100.0);
        return sampleworks::noteName(nearest)
             + (cents == 0 ? juce::String() : (cents > 0 ? " +" : " ") + juce::String(cents) + " ct");
    }

    juce::String signedNumber(double v, int decimals)
    {
        return (v > 0.0 ? "+" : "") + juce::String(v, decimals);
    }
}

//==============================================================================
// Tune Percussion: the hit's pitch over time, with the current and target pitch
//==============================================================================

class TimePitchDialog::PitchCurve : public juce::Component
{
public:
    explicit PitchCurve(std::vector<PercussionPitch::Point> t) : track(std::move(t))
    {
        setInterceptsMouseClicks(false, false);
        setTitle("Pitch over time");
    }

    void setPitches(double sourceNote, double targetNote)
    {
        source = sourceNote;
        target = targetNote;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        const auto bounds = getLocalBounds().toFloat();
        g.setColour(theme.waveformBackground);
        g.fillRect(bounds);
        g.setColour(theme.border);
        g.drawRect(bounds, 1.0f);
        g.setFont(ui::smallFont());

        if (track.empty())
        {
            g.setColour(theme.textMuted);
            g.drawText("No pitch found", getLocalBounds(), juce::Justification::centred);
            return;
        }

        double low = 1.0e9, high = -1.0e9;
        auto include = [&](double note) { low = std::min(low, note); high = std::max(high, note); };
        for (const auto& p : track)
            include(PercussionPitch::hzToNote(p.hz));
        if (source > 0.0) include(source);
        if (target > 0.0) include(target);
        low -= 2.0;
        high += 2.0;

        const auto area = bounds.reduced(1.0f);
        const double end = std::max(0.05, track.back().seconds * 1.05);
        auto yOf = [&](double note)
            { return area.getBottom() - static_cast<float>((note - low) / (high - low)) * area.getHeight(); };
        auto xOf = [&](double seconds)
            { return area.getX() + static_cast<float>(seconds / end) * area.getWidth(); };

        // The track: louder moments are more opaque; a break where it jumps.
        for (size_t i = 1; i < track.size(); ++i)
        {
            const auto& a = track[i - 1];
            const auto& b = track[i];
            const double na = PercussionPitch::hzToNote(a.hz), nb = PercussionPitch::hzToNote(b.hz);
            if (b.seconds - a.seconds > 0.012 || std::abs(na - nb) > 5.0)
                continue;
            g.setColour(theme.text.withAlpha(0.25f + 0.75f * std::sqrt(b.level)));
            g.drawLine(xOf(a.seconds), yOf(na), xOf(b.seconds), yOf(nb), 2.0f);
        }

        auto drawPitch = [&](double note, const juce::String& name, juce::Colour colour, bool above)
        {
            if (note <= 0.0)
                return;
            const float y = yOf(note);
            g.setColour(colour);
            const float dashes[] = { 5.0f, 4.0f };
            g.drawDashedLine({ area.getX(), y, area.getRight(), y }, dashes, 2, 1.0f);
            const int textY = juce::jlimit(1, getHeight() - 15, juce::roundToInt(above ? y - 15.0f : y + 1.0f));
            g.drawText(name + " " + describeNote(note), 0, textY, getWidth() - 6, 14,
                       juce::Justification::centredRight);
        };
        const bool targetAbove = target >= source;
        drawPitch(source, "Now", theme.textMuted, ! targetAbove);
        drawPitch(target, "Target", theme.accent, targetAbove);
    }

private:
    std::vector<PercussionPitch::Point> track;
    double source = 0.0, target = 0.0;
};

//==============================================================================
// Construction
//==============================================================================

TimePitchDialog::TimePitchDialog(Mode mode,
                                 const juce::AudioBuffer<float>& audioBuffer,
                                 double sampleRate,
                                 bool hasSelection,
                                 double selectionStartSeconds,
                                 double selectionEndSeconds,
                                 double cursorSeconds,
                                 AudioEngine* audioEngine,
                                 juce::Component* documentLifeline)
    : m_mode(mode)
    , m_sampleRate(sampleRate)
    , m_audioEngine(audioEngine)
    , m_documentLifeline(documentLifeline)
{
    const bool isStretch = (m_mode == Mode::TimeStretch);
    const bool isRepitch = (m_mode == Mode::Repitch);
    const bool isTuning  = (m_mode == Mode::TunePercussion);

    // Accessible name: preserved even when the native title bar hides the
    // in-content header text drawn in paint().
    setTitle(modeTitle(m_mode));

    m_hasSelection          = hasSelection;
    m_selectionStartSeconds = selectionStartSeconds;
    m_selectionEndSeconds   = selectionEndSeconds;

    if (sampleRate > 0.0)
        m_fullDurationSeconds = (double) audioBuffer.getNumSamples() / sampleRate;

    // Apply is selection-scoped when a selection exists, so projections and the
    // target-duration entry describe the selected range (else the whole file).
    m_processDurationSeconds =
        (hasSelection && selectionEndSeconds > selectionStartSeconds)
            ? (selectionEndSeconds - selectionStartSeconds)
            : m_fullDurationSeconds;

    // Own a copy of the preview excerpt (not the live document buffer). Rendering
    // the whole file through SoundTouch is slow, so we only render this excerpt.
    const auto range = computePreviewExcerpt(audioBuffer.getNumSamples(), sampleRate,
                                             hasSelection, selectionStartSeconds,
                                             selectionEndSeconds, cursorSeconds);
    m_excerptFileStartSeconds = (sampleRate > 0.0) ? (range.getStart() / sampleRate) : 0.0;
    const int excerptLen = (int) juce::jmax((juce::int64) 0, range.getLength());
    if (excerptLen > 0 && audioBuffer.getNumChannels() > 0)
    {
        m_originalExcerpt.setSize(audioBuffer.getNumChannels(), excerptLen);
        for (int ch = 0; ch < audioBuffer.getNumChannels(); ++ch)
            m_originalExcerpt.copyFrom(ch, 0, audioBuffer, ch,
                                       (int) range.getStart(), excerptLen);
    }

    //--------------------------------------------------------------------------
    // Help line -- wording mirrors the previous AlertWindow prompts.

    m_helpLabel.setText(isStretch
        ? "Stretch or compress the file's tempo without changing pitch. "
          "Range: -95% (very slow) to +5000% (very fast)."
        : isRepitch
        ? "Change pitch like tape or a sampler: higher plays faster and shorter, "
          "lower plays slower and longer. Nothing is time-stretched, so there are "
          "no stretch artifacts."
        : isTuning
        ? "Tune a kick, tom, 808 or other pitched hit to a note. It is resampled, "
          "never time-stretched, so there are no stretch artifacts and the length "
          "changes a little with the pitch."
        : "Shift the file's pitch without changing length. Use whole semitones "
          "(e.g. 12 = 1 octave up) or fractions for cents. Range: -60 to +60 (5 octaves).",
        juce::dontSendNotification);
    m_helpLabel.setJustificationType(juce::Justification::topLeft);
    m_helpLabel.setColour(juce::Label::textColourId,
                          sampleworks::ThemeManager::getInstance().getCurrent().textMuted);
    m_helpLabel.setFont(ui::smallFont());
    addAndMakeVisible(m_helpLabel);

    // The help label caches a theme token, so re-apply it on theme switches
    // (Sec 6.11) for the case where the theme changes while the dialog is open.
    sampleworks::ThemeManager::getInstance().addChangeListener(this);

    //--------------------------------------------------------------------------
    // Parameter row.

    m_paramLabel.setText(isStretch ? "Tempo change (%):" : "Semitones:",
                         juce::dontSendNotification);
    m_paramLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(m_paramLabel);

    m_paramSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    if (isStretch)
    {
        m_paramSlider.setRange(-95.0, 5000.0, 0.1);
        m_paramSlider.setTextValueSuffix(" %");
    }
    else if (isRepitch)
    {
        m_paramSlider.setRange(-RepitchEngine::kMaxSemitones, RepitchEngine::kMaxSemitones, 1.0);
        m_paramSlider.setTextValueSuffix(" st");
    }
    else
    {
        m_paramSlider.setRange(-60.0, 60.0, 0.01);
        m_paramSlider.setTextValueSuffix(" st");
    }
    m_paramSlider.setValue(0.0, juce::dontSendNotification);
    m_paramSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false,
                                  ui::kSliderTextWidth + 20, ui::kInputHeight);
    m_paramSlider.onValueChange = [this]() { updateSummary(); };
    addAndMakeVisible(m_paramSlider);
    m_paramLabel.setVisible(! isTuning);
    m_paramSlider.setVisible(! isTuning);

    //--------------------------------------------------------------------------
    // Cents row (Repitch and Tune) -- fine tuning on top of whole semitones.

    if (isRepitch || isTuning)
    {
        m_centsLabel.setText(isTuning ? "Fine tune:" : "Cents:", juce::dontSendNotification);
        m_centsLabel.setJustificationType(juce::Justification::centredLeft);
        addAndMakeVisible(m_centsLabel);

        m_centsSlider.setSliderStyle(juce::Slider::LinearHorizontal);
        m_centsSlider.setRange(isTuning ? -50.0 : -100.0, isTuning ? 50.0 : 100.0, 1.0);
        m_centsSlider.setTextValueSuffix(" ct");
        m_centsSlider.setValue(0.0, juce::dontSendNotification);
        m_centsSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false,
                                      ui::kSliderTextWidth + 20, ui::kInputHeight);
        m_centsSlider.setDoubleClickReturnValue(true, 0.0);
        m_centsSlider.onValueChange = [this]() { updateSummary(); };
        addAndMakeVisible(m_centsSlider);

        m_paramSlider.setDoubleClickReturnValue(true, 0.0);
    }

    //--------------------------------------------------------------------------
    // Summary line.

    m_summaryLabel.setJustificationType(juce::Justification::centredLeft);
    m_summaryLabel.setFont(ui::smallFont());
    addAndMakeVisible(m_summaryLabel);

    //--------------------------------------------------------------------------
    // Target-duration entry (TimeStretch only) -- type an exact output length.

    if (isStretch)
    {
        m_targetLabel.setText("Target duration (s):", juce::dontSendNotification);
        m_targetLabel.setJustificationType(juce::Justification::centredLeft);
        addAndMakeVisible(m_targetLabel);

        m_targetEditor.setJustification(juce::Justification::centredLeft);
        m_targetEditor.setInputRestrictions(12, "0123456789.");
        m_targetEditor.onReturnKey  = [this]() { commitTargetDuration(); };
        m_targetEditor.onFocusLost  = [this]() { commitTargetDuration(); };
        addAndMakeVisible(m_targetEditor);
    }

    //--------------------------------------------------------------------------
    // Scope line -- makes it explicit that Apply matches Preview's scope.

    m_scopeLabel.setJustificationType(juce::Justification::centredLeft);
    m_scopeLabel.setFont(ui::smallFont());
    m_scopeLabel.setColour(juce::Label::textColourId,
                           sampleworks::ThemeManager::getInstance().getCurrent().textMuted);
    addAndMakeVisible(m_scopeLabel);
    updateScopeLabel();

    //--------------------------------------------------------------------------
    // Footer buttons (Sec 6.8).

    m_previewButton.setButtonText("Preview");
    m_previewButton.onClick = [this]()
    {
        // Stop only if the preview is really playing; if it already stopped
        // (ended, or stopped elsewhere) this click starts it again.
        if (m_previewActive && engineUsable() && m_audioEngine->isPlaying())
            stopPreview();
        else
            startPreview();
    };

    m_previewWatcher.onTick = [this]()
    {
        // Debounced re-render pending: it restarts playback itself.
        if (! m_previewActive || isTimerRunning())
            return;
        if (! engineUsable() || ! m_audioEngine->isPlaying())
            stopPreview();
    };
    addAndMakeVisible(m_previewButton);

    m_bypassButton.setButtonText("Bypass");
    m_bypassButton.setEnabled(false);   // Enabled only while previewing.
    m_bypassButton.onClick = [this]()
    {
        if (! m_previewActive || ! engineUsable())
            return;
        m_bypassActive = ! m_bypassActive;
        m_bypassButton.setButtonText(m_bypassActive ? "Bypassed" : "Bypass");
        if (m_bypassActive)
        {
            // Themed warning surface with brightness-computed text (Sec 6.11),
            // mirroring PluginChainPanel::updateBypassButtonAppearance().
            const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
            const auto textColour = theme.warning.getPerceivedBrightness() > 0.5f
                                        ? juce::Colours::black
                                        : juce::Colours::white;
            m_bypassButton.setColour(juce::TextButton::buttonColourId, theme.warning);
            m_bypassButton.setColour(juce::TextButton::textColourOffId, textColour);
        }
        else
        {
            m_bypassButton.removeColour(juce::TextButton::buttonColourId);
            m_bypassButton.removeColour(juce::TextButton::textColourOffId);
        }

        reloadActiveBuffer();   // startBufferPreview restarts playback itself
    };
    addAndMakeVisible(m_bypassButton);

    m_loopToggle.setButtonText("Loop");
    m_loopToggle.setToggleState(true, juce::dontSendNotification);  // Default ON.
    m_loopToggle.onClick = [this]()
    {
        if (m_previewActive && engineUsable())
            reloadActiveBuffer();
    };
    addAndMakeVisible(m_loopToggle);

    m_applyButton.setButtonText("Apply");
    m_applyButton.onClick = [this]()
    {
        stopPreview();   // tear down before applying so the doc isn't left previewing
        if (m_mode == Mode::TunePercussion)
            commitSourcePitch();   // a pitch typed without pressing Return
        if (onApply)
            onApply(currentValue());

        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(1);
    };
    addAndMakeVisible(m_applyButton);

    m_cancelButton.setButtonText("Cancel");
    m_cancelButton.onClick = [this]()
    {
        stopPreview();
        if (onCancel)
            onCancel();

        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(0);
    };
    addAndMakeVisible(m_cancelButton);

    //--------------------------------------------------------------------------
    // Initial state.

    if (isTuning)
        setUpTuning();
    updateSummary();
    // TimeStretch adds a target-duration row and Repitch a cents row; all
    // modes add a scope line. Heights exclude the 36px header, which the
    // native title bar reclaims (useNativeTitleBar is always true here).
    setSize(490, isTuning ? 404 : isStretch ? 252 : isRepitch ? 252 : 212);

    setWantsKeyboardFocus(true);
    juce::Component::SafePointer<juce::Component> firstControl(
        isTuning ? static_cast<juce::Component*>(&m_noteBox) : &m_paramSlider);
    juce::MessageManager::callAsync([firstControl]()
    {
        if (firstControl != nullptr)
            firstControl->grabKeyboardFocus();
    });
}

TimePitchDialog::~TimePitchDialog()
{
    sampleworks::ThemeManager::getInstance().removeChangeListener(this);

    // Safety net for every close path: never leave the engine in preview mode.
    stopTimer();
    stopPreview();
}

void TimePitchDialog::changeListenerCallback(juce::ChangeBroadcaster* source)
{
    if (source == &sampleworks::ThemeManager::getInstance())
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        m_helpLabel.setColour(juce::Label::textColourId, theme.textMuted);
        m_scopeLabel.setColour(juce::Label::textColourId, theme.textMuted);

        // Re-apply the cached bypass-active colour so it tracks the new theme.
        if (m_bypassActive)
        {
            const auto textColour = theme.warning.getPerceivedBrightness() > 0.5f
                                        ? juce::Colours::black
                                        : juce::Colours::white;
            m_bypassButton.setColour(juce::TextButton::buttonColourId, theme.warning);
            m_bypassButton.setColour(juce::TextButton::textColourOffId, textColour);
        }
        repaint();
    }
}

//==============================================================================
// Tune Percussion
//==============================================================================

void TimePitchDialog::setUpTuning()
{
    const auto pitch = PercussionPitch::detect(m_originalExcerpt, m_sampleRate);

    m_pitchCurve = std::make_unique<PitchCurve>(pitch.track);
    addAndMakeVisible(*m_pitchCurve);

    m_sourceLabel.setText("Current pitch:", juce::dontSendNotification);
    m_sourceLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(m_sourceLabel);

    m_sourceEditor.setTitle("Current pitch");
    m_sourceEditor.setTooltip("Detected from the audio. If it is wrong, type a frequency (52.3) or a note (G#1).");
    m_sourceEditor.onReturnKey = [this]() { commitSourcePitch(); };
    m_sourceEditor.onFocusLost = [this]() { commitSourcePitch(); };
    addAndMakeVisible(m_sourceEditor);

    m_sourceInfo.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(m_sourceInfo);

    m_targetLabel.setText("Tune to:", juce::dontSendNotification);
    m_targetLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(m_targetLabel);

    m_noteBox.setTitle("Tune to");
    m_noteBox.onChange = [this]()
    {
        m_notePicked = true;
        updateSummary();
    };
    addAndMakeVisible(m_noteBox);

    setSourcePitch(pitch.found() ? PercussionPitch::hzToNote(pitch.hz) : 0.0,
                   ! pitch.found() ? "Not found: type a frequency or note"
                                   : pitch.clear ? juce::String()
                                                 : juce::String("unclear, check by ear"));
}

double TimePitchDialog::parsePitch(const juce::String& textIn)
{
    auto text = textIn.trim().toLowerCase();
    if (text.endsWith("hz"))
        text = text.dropLastCharacters(2).trim();
    text = text.replaceCharacter(',', '.');

    double note = 0.0;
    if (text.isNotEmpty() && text.containsOnly("0123456789."))
        note = PercussionPitch::hzToNote(text.getDoubleValue());
    else
        note = juce::jmax(0, sampleworks::parseNoteName(text));

    const double hz = PercussionPitch::noteToHz(note);
    return hz >= 10.0 && hz <= 10000.0 ? note : 0.0;
}

void TimePitchDialog::commitSourcePitch()
{
    if (m_sourceEditor.getText() == m_sourceText)
        return;   // untouched: keep the detected value's full precision

    const double note = parsePitch(m_sourceEditor.getText());
    if (note > 0.0)
        setSourcePitch(note, {});
    else
        m_sourceEditor.setText(m_sourceText, false);
}

void TimePitchDialog::setSourcePitch(double note, const juce::String& remark)
{
    m_sourceNote = note;
    const bool known = note > 0.0;

    m_sourceText = known ? juce::String(PercussionPitch::noteToHz(note), 2) + " Hz" : juce::String();
    m_sourceEditor.setText(m_sourceText, false);
    m_sourceInfo.setText((known ? describeNote(note) : juce::String())
                             + (known && remark.isNotEmpty() ? "  (" + remark + ")" : remark),
                         juce::dontSendNotification);

    // An octave either way; the nearest note unless the user picked another.
    const int nearest = juce::roundToInt(note);
    const int picked = m_noteBox.getSelectedId() - 1;
    m_noteBox.clear(juce::dontSendNotification);
    if (known)
    {
        for (int n = juce::jmin(127, nearest + 12); n >= juce::jmax(0, nearest - 12); --n)
            m_noteBox.addItem(sampleworks::noteName(n) + "   (" + signedNumber(n - note, 2) + " st)", n + 1);
        const bool keep = m_notePicked && m_noteBox.indexOfItemId(picked + 1) >= 0;
        m_noteBox.setSelectedId((keep ? picked : nearest) + 1, juce::dontSendNotification);
    }
    m_noteBox.setEnabled(known);
    m_centsSlider.setEnabled(known);
    m_applyButton.setEnabled(known);
    updateSummary();
}

double TimePitchDialog::targetNote() const
{
    const int id = m_noteBox.getSelectedId();
    return m_sourceNote > 0.0 && id > 0 ? (id - 1) + m_centsSlider.getValue() / 100.0 : 0.0;
}

//==============================================================================
// Pure helpers
//==============================================================================

juce::Range<juce::int64> TimePitchDialog::computePreviewExcerpt(
    juce::int64 totalSamples, double sampleRate,
    bool hasSelection, double selectionStartSeconds,
    double selectionEndSeconds, double cursorSeconds) noexcept
{
    if (totalSamples <= 0 || sampleRate <= 0.0)
        return { 0, 0 };

    const double startSeconds = hasSelection ? selectionStartSeconds : cursorSeconds;
    juce::int64 start = (juce::int64) std::llround(startSeconds * sampleRate);
    start = juce::jlimit((juce::int64) 0, totalSamples, start);

    const juce::int64 maxLen =
        (juce::int64) std::llround(kPreviewSeconds * sampleRate);
    juce::int64 end = juce::jmin(totalSamples, start + maxLen);

    // When a selection exists, never preview past its end -- Apply is
    // selection-scoped, so preview and Apply must cover the same range
    // (capped at kPreviewSeconds when the selection is longer).
    if (hasSelection)
    {
        juce::int64 selEnd = (juce::int64) std::llround(selectionEndSeconds * sampleRate);
        selEnd = juce::jlimit(start, totalSamples, selEnd);
        end = juce::jmin(end, selEnd);
    }

    return { start, end };
}

bool TimePitchDialog::previewIsPlayable(int numSamples, int numChannels) noexcept
{
    return numSamples > 0 && numChannels > 0;
}

//==============================================================================
// Audio preview (Sec 6.8)
//==============================================================================

bool TimePitchDialog::engineUsable() const noexcept
{
    return m_audioEngine != nullptr && m_documentLifeline.getComponent() != nullptr;
}

void TimePitchDialog::renderProcessed()
{
    try
    {
        TimePitchEngine::Recipe recipe;
        if (m_mode == Mode::TimeStretch)
            recipe.tempoPercent = currentValue();
        else if (m_mode == Mode::Repitch || m_mode == Mode::TunePercussion)
            recipe.repitchSemitones = currentValue();
        else
            recipe.pitchSemitones = currentValue();

        if (TimePitchEngine::isIdentity(recipe))
            m_processedBuffer.makeCopyOf(m_originalExcerpt);   // preview original
        else
            m_processedBuffer =
                TimePitchEngine::apply(m_originalExcerpt, m_sampleRate, recipe);
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("TimePitchDialog::renderProcessed - "
                                 + juce::String(e.what()));
        m_summaryLabel.setText("Preview failed: " + juce::String(e.what()),
                               juce::dontSendNotification);
        m_processedBuffer.setSize(0, 0);
    }

    m_processedPlayable = previewIsPlayable(m_processedBuffer.getNumSamples(),
                                            m_processedBuffer.getNumChannels());
}

bool TimePitchDialog::reloadActiveBuffer()
{
    if (! engineUsable() || ! m_previewActive)
        return false;

    const auto& buf = m_bypassActive ? m_originalExcerpt : m_processedBuffer;
    return m_audioEngine->startBufferPreview(buf, m_sampleRate, buf.getNumChannels(),
                                             m_loopToggle.getToggleState(),
                                             m_excerptFileStartSeconds);
}

void TimePitchDialog::startPreview()
{
    if (! engineUsable())
        return;

    if (! previewIsPlayable(m_originalExcerpt.getNumSamples(),
                            m_originalExcerpt.getNumChannels()))
    {
        m_summaryLabel.setText("Nothing to preview at the cursor / selection.",
                               juce::dontSendNotification);
        return;
    }

    renderProcessed();
    if (! m_processedPlayable)
    {
        m_summaryLabel.setText("Result is empty - nothing to preview.",
                               juce::dontSendNotification);
        return;
    }

    m_previewActive = true;
    m_bypassActive  = false;
    if (! reloadActiveBuffer())
    {
        stopPreview();
        return;
    }

    m_previewButton.setButtonText("Stop Preview");   // matches sibling dialogs (Sec 6.8)
    m_previewWatcher.startTimer(kPreviewWatchMs);
    m_previewButton.setColour(juce::TextButton::buttonColourId,
                              ui::colour(ui::kButtonPreviewActive));
    m_bypassButton.setEnabled(true);
}

void TimePitchDialog::stopPreview()
{
    if (engineUsable())
        m_audioEngine->stopSelectionPreview();
    stopTimer();
    m_previewWatcher.stopTimer();

    m_previewActive = false;
    m_bypassActive  = false;
    m_previewButton.setButtonText("Preview");
    m_previewButton.removeColour(juce::TextButton::buttonColourId);
    m_bypassButton.setButtonText("Bypass");
    m_bypassButton.removeColour(juce::TextButton::buttonColourId);
    m_bypassButton.removeColour(juce::TextButton::textColourOffId);
    m_bypassButton.setEnabled(false);
}

void TimePitchDialog::timerCallback()
{
    stopTimer();
    if (! m_previewActive)
        return;

    if (! engineUsable())   // document closed while a re-render was pending
    {
        stopPreview();
        return;
    }

    renderProcessed();
    if (! m_processedPlayable)
    {
        m_summaryLabel.setText("Result is empty - nothing to preview.",
                               juce::dontSendNotification);
        stopPreview();
        return;
    }

    reloadActiveBuffer();   // startBufferPreview restarts playback itself
}

//==============================================================================
// UI helpers
//==============================================================================

void TimePitchDialog::updateSummary()
{
    if (m_mode == Mode::TimeStretch)
    {
        const double tempoPercent = m_paramSlider.getValue();
        // Slower tempo -> longer output: scale by 100 / (100 + tempoPercent).
        // tempoPercent is clamped to [-50, +500], so the denominator stays >= 50.
        const double denom = 100.0 + tempoPercent;
        if (m_processDurationSeconds > 0.0 && denom > 0.0)
        {
            const double projected = m_processDurationSeconds * (100.0 / denom);
            m_summaryLabel.setText(
                "Projected duration: " + juce::String(projected, 3) + " s"
                + "  (was " + juce::String(m_processDurationSeconds, 3) + " s)",
                juce::dontSendNotification);

            // Reflect the projected length back into the target-duration editor.
            // setText(false) does not notify, so this never re-triggers commit.
            m_targetEditor.setText(juce::String(projected, 3), false);
        }
        else
        {
            m_summaryLabel.setText(juce::String(), juce::dontSendNotification);
        }
    }
    else if (m_mode == Mode::Repitch)
    {
        // Echo the two controls as set, then the combined result.
        auto signedInt = [](double v)
        {
            const int i = juce::roundToInt(v);
            return (i > 0 ? "+" : "") + juce::String(i);
        };
        const double semis = currentValue();
        const double speed = RepitchEngine::speedRatio(semis);
        juce::String text = signedInt(m_paramSlider.getValue()) + " st "
                          + signedInt(m_centsSlider.getValue()) + " ct";
        if (std::abs(m_centsSlider.getValue()) > 0.0)
            text += " (" + juce::String(semis, 2) + " st)";
        text += ":  speed x" + juce::String(speed, 4);
        if (m_processDurationSeconds > 0.0)
            text += ",  length " + juce::String(m_processDurationSeconds, 3) + " s -> "
                  + juce::String(m_processDurationSeconds / speed, 3) + " s";
        m_summaryLabel.setText(text, juce::dontSendNotification);
    }
    else if (m_mode == Mode::TunePercussion)
    {
        const double target = targetNote();
        m_pitchCurve->setPitches(m_sourceNote, target);
        juce::String text;
        if (target > 0.0)
        {
            const double semis = currentValue();
            text = signedNumber(semis, 2) + " st:  "
                 + juce::String(PercussionPitch::noteToHz(m_sourceNote), 2) + " Hz -> "
                 + juce::String(PercussionPitch::noteToHz(target), 2) + " Hz,  length "
                 + juce::String(m_processDurationSeconds, 3) + " s -> "
                 + juce::String(m_processDurationSeconds / RepitchEngine::speedRatio(semis), 3) + " s";
        }
        m_summaryLabel.setText(text, juce::dontSendNotification);
    }
    else
    {
        const double semis = m_paramSlider.getValue();
        // Snap sub-audible residue (e.g. 5e-14) to a clean zero for display.
        double cents = semis * 100.0;
        if (std::abs(cents) < 0.05)
            cents = 0.0;
        m_summaryLabel.setText(
            "Length is preserved. Shift: " + juce::String(semis, 2)
            + " semitones (" + juce::String(cents, 1) + " cents).",
            juce::dontSendNotification);
    }

    // Debounced preview re-render: a single hook covers the slider.
    if (m_previewActive)
        startTimer(kPreviewDebounceMs);
}

double TimePitchDialog::currentValue() const
{
    if (m_mode == Mode::TunePercussion)
    {
        const double target = targetNote();
        return target > 0.0 ? target - m_sourceNote : 0.0;
    }
    if (m_mode == Mode::Repitch)
        return m_paramSlider.getValue() + m_centsSlider.getValue() / 100.0;
    return m_paramSlider.getValue();
}

juce::String TimePitchDialog::modeTitle(Mode mode)
{
    switch (mode)
    {
        case Mode::TimeStretch: return "Time Stretch";
        case Mode::Repitch:     return "Repitch";
        case Mode::TunePercussion: return "Tune Percussion";
        case Mode::PitchShift:  break;
    }
    return "Pitch Shift";
}

void TimePitchDialog::updateScopeLabel()
{
    if (m_hasSelection && m_selectionEndSeconds > m_selectionStartSeconds)
    {
        m_scopeLabel.setText(
            "Applies to: selection (" + formatTime(m_selectionStartSeconds)
            + " - " + formatTime(m_selectionEndSeconds) + ")",
            juce::dontSendNotification);
    }
    else
    {
        m_scopeLabel.setText("Applies to: entire file", juce::dontSendNotification);
    }
}

void TimePitchDialog::commitTargetDuration()
{
    if (m_mode != Mode::TimeStretch)
        return;

    const double target = m_targetEditor.getText().getDoubleValue();
    if (target <= 0.0 || m_processDurationSeconds <= 0.0)
    {
        updateSummary();   // reject invalid input; restore the shown target
        return;
    }

    // tempoPercent so that processDuration * 100 / (100 + tempo) == target.
    double tempoPercent = (m_processDurationSeconds / target - 1.0) * 100.0;
    tempoPercent = juce::jlimit(-95.0, 5000.0, tempoPercent);

    // Notify so onValueChange -> updateSummary() refreshes the readout/editor.
    m_paramSlider.setValue(tempoPercent, juce::sendNotificationSync);
}

juce::String TimePitchDialog::formatTime(double seconds)
{
    if (seconds < 0.0)
        seconds = 0.0;

    const int totalMs = (int) std::llround(seconds * 1000.0);
    const int minutes = totalMs / 60000;
    const int secs    = (totalMs / 1000) % 60;
    const int millis  = totalMs % 1000;

    return juce::String::formatted("%02d:%02d.%03d", minutes, secs, millis);
}

//==============================================================================
// Component overrides
//==============================================================================

bool TimePitchDialog::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey)
    {
        m_applyButton.triggerClick();
        return true;
    }
    if (key == juce::KeyPress::escapeKey)
    {
        m_cancelButton.triggerClick();
        return true;
    }
    return false;
}

void TimePitchDialog::paint(juce::Graphics& g)
{
    const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
    g.fillAll(theme.panel);

    // Title: redundant when the native OS title bar already shows "Time Stretch"/
    // "Pitch Shift", so skip drawing it and reclaim its space below.
    if (!m_usingNativeTitleBar)
    {
        g.setColour(theme.text);
        g.setFont(ui::sectionHeaderFont());
        g.drawText(modeTitle(m_mode),
                   getLocalBounds().removeFromTop(36),
                   juce::Justification::centred, true);
    }
}

void TimePitchDialog::resized()
{
    if (auto* topLevel = findParentComponentOfClass<juce::TopLevelWindow>())
        m_usingNativeTitleBar = topLevel->isUsingNativeTitleBar();

    auto area = getLocalBounds().reduced(ui::kDialogPadding);
    if (!m_usingNativeTitleBar)
        area.removeFromTop(36);   // Title space (painted in paint()).

    m_helpLabel.setBounds(area.removeFromTop(40));
    area.removeFromTop(ui::kSectionGap);

    if (m_mode == Mode::TunePercussion)
    {
        m_pitchCurve->setBounds(area.removeFromTop(108));
        area.removeFromTop(ui::kSectionGap);

        auto row = area.removeFromTop(ui::kInputHeight);
        m_sourceLabel.setBounds(row.removeFromLeft(120));
        m_sourceEditor.setBounds(row.removeFromLeft(100));
        row.removeFromLeft(ui::kRowGap);
        m_sourceInfo.setBounds(row);

        area.removeFromTop(ui::kRowGap);
        row = area.removeFromTop(ui::kInputHeight);
        m_targetLabel.setBounds(row.removeFromLeft(120));
        m_noteBox.setBounds(row.removeFromLeft(180));
    }
    else
    {
        auto row = area.removeFromTop(ui::kInputHeight + 6);
        m_paramLabel.setBounds(row.removeFromLeft(120));
        m_paramSlider.setBounds(row);
    }

    // Cents row (Repitch and Tune).
    if (m_mode == Mode::Repitch || m_mode == Mode::TunePercussion)
    {
        area.removeFromTop(ui::kRowGap);
        auto row = area.removeFromTop(ui::kInputHeight + 6);
        m_centsLabel.setBounds(row.removeFromLeft(120));
        m_centsSlider.setBounds(row);
    }

    area.removeFromTop(ui::kRowGap);
    m_summaryLabel.setBounds(area.removeFromTop(20));

    // Target-duration entry (TimeStretch only).
    if (m_mode == Mode::TimeStretch)
    {
        area.removeFromTop(ui::kRowGap);
        auto targetRow = area.removeFromTop(ui::kInputHeight);
        m_targetLabel.setBounds(targetRow.removeFromLeft(140));
        m_targetEditor.setBounds(targetRow.removeFromLeft(120));
    }

    area.removeFromTop(ui::kRowGap);
    m_scopeLabel.setBounds(area.removeFromTop(18));

    //--------------------------------------------------------------------------
    // Footer -- Sec 6.8: Left Preview | Bypass | Loop   Right Cancel | Apply.

    area.removeFromTop(area.getHeight() - 40);   // Push to bottom.
    auto buttonRow = area.removeFromTop(40);

    const int kBtnW = ui::kButtonWidth;
    const int kGapBtn = ui::kButtonGap;

    m_previewButton.setBounds(buttonRow.removeFromLeft(kBtnW));
    buttonRow.removeFromLeft(kGapBtn);
    m_bypassButton.setBounds(buttonRow.removeFromLeft(ui::kButtonWidthNarrow));
    buttonRow.removeFromLeft(kGapBtn);
    m_loopToggle.setBounds(buttonRow.removeFromLeft(60));

    m_applyButton.setBounds(buttonRow.removeFromRight(kBtnW));
    buttonRow.removeFromRight(kGapBtn);
    m_cancelButton.setBounds(buttonRow.removeFromRight(kBtnW));
}
