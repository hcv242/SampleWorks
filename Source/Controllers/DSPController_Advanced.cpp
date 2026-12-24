/*
  ==============================================================================

    DSPController_Advanced.cpp
    Part of SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Split out from DSPController.cpp under CLAUDE.md §7.5 (file size cap).
    Hosts the heavier "advanced" DSP operations: EQ dialogs, channel
    converter / extractor, trim silence, loop editor,
    resample, and time-stretch / pitch-shift (plugin chain and offline
    plugin application live in DSPController_Plugins.cpp). Simple level operations (gain, normalize, fade,
    DC offset, silence/reverse/invert/trim) stay in DSPController.cpp.

  ==============================================================================
*/

#include "DSPController.h"
#include "ChannelFocus.h"
#include <limits>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Audio/AudioEngine.h"
#include "../Audio/AudioFileManager.h"
#include "../Audio/AudioBufferManager.h"
#include "../Audio/AudioProcessor.h"
#include "../Audio/ChannelLayout.h"
#include "../Utils/UndoActions/AudioUndoActions.h"
#include "../Utils/UndoActions/PluginUndoActions.h"
#include "../Utils/UndoActions/ChannelUndoActions.h"
#include "../Utils/BroadcastChunkPreserver.h"
#include "../DSP/TimePitchEngine.h"
#include "../DSP/RepitchEngine.h"
#include "../Utils/UndoableEdits.h"
#include "RegionController.h"
#include "../DSP/AudioGenerator.h"
#include "../UI/GenerateDialog.h"
#include "../UI/InsertSilenceDialog.h"
#include "../UI/GraphicalEQEditor.h"
#include "../UI/OfflinePluginDialog.h"
#include "../UI/ProgressDialog.h"
#include "../UI/ChannelConverterDialog.h"
#include "../UI/ChannelExtractorDialog.h"
#include "../UI/ErrorDialog.h"
#include "../DSP/HeadTailEngine.h"
#include "../UI/TrimSilenceDialog.h"
#include "../UI/TimePitchDialog.h"
#include "../UI/KickTuneDialog.h"
#include "../UI/LoopEditorDialog.h"
#include "../DSP/LoopEditModel.h"
#include "../Utils/SamplerLoops.h"
#include "../Utils/UndoActions/TrimToRangeAction.h"
#include "../Utils/UndoActions/RegionEditUndoActions.h"
#include "../Utils/UndoActions/RegionLifecycleUndoActions.h"
#include "../UI/ThemeManager.h"
#include "../UI/ClosableDialogWindow.h"
#include "../Plugins/PluginManager.h"
#include "../Plugins/PluginChainRenderer.h"

//==============================================================================
// EQ dialogs
//==============================================================================

void DSPController::showGraphicalEQDialog(Document* doc, juce::Component* /*parent*/)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    auto& waveform = doc->getWaveformDisplay();
    auto& engine = doc->getAudioEngine();
    const bool hasSelection = waveform.hasSelection();
    const double sampleRate = engine.getSampleRate();

    const int64_t startSample = hasSelection
        ? static_cast<int64_t>(waveform.getSelectionStart() * sampleRate)
        : 0;
    const int64_t endSample = hasSelection
        ? static_cast<int64_t>(waveform.getSelectionEnd() * sampleRate)
        : static_cast<int64_t>(engine.getTotalLength() * sampleRate);
    const int64_t numSamples = endSample - startSample;

    auto eqParams = DynamicParametricEQ::createDefaultPreset();
    std::optional<DynamicParametricEQ::Parameters> result;
    {
        const ChannelFocus::ScopedPreviewMask previewMask(*doc);  // preview the focused channels
        result = GraphicalEQEditor::showDialog(&engine, eqParams, startSample, endSample);
    }
    if (!result.has_value())
        return;

    try
    {
        // Unfocused channels are put back from this snapshot (channel focus).
        const auto beforeRange = ChannelFocus::snapshotIfPartial(*doc, startSample, numSamples);
        doc->getUndoManager().beginNewTransaction("Graphical EQ");
        doc->getUndoManager().perform(ChannelFocus::wrap(*doc, new ApplyDynamicParametricEQAction(
            doc->getBufferManager(),
            doc->getAudioEngine(),
            doc->getWaveformDisplay(),
            startSample,
            numSamples,
            result.value()), beforeRange, startSample));
        doc->setModified(true);
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("DSPController::showGraphicalEQDialog - "
                                 + juce::String(e.what()));
        ErrorDialog::show("Error",
                          "Graphical EQ failed: " + juce::String(e.what()));
    }
}

//==============================================================================
// Channel converter / extractor
//==============================================================================

void DSPController::showChannelConverterDialog(Document* doc, juce::Component* /*parent*/)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    const int currentChannels = doc->getBufferManager().getBuffer().getNumChannels();

    auto result = ChannelConverterDialog::showDialog(currentChannels);
    if (!result.has_value())
        return;

    if (result->targetChannels == currentChannels)
        return;

    try
    {
        const auto& source = doc->getBufferManager().getBuffer();
        auto converted = sampleworks::ChannelConverter::convert(
            source,
            result->targetChannels,
            result->targetLayout,
            result->downmixPreset,
            result->lfeHandling,
            result->upmixStrategy);

        doc->getUndoManager().beginNewTransaction("Channel Conversion");
        doc->getUndoManager().perform(new ChannelConvertAction(
            doc->getBufferManager(),
            doc->getAudioEngine(),
            doc->getWaveformDisplay(),
            converted));
        doc->setModified(true);
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("DSPController::showChannelConverterDialog - "
                                 + juce::String(e.what()));
        ErrorDialog::show("Error",
                          "Channel conversion failed: " + juce::String(e.what()));
    }
}

