/*
  ==============================================================================

    SamplerModel.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerModel.h"
#include "../Utils/InstrumentReaders.h"
#include "../Utils/NoteNames.h"
#include "../Utils/TempoInfo.h"
#include <algorithm>
#include <map>
#include <set>

namespace sampler
{

namespace ins = sampleworks::instruments;

void Zone::prepare()
{
    const auto total = (juce::int64) numFrames();
    if (loop.totalSamples != total)
    {
        // A new sample: the whole of it, the loop kept where it fits
        const bool on = loop.loopOn;
        const auto start = loop.loopStart, end = loop.loopEnd;
        loop = LoopEdit::makeInitial(total, on && end > start, start, end, false, 0, 0);
    }
    LoopEdit::normalise(loop);
    if (original.totalSamples != total)
        original = loop;
    // The wavetable: made once per sample and frame size (kept when other settings change)
    if (wavetableFrame <= 0 || sample == nullptr || numFrames() < wavetableFrame)
        wavetable.reset();
    else if (wavetable == nullptr || wavetable->source != sample.get() || wavetable->frameSize != wavetableFrame)
        wavetable = Wavetable::build(sample->audio, wavetableFrame, sample.get());
    // The formants, when they are to be kept: found once per sample
    if (! formant || isWavetable() || sample == nullptr || numFrames() < 4)
        formants.reset();
    else if (formants == nullptr || formants->source != sample.get())
        formants = FormantMap::build(sample->audio, sample->sampleRate, sample.get());

    crossfade.reset();
    if (sample != nullptr && loop.loopOn && loop.crossfade > 0)
    {
        auto fade = LoopEdit::renderCrossfade(sample->audio, loop);
        if (fade.getNumSamples() > 0)
            crossfade = std::make_shared<const juce::AudioBuffer<float>>(std::move(fade));
    }
}

int Program::roundRobinLength() const
{
    int n = 0;
    for (auto& z : zones)
        n = std::max(n, z.roundRobin);
    return n;
}

juce::StringArray loadableExtensions()
{
    auto extensions = ins::supportedExtensions();
    extensions.addArray({ "wav", "wave", "bwf", "aif", "aiff", "aifc", "flac", "ogg", "mp3", "caf", "m4a", "w64", "rf64" });
    return extensions;
}

bool canLoad(const juce::File& file)
{
    if (file.hasFileExtension("bin"))
        return file.getFileName().equalsIgnoreCase("PADCONF.BIN") || ins::isSrJv80Rom(file);
    return loadableExtensions().contains(file.getFileExtension().substring(1), true);
}

bool isWaveRom(const juce::File& file)
{
    return ins::isSrJv80Rom(file);
}

bool isAudioFile(const juce::File& file)
{
    static const juce::StringArray audio { "wav", "wave", "bwf", "aif", "aiff", "aifc", "flac", "ogg", "mp3", "caf", "m4a", "w64", "rf64" };
    return audio.contains(file.getFileExtension().substring(1), true);
}

juce::File siblingFile(const juce::File& file, int direction)
{
    const bool audio = isAudioFile(file);
    juce::Array<juce::File> files;
    for (const auto& entry : juce::RangedDirectoryIterator(file.getParentDirectory(), false, "*", juce::File::findFiles))
    {
        const auto& f = entry.getFile();
        if (! entry.isHidden() && canLoad(f) && isAudioFile(f) == audio)
            files.add(f);
    }
    if (! files.contains(file))
        files.add(file);   // moved or deleted: step from where it was
    if (files.size() < 2)
        return {};
    std::sort(files.begin(), files.end(), [](const juce::File& a, const juce::File& b)
    {
        return a.getFileName().compareNatural(b.getFileName()) < 0;
    });
    const int index = files.indexOf(file);
    return files[(index + (direction < 0 ? -1 : 1) + files.size()) % files.size()];
}

namespace
{
    std::shared_ptr<SampleData> toSampleData(ins::ExtractedSample& s)
    {
        auto data = std::make_shared<SampleData>();
        data->name = s.name;
        data->audio = std::move(s.audio);
        if (data->audio.getNumChannels() > 2)
            data->audio.setSize(2, data->audio.getNumSamples(), true);
        data->sampleRate = s.sampleRate > 0.0 ? s.sampleRate : 44100.0;
        data->bitsPerSample = s.bitsPerSample;
        return data;
    }

    /** The sample's details without its audio. */
    ins::ExtractedSample detailsOf(const ins::ExtractedSample& s)
    {
        ins::ExtractedSample d;
        d.zones = s.zones;
        d.name = s.name;
        d.sampleRate = s.sampleRate;
        d.bitsPerSample = s.bitsPerSample;
        d.rootNote = s.rootNote;
        d.fineTuneCents = s.fineTuneCents;
        d.loopStart = s.loopStart;
        d.loopEnd = s.loopEnd;
        d.loopType = s.loopType;
        d.loopCrossfade = s.loopCrossfade;
        return d;
    }

    Zone baseZone(const ins::ExtractedSample& s, std::shared_ptr<SampleData> data)
    {
        Zone z;
        z.sample = data;
        z.name = s.name;
        z.root = s.rootNote >= 0 ? s.rootNote : 60;
        z.tuneCents = -s.fineTuneCents;
        z.loop = LoopEdit::makeInitial(data->audio.getNumSamples(), s.loopStart >= 0 && s.loopEnd > s.loopStart,
                                       s.loopStart, s.loopEnd + 1, false, 0, 0);
        z.loop.crossfade = s.loopCrossfade;
        z.loopMode = s.loopType == 1 ? LoopMode::PingPong : LoopMode::Forward;
        z.bpm = (float) sampleworks::tempoFromFileName(s.name);
        return z;
    }
}

