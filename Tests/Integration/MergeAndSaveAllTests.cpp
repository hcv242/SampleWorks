/*
  ==============================================================================

    MergeAndSaveAllTests.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2026 ZQ SFX

    Edit > Merge mixes the clipboard into the file at the cursor: nothing
    moves, the file grows only past its end, and undo restores it exactly.
    File > Save All writes every changed file in place and leaves the
    unchanged ones and the current tab alone.

  ==============================================================================
*/

#include <juce_core/juce_core.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "Audio/AudioFileManager.h"
#include "Commands/CommandHandler.h"
#include "Commands/CommandIDs.h"
#include "Controllers/ClipboardController.h"
#include "Controllers/FileController.h"
#include "Utils/AudioClipboard.h"
#include "Utils/Document.h"
#include "Utils/DocumentManager.h"
#include "Utils/KeymapManager.h"
#include "Utils/Settings.h"
#include "../TestUtils/TestAudioFiles.h"

namespace
{
    constexpr double rate = 48000.0;

    juce::AudioBuffer<float> constant(int channels, int samples, float value)
    {
        juce::AudioBuffer<float> b(channels, samples);
        for (int ch = 0; ch < channels; ++ch)
            juce::FloatVectorOperations::fill(b.getWritePointer(ch), value, samples);
        return b;
    }

    Document* load(DocumentManager& docs, const juce::AudioBuffer<float>& audio)
    {
        auto* doc = docs.createDocument();
        doc->getBufferManager().setBuffer(audio, rate);
        doc->getAudioEngine().loadFromBuffer(audio, rate, audio.getNumChannels());
        doc->getWaveformDisplay().reloadFromBuffer(audio, rate, false, false);
        return doc;
    }

    float at(Document* doc, int ch, int i) { return doc->getBufferManager().getBuffer().getSample(ch, i); }
}

class MergeTests : public juce::UnitTest
{
public:
    MergeTests() : juce::UnitTest("Merge (mix clipboard at cursor)", "Integration") {}

    void shutdown() override { AudioClipboard::getInstance().clear(); }

    void runTest() override
    {
        beginTest("Mixes at the cursor, moves nothing, undoes and redoes");
        {
            DocumentManager docs;
            ClipboardController clipboard(docs);
            auto* doc = load(docs, constant(2, 48000, 0.25f));
            doc->getRegionManager().addRegion(Region("r", 30000, 40000));
            doc->getMarkerManager().addMarker(Marker("m", 25000));
            AudioClipboard::getInstance().copyAudio(constant(2, 4800, 0.5f), rate);
            doc->getWaveformDisplay().setEditCursor(0.5);
            clipboard.mergeAtCursor(doc);

            expectEquals((int) doc->getBufferManager().getNumSamples(), 48000);
            expectWithinAbsoluteError(at(doc, 0, 23999), 0.25f, 1.0e-6f);
            expectWithinAbsoluteError(at(doc, 0, 24000), 0.75f, 1.0e-6f);
            expectWithinAbsoluteError(at(doc, 1, 28799), 0.75f, 1.0e-6f);
            expectWithinAbsoluteError(at(doc, 1, 28800), 0.25f, 1.0e-6f);
            expect(doc->isModified());
            expectEquals(doc->getRegionManager().getNumRegions(), 1);
            expectEquals((int) doc->getRegionManager().getRegion(0)->getStartSample(), 30000);
            expectEquals((int) doc->getMarkerManager().getMarker(0)->getPosition(), 25000);

            doc->getUndoManager().undo();
            expectEquals(at(doc, 0, 24000), 0.25f);
            doc->getUndoManager().redo();
            expectWithinAbsoluteError(at(doc, 0, 24000), 0.75f, 1.0e-6f);
        }

        beginTest("Grows the file past its end, and appends at the very end");
        {
            DocumentManager docs;
            ClipboardController clipboard(docs);
            auto* doc = load(docs, constant(1, 48000, 0.25f));
            AudioClipboard::getInstance().copyAudio(constant(1, 4800, 0.5f), rate);
            doc->getWaveformDisplay().setEditCursor(0.95);
            clipboard.mergeAtCursor(doc);
            expectEquals((int) doc->getBufferManager().getNumSamples(), 50400);
            expectWithinAbsoluteError(at(doc, 0, 47999), 0.75f, 1.0e-6f);
            expectWithinAbsoluteError(at(doc, 0, 48000), 0.5f, 1.0e-6f);
            doc->getUndoManager().undo();
            expectEquals((int) doc->getBufferManager().getNumSamples(), 48000);
            expectEquals(at(doc, 0, 47999), 0.25f);

            doc->getWaveformDisplay().setEditCursor(1.0);
            clipboard.mergeAtCursor(doc);
            expectEquals((int) doc->getBufferManager().getNumSamples(), 52800);
            doc->getUndoManager().undo();
            expectEquals((int) doc->getBufferManager().getNumSamples(), 48000);
        }

        beginTest("Converts the clipboard's sample rate; mono goes to both channels");
        {
            DocumentManager docs;
            ClipboardController clipboard(docs);
            auto* doc = load(docs, constant(2, 48000, 0.0f));
            AudioClipboard::getInstance().copyAudio(constant(1, 2400, 0.5f), rate / 2.0);
            doc->getWaveformDisplay().setEditCursor(0.0);
            clipboard.mergeAtCursor(doc);
            expectWithinAbsoluteError(at(doc, 0, 2400), 0.5f, 1.0e-3f);
            expectWithinAbsoluteError(at(doc, 1, 4700), 0.5f, 1.0e-3f);
            expectWithinAbsoluteError(at(doc, 1, 4900), 0.0f, 1.0e-6f);
        }

        beginTest("Only the focused channel is mixed into");
        {
            DocumentManager docs;
            ClipboardController clipboard(docs);
            auto* doc = load(docs, constant(2, 48000, 0.25f));
            AudioClipboard::getInstance().copyAudio(constant(1, 4800, 0.5f), rate);
            doc->getWaveformDisplay().setEditCursor(0.0);
            doc->getWaveformDisplay().setFocusedChannels(2);
            clipboard.mergeAtCursor(doc);
            expectEquals(at(doc, 0, 100), 0.25f);
            expectWithinAbsoluteError(at(doc, 1, 100), 0.75f, 1.0e-6f);
        }
    }
};

