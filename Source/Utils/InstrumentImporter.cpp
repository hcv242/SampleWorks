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
#include "Settings.h"

#include <atomic>
#include <thread>

namespace sampleworks
{

namespace
{
    constexpr const char* kPathSetting  = "import.convertWithMossPath";
    constexpr const char* kDownloadUrl  = "https://github.com/git-moss/ConvertWithMoss/releases";

    struct SourceFormat
    {
        const char* cliName;    // ConvertWithMoss -s value (its detector prefix)
        const char* display;
        const char* extensions; // space separated, no dots
    };

    // ConvertWithMoss's detectors and the file endings they read (from its
    // source: format/*/...Detector.java). Disk images (.img/.iso/.hfe/...) are
    // shared by several samplers, so the user picks which one it is.
    const SourceFormat kFormats[] = {
        // First, so it is the default choice for a disk image.
        { "ISO",             "Disk image (auto-detect)",       "iso img out sdk hda" },
        { "GIG",             "GigaStudio / GigaSampler",       "gig" },
        { "Nki",             "Native Instruments Kontakt",     "nki nkm" },
        { "samplefile",      "Kontakt compressed sample (NCW)", "ncw" },
        { "Battery",         "Native Instruments Battery",     "kt2 kt3 nbkt" },
        { "Sf2",             "SoundFont 2",                    "sf2" },
        { "DLS",             "Downloadable Sounds",            "dls" },
        { "SFZ",             "SFZ",                            "sfz" },
        { "EXS24",           "Logic EXS24",                    "exs" },
        { "S5000",           "Akai S5000/S6000/Z4/Z8/MPC4000", "akp akm" },
        { "MPC",             "Akai MPC (modern)",              "xpm xpj xty" },
        { "MESA",            "Akai MESA",                      "s3p" },
        { "MPC1000",         "Akai MPC500/1000/2500",          "pgm" },
        { "MPC2000",         "Akai MPC2000/2000XL/3000",       "pgm img iso hfe" },
        { "MPC60",           "Akai MPC60",                     "set img hfe" },
        { "S1000",           "Akai S1000/S3000",               "img iso" },
        { "S900",            "Akai S900/S950",                 "img akai" },
        { "Bitwig",          "Bitwig Multisample",             "multisample" },
        { "SXT",             "Reason NN-XT",                   "sxt" },
        { "KMP",             "Korg KSC/KMP/KSF",               "ksc kmp" },
        { "KorgMultisample", "Korg wavestate/modwave",         "korgmultisample" },
        { "Kurzweil",        "Kurzweil K2000/K2500/K2600",     "krz k25 k26" },
        { "EXB",             "E-mu Emulator X",                "exb ebl" },
        { "E4B",             "E-mu Emulator IV",               "e4b iso img hda" },
        { "EIII",            "E-mu Emulator III",              "e3x e3b esi iso img hda" },
        { "Emax",            "E-mu Emax",                      "em1 eb1 em2 eb2 emx em1fd em2fd ez1 ez2 img hfe" },
        { "EII",             "E-mu Emulator II",               "emuiifd eii img hfe" },
        { "EI",              "E-mu Emulator",                  "emufd img hfe" },
        { "CasioFZ",         "Casio FZ-1/10M/20M",             "fzf fzv fzb img hfe" },
        { "CMI3",            "Fairlight CMI",                  "vc hfe img imd" },
        { "Mirage",          "Ensoniq Mirage",                 "edm img hfe" },
        { "Ensoniq",         "Ensoniq EPS/ASR",                "iso hfe gkh img efe ede eda" },
        { "S7xx",            "Roland S-7xx",                   "out img iso" },
        { "S5xx",            "Roland S-5xx",                   "out img sdk iso" },
        { "S1xx",            "Roland S-10/S-220/MKS-100",      "syx" },
        { "MV8000",          "Roland MV-8000/8800",            "mv0" },
        { "MC707",           "Roland MC-707/MC-101",           "mpj" },
        { "ZenCore",         "Roland ZEN-Core",                "svz" },
        { "DirectWave",      "FL Studio DirectWave",           "dwp dwb" },
        { "ZBP",             "discoDSP Bliss",                 "zbp zbb" },
        { "Ableton",         "Ableton Sampler",                "adv adg" },
        { "SynclavierV",     "Arturia Synclavier V",           "synx" },
        { "TALSampler",      "TAL Sampler",                    "talsmpl" },
        { "TX16Wx",          "CWITEC TX16Wx",                  "txprog" },
        { "PolyendTracker",  "Polyend Tracker",                "pti" },
        { "distingEX",       "Expert Sleepers disting EX",     "dexpreset" },
        { "Elektron",        "Elektron Tonverk multisample",   "elmulti eldrum" },
        { "Tonverk",         "Elektron Tonverk preset",        "tvpst" },
        { "Soundbox",        "Audiomodern Soundbox",           "sbpack" },
        { "QPAT",            "Waldorf Quantum/Iridium",        "qpat" },
        { "Ysfc",            "Yamaha YSFC",                    "x0a x0w x3a x3w x6a x6w x7u" },
    };

