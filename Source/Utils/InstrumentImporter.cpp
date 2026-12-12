/*
  ==============================================================================

    InstrumentImporter.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "InstrumentImporter.h"
#include "InstrumentReaders.h"

namespace sampleworks
{

namespace
{
    /** Marks a folder SampleWorks extracted samples into, so opening the
        instrument again reuses it instead of making another. */
    const char* const kMarkerName = ".sampleworks-extracted";

    bool isExtractedName(const juce::String& fileName)
    {
        // "001 name.wav", as ExtractJob names them
        return fileName.length() > 8 && fileName.substring(0, 3).containsOnly("0123456789")
               && fileName[3] == ' ' && fileName.endsWithIgnoreCase(".wav");
    }

    /** True for a folder SampleWorks made: marked, or (made before the
        marker) holding nothing but extracted samples. Anything else, such as
        the library's own "Samples" folder, is never written to. */
    bool isOurFolder(const juce::File& dir)
    {
        if (dir.getChildFile(kMarkerName).existsAsFile())
            return true;
        const auto entries = dir.findChildFiles(juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles, false);
        if (entries.isEmpty())
            return true;
        for (const auto& f : entries)
            if (f.isDirectory() || ! isExtractedName(f.getFileName()))
                return false;
        return true;
    }

    /** The folder to extract into: "<instrument> samples" in `parent`, reused
        when SampleWorks made it; when that name is taken by a folder of the
        user's, "<instrument> SampleWorks samples". */
    juce::File extractionFolderIn(const juce::File& parent, const juce::String& base)
    {
        for (const auto& name : { base + " samples", base + " SampleWorks samples" })
        {
            const auto dir = parent.getChildFile(name);
            if (dir.existsAsFile())
                continue;
            if (dir.isDirectory() ? isOurFolder(dir) : dir.createDirectory().wasOk())
            {
                dir.getChildFile(kMarkerName).create();
                if (dir.isDirectory() && dir.hasWriteAccess())
                    return dir;
            }
        }
        return {};
    }

    /** Next to the instrument, or in Documents/SampleWorks/Imported when that
        folder is read-only. */
    juce::File outputFolderFor(const juce::File& instrument)
    {
        const auto base = instrument.getFileNameWithoutExtension();
        auto dir = extractionFolderIn(instrument.getParentDirectory(), base);
        if (dir == juce::File())
            dir = extractionFolderIn(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                                         .getChildFile("SampleWorks/Imported"), base);
        return dir;
    }

    /** A sample name usable as a file name on every system. */
    juce::String safeFileName(const juce::String& name)
    {
        auto s = name.removeCharacters("\\/:*?\"<>|").replaceCharacters("\t\r\n", "   ").trim();
        return s.isEmpty() ? juce::String("Sample") : s.substring(0, 80);
    }

    class ExtractJob final : public juce::ThreadWithProgressWindow
    {
    public:
        ExtractJob(juce::File instrument, juce::File outDir,
                   std::function<void(const juce::Array<juce::File>&, const instrument::Instrument&)> done)
            : juce::ThreadWithProgressWindow("Opening " + instrument.getFileName() + "...", true, true),
              m_instrument(std::move(instrument)), m_outDir(std::move(outDir)), m_done(std::move(done))
        {
            setStatusMessage("Extracting the samples...");
        }

        void run() override
        {
            int index = 0;
            m_result = instruments::readInstrument(m_instrument,
                [this, &index](instruments::ExtractedSample& sample)
                {
                    if (threadShouldExit())
                        return false;
                    ++index;
                    const auto file = m_outDir.getChildFile(juce::String(index).paddedLeft('0', 3) + " "
                                                            + safeFileName(sample.name) + ".wav");
                    setStatusMessage(sample.name);
                    const auto written = instruments::writeSampleAsWav(sample, file);
                    if (written.failed())
                    {
                        m_writeError = written.getErrorMessage();
                        return false;
                    }
                    m_samples.add(file);
                    addZones(sample, file);
                    return true;
                },
                [this](double p) { setProgress(p); });
        }

        void threadComplete(bool userPressedCancel) override
        {
            if (m_samples.isEmpty())
            {
                // Nothing extracted: leave the folder as it was (remove it only if empty)
                if (m_outDir.findChildFiles(juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles, false).isEmpty())
                    m_outDir.deleteRecursively();
            }
            else if (! userPressedCancel)
            {
                // Samples of an earlier extraction that this one did not write again
                for (const auto& f : m_outDir.findChildFiles(juce::File::findFiles | juce::File::ignoreHiddenFiles, false))
                    if (isExtractedName(f.getFileName()) && ! m_samples.contains(f))
                        f.deleteFile();
            }

            if (! userPressedCancel)
            {
                if (m_samples.isEmpty())
                    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                        "Could not open " + m_instrument.getFileName(),
                        m_writeError.isNotEmpty() ? m_writeError
                                                  : m_result.failed() ? m_result.getErrorMessage()
                                                                      : juce::String("The file contains no samples."));
                else
                    finish();
            }
            delete this;
        }

    private:
        /** The zones of one extracted sample (its root, tuning and loop are in the WAV). */
        void addZones(const instruments::ExtractedSample& s, const juce::File& file)
        {
            instrument::Zone base;
            base.sample = file;
            base.name = s.name;
            base.root = s.rootNote;
            base.tuneCents = -s.fineTuneCents;   // the recording's offset, corrected on playback
            base.loopStart = s.loopStart;
            base.loopEnd = s.loopEnd;
            base.loopType = s.loopType;
            if (s.zones.empty())
            {
                m_unmapped.push_back(base);
                return;
            }
            for (const auto& m : s.zones)
            {
                auto z = base;
                z.keyLow = m.keyLow;
                z.keyHigh = juce::jmax(m.keyLow, m.keyHigh);
                z.velLow = m.velLow;
                z.velHigh = juce::jmax(m.velLow, m.velHigh);
                if (m.root >= 0)
                    z.root = m.root;
                if (z.root < 0)
                    z.root = 60;
                z.tuneCents = m.tuneCents - s.fineTuneCents;
                z.volumeDb = m.volumeDb;
                z.pan = m.pan;
                z.roundRobin = m.roundRobin;
                z.group = m.group;
                m_instrumentModel.zones.push_back(z);
            }
        }

        void finish()
        {
            // Samples whose format's mapping is not read are spread by their roots
            instrument::Instrument::autoMap(m_unmapped);
            m_instrumentModel.zones.insert(m_instrumentModel.zones.end(), m_unmapped.begin(), m_unmapped.end());
            m_instrumentModel.name = m_instrument.getFileNameWithoutExtension();
            // Every extracted sample opens
            if (m_done)
                m_done(m_samples, m_instrumentModel);
        }

        juce::File m_instrument, m_outDir;
        std::function<void(const juce::Array<juce::File>&, const instrument::Instrument&)> m_done;
        juce::Array<juce::File> m_samples;
        instrument::Instrument m_instrumentModel;
        std::vector<instrument::Zone> m_unmapped;
        juce::Result m_result = juce::Result::ok();
        juce::String m_writeError;
    };
}

juce::StringArray InstrumentImporter::getExtensions()
{
    return instruments::supportedExtensions();
}

bool InstrumentImporter::isInstrumentFile(const juce::File& file)
{
    return getExtensions().contains(file.getFileExtension().substring(1), true);
}

void InstrumentImporter::import(const juce::File& instrument,
                                std::function<void(const juce::Array<juce::File>&, const instrument::Instrument&)> openSamples)
{
    const auto outDir = outputFolderFor(instrument);
    if (outDir == juce::File())
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
            "Could not open " + instrument.getFileName(),
            "There is no folder SampleWorks can write the extracted samples to.");
        return;
    }
    (new ExtractJob(instrument, outDir, std::move(openSamples)))->launchThread();   // deletes itself
}

} // namespace sampleworks