void DSPController::showChannelExtractorDialog(Document* doc, juce::Component* /*parent*/)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    auto& bufferManager = doc->getBufferManager();
    const int currentChannels = bufferManager.getNumChannels();
    const juce::File sourceFile = doc->getFile();
    const juce::String sourceFileName = sourceFile.getFileName();

    // Raw broadcast chunks come from the file playback streamed from: it keeps
    // the recorder's full iXML, which SampleWorks's own save rewrites as a subset.
    const juce::File engineFile = doc->getAudioEngine().getCurrentFile();
    const juce::File chunkSource = engineFile.existsAsFile() ? engineFile : sourceFile;

    auto result = ChannelExtractorDialog::showDialog(currentChannels, sourceFileName);
    if (!result.has_value())
        return;

    const juce::String baseName = sourceFile.getFileNameWithoutExtension();
    const double sampleRate = bufferManager.getSampleRate();
    int bitDepth = bufferManager.getBitDepth();
    if (bitDepth <= 0) bitDepth = 16;

    sampleworks::ChannelLayout layout(currentChannels);

    juce::String extension;
    std::unique_ptr<juce::AudioFormat> audioFormat;

    switch (result->exportFormat)
    {
        case ChannelExtractorDialog::ExportFormat::FLAC:
            extension = ".flac";
            audioFormat = std::make_unique<juce::FlacAudioFormat>();
            // JUCE FLAC supports 16/24-bit only
            bitDepth = juce::jlimit(16, 24, bitDepth);
            break;

        case ChannelExtractorDialog::ExportFormat::OGG:
            extension = ".ogg";
            audioFormat = std::make_unique<juce::OggVorbisAudioFormat>();
            break;

        case ChannelExtractorDialog::ExportFormat::AIFF:
            extension = ".aiff";
            audioFormat = std::make_unique<juce::AiffAudioFormat>();
            // JUCE AIFF supports 8/16/24-bit only (no 32-bit float)
            if (bitDepth > 24) bitDepth = 24;
            break;

        case ChannelExtractorDialog::ExportFormat::WAV:
        default:
            extension = ".wav";
            audioFormat = std::make_unique<juce::WavAudioFormat>();
            break;
    }

    // JUCE 8 createWriterFor takes the unique_ptr by reference and only
    // assumes ownership of the stream when writer creation succeeds.
    auto createWriter = [&](std::unique_ptr<juce::OutputStream>& stream, int numChannels)
        -> std::unique_ptr<juce::AudioFormatWriter>
    {
        const int writerBitDepth =
            (result->exportFormat == ChannelExtractorDialog::ExportFormat::OGG)
                ? 16 : bitDepth;
        const int qualityIndex =
            (result->exportFormat == ChannelExtractorDialog::ExportFormat::OGG)
                ? 5 : 0;

        return audioFormat->createWriterFor(stream,
                                            juce::AudioFormatWriterOptions()
                                                .withSampleRate(sampleRate)
                                                .withNumChannels(numChannels)
                                                .withBitsPerSample(writerBitDepth)
                                                .withQualityOptionIndex(qualityIndex));
    };

    try
    {
        if (result->exportMode == ChannelExtractorDialog::ExportMode::IndividualMono)
        {
            int successCount = 0;
            for (int srcChannel : result->channels)
            {
                const juce::String channelLabel = layout.getShortLabel(srcChannel);
                const juce::String filename = baseName + "_Ch"
                    + juce::String(srcChannel + 1) + "_"
                    + channelLabel + extension;
                const juce::File outFile = result->outputDirectory.getChildFile(filename);

                juce::AudioBuffer<float> monoBuffer(1, static_cast<int>(bufferManager.getNumSamples()));
                monoBuffer.copyFrom(0, 0, bufferManager.getBuffer(),
                                    srcChannel, 0, static_cast<int>(bufferManager.getNumSamples()));

                std::unique_ptr<juce::OutputStream> outputStream = outFile.createOutputStream();
                if (!outputStream) continue;

                auto writer = createWriter(outputStream, 1);
                if (!writer) continue;

                if (writer->writeFromAudioSampleBuffer(monoBuffer, 0, monoBuffer.getNumSamples()))
                {
                    // Flush and close the writer before reopening the file to append
                    // broadcast metadata chunks -- the writer must release its file
                    // handle first so the append below sees a complete, closed file.
                    writer.reset();

                    if (result->exportFormat == ChannelExtractorDialog::ExportFormat::WAV)
                    {
                        juce::String metadataMessage;
                        if (!BroadcastChunkPreserver::preserve(chunkSource, outFile, metadataMessage))
                            juce::Logger::writeToLog("DSPController::showChannelExtractorDialog - "
                                                     "broadcast metadata not fully preserved for "
                                                     + outFile.getFileName() + ": " + metadataMessage);
                    }

                    ++successCount;
                }
            }

            juce::AlertWindow::showMessageBoxAsync(
                juce::AlertWindow::InfoIcon,
                "Export Complete",
                "Successfully exported " + juce::String(successCount) + " of "
                + juce::String(static_cast<int>(result->channels.size()))
                + " channel(s) to:\n" + result->outputDirectory.getFullPathName());
        }
        else // CombinedMulti
        {
            juce::String channelSuffix;
            for (size_t i = 0; i < result->channels.size(); ++i)
            {
                if (i > 0) channelSuffix += "-";
                channelSuffix += layout.getShortLabel(result->channels[i]);
            }
            const juce::String filename = baseName + "_" + channelSuffix
                + "_extracted" + extension;
            const juce::File outFile = result->outputDirectory.getChildFile(filename);

            auto combinedBuffer = sampleworks::ChannelConverter::extractChannels(
                bufferManager.getBuffer(), result->channels);

            std::unique_ptr<juce::OutputStream> outputStream = outFile.createOutputStream();
            if (!outputStream)
            {
                ErrorDialog::show("Export Error", "Failed to create output file.");
                return;
            }

            auto writer = createWriter(outputStream, combinedBuffer.getNumChannels());
            if (!writer)
            {
                ErrorDialog::show("Export Error",
                    "Failed to create audio writer. Check format compatibility.");
                return;
            }

            if (writer->writeFromAudioSampleBuffer(combinedBuffer, 0,
                                                   combinedBuffer.getNumSamples()))
            {
                // Flush and close the writer before reopening the file to append
                // broadcast metadata chunks -- the writer must release its file
                // handle first so the append below sees a complete, closed file.
                writer.reset();

                if (result->exportFormat == ChannelExtractorDialog::ExportFormat::WAV)
                {
                    juce::String metadataMessage;
                    if (!BroadcastChunkPreserver::preserve(chunkSource, outFile, metadataMessage))
                        juce::Logger::writeToLog("DSPController::showChannelExtractorDialog - "
                                                 "broadcast metadata not fully preserved for "
                                                 + outFile.getFileName() + ": " + metadataMessage);
                }

                juce::AlertWindow::showMessageBoxAsync(
                    juce::AlertWindow::InfoIcon,
                    "Export Complete",
                    "Successfully exported "
                    + juce::String(combinedBuffer.getNumChannels())
                    + " channel(s) to:\n" + outFile.getFullPathName());
            }
            else
            {
                ErrorDialog::show("Export Error",
                                  "Failed to write audio data to file.");
            }
        }
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("DSPController::showChannelExtractorDialog - "
                                 + juce::String(e.what()));
        ErrorDialog::show("Error",
                          "Channel extraction failed: " + juce::String(e.what()));
    }
}

