/*
  ==============================================================================

    WaveformDisplay_Render.cpp
    WaveformEdit - Professional Audio Editor
    Copyright (C) 2025 ZQ SFX

    Split out from WaveformDisplay.cpp under CLAUDE.md §7.5 (file-size
    cap). Hosts the paint pipeline: the top-level paint/resized
    overrides plus every drawXxx helper (time ruler, channel waveforms,
    selection box, playback / preview / edit cursors, region overlays).
    State, lifecycle, mouse, navigation, and zoom all stay in the main
    WaveformDisplay.cpp.

  ==============================================================================
*/

#include "WaveformDisplay.h"
#include "../Utils/AudioBufferInputSource.h"
#include "../Utils/RegionManager.h"
#include "../Utils/Region.h"
#include "../Utils/Settings.h"
#include "ThemeManager.h"
#include "../Audio/ChannelLayout.h"
#include <cmath>
#include <juce_gui_extra/juce_gui_extra.h>

void WaveformDisplay::paint(juce::Graphics& g)
{
    // Background
    g.fillAll(sampleworks::ThemeManager::getInstance().getCurrent().background);

    auto bounds = getLocalBounds();

    // Reserve space for scrollbar
    bounds.removeFromBottom(SCROLLBAR_HEIGHT);

    // Draw time ruler
    auto rulerBounds = bounds.removeFromTop(RULER_HEIGHT);
    drawTimeRuler(g, rulerBounds);

    if (m_isLoading)
    {
        // Loading in progress
        g.setColour(sampleworks::ThemeManager::getInstance().getCurrent().text);
        g.setFont(16.0f);
        g.drawText("Loading waveform...", bounds, juce::Justification::centred, true);
        return;
    }

    if (!m_fileLoaded)
    {
        // No file loaded
        g.setColour(sampleworks::ThemeManager::getInstance().getCurrent().textMuted);
        g.setFont(14.0f);
        g.drawText("No audio file loaded", bounds, juce::Justification::centred, true);
        return;
    }

    // Save the full waveform area bounds BEFORE we start modifying it
    auto waveformArea = bounds;

    // Draw waveforms for each channel FIRST
    if (m_numChannels == 1)
    {
        // Mono - use full height
        drawChannelWaveform(g, bounds, 0);
    }
    else if (m_numChannels >= 2)
    {
        // Stereo or multichannel - split vertically
        int channelHeight = bounds.getHeight() / m_numChannels;

        for (int ch = 0; ch < m_numChannels; ++ch)
        {
            auto channelBounds = bounds.removeFromTop(channelHeight);
            if (ch < m_numChannels - 1)
            {
                channelBounds.removeFromBottom(CHANNEL_GAP);
            }
            drawChannelWaveform(g, channelBounds, ch);
        }
    }

    // Draw region overlays ON TOP of waveform (semi-transparent colored bands)
    drawRegionOverlays(g, waveformArea);

    // Draw selection highlight ON TOP of waveform (so it's visible!)
    if (m_hasSelection)
    {
        drawSelection(g, waveformArea);
    }

    // Draw playback cursor (green)
    drawPlaybackCursor(g, waveformArea);

    // Draw preview cursor (orange) - shows position during DSP preview mode
    drawPreviewCursor(g, waveformArea);

    // Draw edit cursor on top of everything (yellow, shows paste position)
    drawEditCursor(g, waveformArea);
}

void WaveformDisplay::resized()
{
    auto bounds = getLocalBounds();

    // Position scrollbar at bottom
    m_scrollbar.setBounds(bounds.removeFromBottom(SCROLLBAR_HEIGHT));

    // Update scrollbar after layout
    updateScrollbar();
}

