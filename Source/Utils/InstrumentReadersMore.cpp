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
#include <utility>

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

SampleFinder::SampleFinder(const juce::File& instrumentFolder, std::vector<juce::File> others) : folder(instrumentFolder)
{
    tops.push_back({ folder, true, {} });
    const auto above = folder.getParentDirectory();
    if (above != folder)
        tops.push_back({ above, above.getParentDirectory() != above
                                    && above != juce::File::getSpecialLocation(juce::File::userHomeDirectory), {} });
    for (auto& f : others)
        if (f.isDirectory())
            tops.push_back({ f, true, {} });
}

juce::File SampleFinder::find(const juce::String& path)
{
    auto [it, isNew] = found.insert({ path, juce::File() });
    if (isNew)
        it->second = findNew(path);
    return it->second;
}

juce::File SampleFinder::findNew(const juce::String& path)
{
    if (juce::File::isAbsolutePath(path))
        for (auto* volumes : { "", "/Volumes" })
            if (const auto f = juce::File::createFileWithoutCheckingPath(volumes + path); f.existsAsFile())
                return f;

    auto parts = juce::StringArray::fromTokens(path, "/", "");
    parts.removeEmptyStrings();
    if (parts.isEmpty())
        return {};
    if (! juce::File::isAbsolutePath(path) && ! path.containsChar(':'))
        if (const auto f = folder.getChildFile(path); f.existsAsFile())
            return f;

    // The end of the path, below each folder
    for (int i = 0; i < parts.size(); ++i)
        if (parts[i] != ".." && ! parts[i].containsChar(':'))
            for (auto& top : tops)
                if (const auto f = top.folder.getChildFile(parts.joinIntoString("/", i)); f.existsAsFile())
                    return f;

    // Anywhere below them, by its name (the one whose folders match best)
    for (auto& top : tops)
        if (top.withSubfolders)
            if (const auto f = search(top, parts); f != juce::File())
                return f;
    return folder.getChildFile(parts[parts.size() - 1]);
}

juce::File SampleFinder::search(Top& top, const juce::StringArray& parts)
{
    const auto key = [](const juce::String& name)
    {
       #if JUCE_MAC
        return name.convertToPrecomposedUnicode().toLowerCase();   // (a Mac may split accents off)
       #else
        return name.toLowerCase();
       #endif
    };
    if (! top.index)
    {
        top.index.emplace();
        for (const auto& entry : juce::RangedDirectoryIterator(top.folder, true, "*", juce::File::findFiles))
            top.index->insert({ key(entry.getFile().getFileName()), entry.getFile() });
    }
    juce::File best;
    int bestMatch = 0;
    const auto [first, last] = top.index->equal_range(key(parts[parts.size() - 1]));
    for (auto it = first; it != last; ++it)
    {
        int match = 1;
        auto parent = it->second.getParentDirectory();
        for (int i = parts.size() - 2; i >= 0 && key(parent.getFileName()) == key(parts[i]); --i, ++match)
            parent = parent.getParentDirectory();
        if (match > bestMatch)
        {
            best = it->second;
            bestMatch = match;
        }
    }
    return best;
}

juce::Range<int> chosenPrograms(ProgramChoice* choice, const juce::StringArray& names)
{
    const int count = names.size();
    if (choice == nullptr || count == 0)
        return { 0, count };
    choice->count = count;
    choice->index = juce::negativeAwareModulo(choice->wanted, count);
    choice->name = names[choice->index];
    return { choice->index, choice->index + 1 };
}

juce::AudioBuffer<float> pcm16(const juce::uint8* data, size_t frames, int channels, bool bigEndian)
{
    juce::AudioBuffer<float> audio(channels, (int) frames);
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* out = audio.getWritePointer(ch);
        auto* in = data + ch * 2;
        for (size_t i = 0; i < frames; ++i, in += channels * 2)
            out[i] = (juce::int16) (bigEndian ? (in[0] << 8) | in[1] : (in[1] << 8) | in[0]) / 32768.0f;
    }
    return audio;
}

void addUntracked(std::vector<Region>& regions, Region region)
{
    auto& z = region.zone;
    for (int note = juce::jmax(0, z.keyLow), last = juce::jmin(127, z.keyHigh); note <= last; ++note)
    {
        z.root = z.keyLow = z.keyHigh = note;
        regions.push_back(region);
    }
}