//==============================================================================
// Resample
//==============================================================================

/**
 * Show resample dialog and apply resampling to the document.
 * Uses a simple AlertWindow with a combo box for sample rate selection.
 */
void DSPController::showResampleDialog(Document* doc, juce::Component* /*parent*/)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    try
    {
        double currentRate = doc->getAudioEngine().getSampleRate();

        // Standard sample rates (game-audio staples 8k-16k through 192k).
        const juce::StringArray standardRates {
            "8000", "11025", "16000", "22050", "32000", "44100",
            "48000", "88200", "96000", "176400", "192000" };
        const juce::String customLabel("Custom...");

        // Create dialog with a combo box (standard rates + Custom) plus a
        // free-entry field used when Custom is chosen (UX11).
        juce::AlertWindow dialog("Resample",
            "Current sample rate: " + juce::String(currentRate, 0) + " Hz\n\n"
            "Select a target sample rate, or choose Custom... and type a rate "
            "(1000 - 384000 Hz):",
            juce::AlertWindow::NoIcon);

        juce::StringArray comboItems(standardRates);
        comboItems.add(customLabel);
        dialog.addComboBox("rate", comboItems, "Sample Rate (Hz)");
        dialog.addTextEditor("custom", juce::String(static_cast<int>(currentRate)),
                             "Custom rate (Hz)");
        dialog.addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
        dialog.addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));

        // Pre-select the current rate when it is a standard rate, else the
        // nearest standard rate (Custom stays available for anything exact).
        auto* combo = dialog.getComboBoxComponent("rate");
        const juce::String currentRateStr = juce::String(static_cast<int>(currentRate));
        int matchIndex = standardRates.indexOf(currentRateStr);
        if (matchIndex < 0)
        {
            double nearestDelta = std::numeric_limits<double>::max();
            for (int i = 0; i < standardRates.size(); ++i)
            {
                const double delta = std::abs(standardRates[i].getDoubleValue() - currentRate);
                if (delta < nearestDelta)
                {
                    nearestDelta = delta;
                    matchIndex = i;
                }
            }
        }
        combo->setSelectedItemIndex(matchIndex, juce::dontSendNotification);

        if (dialog.runModalLoop() == 1)
        {
            // When Custom is selected, take the typed value; otherwise use the
            // combo's standard rate.
            double newRate = 0.0;
            if (combo->getText() == customLabel)
                newRate = dialog.getTextEditorContents("custom").trim().getDoubleValue();
            else
                newRate = combo->getText().getDoubleValue();

            // Validate the target rate before doing any work (UX11).
            if (newRate < 1000.0 || newRate > 384000.0)
            {
                ErrorDialog::show("Resample",
                    "Sample rate must be between 1000 and 384000 Hz.\n"
                    "No changes were made.");
                return;
            }

            if (newRate > 0 && std::abs(newRate - currentRate) > 0.01)
            {
                auto& buffer = doc->getBufferManager().getBuffer();

                doc->getUndoManager().beginNewTransaction(
                    "Resample to " + juce::String(newRate, 0) + " Hz");
                doc->getUndoManager().perform(new ResampleUndoAction(
                    doc->getBufferManager(),
                    doc->getWaveformDisplay(),
                    doc->getAudioEngine(),
                    buffer,
                    currentRate,
                    newRate
                ));

                doc->setModified(true);
            }
        }
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("DSPController::showResampleDialog - " + juce::String(e.what()));
        ErrorDialog::show("Resample",
            "Could not resample the audio. No changes were made -- the original "
            "audio is intact.\n\nDetails: " + juce::String(e.what()));
    }
}

//==============================================================================
// Time stretch / pitch shift (SoundTouch-backed)
//==============================================================================

namespace
{
    // Progress-dialog threshold for time-stretch/pitch-shift renders. Mirrors
    // DSPController::kProgressDialogThreshold (private, so duplicated here); the
    // SoundTouch render is markedly more expensive per sample than gain/normalize,
    // so above this SOURCE length it runs behind a cancellable ProgressDialog (H4).
    constexpr juce::int64 kTimePitchProgressThreshold = 500000;

    // Register a finished time-pitch render as an undoable transaction. When
    // selection-scoped, splice the (unequal-length) result back over the source
    // range via ReplaceAction; else replace the whole file via TimePitchUndoAction.
    // Runs on the message thread (called from the sync path or the progress-dialog
    // completion callback).
    void commitTimePitchResult(Document* doc,
                               const juce::AudioBuffer<float>& processed,
                               juce::int64 rangeStart,
                               juce::int64 rangeLen,
                               bool selectionScoped,
                               double sampleRate,
                               const juce::String& description)
    {
        auto& bufferManager = doc->getBufferManager();

        doc->getUndoManager().beginNewTransaction(description);
        if (selectionScoped)
        {
            doc->getUndoManager().perform(new ReplaceAction(
                bufferManager,
                doc->getAudioEngine(),
                doc->getWaveformDisplay(),
                rangeStart,
                rangeLen,
                processed,
                &doc->getRegionManager(),
                &doc->getRegionDisplay(),
                &doc->getMarkerManager(),
                &doc->getMarkerDisplay(),
                true));   // stretch regions/markers/loops with the audio
        }
        else
        {
            doc->getUndoManager().perform(new TimePitchUndoAction(
                bufferManager,
                doc->getWaveformDisplay(),
                doc->getAudioEngine(),
                bufferManager.getBuffer(),   // "before" == current whole-file buffer
                processed,
                sampleRate,
                description,
                &doc->getRegionManager(),
                &doc->getRegionDisplay(),
                &doc->getMarkerManager(),
                &doc->getMarkerDisplay()));
        }
        doc->setModified(true);
    }