void WaveformDisplay::drawTimeRuler(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();

    // Background for ruler
    g.setColour(theme.ruler);
    g.fillRect(bounds);

    // Border
    g.setColour(theme.border);
    g.drawLine(bounds.getX(), bounds.getBottom(), bounds.getRight(), bounds.getBottom(), 1.0f);

    if (!m_fileLoaded)
    {
        return;
    }

    // Calculate time markers
    double visibleDuration = m_visibleEnd - m_visibleStart;
    double pixelsPerSecond = bounds.getWidth() / visibleDuration;

    // The marker interval: the smallest "nice" step (1, 2 or 5 x 10^n seconds,
    // or 15 s, 30 s and whole minutes) whose labels do not overlap, with
    // unlabelled ticks between them
    g.setFont(12.0f);
    const int labelWidth = juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(), "00:00.000") + 16;
    const double minimumInterval = labelWidth / juce::jmax(1.0e-9, pixelsPerSecond);
    double markerInterval = 1.0;
    int subdivisions = 5;
    if (minimumInterval <= 10.0)
    {
        const double decade = std::pow(10.0, std::ceil(std::log10(juce::jmax(1.0e-6, minimumInterval))) - 1.0);
        for (double step : { 1.0, 2.0, 5.0, 10.0 })
            if (decade * step >= minimumInterval * 0.999)
            {
                markerInterval = decade * step;
                subdivisions = step == 2.0 ? 4 : 5;
                break;
            }
    }
    else
    {
        markerInterval = 15.0;
        subdivisions = 3;
        for (double step : { 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 900.0, 1800.0, 3600.0 })
        {
            markerInterval = step;
            subdivisions = step == 15.0 ? 3 : step == 30.0 ? 6 : step <= 120.0 ? 4 : 5;
            if (step >= minimumInterval)
                break;
        }
        while (markerInterval < minimumInterval)
            markerInterval *= 2.0;
    }
    const int decimals = markerInterval >= 1.0 ? 0 : markerInterval >= 0.1 ? 1 : markerInterval >= 0.01 ? 2 : 3;

    g.setColour(sampleworks::ThemeManager::getInstance().getCurrent().rulerText);

    // Unlabelled ticks
    const double tickInterval = markerInterval / subdivisions;
    if (tickInterval * pixelsPerSecond >= 4.0)
        for (double index = std::ceil(m_visibleStart / tickInterval); index * tickInterval <= m_visibleEnd; index += 1.0)
        {
            const int x = timeToX(index * tickInterval);
            g.drawLine((float) x, (float) bounds.getBottom() - 4.0f, (float) x, (float) bounds.getBottom(), 1.0f);
        }

    // Labelled markers (counted, not summed, so the times do not drift)
    for (double index = std::ceil(m_visibleStart / markerInterval - 1.0e-9); index * markerInterval <= m_visibleEnd; index += 1.0)
    {
        const double time = index * markerInterval;
        const int x = timeToX(time);
        g.drawLine((float) x, (float) bounds.getBottom() - 8.0f, (float) x, (float) bounds.getBottom(), 1.0f);

        juce::String timeLabel;
        if (time >= 60.0)
        {
            const int minutes = static_cast<int>(time / 60.0 + 1.0e-9);
            const double seconds = juce::jmax(0.0, time - minutes * 60.0);
            timeLabel = juce::String(minutes) + ":" + (seconds < 10.0 ? "0" : "") + juce::String(seconds, decimals);
        }
        else
        {
            timeLabel = juce::String(time, decimals) + "s";
        }

        g.drawText(timeLabel, x - labelWidth / 2, bounds.getY() + 2, labelWidth, bounds.getHeight() - 4,
                   juce::Justification::centred, false);
    }
}

void WaveformDisplay::setTempo(double bpm, int beatsPerBar)
{
    m_tempoBpm = bpm > 0.0 ? bpm : 0.0;
    m_beatsPerBar = juce::jlimit(1, 32, beatsPerBar);
    repaint();
}