namespace
{
    bool isCycleLength(int length) { return length >= Wavetable::kMinFrameSize && length <= Wavetable::kMaxFrameSize; }
    bool loopsWhole(const LoopEdit::State& loop, int length) { return loop.loopOn && loop.loopStart <= 1 && loop.loopEnd >= length - 1; }
}

bool looksLikeSingleCycle(const SampleData& sample, const LoopEdit::State& loop)
{
    const int length = sample.audio.getNumSamples();
    if (! isCycleLength(length) || (loop.loopOn && ! loopsWhole(loop, length)))
        return false;
    const int tail = length / 8;
    const float peak = sample.audio.getMagnitude(0, length);
    return peak > 0.0f && sample.audio.getMagnitude(length - tail, tail) > 0.02f * peak;
}

void detectSingleCycle(Zone& zone)
{
    const int length = zone.numFrames();
    if (! isCycleLength(length) || ! loopsWhole(zone.loop, length) || zone.loopMode != LoopMode::Forward)
        return;
    // How far the cycle is from the root's pitch: beyond half a semitone, the loop
    // holds several cycles, or the zone transposes it
    const double rootFrequency = 440.0 * std::pow(2.0, (zone.root - 69) / 12.0);
    const double cents = 1200.0 * std::log2(zone.sample->sampleRate / length / rootFrequency) + zone.tuneCents;
    if (std::abs(cents) > 50.0)
        return;
    zone.wavetableFrame = length;
    zone.tuneCents = juce::roundToInt(cents);   // (a wavetable's root is exactly in tune)
}

void detectTempos(Program& program)
{
    // Zones whose sample states no tempo (nor its name): listened to, once a sample
    std::map<const SampleData*, float> found;
    for (auto& z : program.zones)
    {
        if (z.bpm > 0.0f || z.sample == nullptr || z.wavetableFrame > 0)
            continue;
        auto it = found.find(z.sample.get());
        if (it == found.end())
            it = found.emplace(z.sample.get(), (float) sampleworks::estimateTempo(z.sample->audio, z.sample->sampleRate)).first;
        z.bpm = it->second;
    }
}

void autoMap(std::vector<Zone*>& zones)
{
    // Zones without a known root get consecutive keys from C3
    int next = 60;
    for (auto* z : zones)
        if (z->root < 0)
            z->root = juce::jmin(127, next++);

    // Each root reaches half way to its neighbours; equal roots share the range (a layer)
    std::set<int> roots;
    for (auto* z : zones)
        roots.insert(z->root);
    for (auto* z : zones)
    {
        const auto it = roots.find(z->root);
        const auto above = std::next(it);
        z->keyLow = it == roots.begin() ? 0 : (*std::prev(it) + z->root) / 2 + 1;
        z->keyHigh = above == roots.end() ? 127 : (z->root + *above) / 2;
        z->velLow = 1;
        z->velHigh = 127;
    }
}

