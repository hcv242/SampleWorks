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
#include "AbletonTemplates.h"
#include "../Utils/InstrumentReaders.h"

#include <map>

namespace sampleworks::instrument::writers
{

juce::String safeName(const juce::String& name)
{
    auto s = name.removeCharacters("\\/:*?\"<>|").replaceCharacters("\t\r\n", "   ").trim();
    return s.isEmpty() ? juce::String("Instrument") : s.substring(0, 100);
}

namespace detail
{
    SampleSet::SampleSet(const Instrument& instrument)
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

using namespace detail;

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
// Shared helpers for the binary formats

namespace
{
    struct LoadedAudio
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 44100.0;
        int bits = 16;
    };

    bool loadAudio(const juce::File& f, LoadedAudio& out)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(f));
        if (r == nullptr || r->lengthInSamples <= 0 || r->lengthInSamples > (1 << 28))
            return false;
        out.sampleRate = r->sampleRate;
        out.bits = r->bitsPerSample > 16 || r->usesFloatingPointData ? 24 : 16;
        out.audio.setSize(juce::jmin(2, (int) r->numChannels), (int) r->lengthInSamples);
        r->read(&out.audio, 0, (int) r->lengthInSamples, 0, true, true);
        return true;
    }

    juce::MemoryBlock riffChunk(const char* id, const juce::MemoryBlock& data)
    {
        juce::MemoryOutputStream m;
        m.write(id, 4);
        m.writeInt((int) data.getSize());
        m.write(data.getData(), data.getSize());
        if ((data.getSize() & 1) != 0)
            m.writeByte(0);
        return m.getMemoryBlock();
    }

    juce::MemoryBlock riffList(const char* id, const char* type, const std::vector<juce::MemoryBlock>& subs)
    {
        juce::MemoryOutputStream body;
        body.write(type, 4);
        for (auto& s : subs)
            body.write(s.getData(), s.getSize());
        return riffChunk(id, body.getMemoryBlock());
    }

    juce::MemoryBlock text(const juce::String& s)
    {
        juce::MemoryBlock b(s.toRawUTF8(), s.getNumBytesAsUTF8());
        b.append("\0", 1);
        if ((b.getSize() & 1) != 0)
            b.append("\0", 1);
        return b;
    }

    /** ASCII name of at most `length` characters for fixed-size fields. */
    juce::String asciiName(const juce::String& s, int length)
    {
        juce::String r;
        for (auto c : s)
            r += (c >= 32 && c < 127) ? c : (juce::juce_wchar) '_';
        return r.substring(0, length).trimEnd();
    }

    void putName(juce::MemoryOutputStream& m, const juce::String& name, int length)
    {
        const auto n = asciiName(name, length);
        for (int i = 0; i < length; ++i)
            m.writeByte(i < n.length() ? (char) n[i] : 0);
    }

    short toPcm16(float v) { return (short) juce::jlimit(-32768, 32767, juce::roundToInt(v * 32768.0f)); }

    /** The tuning split into whole semitones and cents in -50..50. */
    std::pair<int, int> splitTune(int cents)
    {
        int semis = juce::roundToInt(cents / 100.0);
        int rest = cents - semis * 100;
        if (rest > 50) { ++semis; rest -= 100; }
        if (rest < -50) { --semis; rest += 100; }
        return { semis, rest };
    }

    juce::StringArray groupsOf(const Instrument& instrument)
    {
        juce::StringArray groups;
        for (auto& z : instrument.zones)
            groups.addIfNotAlreadyThere(z.group);
        return groups;
    }

    juce::String nameFor(const Instrument& instrument, const juce::File& destination)
    {
        return instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension();
    }
}

//==============================================================================
// SoundFont 2: the samples (16-bit) and one instrument per group, layered by one preset