void WaveformDisplay::drawBeatGrid(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    if (! m_gridVisible || m_tempoBpm <= 0.0 || m_visibleEnd <= m_visibleStart || bounds.getWidth() <= 0)
        return;
    const double secondsPerBeat = 60.0 / m_tempoBpm;
    const double pixelsPerBeat = bounds.getWidth() / (m_visibleEnd - m_visibleStart) * secondsPerBeat;
    const double pixelsPerBar = pixelsPerBeat * m_beatsPerBar;
    if (pixelsPerBar < 6.0)
        return;   // too dense to read
    const bool showBeats = pixelsPerBeat >= 8.0;
    const auto colour = sampleworks::ThemeManager::getInstance().getCurrent().gridLine;
    const auto top = (float) bounds.getY(), bottom = (float) bounds.getBottom();
    // Bars (and beats) counted from bar 1 (the grid offset), before it too
    const double step = showBeats ? secondsPerBeat : secondsPerBeat * m_beatsPerBar;
    const auto first = (juce::int64) std::floor((m_visibleStart - m_gridOffset) / step);
    for (auto index = first; m_gridOffset + (double) index * step <= m_visibleEnd; ++index)
    {
        const double time = m_gridOffset + (double) index * step;
        if (time < 0.0)
            continue;
        const bool isBar = ! showBeats || ((index % m_beatsPerBar) + m_beatsPerBar) % m_beatsPerBar == 0;
        const float x = (float) timeToX(time);
        if (x < (float) bounds.getX() || x > (float) bounds.getRight())
            continue;
        g.setColour(colour.withMultipliedAlpha(isBar ? 0.9f : 0.4f));
        g.drawVerticalLine((int) x, top, bottom);
    }
}

void WaveformDisplay::drawChannelWaveform(juce::Graphics& g, juce::Rectangle<int> bounds, int channelNum)
{
    const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();

    // Channel background - slightly different shade for unfocused channels.
    // The "dimmer" variant is the theme's panel surface darkened by
    // ~25% so the relationship holds whether we're on Dark or Light.
    bool isFocused = isChannelFocused(channelNum);
    bool showFocusIndicator = (m_focusedChannels != -1);  // Only show when not all focused

    if (!isFocused && showFocusIndicator)
    {
        g.setColour(theme.waveformBackground.darker(0.4f));
    }
    else
    {
        g.setColour(theme.waveformBackground);
    }
    g.fillRect(bounds);

    // The beat grid, behind the waveform
    drawBeatGrid(g, bounds);

    // Draw focus indicator border for focused channels (when not all are focused)
    if (isFocused && showFocusIndicator)
    {
        g.setColour(theme.waveformBorder.withAlpha(0.6f));
        g.drawRect(bounds.reduced(1), 2);
    }

    // Center line
    g.setColour(theme.gridLine);
    g.drawLine(bounds.getX(), bounds.getCentreY(),
               bounds.getRight(), bounds.getCentreY(), 1.0f);

    // Draw waveform - use fast direct rendering if enabled, otherwise use thumbnail
    // Dim unfocused channels when single channel is focused
    float waveformAlpha = (isFocused || !showFocusIndicator) ? 1.0f : 0.4f;

    if (m_useDirectRendering)
    {
        // For direct rendering, we'll handle alpha in drawChannelWaveformDirect
        drawChannelWaveformDirect(g, bounds, channelNum);

        // Apply dimming overlay for unfocused channels
        if (!isFocused && showFocusIndicator)
        {
            g.setColour(juce::Colours::black.withAlpha(0.5f));
            g.fillRect(bounds);
        }
    }
    else
    {
        juce::Colour waveformColor = getChannelWaveformColour(channelNum).withAlpha(waveformAlpha);
        g.setColour(waveformColor);
        m_thumbnail.drawChannel(g, bounds, m_visibleStart, m_visibleEnd, channelNum, 1.0f);
    }

    // Channel label with solo/mute indicators (for all channel counts)
    if (m_numChannels >= 1 && channelNum < 8)
    {
        // Store label bounds for hit testing
        juce::Rectangle<int> labelBounds(bounds.getX() + 2, bounds.getY() + 2,
                                          CHANNEL_LABEL_WIDTH, CHANNEL_LABEL_HEIGHT);
        m_channelLabelBounds[static_cast<size_t>(channelNum)] = labelBounds;

        // Check solo/mute/focus state
        bool isSolo = getChannelSolo ? getChannelSolo(channelNum) : false;
        bool isMute = getChannelMute ? getChannelMute(channelNum) : false;
        bool isChannelCurrentlyFocused = isChannelFocused(channelNum);
        bool showingFocusMode = (m_focusedChannels != -1);  // In per-channel focus mode

        // Draw background based on state priority: Solo > Mute > Focused > Default
        const auto& laneTheme = sampleworks::ThemeManager::getInstance().getCurrent();
        juce::Colour labelBgColor(0x00000000);  // Transparent by default
        juce::Colour labelTextColor = laneTheme.textMuted;

        if (isSolo)
        {
            // Solo — warning token (yellow / amber across themes)
            labelBgColor = laneTheme.warning.withAlpha(0.9f);
            // contrasting() picks black/white against the chip itself, so the
            // label stays readable no matter how bright the warning token is
            // in the active theme (Dark/Light/High Contrast).
            labelTextColor = laneTheme.warning.contrasting();
        }
        else if (isMute)
        {
            // Mute — error token (red across themes)
            labelBgColor = laneTheme.error.withAlpha(0.9f);
            labelTextColor = laneTheme.error.contrasting();
        }
        else if (showingFocusMode && isChannelCurrentlyFocused)
        {
            // Focused channel — accent token (blue-ish across themes)
            labelBgColor = laneTheme.accent.withAlpha(0.9f);
            labelTextColor = laneTheme.accent.contrasting();
        }
        else if (showingFocusMode && !isChannelCurrentlyFocused)
        {
            // Dimmed label for unfocused channels
            labelTextColor = laneTheme.textMuted.withAlpha(0.5f);
        }

        // Draw label background if not transparent
        if (labelBgColor.getAlpha() > 0)
        {
            g.setColour(labelBgColor);
            g.fillRoundedRectangle(labelBounds.toFloat(), 3.0f);
        }

        // Use ChannelLayout for proper labels
        sampleworks::ChannelLayout layout = sampleworks::ChannelLayout::fromChannelCount(m_numChannels);
        juce::String label = layout.getShortLabel(channelNum);

        // Fallback to generic numbering if no label defined
        if (label.isEmpty() || label == "?")
            label = "Ch " + juce::String(channelNum + 1);

        // Note: Channel state is indicated by background color:
        // - Yellow = Solo, Red = Mute, Blue = Focused, None = Default
        // No text suffix needed to avoid confusion with surround labels.

        // Draw label text
        g.setColour(labelTextColor);
        g.setFont(10.0f);
        g.drawText(label, labelBounds.reduced(3, 0),
                   juce::Justification::centredLeft, true);
    }
}