    // Apply a TimePitchEngine recipe to a document. When a selection exists the
    // render is selection-scoped (M6/UX4): only the selected range is processed and
    // spliced back. The selection is captured (in seconds) at dialog-open time and
    // RE-VALIDATED here against the current buffer -- it may have changed while the
    // async dialog was open; the range is clamped and bails with a themed error if
    // it collapsed. Shared by both the Time Stretch and Pitch Shift Apply callbacks.
    void applyTimePitchToDocument(Document* doc,
                                   const TimePitchEngine::Recipe& requestedRecipe,
                                   const juce::String& description,
                                   bool hasSelection,
                                   double selStartSeconds,
                                   double selEndSeconds)
    {
        if (! doc || ! doc->getAudioEngine().isFileLoaded())
            return;

        auto& bufferManager = doc->getBufferManager();
        const auto& srcBuffer = bufferManager.getBuffer();
        const double sampleRate = doc->getAudioEngine().getSampleRate();
        const juce::int64 totalSamples = bufferManager.getNumSamples();

        // Resolve + re-validate the processing range against the CURRENT buffer.
        juce::int64 rangeStart = 0;
        juce::int64 rangeLen   = totalSamples;
        bool selectionScoped   = false;

        if (hasSelection)
        {
            // timeToSample returns int64_t, which GCC treats as a distinct
            // type from juce::int64 on Linux -- cast so jlimit's template
            // deduction sees one type on every platform.
            rangeStart = juce::jlimit((juce::int64) 0, totalSamples,
                                      (juce::int64) bufferManager.timeToSample(selStartSeconds));
            const juce::int64 rangeEnd = juce::jlimit((juce::int64) 0, totalSamples,
                                                      (juce::int64) bufferManager.timeToSample(selEndSeconds));
            rangeLen = rangeEnd - rangeStart;

            if (rangeLen <= 0)
            {
                ErrorDialog::show(description,
                                  "The selection is no longer valid. "
                                  "Reselect a range and try again.");
                return;
            }
            selectionScoped = true;
        }

        if (rangeLen <= 0 || srcBuffer.getNumChannels() <= 0)
            return;

        // Repitch of audio holding a sampler loop: nudge the amount (by well
        // under a cent for typical loops) so the longest loop inside the range
        // comes out a whole number of samples long. Loop points sit on whole
        // samples, so this is what keeps the loop seamless after the repitch.
        TimePitchEngine::Recipe recipe = requestedRecipe;
        if (std::abs(recipe.repitchSemitones) >= 1.0e-6)
        {
            juce::int64 longestLoop = 0;
            const auto& regions = doc->getRegionManager().getAllRegions();
            for (int i = 0; i < regions.size(); ++i)
            {
                const auto& r = regions.getReference(i);
                if (r.isSamplerLoop() && r.getStartSample() >= rangeStart
                    && r.getEndSample() <= rangeStart + rangeLen)
                    longestLoop = std::max<juce::int64>(longestLoop, r.getLengthInSamples());
            }
            if (longestLoop > 0)
                recipe.repitchSemitones = RepitchEngine::snapToLoopLength(recipe.repitchSemitones,
                                                                          longestLoop);
        }

        // Extract the source range to process (the whole file when not scoped).
        auto srcRange = std::make_shared<juce::AudioBuffer<float>>();
        srcRange->setSize(srcBuffer.getNumChannels(), (int) rangeLen);
        for (int ch = 0; ch < srcBuffer.getNumChannels(); ++ch)
            srcRange->copyFrom(ch, 0, srcBuffer, ch, (int) rangeStart, (int) rangeLen);

        // Below the threshold: process synchronously on the message thread.
        if (rangeLen < kTimePitchProgressThreshold)
        {
            try
            {
                const auto processed =
                    TimePitchEngine::apply(*srcRange, sampleRate, recipe);
                if (processed.getNumSamples() <= 0)
                {
                    ErrorDialog::show("Error",
                                       description + " produced an empty result.");
                    return;
                }
                commitTimePitchResult(doc, processed, rangeStart, rangeLen,
                                      selectionScoped, sampleRate, description);
            }
            catch (const std::exception& e)
            {
                juce::Logger::writeToLog(
                    "DSPController::applyTimePitchToDocument - " + juce::String(e.what()));
                ErrorDialog::show("Error",
                                   description + " failed: " + juce::String(e.what()));
            }
            return;
        }

        // Large render: offload to the ProgressDialog worker thread with a working
        // cancel; splice/commit on the message thread in the completion callback.
        // The ProgressDialog is NOT modal (launchAsync) and the native macOS
        // menu bar stays live, so the document CAN be closed mid-render --
        // re-check the lifeline before committing.
        juce::Component::SafePointer<WaveformDisplay> docLifeline(&doc->getWaveformDisplay());
        auto result = std::make_shared<juce::AudioBuffer<float>>();

        ProgressDialog::runWithProgress(
            description,
            [srcRange, result, sampleRate, recipe]
            (std::function<bool(float, const juce::String&)> progress) -> bool
            {
                try
                {
                    auto out = TimePitchEngine::apply(
                        *srcRange, sampleRate, recipe,
                        [&progress](float p) { return progress(p, "Processing..."); });
                    if (out.getNumSamples() <= 0)
                        return false;   // cancelled or empty
                    *result = std::move(out);
                    return true;
                }
                catch (const std::exception& e)
                {
                    juce::Logger::writeToLog(
                        "DSPController::applyTimePitchToDocument - " + juce::String(e.what()));
                    return false;
                }
            },
            [doc, docLifeline, result, rangeStart, rangeLen, selectionScoped, sampleRate, description]
            (bool success)
            {
                if (! success || result->getNumSamples() <= 0)
                    return;   // cancelled / failed -- buffer left untouched
                if (docLifeline.getComponent() == nullptr)
                    return;   // document closed during the render (C6 class)
                commitTimePitchResult(doc, *result, rangeStart, rangeLen,
                                      selectionScoped, sampleRate, description);
            });
    }

    // Validate the applied value, short-circuit identity, build the recipe, and
    // apply it. Threads the selection range (captured at dialog-open) through to
    // the selection-scoped Apply path.
    void applyTimePitchValue(Document* doc, TimePitchDialog::Mode mode, double value,
                             bool hasSelection, double selStartSeconds, double selEndSeconds)
    {
        if (std::abs(value) < 1.0e-6)
            return;  // identity

        TimePitchEngine::Recipe recipe;
        juce::String desc;

        if (mode == TimePitchDialog::Mode::TimeStretch)
        {
            if (value < -95.0 || value > 5000.0)
            {
                ErrorDialog::show("Time Stretch",
                                  "Tempo change out of range. Use -95 to +5000.");
                return;
            }
            recipe.tempoPercent = value;
            desc = juce::String::formatted("Time stretch %+.1f%%", value);
        }
        else if (mode == TimePitchDialog::Mode::Repitch)
        {
            // Whole semitones (+/- kMaxSemitones) plus up to +/- 100 cents.
            const double limit = RepitchEngine::kMaxSemitones + 1.0;
            if (value < -limit || value > limit)
            {
                ErrorDialog::show("Repitch",
                                  "Repitch out of range. Use -48 to +48 semitones.");
                return;
            }
            recipe.repitchSemitones = juce::jlimit(-RepitchEngine::kMaxSemitones,
                                                   RepitchEngine::kMaxSemitones, value);
            desc = juce::String::formatted("Repitch %+.2f semitones", value);
        }
        else
        {
            if (value < -60.0 || value > 60.0)
            {
                ErrorDialog::show("Pitch Shift",
                                  "Semitone count out of range. Use -60 to +60.");
                return;
            }
            recipe.pitchSemitones = value;
            desc = juce::String::formatted("Pitch shift %+.2f semitones", value);
        }

        applyTimePitchToDocument(doc, recipe, desc,
                                 hasSelection, selStartSeconds, selEndSeconds);
    }