juce::Result writeSf2(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);

    // Sample data and headers: a stereo file becomes a linked left/right pair
    struct Header { juce::String name; juce::uint32 start, end, loopStart, loopEnd, rate; int root, link, type; };
    std::vector<Header> headers;
    std::vector<std::vector<int>> headersOfFile(set.files.size());
    std::vector<int> loopStartOfFile(set.files.size(), 0), loopEndOfFile(set.files.size(), 0);
    juce::MemoryOutputStream smpl;
    juce::uint32 position = 0;
    for (size_t f = 0; f < set.files.size(); ++f)
    {
        LoadedAudio a;
        if (! loadAudio(set.files[f], a))
            return juce::Result::fail("The sample " + set.files[f].getFullPathName() + " cannot be read.");
        // The first zone using the sample gives the sample's root and loop
        const Zone* first = nullptr;
        for (auto& z : instrument.zones)
            if (z.sample == set.files[f]) { first = &z; break; }
        const int length = a.audio.getNumSamples();
        loopStartOfFile[f] = first->hasLoop() ? first->loopStart : 0;
        loopEndOfFile[f] = first->hasLoop() ? first->loopEnd : length - 1;
        const auto base = set.names[f].upToLastOccurrenceOf(".", false, false);
        const int channels = a.audio.getNumChannels();
        for (int ch = 0; ch < channels; ++ch)
        {
            Header h;
            h.name = channels == 2 ? asciiName(base, 18) + (ch == 0 ? "L" : "R") : asciiName(base, 20);
            h.start = position;
            h.end = position + (juce::uint32) length;
            h.loopStart = position + (juce::uint32) loopStartOfFile[f];
            h.loopEnd = position + (juce::uint32) loopEndOfFile[f] + 1;   // SF2: the first sample after the loop
            h.rate = (juce::uint32) juce::roundToInt(a.sampleRate);
            h.root = first->root;
            h.type = channels == 2 ? (ch == 0 ? 4 : 2) : 1;
            h.link = channels == 2 ? (int) headers.size() + (ch == 0 ? 1 : -1) : 0;
            headersOfFile[f].push_back((int) headers.size());
            headers.push_back(h);
            for (int i = 0; i < length; ++i)
                smpl.writeShort(toPcm16(a.audio.getSample(ch, i)));
            for (int i = 0; i < 46; ++i)   // each sample is followed by 46 zero samples
                smpl.writeShort(0);
            position += (juce::uint32) length + 46;
        }
    }

    // Instruments (one per group) with their zones
    const auto groups = groupsOf(instrument);
    juce::MemoryOutputStream inst, ibag, igen, imod;
    int bagIndex = 0, genIndex = 0;
    auto gen = [&](int oper, int amount) { igen.writeShort((short) oper); igen.writeShort((short) amount); ++genIndex; };
    for (int g = 0; g < groups.size(); ++g)
    {
        putName(inst, groups[g].isNotEmpty() ? groups[g] : nameFor(instrument, destination), 20);
        inst.writeShort((short) bagIndex);
        for (auto& z : instrument.zones)
        {
            if (z.group != groups[g])
                continue;
            const auto f = set.indexOf.at(z.sample.getFullPathName());
            const auto& ids = headersOfFile[f];
            for (size_t c = 0; c < ids.size(); ++c)
            {
                ibag.writeShort((short) genIndex);
                ibag.writeShort(0);
                ++bagIndex;
                gen(43, z.keyLow | z.keyHigh << 8);
                gen(44, z.velLow | z.velHigh << 8);
                const auto [semis, cents] = splitTune(z.tuneCents);
                if (semis != 0) gen(51, semis);
                if (cents != 0) gen(52, cents);
                if (z.volumeDb < -0.05) gen(48, juce::jmin(1440, juce::roundToInt(-z.volumeDb * 10.0)));
                const int pan = ids.size() == 2 ? (c == 0 ? -500 : 500) : juce::roundToInt(z.pan * 500.0);
                if (pan != 0) gen(17, pan);
                if (z.hasLoop())
                {
                    // A zone whose loop differs from its sample's moves the loop points
                    const int ds = z.loopStart - loopStartOfFile[f], de = z.loopEnd - loopEndOfFile[f];
                    if (ds != 0) { gen(45, ds / 32768); gen(2, ds % 32768); }
                    if (de != 0) { gen(50, de / 32768); gen(3, de % 32768); }
                }
                gen(54, z.hasLoop() ? 1 : 0);
                gen(58, z.root);
                gen(53, ids[c]);
            }
        }
    }
    putName(inst, "EOI", 20); inst.writeShort((short) bagIndex);
    ibag.writeShort((short) genIndex); ibag.writeShort(0);
    for (int i = 0; i < 10; ++i) imod.writeByte(0);
    igen.writeInt(0);

    // One preset which layers all instruments
    juce::MemoryOutputStream phdr, pbag, pgen, pmod;
    putName(phdr, nameFor(instrument, destination), 20);
    phdr.writeShort(0); phdr.writeShort(0); phdr.writeShort(0); phdr.writeInt(0); phdr.writeInt(0); phdr.writeInt(0);
    for (int g = 0; g < groups.size(); ++g)
    {
        pbag.writeShort((short) g); pbag.writeShort(0);
        pgen.writeShort(41); pgen.writeShort((short) g);
    }
    putName(phdr, "EOP", 20);
    phdr.writeShort(0); phdr.writeShort(0); phdr.writeShort((short) groups.size()); phdr.writeInt(0); phdr.writeInt(0); phdr.writeInt(0);
    pbag.writeShort((short) groups.size()); pbag.writeShort(0);
    pgen.writeInt(0);
    for (int i = 0; i < 10; ++i) pmod.writeByte(0);

    juce::MemoryOutputStream shdr;
    for (auto& h : headers)
    {
        putName(shdr, h.name, 20);
        shdr.writeInt((int) h.start); shdr.writeInt((int) h.end); shdr.writeInt((int) h.loopStart); shdr.writeInt((int) h.loopEnd);
        shdr.writeInt((int) h.rate); shdr.writeByte((char) juce::jlimit(0, 127, h.root)); shdr.writeByte(0);
        shdr.writeShort((short) h.link); shdr.writeShort((short) h.type);
    }
    putName(shdr, "EOS", 20);
    for (int i = 0; i < 26; ++i) shdr.writeByte(0);

    juce::MemoryOutputStream ifil;
    ifil.writeShort(2); ifil.writeShort(1);
    const auto file = riffList("RIFF", "sfbk", {
        riffList("LIST", "INFO", { riffChunk("ifil", ifil.getMemoryBlock()), riffChunk("isng", text("EMU8000")),
                                   riffChunk("INAM", text(asciiName(nameFor(instrument, destination), 255))),
                                   riffChunk("ISFT", text("SampleWorks")) }),
        riffList("LIST", "sdta", { riffChunk("smpl", smpl.getMemoryBlock()) }),
        riffList("LIST", "pdta", { riffChunk("phdr", phdr.getMemoryBlock()), riffChunk("pbag", pbag.getMemoryBlock()),
                                   riffChunk("pmod", pmod.getMemoryBlock()), riffChunk("pgen", pgen.getMemoryBlock()),
                                   riffChunk("inst", inst.getMemoryBlock()), riffChunk("ibag", ibag.getMemoryBlock()),
                                   riffChunk("imod", imod.getMemoryBlock()), riffChunk("igen", igen.getMemoryBlock()),
                                   riffChunk("shdr", shdr.getMemoryBlock()) }) });
    return destination.replaceWithData(file.getData(), file.getSize())
               ? juce::Result::ok() : juce::Result::fail("Could not write " + destination.getFullPathName());
}