void WaveformDisplay::drawChannelWaveformDirect(juce::Graphics& g, juce::Rectangle<int> bounds, int channelNum)
{
    // PERFORMANCE-CRITICAL: Fast direct rendering from cached buffer
    // Achieves <10ms redraw by bypassing AudioThumbnail regeneration

    juce::ScopedLock lock(m_bufferLock);

    // Validate buffer
    if (m_cachedBuffer.getNumSamples() == 0 || channelNum >= m_cachedBuffer.getNumChannels())
    {
        return;
    }

    const float* channelData = m_cachedBuffer.getReadPointer(channelNum);
    const int totalSamples = m_cachedBuffer.getNumSamples();

    // Calculate visible sample range
    const int64_t startSample = static_cast<int64_t>(m_visibleStart * m_sampleRate);
    const int64_t endSample = static_cast<int64_t>(m_visibleEnd * m_sampleRate);
    const int64_t visibleSamples = endSample - startSample;

    if (visibleSamples <= 0)
    {
        return;
    }

    // Rendering parameters
    const int width = bounds.getWidth();
    const int height = bounds.getHeight();
    const float centerY = bounds.getCentreY();
    const float halfHeight = height * 0.5f;

    // Set waveform color (per-channel override falls back to global setting)
    g.setColour(getChannelWaveformColour(channelNum));

    // Calculate samples per pixel
    const double samplesPerPixel = static_cast<double>(visibleSamples) / width;

    // Fast rendering: for each pixel column, find min/max and draw vertical line
    for (int x = 0; x < width; ++x)
    {
        // Calculate sample range for this pixel
        const int64_t pixelStartSample = startSample + static_cast<int64_t>(x * samplesPerPixel);
        const int64_t pixelEndSample = startSample + static_cast<int64_t>((x + 1) * samplesPerPixel);

        // Clamp to buffer bounds
        const int64_t clampedStart = juce::jlimit<int64_t>(0, totalSamples - 1, pixelStartSample);
        const int64_t clampedEnd = juce::jlimit<int64_t>(clampedStart + 1, totalSamples, pixelEndSample);

        // Find min/max in this pixel's sample range
        float minSample = 0.0f;
        float maxSample = 0.0f;

        for (int64_t i = clampedStart; i < clampedEnd; ++i)
        {
            const float sample = channelData[i];
            minSample = juce::jmin(minSample, sample);
            maxSample = juce::jmax(maxSample, sample);
        }

        // Convert to pixel coordinates (flipped Y axis, -1.0 is top, +1.0 is bottom)
        const float minY = centerY - (maxSample * halfHeight);
        const float maxY = centerY - (minSample * halfHeight);

        // Draw vertical line for this pixel column
        g.drawLine(bounds.getX() + x, minY,
                   bounds.getX() + x, maxY,
                   1.0f);
    }
}