    // Construct + launch the shared TimePitchDialog for either mode. Mirrors
    // DSPController::showTrimSilenceDialog: passes the AudioEngine plus the
    // document's WaveformDisplay as a SafePointer lifeline for the async dialog.
    void showTimePitchDialog(Document* doc, TimePitchDialog::Mode mode)
    {
        if (! doc || ! doc->getAudioEngine().isFileLoaded())
            return;

        // Stretch/shift/repitch change the length: not on some channels only.
        if (ChannelFocus::refuseIfPartial(*doc, TimePitchDialog::modeTitle(mode)))
            return;

        auto& waveform = doc->getWaveformDisplay();
        const auto& buffer = doc->getBufferManager().getBuffer();
        const double sr = doc->getAudioEngine().getSampleRate();

        // Capture the selection (in seconds) now; re-validated at apply time.
        const bool   hasSel          = waveform.hasSelection();
        const double selStartSeconds = waveform.getSelectionStart();
        const double selEndSeconds   = waveform.getSelectionEnd();

        auto* dialog = new TimePitchDialog(mode, buffer, sr,
                                           hasSel,
                                           selStartSeconds,
                                           selEndSeconds,
                                           waveform.getEditCursorPosition(),
                                           &doc->getAudioEngine(),
                                           &waveform);

        // C6: the dialog is async. If the document (and its waveform/engine) is
        // closed while it is open, bail instead of writing through a dangling
        // Document*. The waveform doubles as the SafePointer lifeline.
        juce::Component::SafePointer<WaveformDisplay> lifeline(&waveform);
        dialog->onApply =
            [doc, mode, lifeline, hasSel, selStartSeconds, selEndSeconds](double value)
        {
            if (lifeline.getComponent() == nullptr)
                return;
            applyTimePitchValue(doc, mode, value, hasSel, selStartSeconds, selEndSeconds);
        };
        dialog->onCancel = []() {};

        juce::DialogWindow::LaunchOptions options;
        options.dialogTitle = TimePitchDialog::modeTitle(mode);
        options.dialogBackgroundColour =
            sampleworks::ThemeManager::getInstance().getCurrent().panel;
        options.content.setOwned(dialog);
        options.escapeKeyTriggersCloseButton = true;
        options.useNativeTitleBar            = true;
        options.resizable                    = false;
        options.launchAsync();
    }
}

void DSPController::showTimeStretchDialog(Document* doc, juce::Component* /*parent*/)
{
    showTimePitchDialog(doc, TimePitchDialog::Mode::TimeStretch);
}

void DSPController::showPitchShiftDialog(Document* doc, juce::Component* /*parent*/)
{
    showTimePitchDialog(doc, TimePitchDialog::Mode::PitchShift);
}

void DSPController::showRepitchDialog(Document* doc, juce::Component* /*parent*/)
{
    showTimePitchDialog(doc, TimePitchDialog::Mode::Repitch);
}

void DSPController::showKickTuneDialog(Document* doc, juce::Component* /*parent*/)
{
    if (! doc || ! doc->getAudioEngine().isFileLoaded())
        return;
    if (ChannelFocus::refuseIfPartial(*doc, "Kick Tune"))   // it changes the length
        return;

    auto& waveform = doc->getWaveformDisplay();
    auto& bufferManager = doc->getBufferManager();
    const double sampleRate = doc->getAudioEngine().getSampleRate();
    const auto total = (juce::int64) bufferManager.getNumSamples();

    // The selected hit, else the whole file.
    const bool selectionScoped = waveform.hasSelection();
    juce::int64 start = 0, end = total;
    if (selectionScoped)
    {
        start = juce::jlimit((juce::int64) 0, total, (juce::int64) bufferManager.timeToSample(waveform.getSelectionStart()));
        end = juce::jlimit(start, total, (juce::int64) bufferManager.timeToSample(waveform.getSelectionEnd()));
    }
    const auto length = end - start;
    if (length < 2 || sampleRate <= 0.0)
        return;
    if ((double) length > KickTuneDialog::kMaxSeconds * sampleRate)
    {
        ErrorDialog::show("Kick Tune", "Kick Tune works on one hit at a time, up to "
                                           + juce::String((int) KickTuneDialog::kMaxSeconds)
                                           + " seconds. Select the hit to tune and try again.");
        return;
    }

    const auto& source = bufferManager.getBuffer();
    juce::AudioBuffer<float> hit(source.getNumChannels(), (int) length);
    for (int ch = 0; ch < hit.getNumChannels(); ++ch)
        hit.copyFrom(ch, 0, source, ch, (int) start, (int) length);

    auto* dialog = new KickTuneDialog(hit, sampleRate, (double) start / sampleRate,
                                      &doc->getAudioEngine(), &waveform);

    // The window is modal, but its document can still be closed (C6 class).
    juce::Component::SafePointer<WaveformDisplay> lifeline(&waveform);
    dialog->onApply = [doc, lifeline, start, length, total, selectionScoped, sampleRate]
                      (const juce::AudioBuffer<float>& tuned)
    {
        if (lifeline.getComponent() == nullptr || tuned.getNumSamples() <= 0)
            return;
        if (doc->getBufferManager().getNumSamples() != total)
        {
            ErrorDialog::show("Kick Tune", "The file changed while Kick Tune was open. Open it again.");
            return;
        }
        commitTimePitchResult(doc, tuned, start, length, selectionScoped, sampleRate, "Kick Tune");
    };

    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Kick Tune";
    options.dialogBackgroundColour = sampleworks::ThemeManager::getInstance().getCurrent().panel;
    options.content.setOwned(dialog);
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar            = true;
    options.resizable                    = true;
    if (auto* window = options.launchAsync())
        window->setResizeLimits(860, 480, 4000, 3000);
}

//==============================================================================
// Trim Silence
//==============================================================================