//==============================================================================
// DLS level 1: the samples in the wave pool, one instrument per group

juce::Result writeDls(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);
    std::vector<juce::MemoryBlock> waves;
    std::vector<juce::uint32> poolOffsets;
    juce::uint32 poolPosition = 0;
    for (size_t f = 0; f < set.files.size(); ++f)
    {
        LoadedAudio a;
        if (! loadAudio(set.files[f], a))
            return juce::Result::fail("The sample " + set.files[f].getFullPathName() + " cannot be read.");
        const Zone* first = nullptr;
        for (auto& z : instrument.zones)
            if (z.sample == set.files[f]) { first = &z; break; }
        const int channels = a.audio.getNumChannels(), length = a.audio.getNumSamples();

        juce::MemoryOutputStream fmt, wsmp, data;
        fmt.writeShort(1); fmt.writeShort((short) channels); fmt.writeInt(juce::roundToInt(a.sampleRate));
        fmt.writeInt(juce::roundToInt(a.sampleRate) * channels * 2); fmt.writeShort((short) (channels * 2)); fmt.writeShort(16);
        wsmp.writeInt(20); wsmp.writeShort((short) first->root); wsmp.writeShort(0); wsmp.writeInt(0); wsmp.writeInt(0);
        wsmp.writeInt(first->hasLoop() ? 1 : 0);
        if (first->hasLoop())
        {
            wsmp.writeInt(16); wsmp.writeInt(0); wsmp.writeInt(first->loopStart); wsmp.writeInt(first->loopEnd - first->loopStart + 1);
        }
        for (int i = 0; i < length; ++i)
            for (int ch = 0; ch < channels; ++ch)
                data.writeShort(toPcm16(a.audio.getSample(ch, i)));
        auto wave = riffList("LIST", "wave", { riffChunk("fmt ", fmt.getMemoryBlock()), riffChunk("wsmp", wsmp.getMemoryBlock()),
                                               riffChunk("data", data.getMemoryBlock()),
                                               riffList("LIST", "INFO", { riffChunk("INAM", text(set.names[f].upToLastOccurrenceOf(".", false, false))) }) });
        poolOffsets.push_back(poolPosition);
        poolPosition += (juce::uint32) wave.getSize();
        waves.push_back(std::move(wave));
    }

    const auto groups = groupsOf(instrument);
    std::vector<juce::MemoryBlock> instruments;
    for (int g = 0; g < groups.size(); ++g)
    {
        std::vector<juce::MemoryBlock> regions;
        for (auto& z : instrument.zones)
        {
            if (z.group != groups[g])
                continue;
            juce::MemoryOutputStream rgnh, wsmp, wlnk;
            rgnh.writeShort((short) z.keyLow); rgnh.writeShort((short) z.keyHigh);
            rgnh.writeShort((short) z.velLow); rgnh.writeShort((short) z.velHigh);
            rgnh.writeShort(0); rgnh.writeShort(0);
            wsmp.writeInt(20); wsmp.writeShort((short) z.root); wsmp.writeShort((short) juce::jlimit(-32768, 32767, z.tuneCents));
            wsmp.writeInt(juce::roundToInt(z.volumeDb * 655360.0)); wsmp.writeInt(0);
            wsmp.writeInt(z.hasLoop() ? 1 : 0);
            if (z.hasLoop())
            {
                wsmp.writeInt(16); wsmp.writeInt(0); wsmp.writeInt(z.loopStart); wsmp.writeInt(z.loopEnd - z.loopStart + 1);
            }
            wlnk.writeShort(0); wlnk.writeShort(0); wlnk.writeInt(1);
            wlnk.writeInt((int) set.indexOf.at(z.sample.getFullPathName()));
            regions.push_back(riffList("LIST", "rgn ", { riffChunk("rgnh", rgnh.getMemoryBlock()),
                                                         riffChunk("wsmp", wsmp.getMemoryBlock()),
                                                         riffChunk("wlnk", wlnk.getMemoryBlock()) }));
        }
        juce::MemoryOutputStream insh;
        insh.writeInt((int) regions.size()); insh.writeInt(0); insh.writeInt(g);
        const auto name = groups[g].isNotEmpty() ? groups[g] : nameFor(instrument, destination);
        instruments.push_back(riffList("LIST", "ins ", { riffChunk("insh", insh.getMemoryBlock()),
                                                         riffList("LIST", "lrgn", regions),
                                                         riffList("LIST", "INFO", { riffChunk("INAM", text(name)) }) }));
    }

    juce::MemoryOutputStream colh, ptbl;
    colh.writeInt((int) instruments.size());
    ptbl.writeInt(8); ptbl.writeInt((int) poolOffsets.size());
    for (auto o : poolOffsets)
        ptbl.writeInt((int) o);
    const auto file = riffList("RIFF", "DLS ", { riffChunk("colh", colh.getMemoryBlock()), riffList("LIST", "lins", instruments),
                                                riffChunk("ptbl", ptbl.getMemoryBlock()), riffList("LIST", "wvpl", waves),
                                                riffList("LIST", "INFO", { riffChunk("INAM", text(nameFor(instrument, destination))) }) });
    return destination.replaceWithData(file.getData(), file.getSize())
               ? juce::Result::ok() : juce::Result::fail("Could not write " + destination.getFullPathName());
}