static MergeTests mergeTests;

class SaveAllTests : public juce::UnitTest
{
public:
    SaveAllTests() : juce::UnitTest("Save All", "Integration") {}

    void runTest() override
    {
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("SampleWorksSaveAll_" + juce::Uuid().toString());
        dir.createDirectory();

        beginTest("Saves every changed file in place, and is greyed out when none changed");
        {
            juce::ApplicationCommandManager commands;
            Settings settings(dir.getChildFile("settings.json"));
            KeymapManager keymaps(commands, settings, juce::File(juce::String(SAMPLEWORKS_TEMPLATES_DIR)),
                                  dir.getChildFile("Keymaps"));
            AudioFileManager fm;
            DocumentManager docs;
            FileController files(docs, fm);

            juce::Array<Document*> open;
            for (int i = 0; i < 3; ++i)
            {
                const auto file = dir.getChildFile("f" + juce::String(i) + ".wav");
                expect(fm.saveAsWav(file, constant(2, 4800, 0.5f), rate, 24));
                open.add(docs.openDocument(file));
                expect(open.getLast() != nullptr);
            }

            CommandHandler handler;
            CommandContext context;
            context.documentManager = &docs;
            context.keymapManager = &keymaps;
            const auto active = [&]
            {
                context.currentDoc = docs.getCurrentDocument();
                juce::ApplicationCommandInfo info(CommandIDs::fileSaveAll);
                handler.getCommandInfo(CommandIDs::fileSaveAll, info, context);
                return (info.flags & juce::ApplicationCommandInfo::isDisabled) == 0;
            };
            expect(!active(), "nothing to save yet");

            juce::MemoryBlock untouchedBefore, untouchedAfter;
            open[1]->getFile().loadFileAsData(untouchedBefore);
            for (int i : { 0, 2 })
            {
                open[i]->getBufferManager().getMutableBuffer().applyGain(0.5f);
                open[i]->setModified(true);
            }
            docs.setCurrentDocument(open[1]);
            expect(active(), "active although the current file is unchanged");

            expect(files.saveAllFiles());
            expect(!files.hasUnsavedChanges());
            expect(!active());
            expect(docs.getCurrentDocument() == open[1], "the current tab stays");
            for (int i : { 0, 2 })
            {
                juce::AudioBuffer<float> saved;
                expect(fm.loadIntoBuffer(open[i]->getFile(), saved));
                expectWithinAbsoluteError(saved.getSample(0, 100), 0.25f, 1.0e-4f);
            }
            open[1]->getFile().loadFileAsData(untouchedAfter);
            expect(untouchedBefore == untouchedAfter, "an unchanged file is not rewritten");
        }
        dir.deleteRecursively();
    }
};

static SaveAllTests saveAllTests;
