/*
  ==============================================================================

    InstrumentWriters.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "InstrumentWriters.h"

#include <map>

namespace sampleworks::instrument::writers
{

juce::String safeName(const juce::String& name)
{
    auto s = name.removeCharacters("\\/:*?\"<>|").replaceCharacters("\t\r\n", "   ").trim();
    return s.isEmpty() ? juce::String("Instrument") : s.substring(0, 100);
}

namespace
{
    /** The distinct sample files of the zones, each with a unique file name. */
    struct SampleSet
    {
        std::vector<juce::File> files;
        std::vector<juce::String> names;   // unique file names (with extension)
        std::map<juce::String, size_t> indexOf;

        explicit SampleSet(const Instrument& instrument)
        {
            std::map<juce::String, int> used;
            for (auto& z : instrument.zones)
            {
                const auto key = z.sample.getFullPathName();
                if (indexOf.count(key) != 0)
                    continue;
                auto name = safeName(z.sample.getFileNameWithoutExtension());
                auto unique = name;
                for (int n = 2; used.count(unique.toLowerCase()) != 0; ++n)
                    unique = name + " " + juce::String(n);
                used[unique.toLowerCase()] = 1;
                indexOf[key] = files.size();
                files.push_back(z.sample);
                names.push_back(unique + z.sample.getFileExtension());
            }
        }
        const juce::String& nameOf(const Zone& z) const { return names[indexOf.at(z.sample.getFullPathName())]; }
    };

    juce::Result copySamples(const SampleSet& set, const juce::File& folder)
    {
        if (! folder.createDirectory().wasOk())
            return juce::Result::fail("Could not create " + folder.getFullPathName());
        for (size_t i = 0; i < set.files.size(); ++i)
        {
            const auto target = folder.getChildFile(set.names[i]);
            if (target == set.files[i])
                continue;
            if (! set.files[i].existsAsFile())
                return juce::Result::fail("The sample " + set.files[i].getFullPathName() + " is missing.");
            if (! set.files[i].copyFileTo(target))
                return juce::Result::fail("Could not copy " + set.files[i].getFileName());
        }
        return juce::Result::ok();
    }

    juce::int64 lengthOf(const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(f));
        return r != nullptr ? r->lengthInSamples : 0;
    }
}

//==============================================================================
// SFZ

juce::Result writeSfz(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);
    const auto folderName = safeName(destination.getFileNameWithoutExtension()) + " samples";
    auto result = copySamples(set, destination.getSiblingFile(folderName));
    if (result.failed())
        return result;

    juce::String text;
    text << "// " << (instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension())
         << "\n// Written by SampleWorks\n\n"
         << "<control>\ndefault_path=" << folderName << "/\n\n";

    // Zones in the order of their groups
    juce::StringArray groups;
    for (auto& z : instrument.zones)
        groups.addIfNotAlreadyThere(z.group);
    const int rrLength = instrument.roundRobinLength();

    for (auto& g : groups)
    {
        text << "<group>";
        if (g.isNotEmpty())
            text << " group_label=" << g;
        text << "\n";
        for (auto& z : instrument.zones)
        {
            if (z.group != g)
                continue;
            const int transpose = juce::roundToInt(z.tuneCents / 100.0);
            const int tune = z.tuneCents - transpose * 100;
            text << "<region> sample=" << set.nameOf(z)
                 << " lokey=" << z.keyLow << " hikey=" << z.keyHigh
                 << " lovel=" << z.velLow << " hivel=" << z.velHigh
                 << " pitch_keycenter=" << z.root;
            if (transpose != 0) text << " transpose=" << transpose;
            if (tune != 0) text << " tune=" << tune;
            if (std::abs(z.volumeDb) > 0.001) text << " volume=" << juce::String(z.volumeDb, 2);
            if (std::abs(z.pan) > 0.001) text << " pan=" << juce::String(z.pan * 100.0, 1);
            if (z.roundRobin > 0 && rrLength > 1)
                text << " seq_length=" << rrLength << " seq_position=" << z.roundRobin;
            if (z.hasLoop())
                text << " loop_mode=loop_continuous loop_start=" << z.loopStart << " loop_end=" << z.loopEnd
                     << (z.loopType == 1 ? " loop_type=alternate" : "");
            else
                text << " loop_mode=no_loop";
            text << "\n";
        }
        text << "\n";
    }

    if (! destination.replaceWithText(text))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