//==============================================================================
// Akai S5000/S6000 program: key-groups of up to 4 velocity zones; the samples are
// WAV files next to the program, named like the zones (root and loop in smpl).
// Chunk layouts and defaults after ConvertWithMoss's AkpFile (generation 3).

juce::Result writeAkp(const Instrument& instrument, const juce::File& destination)
{
    const auto folder = destination.getParentDirectory();

    // One WAV per sample + root + loop (Akai keeps root and loop in the sample)
    std::map<juce::String, juce::String> written;   // key -> Akai sample name
    std::map<juce::String, int> usedNames;
    auto sampleName = [&](const Zone& z) -> juce::String
    {
        const auto key = z.sample.getFullPathName() + "|" + juce::String(z.root) + "|" + juce::String(z.loopStart)
                       + "|" + juce::String(z.loopEnd) + "|" + juce::String(z.loopType);
        auto it = written.find(key);
        if (it != written.end())
            return it->second;
        auto base = asciiName(z.sample.getFileNameWithoutExtension(), 20).trim();
        if (base.isEmpty()) base = "SAMPLE";
        auto name = base;
        for (int n = 2; usedNames.count(name.toUpperCase()) != 0; ++n)
            name = base.substring(0, 20 - juce::String(n).length() - 1).trimEnd() + " " + juce::String(n);
        usedNames[name.toUpperCase()] = 1;

        LoadedAudio a;
        if (! loadAudio(z.sample, a))
            return {};
        sampleworks::instruments::ExtractedSample s;
        s.audio = std::move(a.audio);
        s.sampleRate = a.sampleRate;
        s.bitsPerSample = a.bits;
        s.rootNote = z.root;
        s.loopStart = z.hasLoop() ? z.loopStart : -1;
        s.loopEnd = z.hasLoop() ? z.loopEnd : -1;
        s.loopType = z.loopType;
        if (sampleworks::instruments::writeSampleAsWav(s, folder.getChildFile(name + ".wav")).failed())
            return {};
        written[key] = name;
        return name;
    };

    // Key-groups: zones of the same key range, at most 4 per key-group
    std::vector<std::pair<std::pair<int, int>, std::vector<const Zone*>>> keygroups;
    for (auto& z : instrument.zones)
    {
        auto it = std::find_if(keygroups.begin(), keygroups.end(), [&](auto& k)
        {
            return k.first == std::make_pair(z.keyLow, z.keyHigh) && k.second.size() < 4;
        });
        if (it == keygroups.end())
            keygroups.push_back({ { z.keyLow, z.keyHigh }, { &z } });
        else
            it->second.push_back(&z);
    }

    auto chunk = [](juce::MemoryOutputStream& out, const char* id, const std::vector<juce::uint8>& data)
    {
        out.write(id, 4);
        out.writeInt((int) data.size());
        out.write(data.data(), data.size());
    };

    juce::MemoryOutputStream body;
    body.write("APRG", 4);
    { std::vector<juce::uint8> d(6, 0); d[0] = 2; d[2] = (juce::uint8) keygroups.size(); d[4] = 2; chunk(body, "prg ", d); }
    { std::vector<juce::uint8> d(8, 0); d[0] = 1; d[1] = 85; d[7] = 25; chunk(body, "out ", d); }
    { std::vector<juce::uint8> d(24, 0); d[0] = 2; d[0x0F] = 2; d[0x10] = 2; d[0x14] = 1; chunk(body, "tune", d); }
    { std::vector<juce::uint8> d(14, 0); d[0] = 2; d[1] = 1; d[2] = 43; d[6] = 1; d[7] = 15; chunk(body, "lfo ", d); }
    { std::vector<juce::uint8> d(14, 0); d[0] = 2; d[1] = 0; d[5] = 1; d[0x0D] = 5; chunk(body, "lfo ", d); }
    {
        // Modulation slots: offset of the source, destination, default source
        static const int slots[][3] = { { 0x05, 2, 6 }, { 0x07, 2, 3 }, { 0x09, 1, 8 }, { 0x0B, 1, 6 }, { 0x0D, 1, 1 },
                                        { 0x0F, 4, 6 }, { 0x11, 5, 6 }, { 0x13, 3, 6 }, { 0x15, 7, 0 }, { 0x17, 8, 0 },
                                        { 0x19, 6, 0 }, { 0x1B, 0, 7 }, { 0x1D, 0, 11 }, { 0x1F, 2, 5 }, { 0x21, 9, 5 },
                                        { 0x23, 9, 8 }, { 0x25, 9, 10 } };
        std::vector<juce::uint8> d(38, 0);
        d[0] = 1;
        d[2] = 17;
        for (auto& s : slots) { d[(size_t) s[0] - 1] = (juce::uint8) s[1]; d[(size_t) s[0]] = (juce::uint8) s[2]; }
        chunk(body, "mods", d);
    }

    for (auto& [range, zones] : keygroups)
    {
        juce::MemoryOutputStream kg;
        { std::vector<juce::uint8> d(16, 0); d[0] = 2; d[1] = 3; d[2] = 1; d[3] = 4; d[4] = (juce::uint8) range.first; d[5] = (juce::uint8) range.second; chunk(kg, "kloc", d); }
        for (int e = 0; e < 2; ++e)
        {
            std::vector<juce::uint8> d(18, 0); d[0] = 1; d[3] = 50; d[4] = 15; d[7] = 100;
            chunk(kg, "env ", d);
        }
        { std::vector<juce::uint8> d(18, 0); d[0] = 1; d[2] = 50; d[3] = 50; d[4] = 15; d[5] = 100; d[6] = 100; d[7] = 100; chunk(kg, "env ", d); }
        { std::vector<juce::uint8> d(10, 0); d[0] = 2; d[2] = 100; d[9] = 5; chunk(kg, "filt", d); }
        for (int i = 0; i < 4; ++i)
        {
            std::vector<juce::uint8> d(48, 0);
            d[0] = 3;
            d[0x23] = 127;
            d[0x28] = 6;      // as sample
            d[0x2B] = 1;      // keyboard track
            if (i < (int) zones.size())
            {
                const auto& z = *zones[(size_t) i];
                const auto name = sampleName(z);
                if (name.isEmpty())
                    return juce::Result::fail("The sample " + z.sample.getFullPathName() + " cannot be written.");
                d[1] = (juce::uint8) name.length();
                for (int c = 0; c < name.length(); ++c)
                    d[(size_t) (2 + c)] = (juce::uint8) name[c];
                d[0x22] = (juce::uint8) z.velLow;
                d[0x23] = (juce::uint8) z.velHigh;
                const auto [semis, cents] = splitTune(z.tuneCents);
                d[0x24] = (juce::uint8) (juce::int8) cents;
                d[0x25] = (juce::uint8) (juce::int8) juce::jlimit(-36, 36, semis);
                d[0x27] = (juce::uint8) (juce::int8) juce::jlimit(-50, 50, juce::roundToInt(z.pan * 50.0));
                d[0x28] = z.hasLoop() ? 2 : 0;   // loop in release / no looping
                d[0x2A] = (juce::uint8) (juce::int8) juce::jlimit(-100, 100, juce::roundToInt(z.volumeDb / 6.0 * 100.0));
            }
            chunk(kg, "zone", d);
        }
        body.write("kgrp", 4);
        body.writeInt((int) kg.getDataSize());
        body.write(kg.getData(), kg.getDataSize());
    }

    juce::MemoryOutputStream file;
    file.write("RIFF", 4);
    file.writeInt((int) body.getDataSize());
    file.write(body.getData(), body.getDataSize());
    return destination.replaceWithData(file.getData(), file.getDataSize())
               ? juce::Result::ok() : juce::Result::fail("Could not write " + destination.getFullPathName());
}