juce::String Bytes::text(size_t n)
{
    const auto p = part(n);
    size_t length = 0;
    while (length < p.size && p.data[length] != 0)
        ++length;
    const auto* chars = reinterpret_cast<const char*>(p.data);
    if (juce::CharPointer_UTF8::isValidString(chars, (int) length))
        return juce::String::fromUTF8(chars, (int) length);
    juce::String s;
    for (size_t i = 0; i < length; ++i)
        s << (juce::juce_wchar) p.data[i];
    return s;
}

juce::String Bytes::text16(size_t n)
{
    if (n > left() / 2) { skip(size); return {}; }
    auto p = part(n * 2);
    std::vector<juce::CharPointer_UTF16::CharType> chars;
    while (p.left() >= 2)
        chars.push_back((juce::CharPointer_UTF16::CharType) p.u16());
    chars.push_back(0);
    return juce::String(juce::CharPointer_UTF16(chars.data()));
}

juce::Result emitRegions(std::vector<Region>& regions, const SampleSink& sink, const ProgressCallback& progress,
                         const juce::String& formatName)
{
    if (regions.empty())
        return juce::Result::fail("The " + formatName + " file has no zones with samples.");

    // Regions by the part of the sample they play, and how
    std::vector<std::vector<Region*>> parts;
    std::map<juce::String, size_t> index;
    for (auto& r : regions)
    {
        const auto source = r.dataKey.isNotEmpty() ? r.dataKey : r.file.getFullPathName();
        const auto key = source + "|" + juce::String(r.start) + "|" + juce::String(r.end) + "|" + juce::String(r.cutFromEnd)
                         + "|" + juce::String(r.loopStart) + "|" + juce::String(r.loopEnd) + "|" + juce::String(r.loopType)
                         + "|" + juce::String(r.loopCrossfade) + "|" + juce::String((int) r.loopFromFile) + juce::String((int) r.reverse);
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
        const auto source = first.dataKey.isNotEmpty() ? first.dataKey : first.file.getFullPathName();
        if (source != cachedKey)
        {
            cached = {};
            if (first.audio != nullptr)
            {
                cached = *first.audio;
                cachedOk = cached.audio.getNumSamples() > 0;
            }
            else if (first.load)
                cachedOk = first.load(cached) && cached.audio.getNumSamples() > 0;
            else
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
        const auto to = first.end > from ? juce::jmin(total, first.end)            // exclusive
                                         : juce::jmax(from + 1, total - first.cutFromEnd);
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
            s.loopCrossfade = first.loopCrossfade;
        }
        else if (first.loopFromFile && cached.loopStart >= 0)
        {
            s.loopStart = (int) (cached.loopStart - from);
            s.loopEnd = (int) (cached.loopEnd - from);
            s.loopType = cached.loopType;
        }
        s.loopEnd = juce::jmin(s.loopEnd, s.audio.getNumSamples() - 1);
        if (s.loopStart < 0 || s.loopEnd <= s.loopStart)
            s.loopStart = s.loopEnd = -1;
        if (first.reverse)
        {
            const int length = s.audio.getNumSamples();
            s.audio.reverse(0, length);
            if (s.loopStart >= 0)
                s.loopStart = length - 1 - std::exchange(s.loopEnd, length - 1 - s.loopStart);
        }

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

//==============================================================================
// Renoise instrument (.xrni): a zip with Instrument.xml and SampleData/*

namespace sampleworks::instruments
{

juce::Result readRenoise(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::ZipFile zip(file);
    const int xmlIndex = zip.getIndexOfFileName("Instrument.xml");
    if (xmlIndex < 0)
        return juce::Result::fail("This is not a Renoise instrument (no Instrument.xml).");
    std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(xmlIndex));
    auto top = in != nullptr ? juce::parseXML(in->readEntireStreamAsString()) : nullptr;
    auto* generator = top != nullptr && top->hasTagName("RenoiseInstrument") ? top->getChildByName("SampleGenerator") : nullptr;
    if (generator == nullptr)
        return juce::Result::fail("The Renoise instrument cannot be read.");

    auto text = [](const juce::XmlElement* e, const char* name, const juce::String& fallback = {})
    {
        if (e == nullptr)
            return fallback;
        auto* c = e->getChildByName(name);
        return c != nullptr ? c->getAllSubText().trim() : fallback;
    };

    // The samples are matched by their position among the sorted SampleData entries
    juce::StringArray entries;
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto name = zip.getEntry(i)->filename;
        const auto lower = name.toLowerCase();
        if (lower.startsWith("sampledata/") && (lower.endsWith(".wav") || lower.endsWith(".flac")
                                                || lower.endsWith(".aif") || lower.endsWith(".aiff")))
            entries.add(name);
    }
    entries.sort(false);

    const bool cycle = text(generator, "KeyzoneOverlappingMode") == "Cycle";
    std::vector<Region> regions;
    int index = 0;
    if (auto* samples = generator->getChildByName("Samples"))
        for (auto* s : samples->getChildWithTagNameIterator("Sample"))
        {
            const int i = index++;
            auto entry = i < entries.size() ? entries[i] : juce::String();
            if (entry.isEmpty())
            {
                // By the name of the file the sample was loaded from
                const auto wanted = text(s, "FileName").replaceCharacter('\\', '/').fromLastOccurrenceOf("/", false, false)
                                        .upToLastOccurrenceOf(".", false, false).toLowerCase();
                for (auto& e : entries)
                    if (wanted.isNotEmpty() && e.fromLastOccurrenceOf("/", false, false).upToLastOccurrenceOf(".", false, false).toLowerCase() == wanted)
                        entry = e;
            }
            if (entry.isEmpty())
                continue;
            Region r;
            r.data = std::make_shared<juce::MemoryBlock>();
            if (std::unique_ptr<juce::InputStream> si { zip.createStreamForEntry(zip.getIndexOfFileName(entry)) })
                si->readIntoMemoryBlock(*r.data);
            r.dataKey = entry;
            r.name = text(s, "Name", entry.fromLastOccurrenceOf("/", false, false).upToLastOccurrenceOf(".", false, false));
            auto& z = r.zone;
            const double volume = text(s, "Volume", "1.0").getDoubleValue();
            z.volumeDb = volume > 0 ? 20.0 * std::log10(volume) : -96.0;
            z.pan = (text(s, "Panning", "0.5").getDoubleValue() - 0.5) * 2.0;
            z.tuneCents = juce::roundToInt((text(s, "Transpose", "0").getIntValue() + text(s, "Finetune", "0").getIntValue() / 127.0) * 100.0);
            if (auto* mapping = s->getChildByName("Mapping"))
            {
                z.root = text(mapping, "BaseNote", "48").getIntValue();
                z.keyLow = text(mapping, "NoteStart", "0").getIntValue();
                z.keyHigh = text(mapping, "NoteEnd", "119").getIntValue();
                z.velLow = juce::jmax(1, text(mapping, "VelocityStart", "0").getIntValue());
                z.velHigh = text(mapping, "VelocityEnd", "127").getIntValue();
            }
            z.group = "Velocity " + juce::String(z.velLow) + "-" + juce::String(z.velHigh);
            const auto loopMode = text(s, "LoopMode", "Off");
            r.loopFromFile = false;
            if (loopMode.isNotEmpty() && loopMode != "Off")
            {
                r.loopStart = text(s, "LoopStart", "0").getIntValue();
                r.loopEnd = text(s, "LoopEnd", "-1").getIntValue();
                r.loopType = loopMode == "PingPong" ? 1 : 0;
            }
            regions.push_back(std::move(r));
        }

    // Overlapping zones of the same ranges take turns when the mode is Cycle
    if (cycle)
    {
        std::map<juce::String, int> count, position;
        auto key = [](const ZoneMapping& z) { return juce::String(z.keyLow) + "/" + juce::String(z.keyHigh) + "/" + juce::String(z.velLow) + "/" + juce::String(z.velHigh); };
        for (auto& r : regions)
            ++count[key(r.zone)];
        for (auto& r : regions)
            if (count[key(r.zone)] > 1)
                r.zone.roundRobin = ++position[key(r.zone)];
    }
    return emitRegions(regions, sink, progress, "Renoise");
}

//==============================================================================
// FL Studio DirectWave (.dwp program, .dwb bank): chunks with the zones, the
// samples next to the program or embedded (FLAC or planar PCM)

namespace
{
    struct DwChunk { int tag; juce::MemoryBlock payload; };

    int dwInt(const void* data, size_t offset)
    {
        auto* b = static_cast<const juce::uint8*>(data) + offset;
        return (int) ((juce::uint32) b[0] | ((juce::uint32) b[1] << 8) | ((juce::uint32) b[2] << 16) | ((juce::uint32) b[3] << 24));
    }

    float dwFloat(const void* data, size_t offset)
    {
        const auto bits = (juce::uint32) dwInt(data, offset);
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    }

    bool dwParse(const juce::uint8* data, size_t size, size_t offset, std::vector<DwChunk>& chunks)
    {
        chunks.clear();
        size_t cursor = offset;
        while (cursor + 12 <= size)
        {
            const int tag = dwInt(data, cursor);
            const int length = dwInt(data, cursor + 4);
            if (length < 0 || cursor + 12 + (size_t) length > size)
                return false;
            chunks.push_back({ tag, juce::MemoryBlock(data + cursor + 12, (size_t) length) });
            cursor += 12 + (size_t) length;
        }
        return cursor == size;
    }

    bool dwBlockStream(const juce::MemoryBlock& content, std::vector<DwChunk>& chunks)
    {
        // The chunks start after a preamble of 0x50 to 0x70 bytes, with the name (0x66)
        auto* data = static_cast<const juce::uint8*>(content.getData());
        for (size_t offset = 0x50; offset <= 0x70 && offset + 4 <= content.getSize(); ++offset)
            if (dwInt(data, offset) == 0x66 && dwParse(data, content.getSize(), offset, chunks))
                return true;
        return false;
    }

    /** The audio between the guard blocks DirectWave pads embedded audio with. */
    void dwRemoveGuard(juce::AudioBuffer<float>& audio, int frames)
    {
        const int total = audio.getNumSamples();
        if (frames <= 0 || total <= frames)
            return;
        const int guard = (total - frames) / 2;
        juce::AudioBuffer<float> trimmed(audio.getNumChannels(), frames);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            trimmed.copyFrom(ch, 0, audio, ch, guard, frames);
        audio = std::move(trimmed);
    }
}

juce::Result readDirectWave(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    if (! file.loadFileAsData(content) || content.getSize() < 0x70 + 12)
        return juce::Result::fail("This is not a DirectWave program.");
    auto* bytes = static_cast<const juce::uint8*>(content.getData());

    // A program, or the first program of a bank with zones
    std::vector<std::vector<DwChunk>> programs;
    if (std::memcmp(bytes, "DwPr", 4) == 0)
    {
        std::vector<DwChunk> chunks;
        if (dwBlockStream(content, chunks))
            programs.push_back(std::move(chunks));
    }
    else if (std::memcmp(bytes, "DwBk", 4) == 0)
    {
        std::vector<DwChunk> bankChunks;
        if (dwParse(bytes, content.getSize(), 0x24, bankChunks))
            for (auto& c : bankChunks)
                if (c.tag == 0x0001)
                {
                    // A program as a .dwp: the bank's header (as DwPr), then the program chunk
                    juce::MemoryBlock program(0x24 + 12 + c.payload.getSize(), true);
                    auto* p = static_cast<juce::uint8*>(program.getData());
                    std::memcpy(p, bytes, 0x24);
                    std::memcpy(p, "DwPr", 4);
                    p[0x24] = 0x01;
                    const auto len = (juce::uint32) c.payload.getSize();
                    for (int i = 0; i < 4; ++i) p[0x28 + i] = (juce::uint8) (len >> (8 * i));
                    std::memcpy(p + 0x24 + 12, c.payload.getData(), c.payload.getSize());
                    std::vector<DwChunk> chunks;
                    if (dwBlockStream(program, chunks))
                        programs.push_back(std::move(chunks));
                }
    }
    if (programs.empty())
        return juce::Result::fail("The DirectWave file cannot be read.");

    std::vector<Region> regions;
    int embeddedIndex = 0;
    for (auto& program : programs)
    {
        for (auto& container : program)
        {
            if (container.tag != 0x0003)
                continue;
            std::vector<DwChunk> chunks;
            if (! dwParse(static_cast<const juce::uint8*>(container.payload.getData()), container.payload.getSize(), 0, chunks))
                continue;
            const juce::MemoryBlock* mapping = nullptr, *parameters = nullptr, *format = nullptr, *flac = nullptr, *pcm = nullptr;
            juce::String sampleName, samplePath;
            for (auto& c : chunks)
                switch (c.tag)
                {
                    case 0x01F4: mapping = &c.payload; break;
                    case 0x01F5: sampleName = juce::String(juce::CharPointer_UTF8((const char*) c.payload.getData()), c.payload.getSize()).trim(); break;
                    case 0x01F6: samplePath = juce::String(juce::CharPointer_UTF8((const char*) c.payload.getData()), c.payload.getSize()).trim(); break;
                    case 0x01F7: format = &c.payload; break;
                    case 0x01F8: parameters = &c.payload; break;
                    case 0x0206: flac = &c.payload; break;
                    case 0x0205: pcm = &c.payload; break;
                    default: break;
                }
            sampleName = sampleName.upToFirstOccurrenceOf(juce::String::charToString(0), false, false);
            samplePath = samplePath.upToFirstOccurrenceOf(juce::String::charToString(0), false, false);

            Region r;
            const int frames = format != nullptr && format->getSize() >= 4 ? dwInt(format->getData(), 0) : 0;

            // The sample next to the program (or in its folder), else the embedded audio
            juce::String fileName, folderName;
            if (samplePath.isNotEmpty())
            {
                const auto parts = juce::StringArray::fromTokens(samplePath.replaceCharacter('\\', '/'), "/", "");
                fileName = parts[parts.size() - 1];
                if (parts.size() > 1)
                    folderName = parts[parts.size() - 2];
            }
            if (fileName.isEmpty() && sampleName.isNotEmpty())
                fileName = sampleName + ".wav";
            const auto folder = file.getParentDirectory();
            for (auto candidate : { folder.getChildFile(fileName), folder.getChildFile(file.getFileNameWithoutExtension()).getChildFile(fileName),
                                    folderName.isNotEmpty() ? folder.getChildFile(folderName).getChildFile(fileName) : juce::File() })
                if (fileName.isNotEmpty() && candidate.existsAsFile())
                {
                    r.file = candidate;
                    break;
                }
            if (r.file == juce::File())
            {
                auto audio = std::make_shared<ExtractedSample>();
                bool ok = false;
                if (flac != nullptr && flac->getSize() > 12 && std::memcmp(static_cast<const char*>(flac->getData()) + 8, "fLaC", 4) == 0)
                {
                    const int stored = dwInt(flac->getData(), 0);
                    const size_t length = stored > 0 && (size_t) stored <= flac->getSize() - 8 ? (size_t) stored : flac->getSize() - 8;
                    ok = loadAudioData(juce::MemoryBlock(static_cast<const char*>(flac->getData()) + 8, length), *audio);
                }
                else if (pcm != nullptr && format != nullptr && format->getSize() >= 40)
                {
                    const int channels = dwInt(format->getData(), 8);
                    const float rate = dwFloat(format->getData(), 16);
                    const int resolution = dwInt(format->getData(), 36);
                    const int bytesPerSample = resolution == 16 ? 2 : resolution == 24 ? 3 : resolution == 32 ? 4 : 0;
                    if (channels >= 1 && channels <= 8 && rate > 0 && bytesPerSample > 0 && pcm->getSize() % (size_t) (channels * bytesPerSample) == 0)
                    {
                        const int planeSamples = (int) (pcm->getSize() / (size_t) channels / (size_t) bytesPerSample);
                        audio->audio.setSize(channels, planeSamples);
                        auto* src = static_cast<const juce::uint8*>(pcm->getData());
                        for (int ch = 0; ch < channels; ++ch)
                            for (int i = 0; i < planeSamples; ++i)
                            {
                                const auto* b = src + ((size_t) ch * (size_t) planeSamples + (size_t) i) * (size_t) bytesPerSample;
                                float v;
                                if (bytesPerSample == 2) v = (float) (juce::int16) (b[0] | (b[1] << 8)) / 32768.0f;
                                else if (bytesPerSample == 3) v = (float) (((juce::int32) ((juce::uint32) b[0] << 8 | (juce::uint32) b[1] << 16 | (juce::uint32) b[2] << 24)) >> 8) / 8388608.0f;
                                else v = dwFloat(b, 0);
                                audio->audio.setSample(ch, i, v);
                            }
                        audio->sampleRate = rate;
                        audio->bitsPerSample = resolution == 16 ? 16 : 24;
                        ok = planeSamples >= frames;
                    }
                }
                if (! ok)
                    continue;
                dwRemoveGuard(audio->audio, frames);
                r.audio = audio;
                r.dataKey = "embedded " + juce::String(embeddedIndex++);
                r.name = sampleName.isNotEmpty() ? sampleName : file.getFileNameWithoutExtension();
            }

            auto& z = r.zone;
            if (mapping != nullptr && mapping->getSize() > 4)
            {
                auto* m = static_cast<const juce::uint8*>(mapping->getData());
                z.root = juce::jmin(127, (int) m[0]);
                z.keyLow = juce::jmin(127, (int) m[1]);
                z.keyHigh = juce::jmin(127, (int) m[2]);
                z.velLow = juce::jlimit(1, 127, (int) m[3]);
                z.velHigh = juce::jlimit(1, 127, (int) m[4]);
                if (mapping->getSize() > 16)
                {
                    const float gain = dwFloat(m, 9);
                    if (gain >= 0 && std::abs(gain - 1.0f) > 0.001f)
                        z.volumeDb = juce::jmax(-96.0, 20.0 * std::log10(juce::jmax(0.0000158, (double) gain)));
                    const float pan = dwFloat(m, 13);
                    if (std::abs(pan - 0.5f) > 0.001f)
                        z.pan = ((double) pan - 0.5) * 2.0;
                }
            }
            if (parameters != nullptr && parameters->getSize() > 5)
            {
                auto* p = static_cast<const juce::int8*>(parameters->getData());
                z.tuneCents = p[4] * 100 + p[5];
            }
            r.loopFromFile = true;
            if (format != nullptr && format->getSize() >= 32)
            {
                const int mode = dwInt(format->getData(), 20);
                if (mode >= 2 && mode <= 4)
                {
                    r.loopStart = dwInt(format->getData(), 24);
                    r.loopEnd = dwInt(format->getData(), 28);
                    r.loopType = mode == 4 ? 1 : 0;
                }
                r.loopFromFile = mode < 1;   // one-shot or a loop given: not the file's
            }
            regions.push_back(std::move(r));
        }
        if (! regions.empty())
            break;   // a bank: its first program with zones
    }
    return emitRegions(regions, sink, progress, "DirectWave");
}

//==============================================================================
// Omnisphere soundsource (.zmap): zones whose samples are in <name>.db files
// next to it (a FileSystem index, then the files: WAVs and XMLs)

namespace
{
    struct OmniFiles { std::map<juce::String, juce::MemoryBlock> files; };

    bool readOmnisphereDb(const juce::File& file, OmniFiles& out)
    {
        juce::MemoryBlock data;
        if (! file.loadFileAsData(data))
            return false;
        const juce::String head(static_cast<const char*>(data.getData()), juce::jmin((size_t) 1 << 20, data.getSize()));
        const auto endTag = juce::String("</FileSystem>\n");
        const int end = head.indexOf(endTag);
        if (end < 0)
            return false;
        const size_t dataStart = (size_t) (end + endTag.length());
        auto index = juce::parseXML(head.substring(0, end + endTag.length()));
        if (index == nullptr)
            return false;
        std::function<void(const juce::XmlElement&)> walk = [&](const juce::XmlElement& e)
        {
            for (auto* c : e.getChildIterator())
            {
                if (c->hasTagName("FILE"))
                {
                    const auto offset = (size_t) c->getStringAttribute("offset").getLargeIntValue();
                    const auto size = (size_t) c->getStringAttribute("size").getLargeIntValue();
                    if (dataStart + offset + size <= data.getSize())
                        out.files[c->getStringAttribute("name")] = juce::MemoryBlock(static_cast<const char*>(data.getData()) + dataStart + offset, size);
                }
                else if (c->hasTagName("DIR"))
                    walk(*c);
            }
        };
        walk(*index);
        return true;
    }

    std::unique_ptr<juce::XmlElement> omniXml(const juce::MemoryBlock& data)
    {
        auto text = juce::String::createStringFromData(data.getData(), (int) data.getSize());
        text = text.replace("<!DOCTYPE s1 SYSTEM \"sbk:/style/dtd/document.dtd\">", "");
        return juce::parseXML(text.trim());
    }

    float omniHexFloat(const juce::String& hex, float fallback)
    {
        if (hex.trim().isEmpty())
            return fallback;
        const auto bits = (juce::uint32) hex.trim().getHexValue64();
        float f;
        std::memcpy(&f, &bits, 4);
        return std::isnan(f) ? fallback : f;
    }
}

juce::Result readOmnisphere(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    auto top = juce::parseXML(file.loadFileAsString().replace("<!DOCTYPE s1 SYSTEM \"sbk:/style/dtd/document.dtd\">", "").trim());
    if (top == nullptr || ! top->hasTagName("InstrumentMultisample"))
        return juce::Result::fail("This is not an Omnisphere soundsource (.zmap).");

    std::vector<Region> regions;
    juce::StringArray missing;
    for (auto* zel : top->getChildWithTagNameIterator("MultisampleZone"))
    {
        auto* soundGroup = zel->getChildByName("SoundGroupWithNames");
        if (soundGroup == nullptr)
            continue;
        const auto name = soundGroup->getStringAttribute("SampledInstrumentName");
        OmniFiles db;
        if (! readOmnisphereDb(file.getSiblingFile(name + ".db"), db))
        {
            missing.add(name + ".db");
            continue;
        }
        ZoneMapping base;
        base.keyLow = zel->getIntAttribute("MinPitch", 0);
        base.keyHigh = zel->getIntAttribute("MaxPitch", 127);
        base.velLow = juce::jmax(1, zel->getIntAttribute("MinVelocity", 1));
        base.velHigh = zel->getIntAttribute("MaxVelocity", 127);
        base.root = zel->getIntAttribute("HitKind", 60);
        const float volume = omniHexFloat(zel->getStringAttribute("Volume"), 1.0f);
        base.volumeDb = volume > 0 ? 20.0 * std::log10(volume) : -96.0;
        const float pitch = omniHexFloat(zel->getStringAttribute("Pitch"), 1.0f);
        base.tuneCents = pitch > 0 ? juce::roundToInt(-1200.0 * std::log2(pitch)) : 0;

        // The layers (round robin stacks) and their waveforms
        for (auto& [fileName, data] : db.files)
        {
            if (! fileName.endsWithIgnoreCase(".xml"))
                continue;
            auto doc = omniXml(data);
            if (doc == nullptr || ! doc->hasTagName("LayerHitStack"))
                continue;
            auto* hitVelocity = doc->getChildByName("HitVelocity");
            if (hitVelocity == nullptr)
                continue;
            const int waveforms = hitVelocity->getNumChildElements();
            for (auto* wave : hitVelocity->getChildWithTagNameIterator("SampleWaveform"))
            {
                const auto wavName = wave->getStringAttribute("AudioFilePath").replaceCharacter('\\', '/').fromLastOccurrenceOf("/", false, false);
                auto it = db.files.find(wavName);
                if (it == db.files.end())
                    continue;
                Region r;
                r.data = std::make_shared<juce::MemoryBlock>(it->second);
                r.dataKey = name + "/" + wavName;
                r.name = wavName.upToLastOccurrenceOf(".", false, false);
                r.zone = base;
                r.zone.root = wave->getIntAttribute("BaseNote", base.root);
                if (waveforms > 1)
                    r.zone.roundRobin = wave->getIntAttribute("RoundRobinSequenceNum", 0) + 1;
                r.zone.group = waveforms > 1 ? fileName.upToLastOccurrenceOf(".", false, false) : juce::String();
                regions.push_back(std::move(r));
            }
        }
    }
    if (regions.empty() && ! missing.isEmpty())
        return juce::Result::fail("The sample files of the soundsource are missing: " + missing.joinIntoString(", "));
    return emitRegions(regions, sink, progress, "Omnisphere");
}

} // namespace sampleworks::instruments