    juce::StringArray candidateExecutables()
    {
       #if JUCE_MAC
        return { "/Applications/ConvertWithMoss.app/Contents/MacOS/ConvertWithMoss",
                 juce::File::getSpecialLocation(juce::File::userApplicationsDirectory)
                     .getChildFile("ConvertWithMoss.app/Contents/MacOS/ConvertWithMoss").getFullPathName() };
       #elif JUCE_WINDOWS
        return { "C:\\Program Files\\ConvertWithMoss\\ConvertWithMossCLI.exe",
                 juce::File::getSpecialLocation(juce::File::globalApplicationsDirectory)
                     .getChildFile("ConvertWithMoss\\ConvertWithMossCLI.exe").getFullPathName() };
       #else
        return { "/opt/convertwithmoss/bin/ConvertWithMoss", "/usr/bin/convertwithmoss",
                 "/usr/local/bin/convertwithmoss" };
       #endif
    }

    /** The program to run for a file or app bundle the user picked. */
    juce::File executableFor(const juce::File& picked)
    {
       #if JUCE_MAC
        if (picked.isDirectory() && picked.hasFileExtension("app"))
            return picked.getChildFile("Contents/MacOS/ConvertWithMoss");
       #elif JUCE_WINDOWS
        // The GUI exe does not write to the console; the CLI one sits next to it.
        if (picked.getFileName().equalsIgnoreCase("ConvertWithMoss.exe"))
        {
            auto cli = picked.getSiblingFile("ConvertWithMossCLI.exe");
            if (cli.existsAsFile())
                return cli;
        }
       #endif
        return picked;
    }

    juce::File findConvertWithMoss()
    {
        const juce::String saved = Settings::getInstance().getSetting(kPathSetting, juce::String()).toString();
        if (saved.isNotEmpty() && juce::File(saved).existsAsFile())
            return juce::File(saved);

        for (const auto& path : candidateExecutables())
            if (juce::File(path).existsAsFile())
                return juce::File(path);
        return {};
    }

    /** "<instrument> samples" next to the instrument, or in
        Documents/SampleWorks/Imported when that folder is read-only. */
    juce::File outputFolderFor(const juce::File& instrument)
    {
        const auto name = instrument.getFileNameWithoutExtension() + " samples";
        auto dir = instrument.getParentDirectory().getChildFile(name).getNonexistentSibling(false);
        if (dir.createDirectory().wasOk())
            return dir;

        dir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                  .getChildFile("SampleWorks/Imported").getChildFile(name).getNonexistentSibling(false);
        return dir.createDirectory().wasOk() ? dir : juce::File();
    }

    //==========================================================================
    class ConvertJob final : public juce::ThreadWithProgressWindow
    {
    public:
        ConvertJob(juce::File exe, juce::File instrument, juce::String sourceFormat,
                   juce::File outDir, std::function<void(const juce::Array<juce::File>&)> done)
            : juce::ThreadWithProgressWindow("Opening " + instrument.getFileName() + "...", true, true),
              m_exe(std::move(exe)), m_instrument(std::move(instrument)),
              m_sourceFormat(std::move(sourceFormat)), m_outDir(std::move(outDir)),
              m_done(std::move(done))
        {
            setStatusMessage("Extracting the samples with ConvertWithMoss...");
        }

