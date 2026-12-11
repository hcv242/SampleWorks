/*
  ==============================================================================

    TrimSilenceDialog.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "TrimSilenceDialog.h"
#include "ThemeManager.h"
#include "ChannelColours.h"
#include "UIConstants.h"
#include "../Audio/AudioEngine.h"
#include "../DSP/HeadTailEngine.h"
#include <algorithm>

namespace ui = sampleworks::ui;

//==============================================================================
// The file's waveform, with the parts that will be cut dimmed.
//==============================================================================
class TrimSilenceDialog::WaveformView : public juce::Component
{
public:
    explicit WaveformView(const juce::AudioBuffer<float>& buffer) : m_buffer(buffer) {}

    void setKeptRange(juce::int64 start, juce::int64 end)
    {
        m_keepStart = start;
        m_keepEnd = end;
        repaint();
    }

    void resized() override { m_cacheWidth = -1; }

    void paint(juce::Graphics& g) override
    {
        const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
        g.fillAll(theme.waveformBackground);

        const int numCh = m_buffer.getNumChannels();
        const juce::int64 total = m_buffer.getNumSamples();
        auto r = getLocalBounds().reduced(1);
        if (numCh > 0 && total > 0 && r.getWidth() > 0)
        {
            buildCache(r.getWidth());
            const float laneH = (float) r.getHeight() / (float) numCh;
            for (int ch = 0; ch < numCh; ++ch)
            {
                g.setColour(sampleworks::channelColour(ch));
                const float mid = r.getY() + laneH * (ch + 0.5f);
                const float half = laneH * 0.5f - 1.0f;
                const auto& col = m_cache[(size_t) ch];
                for (int x = 0; x < (int) col.size(); ++x)
                    g.drawVerticalLine(r.getX() + x, mid - col[(size_t) x].second * half,
                                       mid - col[(size_t) x].first * half + 1.0f);
            }

            // Dim what will be cut; mark the kept edges.
            const auto xOf = [&](juce::int64 s) { return r.getX() + (float) ((double) s / (double) total * r.getWidth()); };
            const float a = xOf(m_keepStart), b = xOf(m_keepEnd);
            g.setColour(theme.background.withAlpha(0.65f));
            g.fillRect(juce::Rectangle<float>((float) r.getX(), (float) r.getY(), a - r.getX(), (float) r.getHeight()));
            g.fillRect(juce::Rectangle<float>(b, (float) r.getY(), r.getRight() - b, (float) r.getHeight()));
            g.setColour(theme.accent);
            g.drawVerticalLine(juce::roundToInt(a), (float) r.getY(), (float) r.getBottom());
            g.drawVerticalLine(juce::jmin(r.getRight() - 1, juce::roundToInt(b)), (float) r.getY(), (float) r.getBottom());
        }

        g.setColour(theme.border);
        g.drawRect(getLocalBounds());
    }

private:
    void buildCache(int width)
    {
        if (width == m_cacheWidth)
            return;
        m_cacheWidth = width;
        const juce::int64 total = m_buffer.getNumSamples();
        m_cache.assign((size_t) m_buffer.getNumChannels(), {});
        for (int ch = 0; ch < m_buffer.getNumChannels(); ++ch)
        {
            auto& col = m_cache[(size_t) ch];
            col.resize((size_t) width);
            const float* d = m_buffer.getReadPointer(ch);
            for (int x = 0; x < width; ++x)
            {
                const juce::int64 s0 = total * x / width;
                const juce::int64 s1 = juce::jmax(s0 + 1, total * (x + 1) / width);
                float lo = 0.0f, hi = 0.0f;
                for (juce::int64 i = s0; i < s1 && i < total; ++i)
                {
                    lo = juce::jmin(lo, d[i]);
                    hi = juce::jmax(hi, d[i]);
                }
                col[(size_t) x] = { juce::jlimit(-1.0f, 1.0f, lo), juce::jlimit(-1.0f, 1.0f, hi) };
            }
        }
    }

    const juce::AudioBuffer<float>& m_buffer;
    juce::int64 m_keepStart = 0;
    juce::int64 m_keepEnd = 0;
    int m_cacheWidth = -1;
    std::vector<std::vector<std::pair<float, float>>> m_cache;
};

//==============================================================================
HeadTailRecipe TrimSilenceDialog::makeRecipe(const Settings& s)
{
    HeadTailRecipe r;
    r.detectEnabled = true;
    r.detectionMode = HeadTailRecipe::DetectionMode::Peak;
    r.thresholdDB = s.thresholdDb;
    r.holdTimeMs = 10.0f;                     // ignore single stray peaks
    r.leadingPadMs = juce::jmax(0.0f, s.keepBeforeMs);
    r.trailingPadMs = juce::jmax(0.0f, s.keepAfterMs);
    r.minKeptDurationMs = 0.0f;
    r.maxTrimMs = 0.0f;
    r.notFoundBehavior = HeadTailRecipe::NotFoundBehavior::Skip;   // all silent: leave it

    // Fades over the kept margins only, so the sound itself is untouched.
    r.fadeInEnabled = s.fadeEdges && r.leadingPadMs > 0.0f;
    r.fadeInMs = r.leadingPadMs;
    r.fadeOutEnabled = s.fadeEdges && r.trailingPadMs > 0.0f;
    r.fadeOutMs = r.trailingPadMs;
    return r;
}

HeadTailRecipe TrimSilenceDialog::makeRecipeFor(const Settings& s, const juce::AudioBuffer<float>& buffer,
                                                double sampleRate)
{
    auto r = makeRecipe(s);
    const auto [soundStart, soundEnd] = HeadTailEngine::detectBoundaries(buffer, sampleRate, r);
    if (soundStart < 0 || soundEnd < 0 || sampleRate <= 0.0)
        return r;
    const double total = (double) buffer.getNumSamples();
    const double before = juce::jmin((double) soundStart, r.leadingPadMs * sampleRate / 1000.0);
    const double after = juce::jmin(total - (double) soundEnd, r.trailingPadMs * sampleRate / 1000.0);
    r.fadeInMs = (float) (before * 1000.0 / sampleRate);
    r.fadeOutMs = (float) (after * 1000.0 / sampleRate);
    r.fadeInEnabled = r.fadeInEnabled && r.fadeInMs > 0.0f;
    r.fadeOutEnabled = r.fadeOutEnabled && r.fadeOutMs > 0.0f;
    return r;
}

bool TrimSilenceDialog::previewIsPlayable(int numSamples, int numChannels) noexcept
{
    return numSamples > 0 && numChannels > 0;
}

//==============================================================================
TrimSilenceDialog::TrimSilenceDialog(const juce::AudioBuffer<float>& audioBuffer,
                                     double sampleRate,
                                     AudioEngine* audioEngine,
                                     juce::Component* documentLifeline)
    : m_sampleRate(sampleRate),
      m_audioEngine(audioEngine),
      m_documentLifeline(documentLifeline)
{
    setTitle("Trim Silence");
    m_originalBuffer.makeCopyOf(audioBuffer);   // nothing here reads the live document

    m_waveform = std::make_unique<WaveformView>(m_originalBuffer);
    addAndMakeVisible(*m_waveform);

    m_resultLabel.setFont(ui::bodyFont());
    addAndMakeVisible(m_resultLabel);

    const Settings defaults;
    addRow(m_thresholdLabel, "Silence threshold", m_thresholdSlider, -90.0, -20.0, 1.0,
           defaults.thresholdDb, " dB");
    m_thresholdSlider.setTooltip("Anything quieter than this at the start and end counts as silence");
    addRow(m_beforeLabel, "Keep before sound", m_beforeSlider, 0.0, 200.0, 1.0,
           defaults.keepBeforeMs, " ms", 20.0);
    m_beforeSlider.setTooltip("How much to keep before the sound starts, so its attack is not cut");
    addRow(m_afterLabel, "Keep after sound", m_afterSlider, 0.0, 2000.0, 1.0,
           defaults.keepAfterMs, " ms", 200.0);
    m_afterSlider.setTooltip("How much to keep after the sound drops below the threshold, for its decay");

    m_fadeToggle.setToggleState(defaults.fadeEdges, juce::dontSendNotification);
    m_fadeToggle.setTooltip("Fade in over the part kept before the sound and out over the part "
                            "kept after it");
    m_fadeToggle.onClick = [this] { settingsChanged(); };
    addAndMakeVisible(m_fadeToggle);

    m_previewButton.onClick = [this]
    {
        if (m_previewActive && engineUsable() && m_audioEngine->isPlaying())
            stopPreview();
        else
            startPreview();
    };
    m_previewButton.setEnabled(audioEngine != nullptr);
    m_cancelButton.onClick = [this]
    {
        stopPreview();
        if (onCancel)
            onCancel();
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(0);
    };
    m_applyButton.onClick = [this]
    {
        stopPreview();
        if (onApply)
            onApply(makeRecipeFor(getSettings(), m_originalBuffer, m_sampleRate));
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(1);
    };
    for (auto* b : { &m_previewButton, &m_cancelButton, &m_applyButton })
        addAndMakeVisible(*b);

    m_previewStopWatcher.isPreviewActive = [this] { return m_previewActive && !isTimerRunning(); };
    m_previewStopWatcher.isEnginePlaying = [this] { return engineUsable() && m_audioEngine->isPlaying(); };
    m_previewStopWatcher.onStoppedElsewhere = [this] { stopPreview(); };
    m_previewStopWatcher.start();

    setWantsKeyboardFocus(true);
    setSize(600, 380);
    updateResult();
}

TrimSilenceDialog::~TrimSilenceDialog()
{
    stopTimer();
    stopPreview();
}

void TrimSilenceDialog::addRow(juce::Label& label, const juce::String& text, juce::Slider& slider,
                               double min, double max, double step, double value,
                               const juce::String& suffix, double skewMidpoint)
{
    label.setText(text, juce::dontSendNotification);
    label.setFont(ui::bodyFont());
    addAndMakeVisible(label);

    slider.setSliderStyle(juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, 24);
    slider.setRange(min, max, step);
    if (skewMidpoint > 0.0)
        slider.setSkewFactorFromMidPoint(skewMidpoint);   // fine control at short times
    slider.setTextValueSuffix(suffix);
    slider.setValue(value, juce::dontSendNotification);
    slider.onValueChange = [this] { settingsChanged(); };
    addAndMakeVisible(slider);
}

TrimSilenceDialog::Settings TrimSilenceDialog::getSettings() const
{
    Settings s;
    s.thresholdDb = (float) m_thresholdSlider.getValue();
    s.keepBeforeMs = (float) m_beforeSlider.getValue();
    s.keepAfterMs = (float) m_afterSlider.getValue();
    s.fadeEdges = m_fadeToggle.getToggleState();
    return s;
}

//==============================================================================
void TrimSilenceDialog::settingsChanged()
{
    updateResult();
    if (m_previewActive)
        startTimer(kPreviewDebounceMs);   // re-render the preview once the slider settles
}

void TrimSilenceDialog::updateResult()
{
    const auto recipe = makeRecipe(getSettings());
    const juce::int64 total = m_originalBuffer.getNumSamples();
    const auto [soundStart, soundEnd] = HeadTailEngine::detectBoundaries(m_originalBuffer, m_sampleRate, recipe);

    if (soundStart < 0 || soundEnd < 0 || total <= 0)
    {
        m_waveform->setKeptRange(0, total);
        m_resultLabel.setText("No sound above " + juce::String(juce::roundToInt(recipe.thresholdDB))
                                  + " dB: nothing will be trimmed.",
                              juce::dontSendNotification);
        m_applyButton.setEnabled(false);
        return;
    }

    const auto samples = [this](float ms) { return (juce::int64) (ms * m_sampleRate / 1000.0); };
    const juce::int64 keepStart = std::max<juce::int64>(0, soundStart - samples(recipe.leadingPadMs));
    const juce::int64 keepEnd = std::min<juce::int64>(total, soundEnd + samples(recipe.trailingPadMs));
    m_waveform->setKeptRange(keepStart, keepEnd);

    const auto secs = [this](juce::int64 n) { return juce::String((double) n / m_sampleRate, 3) + " s"; };
    if (keepStart == 0 && keepEnd == total)
        m_resultLabel.setText("No silence to remove at these settings.", juce::dontSendNotification);
    else
        m_resultLabel.setText("Removes " + secs(keepStart) + " at the start and "
                                  + secs(total - keepEnd) + " at the end.",
                              juce::dontSendNotification);
    m_applyButton.setEnabled(keepStart > 0 || keepEnd < total || recipe.fadeInEnabled || recipe.fadeOutEnabled);
}

//==============================================================================
// Preview: the trimmed result, looped.

bool TrimSilenceDialog::engineUsable() const noexcept
{
    return m_audioEngine != nullptr && m_documentLifeline.getComponent() != nullptr;
}

void TrimSilenceDialog::renderProcessed()
{
    try
    {
        HeadTailEngine::process(m_originalBuffer, m_sampleRate,
                                makeRecipeFor(getSettings(), m_originalBuffer, m_sampleRate), m_processedBuffer);
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("TrimSilenceDialog::renderProcessed - " + juce::String(e.what()));
        m_processedBuffer.setSize(0, 0);
    }
}

void TrimSilenceDialog::startPreview()
{
    if (!engineUsable())
        return;
    renderProcessed();
    if (!previewIsPlayable(m_processedBuffer.getNumSamples(), m_processedBuffer.getNumChannels()))
        return;
    if (!m_audioEngine->startBufferPreview(m_processedBuffer, m_sampleRate,
                                           m_processedBuffer.getNumChannels(), true))
    {
        stopPreview();
        return;
    }
    m_previewActive = true;
    m_previewButton.setButtonText("Stop");
    m_previewButton.setColour(juce::TextButton::buttonColourId, ui::colour(ui::kButtonPreviewActive));
}

void TrimSilenceDialog::stopPreview()
{
    stopTimer();
    if (m_previewActive && engineUsable())
        m_audioEngine->stopSelectionPreview();
    m_previewActive = false;
    m_previewButton.setButtonText("Preview");
    m_previewButton.removeColour(juce::TextButton::buttonColourId);
}

void TrimSilenceDialog::timerCallback()
{
    stopTimer();
    if (!m_previewActive)
        return;
    if (!engineUsable())
    {
        stopPreview();
        return;
    }
    renderProcessed();
    if (!previewIsPlayable(m_processedBuffer.getNumSamples(), m_processedBuffer.getNumChannels())
        || !m_audioEngine->startBufferPreview(m_processedBuffer, m_sampleRate,
                                              m_processedBuffer.getNumChannels(), true))
        stopPreview();
}

//==============================================================================
bool TrimSilenceDialog::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey)
    {
        if (m_applyButton.isEnabled())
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

void TrimSilenceDialog::paint(juce::Graphics& g)
{
    g.fillAll(sampleworks::ThemeManager::getInstance().getCurrent().panel);
}

void TrimSilenceDialog::resized()
{
    auto r = getLocalBounds().reduced(16);

    auto buttons = r.removeFromBottom(30);
    m_previewButton.setBounds(buttons.removeFromLeft(100));
    m_applyButton.setBounds(buttons.removeFromRight(90));
    buttons.removeFromRight(8);
    m_cancelButton.setBounds(buttons.removeFromRight(90));
    r.removeFromBottom(12);

    m_waveform->setBounds(r.removeFromTop(130));
    r.removeFromTop(6);
    m_resultLabel.setBounds(r.removeFromTop(24));
    r.removeFromTop(8);

    const auto row = [&r](juce::Label& label, juce::Component& control)
    {
        auto line = r.removeFromTop(30);
        label.setBounds(line.removeFromLeft(150));
        control.setBounds(line);
        r.removeFromTop(4);
    };
    row(m_thresholdLabel, m_thresholdSlider);
    row(m_beforeLabel, m_beforeSlider);
    row(m_afterLabel, m_afterSlider);
    m_fadeToggle.setBounds(r.removeFromTop(28).withTrimmedLeft(150));
}