void WaveformDisplay::drawSelection(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    int startX = timeToX(m_selectionStart);
    int endX = timeToX(m_selectionEnd);

    // Clamp to visible area
    startX = juce::jmax(0, startX);
    endX = juce::jmin(getWidth(), endX);

    // Debug logging to verify coordinates
    if (endX <= startX)
    {
        // Selection is too small or outside visible range
        return;
    }

    // Create a clipped graphics context to ensure we only draw within bounds
    g.saveState();
    g.reduceClipRegion(bounds);

    // Theme selection token: carries its own per-theme alpha for the
    // translucent edge highlight, plus an opaque variant for the
    // fully-solid accents (border lines, handles, duration label) below.
    const auto& theme = sampleworks::ThemeManager::getInstance().getCurrent();
    const juce::Colour selectionOpaque = theme.selection.withAlpha(1.0f);

    // METHOD 1: Animated pulsing overlay for better visibility
    // Use animated alpha for subtle pulsing effect (Phase 1.2 requirement)
    g.setColour(juce::Colours::black.withAlpha(m_selectionAlpha)); // Black overlay with animated alpha
    g.fillRect(startX, bounds.getY(), endX - startX, bounds.getHeight());

    // METHOD 2: Inverted/brightened area using blend mode
    // Draw a bright accent color on the edges for clear boundaries
    g.setColour(theme.selection); // Theme selection highlight (per-theme alpha)
    g.fillRect(startX, bounds.getY(), 3, bounds.getHeight()); // Left edge highlight
    g.fillRect(endX - 3, bounds.getY(), 3, bounds.getHeight()); // Right edge highlight

    // METHOD 3: Strong border lines for clear delineation (2.5px as per Phase 1.2)
    // Draw thick borders (theme selection accent) with drop shadow effect
    g.setColour(juce::Colours::black.withAlpha(0.5f));
    g.drawLine(startX - 1, bounds.getY(), startX - 1, bounds.getBottom(), 2.5f); // Shadow left
    g.drawLine(endX + 1, bounds.getY(), endX + 1, bounds.getBottom(), 2.5f); // Shadow right

    g.setColour(selectionOpaque);
    g.drawLine(startX, bounds.getY(), startX, bounds.getBottom(), 2.5f); // Bright left edge
    g.drawLine(endX, bounds.getY(), endX, bounds.getBottom(), 2.5f); // Bright right edge

    // METHOD 4: Corner handles for visual anchoring (Phase 1.2)
    g.setColour(selectionOpaque);
    g.fillRect(startX - 3, bounds.getY(), 6, 12); // Top left handle
    g.fillRect(startX - 3, bounds.getBottom() - 12, 6, 12); // Bottom left handle
    g.fillRect(endX - 3, bounds.getY(), 6, 12); // Top right handle
    g.fillRect(endX - 3, bounds.getBottom() - 12, 6, 12); // Bottom right handle

    // METHOD 5: Duration label at center of selection (Phase 1.2)
    double duration = getSelectionDuration();
    juce::String durationLabel;
    int hours = static_cast<int>(duration / 3600.0);
    int minutes = static_cast<int>((duration - hours * 3600.0) / 60.0);
    double seconds = duration - hours * 3600.0 - minutes * 60.0;

    if (hours > 0)
    {
        durationLabel = juce::String::formatted("%dh %dm %.1fs", hours, minutes, seconds);
    }
    else if (minutes > 0)
    {
        durationLabel = juce::String::formatted("%dm %.1fs", minutes, seconds);
    }
    else if (duration >= 1.0)
    {
        durationLabel = juce::String::formatted("%.2fs", duration);
    }
    else
    {
        // Short selections read better in ms ("0.06s" hid most of the detail)
        durationLabel = juce::String::formatted("%.1f ms", duration * 1000.0);
    }

    // The label is always drawn. It sits centred inside the selection when it
    // fits; for a narrow selection it moves just outside the end edge (or the
    // start edge when there is no room on the right) instead of disappearing.
    g.setFont(13.0f);
    const int labelWidth = juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(), durationLabel) + 16;
    const int labelHeight = 24;
    const int labelY = bounds.getCentreY() - labelHeight / 2;
    const int gap = 8;

    int labelX;
    if (endX - startX > labelWidth + 2 * gap)
        labelX = (startX + endX) / 2 - labelWidth / 2;
    else if (endX + gap + labelWidth <= bounds.getRight())
        labelX = endX + gap;
    else
        labelX = startX - gap - labelWidth;
    labelX = juce::jlimit(bounds.getX(), juce::jmax(bounds.getX(), bounds.getRight() - labelWidth), labelX);

    // Label background with semi-transparent black
    g.setColour(juce::Colours::black.withAlpha(0.8f));
    g.fillRoundedRectangle(static_cast<float>(labelX), static_cast<float>(labelY),
                           static_cast<float>(labelWidth), static_cast<float>(labelHeight), 4.0f);

    // Label text in the theme's selection accent
    g.setColour(selectionOpaque);
    g.drawText(durationLabel, labelX, labelY, labelWidth, labelHeight, juce::Justification::centred, true);

    // Restore graphics state
    g.restoreState();
}