        void run() override
        {
            juce::StringArray args { m_exe.getFullPathName(),
                                     "-s", m_sourceFormat, "-d", "Wav", "-P",
                                     m_instrument.getFullPathName(), m_outDir.getFullPathName() };

            juce::ChildProcess process;
            if (! process.start(args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
            {
                m_log = "Could not start " + m_exe.getFullPathName();
                return;
            }

            // Reading blocks until the program writes something, so Cancel is
            // watched on a second thread, which stops the program.
            std::atomic<bool> finished { false };
            std::thread watcher([&]
            {
                while (! finished.load())
                {
                    if (threadShouldExit() && process.isRunning())
                        process.kill();
                    juce::Thread::sleep(100);
                }
            });

            juce::String pending;
            char buffer[4096];
            for (;;)
            {
                const int n = process.readProcessOutput(buffer, sizeof(buffer));
                if (n <= 0)
                    break;
                pending += juce::String::fromUTF8(buffer, n);

                int nl;
                while ((nl = pending.indexOfChar('\n')) >= 0)
                {
                    handleLine(pending.substring(0, nl).trim());
                    pending = pending.substring(nl + 1);
                }
            }
            handleLine(pending.trim());

            process.waitForProcessToFinish(5000);
            m_exitCode = static_cast<int>(process.getExitCode());
            finished = true;
            watcher.join();
        }

        void threadComplete(bool userPressedCancel) override
        {
            auto samples = m_outDir.findChildFiles(juce::File::findFiles, true, "*.wav");
            std::sort(samples.begin(), samples.end(), [](const juce::File& a, const juce::File& b)
            {
                return a.getFullPathName().compareNatural(b.getFullPathName()) < 0;
            });

            if (userPressedCancel)
            {
                if (samples.isEmpty())
                    m_outDir.deleteRecursively();
                delete this;
                return;
            }

            if (samples.isEmpty())
            {
                m_outDir.deleteRecursively();
                auto lastLines = juce::StringArray::fromLines(m_log);
                lastLines.removeEmptyStrings();
                while (lastLines.size() > 12)
                    lastLines.remove(0);
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                    "Could not open " + m_instrument.getFileName(),
                    "ConvertWithMoss did not extract any samples from this file "
                    "(exit code " + juce::String(m_exitCode) + ").\n\n" + lastLines.joinIntoString("\n"));
                delete this;
                return;
            }

            juce::Array<juce::File> toOpen;
            for (int i = 0; i < juce::jmin(samples.size(), kMaxSamplesToOpen); ++i)
                toOpen.add(samples[i]);

            if (samples.size() > kMaxSamplesToOpen)
            {
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,
                    m_instrument.getFileName(),
                    juce::String(samples.size()) + " samples were extracted to\n"
                    + m_outDir.getFullPathName() + "\n\nThe first "
                    + juce::String(kMaxSamplesToOpen) + " are opened; the folder is shown so you can open the others.");
                m_outDir.revealToUser();
            }

            if (m_done)
                m_done(toOpen);
            delete this;
        }

    private:
        static constexpr int kMaxSamplesToOpen = InstrumentImporter::kMaxSamplesToOpen;

        void handleLine(const juce::String& line)
        {
            if (line.isEmpty())
                return;
            // -P: "CWM_PROGRESS pct=<0..100> phase=<token> detail=<text>"
            if (line.startsWith("CWM_PROGRESS"))
            {
                const auto pct = line.fromFirstOccurrenceOf("pct=", false, false).getIntValue();
                setProgress(juce::jlimit(0, 100, pct) / 100.0);
                const auto detail = line.fromFirstOccurrenceOf("detail=", false, false);
                if (detail.isNotEmpty())
                    setStatusMessage(detail);
                return;
            }
            m_log << line << "\n";
        }

        juce::File m_exe, m_instrument;
        juce::String m_sourceFormat;
        juce::File m_outDir;
        std::function<void(const juce::Array<juce::File>&)> m_done;
        juce::String m_log;
        int m_exitCode = -1;
    };

    void startConversion(const juce::File& exe, const juce::File& instrument, const juce::String& sourceFormat,
                         std::function<void(const juce::Array<juce::File>&)> openSamples)
    {
        const auto outDir = outputFolderFor(instrument);
        if (outDir == juce::File())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                "Could not open " + instrument.getFileName(),
                "There is no folder SampleWorks can write the extracted samples to.");
            return;
        }

