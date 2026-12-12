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
    /** A new folder in the cache for one opening of `instrument`. */
    juce::File outputFolderFor(const juce::File& instrument)
    {
        auto dir = InstrumentImporter::getCacheFolder()
                       .getChildFile(instrument.getFileNameWithoutExtension())
                       .getNonexistentSibling(false);
        return dir.createDirectory().wasOk() ? dir : juce::File();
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
                m_outDir.deleteRecursively();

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

juce::File InstrumentImporter::getCacheFolder()
{
    return juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("SampleWorks Instruments");
}

bool InstrumentImporter::isInCache(const juce::File& file)
{
    return file.isAChildOf(getCacheFolder());
}

void InstrumentImporter::clearCache()
{
    getCacheFolder().deleteRecursively();
}

juce::StringArray InstrumentImporter::getExtensions()
{
    return instruments::supportedExtensions();
}

bool InstrumentImporter::isInstrumentFile(const juce::File& file)
{
    // Of .bin files only an SP-404MK2 project (PADCONF.BIN)
    if (file.hasFileExtension("bin"))
        return file.getFileName().equalsIgnoreCase("PADCONF.BIN");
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
            "SampleWorks could not make a folder for the extracted samples in " + getCacheFolder().getParentDirectory().getFullPathName() + ".");
        return;
    }
    (new ExtractJob(instrument, outDir, std::move(openSamples)))->launchThread();   // deletes itself
}

} // namespace sampleworks