juce::Result loadProgram(const juce::File& file, Program& program, const std::function<void(double)>& progress, int romIndex)
{
    program = {};
    program.name = file.getFileNameWithoutExtension();
    if (! ins::supportedExtensions().contains(file.getFileExtension().substring(1), true))
        return addAudioFiles({ file }, program);

    std::vector<Zone> unmapped;
    auto result = ins::readInstrument(file, [&](ins::ExtractedSample& s)
    {
        if (s.audio.getNumSamples() <= 0)
            return true;
        const auto info = detailsOf(s);
        const auto& zoneMaps = info.zones;
        auto data = toSampleData(s);
        auto base = baseZone(info, data);
        if (zoneMaps.empty())
        {
            base.root = info.rootNote;
            unmapped.push_back(base);
            return true;
        }
        for (const auto& m : zoneMaps)
        {
            auto z = base;
            z.keyLow = juce::jlimit(0, 127, m.keyLow);
            z.keyHigh = juce::jlimit(z.keyLow, 127, m.keyHigh);
            z.velLow = juce::jlimit(1, 127, m.velLow);
            z.velHigh = juce::jlimit(z.velLow, 127, m.velHigh);
            if (m.root >= 0)
                z.root = m.root;
            z.tuneCents = m.tuneCents - info.fineTuneCents;
            z.volumeDb = (float) m.volumeDb;
            z.pan = (float) m.pan;
            z.roundRobin = m.roundRobin;
            z.group = m.group;
            program.zones.push_back(std::move(z));
        }
        return true;
    }, progress);

    // A wave ROM: only its multisample number romIndex (wrapping around)
    if (isWaveRom(file) && ! program.zones.empty())
    {
        juce::StringArray groups;
        for (auto& z : program.zones)
            groups.addIfNotAlreadyThere(z.group);
        program.sourceCount = groups.size();
        program.sourceIndex = ((romIndex % groups.size()) + groups.size()) % groups.size();
        const auto group = groups[program.sourceIndex];
        auto& zones = program.zones;
        zones.erase(std::remove_if(zones.begin(), zones.end(), [&](const Zone& z) { return z.group != group; }), zones.end());
        program.name << " " << group;
    }

    std::vector<Zone*> spread;
    for (auto& z : unmapped)
        spread.push_back(&z);
    autoMap(spread);
    for (auto& z : unmapped)
        program.zones.push_back(std::move(z));
    // No tempo from a sample's name: the instrument's name, else listening
    const auto nameTempo = (float) sampleworks::tempoFromFileName(file.getFileNameWithoutExtension());
    for (auto& z : program.zones)
    {
        detectSingleCycle(z);
        z.prepare();
        if (z.bpm <= 0.0f)
            z.bpm = nameTempo;
    }
    detectTempos(program);
    if (program.zones.empty())
        return result.failed() ? result : juce::Result::fail("The file contains no samples.");
    return juce::Result::ok();
}

juce::Result addAudioFiles(const juce::Array<juce::File>& files, Program& program)
{
    std::vector<Zone> added;
    juce::StringArray failed;
    for (auto& file : files)
    {
        ins::ExtractedSample s;
        if (! ins::loadAudioFile(file, s) || s.audio.getNumSamples() <= 0)
        {
            failed.add(file.getFileName());
            continue;
        }
        s.name = file.getFileNameWithoutExtension();
        const auto info = detailsOf(s);
        auto data = toSampleData(s);
        auto z = baseZone(info, data);
        // The note in the file's name; else the one in its metadata
        z.root = sampleworks::noteFromFileName(s.name);
        if (z.root < 0)
            z.root = info.rootNote;
        // The tempo the file states (ACID, iXML, tags) or its name gives
        const auto tempo = sampleworks::readTempoInfo(file, data->audio.getNumSamples() / data->sampleRate);
        // A wavetable (its frame size in the file): single cycles, no tempo, no loop
        z.sourceFile = file.getFullPathName();
        z.wavetableFrame = wavetableFrameSizeOf(file);
        if (z.wavetableFrame > 0)
            z.loop.loopOn = false;
        else if (looksLikeSingleCycle(*data, z.loop))
        {
            // One cycle: an oscillator, in tune as it is (looped, for when Wavetable is switched off)
            const int length = data->audio.getNumSamples();
            z.wavetableFrame = length;
            z.tuneCents = 0;
            z.loop = LoopEdit::makeInitial(length, true, 0, length, false, 0, 0);
        }
        else if (tempo.isValid())
            z.bpm = (float) tempo.bpm;
        added.push_back(std::move(z));
    }
    std::vector<Zone*> spread;
    for (auto& z : added)
        spread.push_back(&z);
    autoMap(spread);
    if (! program.zones.empty())
        for (auto* z : spread)
            z->keyLow = z->keyHigh = z->root;   // added to a mapping: its root key only
    for (auto& z : added)
    {
        z.prepare();
        program.zones.push_back(std::move(z));
    }
    detectTempos(program);
    if (added.empty())
        return juce::Result::fail("Could not read " + failed.joinIntoString(", "));
    return juce::Result::ok();
}

//==============================================================================
// State