        auto* job = new ConvertJob(exe, instrument, sourceFormat, outDir, std::move(openSamples));
        job->launchThread();   // deletes itself in threadComplete()
    }

    /** Asks which sampler a shared file type (e.g. a disk image) is from. */
    void chooseFormat(const juce::File& instrument,
                      const juce::Array<std::pair<juce::String, juce::String>>& formats,
                      std::function<void(juce::String)> chosen)
    {
        auto* window = new juce::AlertWindow("Open " + instrument.getFileName(),
            "Several samplers use ." + instrument.getFileExtension().substring(1).toLowerCase()
            + " files. Which one is this from?", juce::MessageBoxIconType::QuestionIcon);
        juce::StringArray names;
        for (const auto& f : formats)
            names.add(f.second);
        window->addComboBox("format", names);
        window->addButton("Open", 1, juce::KeyPress(juce::KeyPress::returnKey));
        window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        window->enterModalState(true, juce::ModalCallbackFunction::create([window, formats, chosen](int result)
        {
            const int index = window->getComboBoxComponent("format")->getSelectedItemIndex();
            if (result == 1 && index >= 0 && index < formats.size())
                chosen(formats[index].first);
        }), true);
    }

    /** Asks the user where ConvertWithMoss is (or to download it). */
    void locateConvertWithMoss(std::function<void(juce::File)> found)
    {
        juce::AlertWindow::showYesNoCancelBox(juce::MessageBoxIconType::QuestionIcon,
            "ConvertWithMoss is needed",
            "SampleWorks opens sampler instruments (.gig, Kontakt, SoundFont, Akai, E-mu, ...) "
            "with ConvertWithMoss, a free program by Jürgen Moßgraber.\n\n"
            "Install it, then show SampleWorks where it is.",
            "Locate ConvertWithMoss...", "Download", "Cancel", nullptr,
            juce::ModalCallbackFunction::create([found](int result)
            {
                if (result == 2)
                {
                    juce::URL(kDownloadUrl).launchInDefaultBrowser();
                    return;
                }
                if (result != 1)
                    return;

               #if JUCE_MAC
                const auto start = juce::File("/Applications");
                const int flags = juce::FileBrowserComponent::openMode
                                | juce::FileBrowserComponent::canSelectFiles
                                | juce::FileBrowserComponent::canSelectDirectories;
               #else
                const auto start = juce::File::getSpecialLocation(juce::File::globalApplicationsDirectory);
                const int flags = juce::FileBrowserComponent::openMode
                                | juce::FileBrowserComponent::canSelectFiles;
               #endif
                auto chooser = std::make_shared<juce::FileChooser>("Where is ConvertWithMoss?", start);
                chooser->launchAsync(flags, [chooser, found](const juce::FileChooser& fc)
                {
                    const auto exe = executableFor(fc.getResult());
                    if (! exe.existsAsFile())
                        return;
                    Settings::getInstance().setSetting(kPathSetting, exe.getFullPathName());
                    found(exe);
                });
            }));
    }
}

//==============================================================================
juce::StringArray InstrumentImporter::getExtensions()
{
    juce::StringArray result;
    for (const auto& f : kFormats)
        result.addTokens(f.extensions, " ", {});
    result.removeDuplicates(true);
    return result;
}

bool InstrumentImporter::isInstrumentFile(const juce::File& file)
{
    return getExtensions().contains(file.getFileExtension().substring(1), true);
}

juce::Array<std::pair<juce::String, juce::String>> InstrumentImporter::sourceFormatsFor(const juce::String& extension)
{
    const auto ext = extension.trimCharactersAtStart(".").toLowerCase();
    juce::Array<std::pair<juce::String, juce::String>> result;
    for (const auto& f : kFormats)
        if (juce::StringArray::fromTokens(f.extensions, " ", {}).contains(ext))
            result.add({ f.cliName, f.display });
    return result;
}

void InstrumentImporter::import(const juce::File& instrument,
                                std::function<void(const juce::Array<juce::File>&)> openSamples)
{
    const auto formats = sourceFormatsFor(instrument.getFileExtension());
    if (formats.isEmpty())
        return;

    auto withFormat = [instrument, openSamples](juce::String sourceFormat)
    {
        auto run = [instrument, openSamples, sourceFormat](juce::File exe)
        {
            startConversion(exe, instrument, sourceFormat, openSamples);
        };

        const auto exe = findConvertWithMoss();
        if (exe.existsAsFile())
            run(exe);
        else
            locateConvertWithMoss(run);
    };

    if (formats.size() == 1)
        withFormat(formats.getFirst().first);
    else
        chooseFormat(instrument, formats, withFormat);
}

} // namespace sampleworks