//==============================================================================
// Ableton Sampler preset (.adv): ConvertWithMoss's Live 11 template, GZIP compressed

juce::Result writeAbleton(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);
    const auto folderName = safeName(destination.getFileNameWithoutExtension()) + " samples";
    const auto folder = destination.getSiblingFile(folderName);
    auto result = copySamples(set, folder);
    if (result.failed())
        return result;

    auto number = [](double v) { return v == 0.0 ? juce::String("0") : juce::String(v, 8); };
    auto xmlEscape = [](const juce::String& s)
    {
        return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("\"", "&quot;");
    };

    // The samples are next to the preset, not in Live's library: point the
    // reference there (relative to the document) and give the absolute path
    auto partTemplate = ableton::partTemplate()
        .replace("../../../Samples/Imported/%SAMPLE_FOLDER%/%SAMPLE_FILE%", "%SAMPLE_FOLDER%/%SAMPLE_FILE%")
        .replace("/Volumes/data/Samples/Imported/%SAMPLE_FOLDER%/%SAMPLE_FILE%", "%SAMPLE_PATH%");

    juce::String parts;
    int id = 0;
    for (auto& z : instrument.zones)
    {
        const auto& fileName = set.nameOf(z);
        const auto sampleFile = folder.getChildFile(fileName);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(sampleFile));
        const juce::int64 length = r != nullptr ? r->lengthInSamples : 0;
        const int rate = r != nullptr ? juce::roundToInt(r->sampleRate) : 44100;
        const auto [semis, cents] = splitTune(z.tuneCents);

        auto p = partTemplate;
        p = p.replace("%SAMPLE_ID%", juce::String(id++))
             .replace("%SAMPLE_FOLDER%", xmlEscape(folderName))
             .replace("%SAMPLE_FILE%", xmlEscape(fileName))
             .replace("%SAMPLE_PATH%", xmlEscape(sampleFile.getFullPathName()))
             .replace("%SAMPLE_START%", "0")
             .replace("%SAMPLE_END%", juce::String(length))
             .replace("%SAMPLE_FILE_SIZE%", juce::String(sampleFile.getSize()))
             .replace("%SAMPLE_FILE_TIMESTAMP%", juce::String(sampleFile.getLastModificationTime().toMilliseconds() / 1000))
             .replace("%SAMPLE_RATE%", juce::String(rate))
             .replace("%SAMPLE_DURATION%", juce::String(length))
             .replace("%KEY_RANGE_LOW%", juce::String(z.keyLow))
             .replace("%KEY_RANGE_HIGH%", juce::String(z.keyHigh))
             .replace("%VEL_RANGE_LOW%", juce::String(z.velLow))
             .replace("%VEL_RANGE_HIGH%", juce::String(z.velHigh))
             .replace("%KEY_RANGE_LOW_CROSSFADE%", juce::String(z.keyLow))
             .replace("%KEY_RANGE_HIGH_CROSSFADE%", juce::String(z.keyHigh))
             .replace("%VEL_RANGE_LOW_CROSSFADE%", juce::String(z.velLow))
             .replace("%VEL_RANGE_HIGH_CROSSFADE%", juce::String(z.velHigh))
             .replace("%SELECTOR_LOW%", "0")
             .replace("%SELECTOR_HIGH%", "127")
             .replace("%ROOT_KEY%", juce::String(juce::jlimit(0, 127, z.root - semis)))
             .replace("%DETUNE%", juce::String(cents))
             .replace("%TUNE_SCALE%", "100")
             .replace("%PANORAMA%", number(z.pan))
             .replace("%VOLUME%", number(std::pow(2.0, z.volumeDb / 6.0)))
             .replace("%LOOP_MODE%", ! z.hasLoop() ? "0" : z.loopType == 1 ? "2" : "1")
             .replace("%SAMPLE_RELEASE_LOOP%", "3")
             .replace("%LOOP_START%", juce::String(z.hasLoop() ? z.loopStart : 0))
             .replace("%LOOP_END%", juce::String(z.hasLoop() ? z.loopEnd : 0))
             .replace("%LOOP_CROSSFADE%", "0")
             .replace("%LOOP_DETUNE%", "0");
        parts << p;
    }

    auto t = ableton::presetTemplate();
    const std::pair<const char*, juce::String> values[] = {
        { "%AMP_EG_ATTACK_TIME%", "0.1" }, { "%AMP_EG_DECAY_TIME%", "600" }, { "%AMP_EG_RELEASE_TIME%", "50" },
        { "%AMP_EG_START_LEVEL%", "0" }, { "%AMP_EG_HOLD_LEVEL%", "1" }, { "%AMP_EG_SUSTAIN_LEVEL%", "1" },
        { "%AMP_EG_END_LEVEL%", "0" }, { "%AMP_EG_ATTACK_SLOPE%", "0" }, { "%AMP_EG_DECAY_SLOPE%", "0" },
        { "%AMP_EG_RELEASE_SLOPE%", "0" },
        { "%PITCH_EG_ENABLED%", "false" }, { "%PITCH_EG_AMOUNT%", "0" }, { "%PITCH_EG_ATTACK_TIME%", "0" },
        { "%PITCH_EG_DECAY_TIME%", "0" }, { "%PITCH_EG_RELEASE_TIME%", "0" }, { "%PITCH_EG_START_LEVEL%", "0" },
        { "%PITCH_EG_HOLD_LEVEL%", "1" }, { "%PITCH_EG_SUSTAIN_LEVEL%", "1" }, { "%PITCH_EG_END_LEVEL%", "0" },
        { "%PITCH_EG_ATTACK_SLOPE%", "0" }, { "%PITCH_EG_DECAY_SLOPE%", "0" }, { "%PITCH_EG_RELEASE_SLOPE%", "0" },
        { "%VOLUME_VELOCITY_MOD%", "1" },
        { "%PRESET_NAME%", xmlEscape(nameFor(instrument, destination).replaceCharacter('.', '_')) },
        { "%FILE_NAME%", xmlEscape(destination.getFileNameWithoutExtension()) },
        { "%PITCHBEND_RANGE%", "2" }, { "%SAMPLE_SELECTOR%", "0" },
        { "%FILTER_ENABLED%", "false" }, { "%FILTER_TYPE%", "0" }, { "%FILTER_SLOPE%", "true" },
        { "%FILTER_FREQ%", number(20000.0) }, { "%FILTER_RES%", "0" }, { "%FILTER_EG_ENABLED%", "false" },
        { "%FILTER_EG_AMOUNT%", "0" }, { "%FILTER_EG_ATTACK_TIME%", "0" }, { "%FILTER_EG_DECAY_TIME%", "0" },
        { "%FILTER_EG_RELEASE_TIME%", "0" }, { "%FILTER_EG_START_LEVEL%", "0" }, { "%FILTER_EG_HOLD_LEVEL%", "1" },
        { "%FILTER_EG_SUSTAIN_LEVEL%", "1" }, { "%FILTER_EG_END_LEVEL%", "0" }, { "%FILTER_EG_ATTACK_SLOPE%", "0" },
        { "%FILTER_EG_DECAY_SLOPE%", "0" }, { "%FILTER_EG_RELEASE_SLOPE%", "0" }, { "%FILTER_VELOCITY_MOD%", "0" },
        { "%FILTER_KEY_MOD%", "0" },
        { "%LFO1_ENABLED%", "false" }, { "%LFO1_SLOT%", "\t\t\t\t<Value />" }, { "%LFO1_VOLUME%", "0" },
        { "%LFO1_PITCH%", "0" }, { "%LFO1_FILTER%", "0" },
        { "%LFO2_ENABLED%", "false" }, { "%LFO2_SLOT%", "\t\t\t\t<Value />" },
        { "%LFO3_ENABLED%", "false" }, { "%LFO3_SLOT%", "\t\t\t\t<Value />" },
        { "%MOD_WHEEL_DESTINATION_1%", "12" }, { "%MOD_WHEEL_AMOUNT_1%", "33.3333321" },
        { "%MOD_WHEEL_DESTINATION_2%", "0" }, { "%MOD_WHEEL_AMOUNT_2%", "0" },
    };
    for (auto& [key, value] : values)
        t = t.replace(key, value);
    t = t.replace("%MULTI_SAMPLE_PARTS%", parts);

    juce::MemoryOutputStream gz;
    {
        juce::GZIPCompressorOutputStream z(gz, 9, juce::GZIPCompressorOutputStream::windowBitsGZIP);
        z.write(t.toRawUTF8(), t.getNumBytesAsUTF8());
    }
    return destination.replaceWithData(gz.getData(), gz.getDataSize())
               ? juce::Result::ok() : juce::Result::fail("Could not write " + destination.getFullPathName());
}