namespace
{
    juce::MemoryBlock encodeAudio(const SampleData& s)
    {
        // FLAC (lossless; 16 or 24 bits as the source). The true sample rate is
        // stored beside it, so the FLAC header gets a standard one.
        // FLAC cannot hold peaks over 0 dB (merged samples can have them): raw float then.
        juce::MemoryBlock block;
        if (s.audio.getMagnitude(0, s.audio.getNumSamples()) <= 1.0f)
        {
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream>(block, false);
            juce::FlacAudioFormat flac;
            auto writer = flac.createWriterFor(stream, juce::AudioFormatWriterOptions()
                                                           .withSampleRate(48000.0)
                                                           .withNumChannels(s.audio.getNumChannels())
                                                           .withBitsPerSample(s.bitsPerSample <= 16 ? 16 : 24)
                                                           .withQualityOptionIndex(5));
            if (writer != nullptr)
            {
                writer->writeFromAudioSampleBuffer(s.audio, 0, s.audio.getNumSamples());
                writer.reset();
                return block;
            }
        }
        // Raw float
        block.reset();
        juce::MemoryOutputStream raw(block, false);
        raw.writeString("RAWF");
        raw.writeInt(s.audio.getNumChannels());
        raw.writeInt(s.audio.getNumSamples());
        for (int ch = 0; ch < s.audio.getNumChannels(); ++ch)
            raw.write(s.audio.getReadPointer(ch), sizeof(float) * (size_t) s.audio.getNumSamples());
        return block;
    }