void WaveformDisplay::drawPlaybackCursor(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    if (m_playbackPosition < m_visibleStart || m_playbackPosition > m_visibleEnd)
    {
        return; // Cursor not visible
    }

    int x = timeToX(m_playbackPosition);

    // Draw playback cursor in GREEN (distinct from yellow edit cursor)
    g.setColour(juce::Colour(0xFF00FF00)); // Bright green for playback
    g.drawLine(x, bounds.getY(), x, bounds.getBottom(), 2.0f);

    // Draw triangle at top
    juce::Path triangle;
    triangle.addTriangle(x - 5, bounds.getY(),
                        x + 5, bounds.getY(),
                        x, bounds.getY() + 8);
    g.fillPath(triangle);
}

void WaveformDisplay::drawPreviewCursor(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    if (!m_hasPreviewPosition)
    {
        return; // No preview position active
    }

    if (m_previewPosition < m_visibleStart || m_previewPosition > m_visibleEnd)
    {
        return; // Cursor not visible
    }

    int x = timeToX(m_previewPosition);

    // Draw preview cursor in ORANGE (distinct from green playback and yellow edit cursor)
    // This indicates DSP preview mode is active during processing dialog preview
    g.setColour(juce::Colour(0xFFFF8000)); // Bright orange for preview
    g.drawLine(x, bounds.getY(), x, bounds.getBottom(), 2.0f);

    // Draw triangle at top (pointing down to indicate preview position)
    juce::Path triangle;
    triangle.addTriangle(x - 5, bounds.getY(),
                        x + 5, bounds.getY(),
                        x, bounds.getY() + 8);
    g.fillPath(triangle);
}