//==============================================================================

juce::StringArray extensions()
{
    // Format identifiers: the extension, except for formats sharing one
    return { "sfz", "sf2", "dls", "akp", "adv", "multisample", "dspreset", "talsmpl", "zbp", "deluge", "blackbox",
             "xrni", "dwp", "dwb", "zmap", "sxt", "pti", "svz", "sp404", "mpj" };
}

juce::String fileExtension(const juce::String& format)
{
    if (format == "deluge" || format == "blackbox")
        return "xml";
    if (format == "sp404")
        return "bin";
    return format;
}

juce::String description(const juce::String& format)
{
    if (format == "sfz") return "SFZ";
    if (format == "sf2") return "SoundFont 2 (no round robin)";
    if (format == "dls") return "DLS (no pan, no round robin)";
    if (format == "akp") return "Akai S5000/S6000 program (no round robin)";
    if (format == "adv") return "Ableton Sampler (no round robin)";
    if (format == "multisample") return "Bitwig multisample (no pan)";
    if (format == "dspreset") return "DecentSampler";
    if (format == "talsmpl") return "TAL-Sampler (4 groups, no round robin)";
    if (format == "zbp") return "Bliss";
    if (format == "deluge") return "Synthstrom Deluge synth (one layer, no round robin)";
    if (format == "blackbox") return "1010music blackbox (no overlapping zones)";
    if (format == "xrni") return "Renoise instrument";
    if (format == "dwp") return "FL Studio DirectWave program (no round robin)";
    if (format == "dwb") return "FL Studio DirectWave bank (no round robin)";
    if (format == "zmap") return "Omnisphere soundsource (with a patch)";
    if (format == "sxt") return "Reason NN-XT";
    if (format == "pti") return "Polyend Tracker (one sample)";
    if (format == "svz") return "Roland ZEN-Core (no tuning or pan per zone, up to 4 velocity layers)";
    if (format == "sp404") return "Roland SP-404MK2 project (a pad per zone)";
    if (format == "mpj") return "Roland MC-707/MC-101 project (one sample per key)";
    return format.toUpperCase();
}