void DSPController::applyTrimSilence(Document* doc, const HeadTailRecipe& recipe)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    if (ChannelFocus::refuseIfPartial(*doc, "Trim Silence"))
        return;

    try
    {
        const auto& inputBuffer = doc->getBufferManager().getBuffer();
        double sampleRate = doc->getAudioEngine().getSampleRate();

        juce::AudioBuffer<float> outputBuffer;
        auto report = HeadTailEngine::process(inputBuffer, sampleRate,
                                              recipe, outputBuffer);

        if (!report.success)
        {
            ErrorDialog::show("Trim Silence", report.errorMessage);
            return;
        }

        doc->getUndoManager().beginNewTransaction("Trim Silence");
        doc->getUndoManager().perform(
            new HeadTailUndoAction(
                doc->getBufferManager(),
                doc->getWaveformDisplay(),
                doc->getAudioEngine(),
                inputBuffer, outputBuffer, sampleRate));
        doc->setModified(true);

        DBG("Trim Silence: " + juce::String(report.originalDurationMs, 1) + "ms -> "
            + juce::String(report.finalDurationMs, 1) + "ms");
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("DSPController::applyTrimSilence - "
                                 + juce::String(e.what()));
        ErrorDialog::show("Error", "Trim Silence failed: "
                          + juce::String(e.what()));
    }
}

void DSPController::showTrimSilenceDialog(Document* doc, juce::Component* /*parent*/)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    // Trims/pads change the length: not on some channels only.
    if (ChannelFocus::refuseIfPartial(*doc, "Trim Silence"))
        return;

    const auto& buffer  = doc->getBufferManager().getBuffer();
    double      sr      = doc->getAudioEngine().getSampleRate();

    // Pass the document's WaveformDisplay as a SafePointer lifeline: the dialog
    // is launched async, so if the document (and its AudioEngine) is closed
    // while the dialog is open, the dialog stops touching the dangling engine.
    auto* dialog = new TrimSilenceDialog(buffer, sr, &doc->getAudioEngine(),
                                      &doc->getWaveformDisplay());

    // C6: same guard as showTimePitchDialog -- the dialog is async, so if the
    // document (and its waveform/engine) is closed while it is open, bail instead
    // of writing through a dangling Document*.
    juce::Component::SafePointer<WaveformDisplay> lifeline(&doc->getWaveformDisplay());
    dialog->onApply = [this, doc, lifeline](const HeadTailRecipe& recipe)
    {
        if (lifeline.getComponent() == nullptr)
            return;
        applyTrimSilence(doc, recipe);
    };

    dialog->onCancel = []() {};

    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle               = "Trim Silence";
    options.dialogBackgroundColour    = sampleworks::ThemeManager::getInstance().getCurrent().panel;
    options.content.setOwned(dialog);
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar            = true;
    options.resizable                    = false;
    options.launchAsync();
}

namespace
{
    /** The sample's root note (the smpl chunk's MIDI unity note), undoable. */
    class SetRootNoteAction final : public juce::UndoableAction
    {
    public:
        SetRootNoteAction(Document& d, int note) : doc(d), before(d.getSamplerHeader()), newNote(note) {}

        bool perform() override
        {
            auto header = before;
            header.set("MidiUnityNote", juce::String(newNote));
            if (! header.containsKey("MidiPitchFraction"))
                header.set("MidiPitchFraction", "0");
            doc.setSamplerHeader(header);
            return true;
        }

        bool undo() override
        {
            doc.setSamplerHeader(before);
            return true;
        }

    private:
        Document& doc;
        juce::StringPairArray before;
        int newNote;
    };
}