void WaveformDisplay::drawEditCursor(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    if (!m_hasEditCursor)
    {
        return; // No edit cursor active
    }

    if (m_editCursorPosition < m_visibleStart || m_editCursorPosition > m_visibleEnd)
    {
        return; // Cursor not visible
    }

    int x = timeToX(m_editCursorPosition);

    // Draw edit cursor in YELLOW (distinct from green playback cursor)
    g.setColour(juce::Colour(0xFFFFFF00)); // Bright yellow for edit cursor
    g.drawLine(x, bounds.getY(), x, bounds.getBottom(), 2.5f); // Slightly thicker than playback

    // Draw triangle at top
    juce::Path triangle;
    triangle.addTriangle(x - 6, bounds.getY(),
                        x + 6, bounds.getY(),
                        x, bounds.getY() + 10);
    g.fillPath(triangle);

    // Draw time label above cursor
    juce::String timeLabel;
    double time = m_editCursorPosition;
    int hours = static_cast<int>(time / 3600.0);
    int minutes = static_cast<int>((time - hours * 3600.0) / 60.0);
    double seconds = time - hours * 3600.0 - minutes * 60.0;

    if (hours > 0)
    {
        timeLabel = juce::String::formatted("%02d:%02d:%06.3f", hours, minutes, seconds);
    }
    else if (minutes > 0)
    {
        timeLabel = juce::String::formatted("%02d:%06.3f", minutes, seconds);
    }
    else
    {
        timeLabel = juce::String::formatted("%.3fs", time);
    }

    // Draw label background
    g.setColour(juce::Colours::black.withAlpha(0.7f));
    int labelWidth = 80;
    int labelHeight = 20;
    int labelX = x - labelWidth / 2;
    int labelY = bounds.getY() + 12; // Just below the triangle
    g.fillRect(labelX, labelY, labelWidth, labelHeight);

    // Draw label text
    g.setColour(juce::Colours::yellow);
    g.setFont(12.0f);
    g.drawText(timeLabel, labelX, labelY, labelWidth, labelHeight,
               juce::Justification::centred, true);
}

void WaveformDisplay::drawRegionOverlays(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    // Early exit if no RegionManager set
    if (m_regionManager == nullptr)
        return;

    // Early exit if no regions
    int numRegions = m_regionManager->getNumRegions();
    if (numRegions == 0)
        return;

    // Draw each region overlay
    for (int i = 0; i < numRegions; ++i)
    {
        const Region* region = m_regionManager->getRegion(i);
        if (region == nullptr)
            continue;

        // Convert region sample positions to time
        double startTime = static_cast<double>(region->getStartSample()) / m_sampleRate;
        double endTime = static_cast<double>(region->getEndSample()) / m_sampleRate;

        // Calculate pixel positions
        int startX = timeToX(startTime);
        int endX = timeToX(endTime);

        // Skip if region is completely outside visible range
        if (endX < 0 || startX > bounds.getWidth())
            continue;

        // Constrain to visible area
        startX = juce::jlimit(bounds.getX(), bounds.getRight(), startX);
        endX = juce::jlimit(bounds.getX(), bounds.getRight(), endX);

        int regionWidth = juce::jmax(1, endX - startX);

        // CRITICAL FIX: Use region's actual color (matches RegionDisplay rendering)
        // This ensures consistent color display across RegionDisplay bars and waveform overlays
        juce::Colour regionColor = region->getColor();

        // Draw region overlay (30% alpha fill)
        g.setColour(regionColor.withAlpha(0.3f));
        g.fillRect(startX, bounds.getY(), regionWidth, bounds.getHeight());

        // Draw region border (80% alpha for stronger outline)
        g.setColour(regionColor.withAlpha(0.8f));
        g.drawRect(startX, bounds.getY(), regionWidth, bounds.getHeight(), 1);
    }
}