juce::Result write(const Instrument& instrument, const juce::File& destination, const juce::String& formatIn)
{
    auto format = formatIn.isNotEmpty() ? formatIn : destination.getFileExtension().substring(1).toLowerCase();
    if (format == "xml")
        format = "deluge";
    if (format == "bin")
        format = "sp404";
    if (format == "sfz")         return writeSfz(instrument, destination);
    if (format == "multisample") return writeBitwig(instrument, destination);
    if (format == "sf2")         return writeSf2(instrument, destination);
    if (format == "dls")         return writeDls(instrument, destination);
    if (format == "akp")         return writeAkp(instrument, destination);
    if (format == "adv")         return writeAbleton(instrument, destination);
    if (format == "dspreset")    return writeDecentSampler(instrument, destination);
    if (format == "talsmpl")     return writeTalSampler(instrument, destination);
    if (format == "zbp")         return writeBliss(instrument, destination);
    if (format == "deluge")      return writeDeluge(instrument, destination);
    if (format == "blackbox")    return writeBlackbox(instrument, destination);
    if (format == "xrni")        return writeRenoise(instrument, destination);
    if (format == "dwp")         return writeDirectWave(instrument, destination);
    if (format == "dwb")         return writeDirectWaveBank(instrument, destination);
    if (format == "zmap")        return writeOmnisphere(instrument, destination);
    if (format == "sxt")         return writeNnxt(instrument, destination);
    if (format == "pti")         return writePolyend(instrument, destination);
    if (format == "svz")         return writeZenCore(instrument, destination);
    if (format == "sp404")       return writeSp404(instrument, destination);
    if (format == "mpj")         return writeMc707(instrument, destination);
    return juce::Result::fail("SampleWorks cannot save " + destination.getFileExtension() + " instruments.");
}

} // namespace sampleworks::instrument::writers