void DSPController::showLoopEditor(Document* doc, juce::Component* /*parent*/)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    auto& bufferManager = doc->getBufferManager();
    auto& waveform = doc->getWaveformDisplay();
    const double sampleRate = doc->getAudioEngine().getSampleRate();
    const int64_t total = bufferManager.getNumSamples();
    if (total <= 0 || sampleRate <= 0.0)
        return;

    // The loop to edit: the file's first sampler loop (the one samplers use).
    auto& regions = doc->getRegionManager();
    int64_t loopRegionId = -1;
    int64_t loopStart = 0, loopEnd = 0;
    for (int i = 0; i < regions.getNumRegions(); ++i)
    {
        if (const auto* r = regions.getRegion(i); r != nullptr && r->isSamplerLoop())
        {
            loopRegionId = r->getId();
            loopStart = r->getStartSample();
            loopEnd = r->getEndSample();
            break;
        }
    }

    const bool hasSelection = waveform.hasSelection();
    auto initial = LoopEdit::makeInitial(
        total, loopRegionId >= 0, loopStart, loopEnd, hasSelection,
        hasSelection ? bufferManager.timeToSample(waveform.getSelectionStart()) : 0,
        hasSelection ? bufferManager.timeToSample(waveform.getSelectionEnd()) : 0);

    LoopEditorDialog::Info info;
    info.name = doc->getFile().existsAsFile() ? doc->getFile().getFileNameWithoutExtension()
                                              : juce::String("Untitled");
    info.sampleRate = sampleRate;
    info.bitDepth = juce::jmax(8, doc->getAudioEngine().getBitDepth());
    const auto& header = doc->getSamplerHeader();
    if (header.containsKey("MidiUnityNote"))
    {
        initial.rootNote = juce::jlimit(0, 127, header["MidiUnityNote"].getIntValue());
        // smpl pitch fraction: fraction of a semitone, as a 32-bit fraction.
        const double cents = (double) (juce::uint32) header["MidiPitchFraction"].getLargeIntValue()
                             / 4294967296.0 * 100.0;
        info.tune = (cents >= 0.0 ? "+" : "") + juce::String(cents, cents == std::floor(cents) ? 0 : 1) + " ct";
    }

    auto* dialog = new LoopEditorDialog(bufferManager.getBuffer(), info, initial);

    // The dialog is non-modal: guard every touch of the document with a
    // lifeline (the document can be closed while the dialog is open).
    juce::Component::SafePointer<WaveformDisplay> lifeline(&waveform);
    auto* enginePtr = &doc->getAudioEngine();

    dialog->onPlay = [enginePtr, lifeline](const juce::AudioBuffer<float>& buffer, double sr,
                                           double fileOffset, double startAt)
    {
        if (lifeline.getComponent() != nullptr)
            enginePtr->startBufferPreview(buffer, sr, buffer.getNumChannels(), true, fileOffset, startAt);
    };
    dialog->onStop = [enginePtr, lifeline]()
    {
        if (lifeline.getComponent() != nullptr)
            enginePtr->stopSelectionPreview();
    };
    dialog->isEnginePlaying = [enginePtr, lifeline]()
    {
        return lifeline.getComponent() != nullptr && enginePtr->isPlaying();
    };
    dialog->getEnginePosition = [enginePtr, lifeline]()
    {
        return lifeline.getComponent() != nullptr ? enginePtr->getCurrentPosition() : 0.0;
    };

    // Apply: one undo step -- crossfade, loop, then the trim (which moves
    // the loop region with the audio).
    const int initialRoot = initial.rootNote;
    dialog->onApply = [doc, lifeline, loopRegionId, initialRoot](const LoopEdit::State& s,
                                                                 const juce::AudioBuffer<float>& crossfade)
    {
        if (lifeline.getComponent() == nullptr)
            return;
        auto& buffers = doc->getBufferManager();
        if (buffers.getNumSamples() != s.totalSamples)
        {
            ErrorDialog::show("Loop Editor",
                              "The audio changed while the Loop Editor was open, so its edit was "
                              "not applied. Open the Loop Editor again.");
            return;
        }

        auto& um = doc->getUndoManager();
        auto& regionMgr = doc->getRegionManager();
        um.beginNewTransaction("Loop Editor");

        const int fadeLen = crossfade.getNumSamples();
        if (s.loopOn && fadeLen > 0 && crossfade.getNumChannels() == buffers.getNumChannels())
        {
            um.perform(new ReplaceAction(buffers, doc->getAudioEngine(), doc->getWaveformDisplay(),
                                         s.loopEnd - fadeLen, fadeLen, crossfade,
                                         &regionMgr, &doc->getRegionDisplay(),
                                         &doc->getMarkerManager(), &doc->getMarkerDisplay(),
                                         true));
        }

        int loopIndex = -1;
        for (int i = 0; i < regionMgr.getNumRegions(); ++i)
            if (const auto* r = regionMgr.getRegion(i); r != nullptr && r->getId() == loopRegionId)
                loopIndex = i;

        if (s.loopOn)
        {
            if (loopIndex >= 0)
            {
                const auto* r = regionMgr.getRegion(loopIndex);
                if (r->getStartSample() != s.loopStart || r->getEndSample() != s.loopEnd)
                    um.perform(new ResizeRegionUndoAction(regionMgr, doc->getRegionDisplay(), loopIndex,
                                                          r->getStartSample(), r->getEndSample(),
                                                          s.loopStart, s.loopEnd));
            }
            else
            {
                RegionController::addSamplerLoop(doc, s.loopStart, s.loopEnd, false);
            }
        }
        else if (loopIndex >= 0)
        {
            // Loop switched off: remove it from the sample.
            um.perform(new DeleteRegionUndoAction(regionMgr, doc->getRegionDisplay(), loopIndex));
        }

        if (s.trimsAudio())
        {
            um.perform(new TrimToRangeAction(buffers, doc->getAudioEngine(), doc->getWaveformDisplay(),
                                             s.sampleStart, s.sampleEnd - s.sampleStart,
                                             &regionMgr, &doc->getRegionDisplay(),
                                             &doc->getMarkerManager(), &doc->getMarkerDisplay()));
        }

        if (s.rootNote >= 0 && s.rootNote != initialRoot)
            um.perform(new SetRootNoteAction(*doc, s.rootNote));

        doc->getRegionDisplay().repaint();
        doc->setModified(true);
    };

    // Export: the edited sample, with its loop, as a new WAV file.
    dialog->onExport = [doc, lifeline, sampleRate, bitDepth = info.bitDepth,
                        header](const juce::AudioBuffer<float>& edited, const LoopEdit::State& s)
    {
        if (lifeline.getComponent() == nullptr)
            return;
        const auto source = doc->getFile();
        const auto folder = source.existsAsFile() ? source.getParentDirectory()
                                                  : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
        const auto name = (source.existsAsFile() ? source.getFileNameWithoutExtension()
                                                 : juce::String("Untitled")) + " loop.wav";
        auto chooser = std::make_shared<juce::FileChooser>("Export sample with loop",
                                                           folder.getChildFile(name), "*.wav");
        auto audio = std::make_shared<juce::AudioBuffer<float>>(edited);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode
                                 | juce::FileBrowserComponent::canSelectFiles
                                 | juce::FileBrowserComponent::warnAboutOverwriting,
            [chooser, audio, s, sampleRate, bitDepth, header](const juce::FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == juce::File())
                    return;
                if (!file.hasFileExtension(".wav"))
                    file = file.withFileExtension(".wav");

                juce::Array<SamplerLoops::Loop> loops;
                if (s.loopOn)
                    loops.add({ s.loopStart - s.sampleStart, s.loopEnd - s.sampleStart, 0 });
                juce::StringPairArray metadata;
                auto withRoot = header;
                if (s.rootNote >= 0)
                {
                    withRoot.set("MidiUnityNote", juce::String(s.rootNote));
                    if (! withRoot.containsKey("MidiPitchFraction"))
                        withRoot.set("MidiPitchFraction", "0");
                }
                SamplerLoops::addToMetadata(metadata, withRoot, loops, sampleRate, audio->getNumSamples());

                AudioFileManager fileManager;
                const int depth = (bitDepth == 16 || bitDepth == 24 || bitDepth == 32) ? bitDepth : 24;
                if (!fileManager.saveAudioFile(file, *audio, sampleRate, depth, 5, metadata))
                    ErrorDialog::show("Export", "Could not write " + file.getFullPathName()
                                                    + ".\n\n" + fileManager.getLastError());
            });
    };

    if (embedLoopEditor)
    {
        // In the main window, in place of the wave editor
        embedLoopEditor(dialog, [dialog]() { dialog->cancel(); });
        return;
    }

    auto* window = new sampleworks::ClosableDialogWindow("Loop Editor - " + info.name,
                                          sampleworks::ThemeManager::getInstance().getCurrent().panel,
                                          true, true);
    window->setUsingNativeTitleBar(true);
    window->setContentOwned(dialog, true);
    window->setResizable(true, false);
    window->setResizeLimits(760, 560, 2400, 1600);
    window->centreAroundComponent(&waveform, window->getWidth(), window->getHeight());
    juce::Component::SafePointer<juce::DialogWindow> windowPtr(window);
    dialog->onClose = [windowPtr]()
    {
        // Dismissing deletes the window (and the dialog) asynchronously.
        if (auto* w = windowPtr.getComponent())
            w->exitModalState(0);
    };
    // The close button and Esc cancel, like the Cancel button
    window->onClose = [dialog]() { dialog->cancel(); };
    window->enterModalState(true, nullptr, true);   // deleted when dismissed (Esc / close)
    dialog->grabKeyboardFocus();
}