//==============================================================================
// Bitwig multisample: a zip with multisample.xml and the samples

juce::Result writeBitwig(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);
    const auto name = instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension();

    juce::XmlElement top("multisample");
    top.setAttribute("name", name);
    top.createNewChildElement("generator")->addTextElement("SampleWorks");
    top.createNewChildElement("category");
    top.createNewChildElement("creator");
    top.createNewChildElement("description");
    top.createNewChildElement("keywords");

    juce::StringArray groups;
    for (auto& z : instrument.zones)
        groups.addIfNotAlreadyThere(z.group);
    for (auto& g : groups)
        top.createNewChildElement("group")->setAttribute("name", g.isNotEmpty() ? g : juce::String("Group"));

    std::map<juce::String, juce::int64> lengths;
    for (auto& z : instrument.zones)
    {
        auto& length = lengths[z.sample.getFullPathName()];
        if (length == 0)
            length = lengthOf(z.sample);

        auto* e = top.createNewChildElement("sample");
        e->setAttribute("file", set.nameOf(z));
        e->setAttribute("sample-start", "0.000");
        e->setAttribute("sample-stop", juce::String((double) length, 3));
        e->setAttribute("gain", juce::String(z.volumeDb, 3));
        e->setAttribute("group", groups.indexOf(z.group));
        e->setAttribute("parameter-1", "0.0000");
        e->setAttribute("parameter-2", "0.0000");
        e->setAttribute("parameter-3", "0.0000");
        e->setAttribute("reverse", "false");
        e->setAttribute("zone-logic", z.roundRobin > 0 ? "round-robin" : "always-play");
        auto* key = e->createNewChildElement("key");
        key->setAttribute("root", z.root);
        key->setAttribute("track", "1.0000");
        key->setAttribute("tune", juce::String(z.tuneCents / 100.0, 2));
        key->setAttribute("low", z.keyLow);
        key->setAttribute("high", z.keyHigh);
        auto* vel = e->createNewChildElement("velocity");
        vel->setAttribute("low", z.velLow);
        vel->setAttribute("high", z.velHigh);
        auto* loop = e->createNewChildElement("loop");
        loop->setAttribute("mode", ! z.hasLoop() ? "off" : z.loopType == 1 ? "ping-pong" : "loop");
        loop->setAttribute("start", juce::String((double) juce::jmax(0, z.loopStart), 3));
        loop->setAttribute("stop", juce::String((double) (z.hasLoop() ? z.loopEnd : length), 3));
    }

    const auto temp = juce::File::createTempFile(".xml");
    temp.replaceWithText(top.toString());
    juce::ZipFile::Builder zip;
    zip.addFile(temp, 9, "multisample.xml");
    for (size_t i = 0; i < set.files.size(); ++i)
    {
        if (! set.files[i].existsAsFile())
            return juce::Result::fail("The sample " + set.files[i].getFullPathName() + " is missing.");
        zip.addFile(set.files[i], 0, set.names[i]);   // audio does not compress: store it
    }
    destination.deleteFile();
    bool ok;
    {
        juce::FileOutputStream out(destination);
        ok = out.openedOk() && zip.writeToStream(out, nullptr);
    }
    temp.deleteFile();
    return ok ? juce::Result::ok() : juce::Result::fail("Could not write " + destination.getFullPathName());
}

//==============================================================================

juce::StringArray extensions()
{
    return { "sfz", "multisample" };
}

juce::String description(const juce::String& extension)
{
    if (extension == "sfz") return "SFZ";
    if (extension == "multisample") return "Bitwig multisample (no pan)";
    return extension.toUpperCase();
}

juce::Result write(const Instrument& instrument, const juce::File& destination)
{
    if (destination.hasFileExtension("sfz"))         return writeSfz(instrument, destination);
    if (destination.hasFileExtension("multisample")) return writeBitwig(instrument, destination);
    return juce::Result::fail("SampleWorks cannot save " + destination.getFileExtension() + " instruments.");
}

} // namespace sampleworks::instrument::writers