    bool decodeAudio(const juce::MemoryBlock& block, SampleData& s)
    {
        if (block.getSize() > 12 && std::memcmp(block.getData(), "RAWF", 4) == 0)
        {
            juce::MemoryInputStream in(block, false);
            in.readString();
            const int channels = in.readInt(), frames = in.readInt();
            if (channels < 1 || channels > 2 || frames < 0)
                return false;
            s.audio.setSize(channels, frames);
            for (int ch = 0; ch < channels; ++ch)
                in.read(s.audio.getWritePointer(ch), (int) sizeof(float) * frames);
            return true;
        }
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::AudioFormatReader> reader(flac.createReaderFor(new juce::MemoryInputStream(block, false), true));
        if (reader == nullptr)
            return false;
        s.audio.setSize((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read(&s.audio, 0, (int) reader->lengthInSamples, 0, true, true);
        return true;
    }
}

juce::ValueTree toValueTree(const Program& program)
{
    juce::ValueTree tree("Program");
    tree.setProperty("name", program.name, nullptr);
    tree.setProperty("source", program.sourceFile, nullptr);
    tree.setProperty("sourceIndex", program.sourceIndex, nullptr);
    tree.setProperty("sourceCount", program.sourceCount, nullptr);
    std::map<const SampleData*, int> indexes;
    juce::ValueTree samples("Samples");
    for (auto& z : program.zones)
    {
        if (z.sample == nullptr || indexes.count(z.sample.get()) != 0)
            continue;
        const int index = (int) indexes.size();
        indexes[z.sample.get()] = index;
        juce::ValueTree s("Sample");
        s.setProperty("name", z.sample->name, nullptr);
        s.setProperty("rate", z.sample->sampleRate, nullptr);
        s.setProperty("bits", z.sample->bitsPerSample, nullptr);
        s.setProperty("audio", encodeAudio(*z.sample), nullptr);
        samples.appendChild(s, nullptr);
    }
    tree.appendChild(samples, nullptr);
    juce::ValueTree zones("Zones");
    for (auto& z : program.zones)
    {
        if (z.sample == nullptr)
            continue;
        juce::ValueTree v("Zone");
        v.setProperty("sample", indexes[z.sample.get()], nullptr);
        v.setProperty("name", z.name, nullptr);
        v.setProperty("keyLow", z.keyLow, nullptr);
        v.setProperty("keyHigh", z.keyHigh, nullptr);
        v.setProperty("velLow", z.velLow, nullptr);
        v.setProperty("velHigh", z.velHigh, nullptr);
        v.setProperty("root", z.root, nullptr);
        v.setProperty("tune", z.tuneCents, nullptr);
        v.setProperty("volume", z.volumeDb, nullptr);
        v.setProperty("pan", z.pan, nullptr);
        v.setProperty("rr", z.roundRobin, nullptr);
        v.setProperty("group", z.group, nullptr);
        v.setProperty("start", (juce::int64) z.loop.sampleStart, nullptr);
        v.setProperty("end", (juce::int64) z.loop.sampleEnd, nullptr);
        v.setProperty("loopOn", z.loop.loopOn, nullptr);
        v.setProperty("loopStart", (juce::int64) z.loop.loopStart, nullptr);
        v.setProperty("loopEnd", (juce::int64) z.loop.loopEnd, nullptr);
        v.setProperty("crossfade", (juce::int64) z.loop.crossfade, nullptr);
        v.setProperty("curve", (int) z.loop.curve, nullptr);
        v.setProperty("loopMode", (int) z.loopMode, nullptr);
        v.setProperty("formant", z.formant, nullptr);
        v.setProperty("origStart", (juce::int64) z.original.sampleStart, nullptr);
        v.setProperty("origEnd", (juce::int64) z.original.sampleEnd, nullptr);
        v.setProperty("origLoopOn", z.original.loopOn, nullptr);
        v.setProperty("origLoopStart", (juce::int64) z.original.loopStart, nullptr);
        v.setProperty("origLoopEnd", (juce::int64) z.original.loopEnd, nullptr);
        v.setProperty("origCrossfade", (juce::int64) z.original.crossfade, nullptr);
        v.setProperty("stretch", z.stretch, nullptr);
        v.setProperty("bpm", z.bpm, nullptr);
        v.setProperty("wavetable", z.wavetableFrame, nullptr);
        v.setProperty("source", z.sourceFile, nullptr);
        zones.appendChild(v, nullptr);
    }
    tree.appendChild(zones, nullptr);
    return tree;
}

std::shared_ptr<Program> fromValueTree(const juce::ValueTree& tree)
{
    if (! tree.hasType("Program"))
        return nullptr;
    auto program = std::make_shared<Program>();
    program->name = tree["name"].toString();
    program->sourceFile = tree["source"].toString();
    program->sourceIndex = tree["sourceIndex"];
    program->sourceCount = tree["sourceCount"];
    std::vector<std::shared_ptr<SampleData>> samples;
    for (auto s : tree.getChildWithName("Samples"))
    {
        auto data = std::make_shared<SampleData>();
        data->name = s["name"].toString();
        data->sampleRate = (double) s.getProperty("rate", 44100.0);
        data->bitsPerSample = (int) s.getProperty("bits", 24);
        if (auto* block = s["audio"].getBinaryData())
            decodeAudio(*block, *data);
        samples.push_back(data);
    }
    for (auto v : tree.getChildWithName("Zones"))
    {
        const int index = v["sample"];
        if (index < 0 || index >= (int) samples.size() || samples[(size_t) index]->audio.getNumSamples() == 0)
            continue;
        Zone z;
        z.sample = samples[(size_t) index];
        z.name = v["name"].toString();
        z.keyLow = v["keyLow"]; z.keyHigh = v["keyHigh"];
        z.velLow = v["velLow"]; z.velHigh = v["velHigh"];
        z.root = v["root"]; z.tuneCents = v["tune"];
        z.volumeDb = (float) (double) v["volume"]; z.pan = (float) (double) v["pan"];
        z.roundRobin = v["rr"]; z.group = v["group"].toString();
        z.loop.totalSamples = z.numFrames();
        z.loop.sampleStart = (juce::int64) v["start"];
        z.loop.sampleEnd = (juce::int64) v["end"];
        z.loop.loopOn = (bool) v["loopOn"];
        z.loop.loopStart = (juce::int64) v["loopStart"];
        z.loop.loopEnd = (juce::int64) v["loopEnd"];
        z.loop.crossfade = (juce::int64) v["crossfade"];
        z.loop.curve = (LoopRecipe::CrossfadeCurve) (int) v["curve"];
        z.loopMode = (LoopMode) (int) v["loopMode"];
        z.formant = (bool) v["formant"];
        if (v.hasProperty("origEnd"))
        {
            z.original = z.loop;
            z.original.totalSamples = z.numFrames();
            z.original.sampleStart = (juce::int64) v["origStart"];
            z.original.sampleEnd = (juce::int64) v["origEnd"];
            z.original.loopOn = (bool) v["origLoopOn"];
            z.original.loopStart = (juce::int64) v["origLoopStart"];
            z.original.loopEnd = (juce::int64) v["origLoopEnd"];
            z.original.crossfade = (juce::int64) v["origCrossfade"];
            LoopEdit::normalise(z.original);
        }
        z.stretch = (bool) v["stretch"];
        z.bpm = (float) (double) v["bpm"];
        z.wavetableFrame = (int) v.getProperty("wavetable", 0);
        z.sourceFile = v.getProperty("source", {}).toString();
        z.prepare();
        program->zones.push_back(std::move(z));
    }
    return program;
}

} // namespace sampler