//==============================================================================
// Generate menu: Insert Silence / Generate Tone / Generate Noise.
//
// Placement is selection-aware (mirrors ClipboardController::pasteAtCursor):
// with a selection, the generated content overwrites it (ReplaceAction, same
// length); otherwise it is inserted at the edit cursor / playhead, growing the
// file and shifting regions + markers (InsertAction).
//==============================================================================
void DSPController::generateAndPlace(Document* doc, double durationSeconds,
                                     const juce::String& transactionName,
                                     const std::function<void(juce::AudioBuffer<float>&, double)>& fill)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    try
    {
        auto& bufferManager = doc->getBufferManager();
        auto& waveform = doc->getWaveformDisplay();
        const int numChannels = bufferManager.getBuffer().getNumChannels();
        const double sampleRate = doc->getAudioEngine().getSampleRate();
        if (numChannels <= 0 || sampleRate <= 0.0)
            return;

        const bool replaceSelection = waveform.hasSelection();
        int64_t startSample = 0;
        int64_t numSamples = 0;

        if (replaceSelection)
        {
            startSample = bufferManager.timeToSample(waveform.getSelectionStart());
            const int64_t endSample = bufferManager.timeToSample(waveform.getSelectionEnd());
            numSamples = endSample - startSample;
        }
        else
        {
            const double cursorPos = waveform.hasEditCursor()
                                         ? waveform.getEditCursorPosition()
                                         : waveform.getPlaybackPosition();
            startSample = juce::jlimit((int64_t) 0, bufferManager.getNumSamples(),
                                       bufferManager.timeToSample(cursorPos));
            numSamples = (int64_t) std::llround(durationSeconds * sampleRate);
        }

        // Defensive bound (the dialogs also validate): reject non-positive
        // lengths and anything that would overflow the int-sample AudioBuffer.
        if (numSamples <= 0 || numSamples > (int64_t) std::numeric_limits<int>::max())
            return;

        // Inserting at the cursor lengthens every channel: refuse it under a
        // partial channel focus. Over a selection only the focused channels
        // are replaced.
        if (!replaceSelection && ChannelFocus::refuseIfPartial(*doc, transactionName))
            return;

        juce::AudioBuffer<float> generated(numChannels, (int) numSamples);
        generated.clear();
        if (fill)
            fill(generated, sampleRate);

        doc->getUndoManager().beginNewTransaction(transactionName);

        if (replaceSelection)
        {
            const auto beforeRange = ChannelFocus::snapshotIfPartial(*doc, startSample, numSamples);
            doc->getUndoManager().perform(ChannelFocus::wrap(*doc, new ReplaceAction(
                bufferManager, doc->getAudioEngine(), waveform,
                startSample, numSamples, generated,
                &doc->getRegionManager(), &doc->getRegionDisplay(),
                &doc->getMarkerManager(), &doc->getMarkerDisplay()), beforeRange, startSample));
        }
        else
        {
            doc->getUndoManager().perform(new InsertAction(
                bufferManager, doc->getAudioEngine(), waveform,
                startSample, generated,
                &doc->getRegionManager(), &doc->getRegionDisplay(),
                &doc->getMarkerManager(), &doc->getMarkerDisplay()));
        }

        doc->setModified(true);
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog("DSPController::generateAndPlace - " + juce::String(e.what()));
        ErrorDialog::show("Generate",
                          "Could not generate audio. No changes were made.\n\nDetails: "
                          + juce::String(e.what()));
    }
}

void DSPController::showInsertSilenceDialog(Document* doc, juce::Component* parent)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    const bool hasSelection = doc->getWaveformDisplay().hasSelection();

    InsertSilenceDialog::showDialog(parent, 1.0, hasSelection,
        [this, doc](double durationSeconds)
        {
            // Silence = a zero-filled buffer (the fill leaves it cleared).
            generateAndPlace(doc, durationSeconds, "Insert Silence",
                             [](juce::AudioBuffer<float>&, double) {});
        });
}

void DSPController::showGenerateToneDialog(Document* doc, juce::Component* parent)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    auto& waveform = doc->getWaveformDisplay();
    const bool hasSelection = waveform.hasSelection();
    const double selectionSeconds = hasSelection
        ? (waveform.getSelectionEnd() - waveform.getSelectionStart()) : 0.0;
    const double sampleRate = doc->getAudioEngine().getSampleRate();
    const int numChannels = doc->getBufferManager().getBuffer().getNumChannels();

    GenerateDialog::showDialog(parent, GenerateDialog::Mode::Tone,
        &doc->getAudioEngine(),
        juce::Component::SafePointer<WaveformDisplay>(&waveform),
        hasSelection, selectionSeconds, sampleRate, numChannels,
        [this, doc](const GenerateDialog::Result& r)
        {
            const float amp = AudioProcessor::dBToLinear(r.amplitudeDb);
            generateAndPlace(doc, r.durationSeconds, "Generate Tone",
                [r, amp](juce::AudioBuffer<float>& buf, double sr)
                {
                    AudioGenerator gen;
                    gen.prepare(sr);
                    gen.generateTone(buf, r.waveform, r.frequencyHz, amp);
                });
        });
}

void DSPController::showGenerateNoiseDialog(Document* doc, juce::Component* parent)
{
    if (!doc || !doc->getAudioEngine().isFileLoaded())
        return;

    auto& waveform = doc->getWaveformDisplay();
    const bool hasSelection = waveform.hasSelection();
    const double selectionSeconds = hasSelection
        ? (waveform.getSelectionEnd() - waveform.getSelectionStart()) : 0.0;
    const double sampleRate = doc->getAudioEngine().getSampleRate();
    const int numChannels = doc->getBufferManager().getBuffer().getNumChannels();

    GenerateDialog::showDialog(parent, GenerateDialog::Mode::Noise,
        &doc->getAudioEngine(),
        juce::Component::SafePointer<WaveformDisplay>(&waveform),
        hasSelection, selectionSeconds, sampleRate, numChannels,
        [this, doc](const GenerateDialog::Result& r)
        {
            const float amp = AudioProcessor::dBToLinear(r.amplitudeDb);
            generateAndPlace(doc, r.durationSeconds, "Generate Noise",
                [r, amp](juce::AudioBuffer<float>& buf, double sr)
                {
                    AudioGenerator gen;
                    gen.prepare(sr);
                    gen.generateNoise(buf, r.noiseType, amp);
                });
        });
}
