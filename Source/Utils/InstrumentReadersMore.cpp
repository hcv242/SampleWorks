/*
  ==============================================================================

    InstrumentReadersMore.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Readers of DecentSampler, TAL-Sampler, 1010music blackbox, Synthstrom
    Deluge and Bliss instruments: C++ ports of the mapping parts of the
    corresponding detectors of ConvertWithMoss by Jürgen Moßgraber
    (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0), conveyed here
    under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#include "InstrumentReadersMore.h"
#include <map>

namespace sampleworks::instruments
{

//==============================================================================
// Shared

int parseNoteC3(const juce::String& textIn)
{
    const auto text = textIn.trim().toLowerCase();
    if (text.isEmpty())
        return -1;
    if (text.containsOnly("0123456789"))
    {
        const int n = text.getIntValue();
        return n >= 0 && n <= 127 ? n : -1;
    }
    static const int semis[] = { 9, 11, 0, 2, 4, 5, 7 };   // a b c d e f g
    const auto letter = text[0];
    if (letter < 'a' || letter > 'g')
        return -1;
    int note = semis[letter - 'a'];
    int i = 1;
    if (text[i] == '#') { ++note; ++i; }
    else if (text[i] == 'b') { --note; ++i; }
    const auto octave = text.substring(i);
    if (octave.isEmpty() || ! octave.containsOnly("0123456789-"))
        return -1;
    note += (octave.getIntValue() + 2) * 12;   // c3 = 60
    return note >= 0 && note <= 127 ? note : -1;
}

namespace more
{

juce::File findSampleFile(const juce::File& folder, const juce::String& pathIn, int levelsUp)
{
    const auto path = pathIn.replaceCharacter('\\', '/').trim();
    if (path.isEmpty())
        return {};
    const auto direct = juce::File::isAbsolutePath(path) ? juce::File(path) : folder.getChildFile(path);
    if (direct.existsAsFile())
        return direct;

    // The sample by its name, from `levelsUp` folders up (libraries are often moved)
    const auto name = path.fromLastOccurrenceOf("/", false, false);
    auto top = folder;
    for (int i = 0; i < levelsUp && top.getParentDirectory() != top; ++i)
        top = top.getParentDirectory();
    for (const auto& entry : juce::RangedDirectoryIterator(top, true, "*", juce::File::findFiles))
        if (entry.getFile().getFileName().equalsIgnoreCase(name))
            return entry.getFile();
    return direct;
}

juce::Result emitRegions(std::vector<Region>& regions, const SampleSink& sink, const ProgressCallback& progress,
                         const juce::String& formatName)
{
    if (regions.empty())
        return juce::Result::fail("The " + formatName + " file has no zones with samples.");

    // Regions by the part of the sample they play
    std::vector<std::vector<Region*>> parts;
    std::map<juce::String, size_t> index;
    for (auto& r : regions)
    {
        const auto source = r.data != nullptr ? r.dataKey : r.file.getFullPathName();
        const auto key = source + "|" + juce::String(r.start) + "|" + juce::String(r.end);
        auto [it, isNew] = index.insert({ key, parts.size() });
        if (isNew)
            parts.push_back({});
        parts[it->second].push_back(&r);
    }

    int extracted = 0;
    juce::StringArray missing;
    juce::String cachedKey;
    ExtractedSample cached;
    bool cachedOk = false;
    for (size_t p = 0; p < parts.size(); ++p)
    {
        if (progress)
            progress((double) (p + 1) / (double) parts.size());
        auto& first = *parts[p].front();
        const auto source = first.data != nullptr ? first.dataKey : first.file.getFullPathName();
        if (source != cachedKey)
        {
            cached = {};
            cachedOk = first.data != nullptr ? loadAudioData(*first.data, cached) : loadAudioFile(first.file, cached);
            cachedKey = source;
        }
        if (! cachedOk)
        {
            missing.addIfNotAlreadyThere(first.name.isNotEmpty() ? first.name : first.file.getFileName());
            continue;
        }

        ExtractedSample s;
        s.name = first.name.isNotEmpty() ? first.name : first.file.getFileNameWithoutExtension();
        s.sampleRate = cached.sampleRate;
        s.bitsPerSample = cached.bitsPerSample;
        s.rootNote = cached.rootNote;
        const auto total = (juce::int64) cached.audio.getNumSamples();
        const auto from = juce::jlimit((juce::int64) 0, juce::jmax((juce::int64) 0, total - 1), first.start);
        const auto to = first.end > from ? juce::jmin(total, first.end) : total;   // exclusive
        if (from > 0 || to < total)
        {
            s.audio.setSize(cached.audio.getNumChannels(), (int) (to - from));
            for (int ch = 0; ch < cached.audio.getNumChannels(); ++ch)
                s.audio.copyFrom(ch, 0, cached.audio, ch, (int) from, (int) (to - from));
            if (parts.size() > 1 && first.name.isEmpty())
                s.name << " part " << juce::String((int) p + 1);
        }
        else
            s.audio = cached.audio;

        // The loop: the region's own, else the file's (unless switched off)
        if (first.loopStart >= 0 && first.loopEnd > first.loopStart)
        {
            s.loopStart = (int) (first.loopStart - from);
            s.loopEnd = (int) (first.loopEnd - from);
            s.loopType = first.loopType;
        }
        else if (first.loopFromFile && cached.loopStart >= 0)
        {
            s.loopStart = (int) (cached.loopStart - from);
            s.loopEnd = (int) (cached.loopEnd - from);
            s.loopType = cached.loopType;
        }
        if (s.loopStart < 0 || s.loopEnd <= s.loopStart || s.loopEnd >= s.audio.getNumSamples())
            s.loopStart = s.loopEnd = -1;

        for (auto* r : parts[p])
        {
            auto z = r->zone;
            z.keyLow = juce::jlimit(0, 127, z.keyLow);
            z.keyHigh = juce::jlimit(z.keyLow, 127, z.keyHigh);
            z.velLow = juce::jlimit(1, 127, z.velLow);
            z.velHigh = juce::jlimit(z.velLow, 127, z.velHigh);
            if (z.root < 0)
                z.root = s.rootNote;
            // The file's pitch (smpl root and fraction) played at the zone's root
            if (r->tuneFromFile && cached.rootNote >= 0 && z.root >= 0)
                z.tuneCents += z.root * 100 - (cached.rootNote * 100 + cached.fineTuneCents);
            z.pan = juce::jlimit(-1.0, 1.0, z.pan);
            s.zones.push_back(z);
        }
        ++extracted;
        if (! sink(s))
            return juce::Result::ok();
    }

    if (extracted == 0)
        return juce::Result::fail(missing.isEmpty() ? "The " + formatName + " file references no samples."
                                                    : "The samples of the " + formatName + " file are missing: "
                                                      + missing.joinIntoString(", "));
    return juce::Result::ok();
}

std::unique_ptr<juce::XmlElement> parseXml(const juce::String& text)
{
    // Some files end with a null byte or start with junk before the root
    auto t = text.trim();
    while (t.isNotEmpty() && t.getLastCharacter() == 0)
        t = t.dropLastCharacters(1);
    return juce::parseXML(t);
}

double volumeToDb(const juce::String& textIn)
{
    // "-3dB" or a linear amplitude (1 = 0 dB)
    const auto text = textIn.trim();
    if (text.isEmpty())
        return 0.0;
    if (text.endsWithIgnoreCase("db"))
        return text.dropLastCharacters(2).getDoubleValue();
    return juce::Decibels::gainToDecibels(text.getDoubleValue(), -96.0);
}

} // namespace more

using namespace more;

//==============================================================================
// DecentSampler (.dspreset, or a .dslibrary zip with presets and samples)

juce::Result readDecentSampler(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    std::unique_ptr<juce::ZipFile> zip;
    juce::String text, basePath;
    if (file.hasFileExtension("dslibrary"))
    {
        zip = std::make_unique<juce::ZipFile>(file);
        for (int i = 0; i < zip->getNumEntries(); ++i)
            if (const auto* e = zip->getEntry(i); e != nullptr && e->filename.endsWithIgnoreCase(".dspreset"))
            {
                if (std::unique_ptr<juce::InputStream> in { zip->createStreamForEntry(i) })
                    text = in->readEntireStreamAsString();
                basePath = e->filename.replaceCharacter('\\', '/').upToLastOccurrenceOf("/", true, false);
                break;
            }
        if (text.isEmpty())
            return juce::Result::fail("The DecentSampler library contains no preset.");
    }
    else
        text = file.loadFileAsString();

    auto top = parseXml(text);
    if (top == nullptr || ! top->hasTagName("DecentSampler"))
        return juce::Result::fail("This is not a DecentSampler preset.");
    auto* groupsEl = top->getChildByName("groups");
    if (groupsEl == nullptr)
        return juce::Result::fail("The DecentSampler preset has no groups.");

    auto isFalse = [](const juce::String& v) { return v.trim().equalsIgnoreCase("false") || v.trim() == "0"; };
    const double globalVolume = volumeToDb(groupsEl->getStringAttribute(groupsEl->hasAttribute("globalVolume") ? "globalVolume" : "volume"));
    const double globalPan = groupsEl->getDoubleAttribute("globalPan") / 100.0;
    const double globalTune = groupsEl->getDoubleAttribute("globalTuning");

    std::vector<Region> regions;
    int groupIndex = 0;
    for (auto* g : groupsEl->getChildWithTagNameIterator("group"))
    {
        ++groupIndex;
        if (isFalse(g->getStringAttribute("enabled", "true")))
            continue;
        const double groupVolume = volumeToDb(g->getStringAttribute(g->hasAttribute("groupVolume") ? "groupVolume" : "volume"));
        const double groupPan = g->getDoubleAttribute("groupPan") / 100.0;
        const double groupTune = g->getDoubleAttribute("groupTuning");
        const auto groupName = g->getStringAttribute("name", "Group " + juce::String(groupIndex));

        for (auto* s : g->getChildWithTagNameIterator("sample"))
        {
            // Sample, then group, then groups
            auto attr = [&](const char* name) -> juce::String
            {
                for (auto* e : { s, g, groupsEl })
                    if (e->hasAttribute(name))
                        return e->getStringAttribute(name);
                return {};
            };
            auto number = [&](const char* name, double fallback)
            {
                const auto v = attr(name);
                return v.isNotEmpty() ? v.getDoubleValue() : fallback;
            };
            const auto path = s->getStringAttribute("path");
            if (path.isEmpty())
                continue;

            Region r;
            const auto fullPath = (basePath + path.replaceCharacter('\\', '/'));
            if (zip != nullptr)
            {
                const int idx = zip->getIndexOfFileName(fullPath, true);
                r.data = std::make_shared<juce::MemoryBlock>();
                if (idx >= 0)
                    if (std::unique_ptr<juce::InputStream> in { zip->createStreamForEntry(idx) })
                        in->readIntoMemoryBlock(*r.data);
                r.dataKey = fullPath;
                r.name = juce::File::createFileWithoutCheckingPath(fullPath).getFileNameWithoutExtension();
            }
            else
                r.file = findSampleFile(file.getParentDirectory(), path, 2);

            r.start = juce::roundToInt(number("start", 0));
            const auto end = juce::roundToInt(number("end", -1));
            r.end = end >= 0 ? end + 1 : -1;   // inclusive in DecentSampler

            auto& z = r.zone;
            const auto root = attr("rootNote");
            z.root = root.isNotEmpty() ? parseNoteC3(root) : -1;
            const auto lo = attr("loNote"), hi = attr("hiNote");
            z.keyLow = lo.isNotEmpty() ? juce::jmax(0, parseNoteC3(lo)) : 0;
            z.keyHigh = hi.isNotEmpty() ? juce::jmax(0, parseNoteC3(hi)) : 127;
            z.velLow = (int) number("loVel", 1);
            z.velHigh = (int) number("hiVel", 127);
            z.tuneCents = juce::roundToInt((number("tuning", 0) + groupTune + globalTune) * 100.0);
            z.volumeDb = volumeToDb(s->getStringAttribute("volume")) + groupVolume + globalVolume;
            z.pan = number("pan", 0) / 100.0 + groupPan + globalPan;
            z.group = groupName;
            const auto seqMode = attr("seqMode");
            if (seqMode.isNotEmpty() && ! seqMode.equalsIgnoreCase("always"))
                z.roundRobin = juce::jmax(0, (int) number("seqPosition", 0));

            const auto loopEnabled = attr("loopEnabled");
            r.loopFromFile = ! isFalse(loopEnabled.isNotEmpty() ? loopEnabled : juce::String("true"));
            if (r.loopFromFile)
            {
                const int ls = juce::roundToInt(number("loopStart", -1));
                const int le = juce::roundToInt(number("loopEnd", -1));
                if (ls >= 0 && le > ls)
                {
                    r.loopStart = ls;
                    r.loopEnd = le;
                }
            }
            regions.push_back(std::move(r));
        }
    }
    return emitRegions(regions, sink, progress, "DecentSampler");
}

//==============================================================================
// TAL-Sampler (.talsmpl): up to 4 layers of zones with external samples

juce::Result readTalSampler(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    auto top = parseXml(file.loadFileAsString());
    if (top == nullptr || ! top->hasTagName("tal"))
        return juce::Result::fail("This is not a TAL-Sampler preset.");
    auto* programs = top->getChildByName("programs");
    auto* program = programs != nullptr ? programs->getChildByName("program") : nullptr;
    if (program == nullptr)
        return juce::Result::fail("The TAL-Sampler preset has no program.");

    static const char* layers[] = { "a", "b", "c", "d" };
    auto volumeToDbTal = [](double v) { return 40.0 * std::log10(juce::jmax(1.0e-6, 2.0 * v)); };   // 0.5 = 0 dB
    const double mainVolume = program->getDoubleAttribute("volume", 0.5);

    std::vector<Region> regions;
    for (int layer = 0; layer < 4; ++layer)
    {
        const juce::String l = layers[layer];
        if (program->getDoubleAttribute("sampleenabled" + l, 0) <= 0)
            continue;
        auto* layerEl = program->getChildByName("samplelayer" + juce::String(layer));
        if (layerEl == nullptr)
            continue;
        const double layerVolume = program->getDoubleAttribute("samplevolume" + l, 0.5);
        const double layerPan = program->getDoubleAttribute("samplepan" + l, 0.5) * 2.0 - 1.0;
        const double sampleTune = std::round(program->getDoubleAttribute("sampletune" + l, 0.5) * 48.0 - 24.0);
        const double sampleFine = program->getDoubleAttribute("samplefinetune" + l, 0.5) * 2.0 - 1.0;
        const int layerTranspose = (int) std::round(program->getDoubleAttribute("layertranspose" + l, 0.5) * 48.0 - 24.0);

        for (auto* ms : layerEl->getChildWithTagNameIterator("multisamples"))
            for (auto* s : ms->getChildWithTagNameIterator("multisample"))
            {
                const auto url = s->getStringAttribute("url");
                if (url.isEmpty() || url.endsWithIgnoreCase(".talwav") || s->getIntAttribute("isromsample") == 1)
                    continue;
                Region r;
                r.file = findSampleFile(file.getParentDirectory(), url, 2);
                r.start = juce::jmax(0, juce::roundToInt(s->getDoubleAttribute("startsample", 0)));
                const int end = juce::roundToInt(s->getDoubleAttribute("endsample", -1));
                r.end = end > 0 ? end : -1;
                auto& z = r.zone;
                double gain = 20.0 * std::log10(juce::jmax(1.0e-6, s->getDoubleAttribute("volume", 0.7843) / 0.7843));
                if (layerVolume > 0) gain += volumeToDbTal(layerVolume);
                if (mainVolume > 0) gain += volumeToDbTal(mainVolume);
                z.volumeDb = gain;
                z.pan = s->getDoubleAttribute("pan", 0.5) * 2.0 - 1.0 + layerPan;
                const double transpose = std::round(s->getDoubleAttribute("transpose", 0.5) * 48.0 - 24.0);
                const double detune = std::round(s->getDoubleAttribute("detune", 0.5) * 48.0 - 24.0);
                double tune = sampleTune + transpose + detune + sampleFine;
                z.root = s->getIntAttribute("rootkey", -1);
                z.keyLow = s->getIntAttribute("lowkey", 0);
                z.keyHigh = s->getIntAttribute("highkey", 127);
                z.velLow = s->getIntAttribute("velocitystart", 1);
                z.velHigh = s->getIntAttribute("velocityend", 127);
                // The layer transpose moves the zones on the keyboard
                if (layerTranspose != 0)
                {
                    z.keyLow -= layerTranspose;
                    z.keyHigh -= layerTranspose;
                    if (z.keyHigh < 0 || z.keyLow > 127)
                        continue;
                    if (z.root >= 0)
                    {
                        const int moved = z.root - layerTranspose;
                        z.root = juce::jlimit(0, 127, moved);
                        tune += z.root - moved;
                    }
                }
                z.tuneCents = juce::roundToInt(tune * 100.0);
                z.group = "Layer " + l.toUpperCase();
                r.loopFromFile = false;
                if (s->getIntAttribute("loopenabled") == 1)
                {
                    r.loopStart = s->getIntAttribute("loopstartsample", -1);
                    r.loopEnd = s->getIntAttribute("loopendsample", -1);
                    r.loopType = s->getIntAttribute("pingpongloop") == 1 ? 1 : 0;
                }
                regions.push_back(std::move(r));
            }
    }
    return emitRegions(regions, sink, progress, "TAL-Sampler");
}

//==============================================================================
// 1010music blackbox (preset.xml): multisample cells with their asset cells

juce::Result readBlackbox(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    auto top = parseXml(file.loadFileAsString());
    auto* session = top != nullptr && top->hasTagName("document") ? top->getChildByName("session") : nullptr;
    if (session == nullptr)
        return juce::Result::fail("This is not a 1010music preset.");

    std::vector<juce::XmlElement*> multi, single, assets;
    for (auto* cell : session->getChildWithTagNameIterator("cell"))
    {
        const auto type = cell->getStringAttribute("type");
        auto* params = cell->getChildByName("params");
        if (type == "sample" && params != nullptr)
            (params->getStringAttribute("multisammode") == "1" ? multi : single).push_back(cell);
        else if (type == "asset")
            assets.push_back(cell);
    }

    const auto base = file.getParentDirectory();
    auto resolve = [&](const juce::String& name)
    {
        // Paths are like "\Presets\name\sample.wav", relative to the SD card
        const auto path = name.replaceCharacter('\\', '/');
        const auto local = base.getChildFile(path.fromLastOccurrenceOf("/", false, false));
        return local.existsAsFile() ? local : findSampleFile(base, path, 2);
    };

    std::vector<Region> regions;
    if (! multi.empty())
    {
        for (auto* cell : multi)
        {
            const int row = cell->getIntAttribute("row"), col = cell->getIntAttribute("column");
            auto* cp = cell->getChildByName("params");
            const double gain = cp->getIntAttribute("gaindb") / 1000.0;
            const double pan = cp->getIntAttribute("panpos") / 1000.0;
            const auto groupName = juce::File::createFileWithoutCheckingPath(cell->getStringAttribute("filename").replaceCharacter('\\', '/')).getFileName();
            for (auto* a : assets)
            {
                auto* p = a->getChildByName("params");
                if (p == nullptr)
                    continue;
                // Assets name the cell they belong to (when there are several)
                if (multi.size() > 1 && p->hasAttribute("asssrcrow")
                    && (p->getIntAttribute("asssrcrow") != row || p->getIntAttribute("asssrccol") != col))
                    continue;
                Region r;
                r.file = resolve(a->getStringAttribute("filename"));
                r.tuneFromFile = true;   // a multisample's tuning is in its WAVs
                const int len = p->getIntAttribute("samlen", 0);
                if (len > 0)
                    r.end = len;
                auto& z = r.zone;
                z.root = p->getIntAttribute("rootnote", -1);
                z.keyLow = p->getIntAttribute("keyrangebottom", 0);
                z.keyHigh = p->getIntAttribute("keyrangetop", 127);
                const int vl = p->getIntAttribute("velrangebottom", -1), vh = p->getIntAttribute("velrangetop", -1);
                if (vl > 0) z.velLow = vl;
                if (vh > 0) z.velHigh = vh;
                z.volumeDb = gain;
                z.pan = pan;
                z.group = groupName;
                regions.push_back(std::move(r));
            }
        }
    }
    else
    {
        // No multisample: the pads, one key each from C1 (36)
        for (auto* cell : single)
        {
            auto* p = cell->getChildByName("params");
            const int pad = cell->getIntAttribute("row") * 4 + cell->getIntAttribute("column");
            Region r;
            r.file = resolve(cell->getStringAttribute("filename"));
            r.start = juce::jmax(0, p->getIntAttribute("samstart"));
            const int len = p->getIntAttribute("samlen");
            if (len > 0)
                r.end = r.start + len;
            auto& z = r.zone;
            z.keyLow = z.keyHigh = 36 + pad;
            z.root = p->getIntAttribute("rootnote", -1);
            z.volumeDb = p->getIntAttribute("gaindb") / 1000.0;
            z.tuneCents = juce::roundToInt(p->getIntAttribute("pitch") / 10.0);
            z.pan = p->getIntAttribute("panpos") / 1000.0;
            const int loopMode = p->getIntAttribute("loopmodes", -1);
            r.loopFromFile = false;
            if (loopMode > 0)
            {
                r.loopStart = p->getIntAttribute("loopstart");
                r.loopEnd = p->getIntAttribute("loopend");
                r.loopType = loopMode == 2 ? 1 : 0;
            }
            regions.push_back(std::move(r));
        }
    }
    return emitRegions(regions, sink, progress, "1010music");
}

//==============================================================================
// Synthstrom Deluge (.xml): a synth's sample oscillator ranges, or a kit's drums

namespace
{
    juce::String delugeValue(const juce::XmlElement& parent, const juce::String& name)
    {
        // Values are attributes or child elements, depending on the firmware
        if (parent.hasAttribute(name))
            return parent.getStringAttribute(name);
        if (auto* c = parent.getChildByName(name))
            return c->getAllSubText().trim();
        return {};
    }

    int delugeInt(const juce::XmlElement& parent, const juce::String& name, int fallback)
    {
        const auto v = delugeValue(parent, name);
        return v.isNotEmpty() ? v.getIntValue() : fallback;
    }

    juce::XmlElement* delugeSampleOsc(juce::XmlElement& sound)
    {
        for (auto* tag : { "osc1", "osc2" })
            if (auto* osc = sound.getChildByName(tag))
                if (delugeValue(*osc, "type") == "sample"
                    && (osc->getChildByName("sampleRanges") != nullptr || delugeValue(*osc, "fileName").isNotEmpty()))
                    return osc;
        return nullptr;
    }
}

juce::Result readDeluge(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    // The root is <sound> or <kit>; anything before it is dropped
    auto text = file.loadFileAsString();
    int pos = -1;
    for (auto* tag : { "<kit", "<sound" })
    {
        for (int p = text.indexOf(tag); p >= 0; p = text.indexOf(p + 1, tag))
        {
            const auto c = text[p + (int) std::strlen(tag)];
            if (c == '>' || c == '/' || juce::CharacterFunctions::isWhitespace(c))
            {
                pos = p;
                break;
            }
        }
        if (pos >= 0)
            break;
    }
    if (pos < 0)
        return juce::Result::fail("This is not a Deluge synth or kit.");
    auto top = juce::parseXML(text.substring(pos));
    if (top == nullptr)
        return juce::Result::fail("The Deluge file cannot be read.");

    // Samples are SD card paths (SAMPLES/...), the presets are in SYNTHS or KITS
    const auto folder = file.getParentDirectory();
    const bool inPresetFolder = folder.getFileName().equalsIgnoreCase("SYNTHS") || folder.getFileName().equalsIgnoreCase("KITS");
    auto resolve = [&](const juce::String& name)
    {
        if (inPresetFolder)
            if (auto f = folder.getParentDirectory().getChildFile(name.replaceCharacter('\\', '/')); f.existsAsFile())
                return f;
        return findSampleFile(folder, name, 2);
    };

    std::vector<Region> regions;
    auto addZone = [&](juce::XmlElement& attributes, juce::XmlElement& zoneParent, int keyLow, int keyHigh,
                       bool isDrum, int loopMode)
    {
        const auto fileName = delugeValue(attributes, "fileName");
        if (fileName.isEmpty())
            return;
        Region r;
        r.file = resolve(fileName);
        auto& z = r.zone;
        z.keyLow = keyLow;
        z.keyHigh = keyHigh;
        const int transpose = delugeInt(attributes, "transpose", 0);
        const int cents = delugeInt(attributes, "cents", 0);
        const double rootNote = 60.0 - transpose - cents / 100.0;
        if (isDrum)
        {
            z.root = keyLow;
            z.tuneCents = juce::roundToInt((rootNote - 60.0) * 100.0);
        }
        else
        {
            z.root = juce::jlimit(0, 127, (int) std::round(rootNote));
            z.tuneCents = juce::roundToInt((rootNote - z.root) * 100.0);
        }
        const bool isLoop = loopMode == 2 || loopMode == 3;
        r.loopFromFile = isLoop;
        if (auto* zoneEl = zoneParent.getChildByName("zone"))
        {
            const int start = delugeInt(*zoneEl, "startSamplePos", -1);
            const int end = delugeInt(*zoneEl, "endSamplePos", -1);
            if (start > 0) r.start = start;
            if (end > 0) r.end = end;
            const int ls = delugeInt(*zoneEl, "startLoopPos", -1);
            const int le = delugeInt(*zoneEl, "endLoopPos", -1);
            if (isLoop && (ls > 0 || le > 0))
            {
                r.loopStart = juce::jmax(0, ls);
                r.loopEnd = le > 0 ? le - 1 : (end > 0 ? end - 1 : -1);
                if (r.loopEnd < 0)
                    r.loopStart = -1;
            }
        }
        regions.push_back(std::move(r));
    };

    if (top->hasTagName("kit"))
    {
        int note = 36;
        if (auto* sources = top->getChildByName("soundSources"))
            for (auto* drum : sources->getChildWithTagNameIterator("sound"))
            {
                if (note > 127)
                    break;
                auto* osc = delugeSampleOsc(*drum);
                if (osc == nullptr)
                    continue;
                const int loopMode = delugeInt(*osc, "loopMode", 0);
                juce::XmlElement* attributes = osc;
                if (auto* ranges = osc->getChildByName("sampleRanges"))
                    attributes = ranges->getChildByName("sampleRange");
                if (attributes == nullptr)
                    continue;
                const auto before = regions.size();
                addZone(*attributes, *attributes, note, note, true, loopMode);
                if (regions.size() > before)
                {
                    regions.back().zone.group = drum->getStringAttribute("name", delugeValue(*drum, "name"));
                    ++note;
                }
            }
    }
    else
    {
        auto* osc = delugeSampleOsc(*top);
        if (osc == nullptr)
            return juce::Result::fail("The Deluge synth has no sample oscillator.");
        const int loopMode = delugeInt(*osc, "loopMode", 0);
        if (auto* ranges = osc->getChildByName("sampleRanges"))
        {
            int previousTop = -1;
            for (auto* range : ranges->getChildWithTagNameIterator("sampleRange"))
            {
                const int topNote = delugeInt(*range, "rangeTopNote", -1);
                const int keyHigh = topNote >= 0 ? topNote : 127;
                addZone(*range, *range, previousTop + 1, keyHigh, false, loopMode);
                previousTop = keyHigh;
            }
        }
        else
            addZone(*osc, *osc, 0, 127, false, loopMode);
    }
    return emitRegions(regions, sink, progress, "Deluge");
}

//==============================================================================
// Bliss (.zbp program / .zbb bank): a zip with program.xml and FLAC zones

juce::Result readBliss(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::ZipFile zip(file);
    const bool isBank = file.hasFileExtension("zbb");
    const int xmlIndex = zip.getIndexOfFileName(isBank ? "bank.xml" : "program.xml");
    if (xmlIndex < 0)
        return juce::Result::fail("This is not a Bliss preset (no " + juce::String(isBank ? "bank" : "program") + ".xml).");
    std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(xmlIndex));
    auto top = in != nullptr ? juce::parseXML(in->readEntireStreamAsString()) : nullptr;
    if (top == nullptr)
        return juce::Result::fail("The Bliss preset cannot be read.");

    // A bank: its first program with zones
    std::vector<juce::XmlElement*> programs;
    if (isBank)
    {
        if (auto* ps = top->getChildByName("programs"))
            for (auto* p : ps->getChildWithTagNameIterator("program"))
                programs.push_back(p);
    }
    else
        programs.push_back(top.get());

    std::vector<Region> regions;
    for (size_t programIndex = 0; programIndex < programs.size() && regions.empty(); ++programIndex)
    {
        auto* program = programs[programIndex];
        auto* zones = program->getChildByName("zones");
        if (zones == nullptr)
            continue;
        int zoneIndex = 0;
        for (auto* zel : zones->getChildWithTagNameIterator("zone"))
        {
            const int index = zoneIndex++;
            auto* low = zel->getChildByName("lo_input_range");
            auto* high = zel->getChildByName("hi_input_range");
            if (low == nullptr || high == nullptr)
                continue;
            Region r;
            const auto entry = juce::String::formatted("program_%03d/zone_%03d.flac", (int) programIndex, index);
            const int idx = zip.getIndexOfFileName(entry);
            if (idx >= 0)
            {
                r.data = std::make_shared<juce::MemoryBlock>();
                if (std::unique_ptr<juce::InputStream> s { zip.createStreamForEntry(idx) })
                    s->readIntoMemoryBlock(*r.data);
                r.dataKey = entry;
            }
            else
                r.file = juce::File(zel->getStringAttribute("path"));   // an external sample
            r.name = juce::File::createFileWithoutCheckingPath(zel->getStringAttribute("name")).getFileNameWithoutExtension();
            auto& z = r.zone;
            z.volumeDb = zel->getIntAttribute("mp_gain");
            z.pan = zel->getIntAttribute("mp_pan") / 100.0;
            z.root = zel->getIntAttribute("midi_root_key", 60);
            z.keyLow = low->getIntAttribute("midi_key", 0);
            z.keyHigh = high->getIntAttribute("midi_key", 127);
            z.velLow = juce::jmax(1, low->getIntAttribute("midi_vel", 1));
            z.velHigh = high->getIntAttribute("midi_vel", 127);
            z.tuneCents = zel->getIntAttribute("midi_coarse_tune") * 100 + zel->getIntAttribute("midi_fine_tune");
            if (zel->getIntAttribute("seq_length") > 1)
                z.roundRobin = juce::jmax(1, zel->getIntAttribute("seq_position", 1));
            z.group = "Group " + juce::String(zel->getIntAttribute("res_group"));
            const int loopMode = zel->getIntAttribute("loop_mode", 1);
            r.loopFromFile = false;
            if (loopMode > 0)
            {
                r.loopStart = zel->getIntAttribute("loop_start");
                r.loopEnd = zel->getIntAttribute("loop_end", -1);
                r.loopType = loopMode == 2 ? 1 : 0;
            }
            regions.push_back(std::move(r));
        }
    }
    return emitRegions(regions, sink, progress, "Bliss");
}

} // namespace sampleworks::instruments
