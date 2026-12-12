/*
  ==============================================================================

    InstrumentWritersMore.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    Writers of DecentSampler, TAL-Sampler, 1010music blackbox, Synthstrom
    Deluge and Bliss instruments, after the corresponding creators of
    ConvertWithMoss by Jürgen Moßgraber (https://github.com/git-moss/
    ConvertWithMoss, LGPL-3.0), conveyed here under the GPL-3.0 as LGPL-3.0
    section 2 allows.

  ==============================================================================
*/

#include "InstrumentWriters.h"
#include "InstrumentWritersMore.h"
#include "../Utils/InstrumentReaders.h"
#include <map>
#include <set>

namespace sampleworks::instrument::writers
{

using namespace detail;

namespace more
{

bool loadAudio(const juce::File& file, juce::AudioBuffer<float>& audio, double& sampleRate)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(file));
    if (r == nullptr || r->lengthInSamples <= 0 || r->lengthInSamples > (1 << 30))
        return false;
    audio.setSize((int) r->numChannels, (int) r->lengthInSamples);
    r->read(&audio, 0, (int) r->lengthInSamples, 0, true, true);
    sampleRate = r->sampleRate;
    return true;
}

juce::AudioBuffer<float> resample(const juce::AudioBuffer<float>& in, double fromRate, double toRate)
{
    if (std::abs(fromRate - toRate) < 0.5 || fromRate <= 0.0)
        return in;
    const double ratio = fromRate / toRate;
    const int outLength = juce::jmax(1, (int) std::floor(in.getNumSamples() / ratio));
    juce::AudioBuffer<float> out(in.getNumChannels(), outLength);
    for (int ch = 0; ch < in.getNumChannels(); ++ch)
    {
        juce::WindowedSincInterpolator interpolator;
        // The input is read a little past its end: pad it with silence
        std::vector<float> padded((size_t) in.getNumSamples() + 256, 0.0f);
        std::memcpy(padded.data(), in.getReadPointer(ch), sizeof(float) * (size_t) in.getNumSamples());
        interpolator.process(ratio, padded.data(), out.getWritePointer(ch), outLength);
    }
    return out;
}

std::map<juce::String, const Zone*> firstZoneOfSample(const Instrument& instrument)
{
    std::map<juce::String, const Zone*> first;
    for (auto& z : instrument.zones)
        first.emplace(z.sample.getFullPathName(), &z);
    return first;
}

juce::Result writeWavWithZone(const juce::File& source, const Zone& zone, const juce::File& destination)
{
    instruments::ExtractedSample s;
    if (! instruments::loadAudioFile(source, s))
        return juce::Result::fail("The sample " + source.getFullPathName() + " cannot be read.");
    // The sample's pitch (root note and fraction) is the zone's root less its tuning
    const int pitch = zone.root * 100 - zone.tuneCents;
    s.rootNote = juce::jlimit(0, 127, (int) std::floor(pitch / 100.0));
    s.fineTuneCents = juce::jlimit(0, 99, pitch - s.rootNote * 100);
    s.loopStart = zone.hasLoop() ? zone.loopStart : -1;
    s.loopEnd = zone.hasLoop() ? zone.loopEnd : -1;
    s.loopType = zone.loopType;
    return instruments::writeSampleAsWav(s, destination);
}

juce::String xmlText(const juce::XmlElement& root, bool standalone)
{
    auto format = juce::XmlElement::TextFormat().withoutHeader();
    juce::String text = standalone ? "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n"
                                   : "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    return text + root.toString(format);
}

} // namespace more

using namespace more;

//==============================================================================
// DecentSampler: a .dspreset with the samples in a folder next to it

juce::Result writeDecentSampler(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);
    const auto folderName = safeName(destination.getFileNameWithoutExtension()) + " samples";
    auto result = copySamples(set, destination.getSiblingFile(folderName));
    if (result.failed())
        return result;

    juce::XmlElement top("DecentSampler");
    top.setAttribute("minVersion", "1.11");
    auto* groups = top.createNewChildElement("groups");
    juce::StringArray groupNames;
    for (auto& z : instrument.zones)
        groupNames.addIfNotAlreadyThere(z.group);
    const int rrLength = instrument.roundRobinLength();

    for (int g = 0; g < groupNames.size(); ++g)
    {
        auto* group = groups->createNewChildElement("group");
        group->setAttribute("name", groupNames[g].isNotEmpty() ? groupNames[g] : "Group " + juce::String(g + 1));
        bool hasRoundRobin = false;
        for (auto& z : instrument.zones)
            hasRoundRobin |= z.group == groupNames[g] && z.roundRobin > 0;
        if (hasRoundRobin && rrLength > 1)
        {
            group->setAttribute("seqMode", "round_robin");
            group->setAttribute("seqLength", rrLength);
        }
        for (auto& z : instrument.zones)
        {
            if (z.group != groupNames[g])
                continue;
            auto* s = group->createNewChildElement("sample");
            s->setAttribute("path", folderName + "/" + set.nameOf(z));
            s->setAttribute("rootNote", z.root);
            s->setAttribute("loNote", z.keyLow);
            s->setAttribute("hiNote", z.keyHigh);
            s->setAttribute("loVel", z.velLow);
            s->setAttribute("hiVel", z.velHigh);
            s->setAttribute("volume", juce::String(z.volumeDb, 2) + "dB");
            s->setAttribute("pan", juce::roundToInt(z.pan * 100.0));
            if (z.tuneCents != 0)
                s->setAttribute("tuning", juce::String(z.tuneCents / 100.0, 2));
            if (hasRoundRobin && rrLength > 1)
                s->setAttribute("seqPosition", juce::jmax(1, z.roundRobin));
            if (z.hasLoop())
            {
                s->setAttribute("loopEnabled", "true");
                s->setAttribute("loopStart", z.loopStart);
                s->setAttribute("loopEnd", z.loopEnd);
            }
            else
                s->setAttribute("loopEnabled", "false");
        }
    }
    auto* ui = top.createNewChildElement("ui");
    ui->setAttribute("width", 812);
    ui->setAttribute("height", 375);
    ui->createNewChildElement("tab")->setAttribute("name", "main");
    top.createNewChildElement("effects");

    if (! destination.replaceWithText(xmlText(top, false)))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

//==============================================================================
// TAL-Sampler: a .talsmpl with up to 4 layers (the groups)

juce::Result writeTalSampler(const Instrument& instrument, const juce::File& destination)
{
    const SampleSet set(instrument);
    const auto folderName = safeName(destination.getFileNameWithoutExtension()) + " samples";
    auto result = copySamples(set, destination.getSiblingFile(folderName));
    if (result.failed())
        return result;

    static const char* layers[] = { "a", "b", "c", "d" };
    juce::StringArray groupNames;
    for (auto& z : instrument.zones)
        groupNames.addIfNotAlreadyThere(z.group);

    // A zone reaches +2.1 dB: the main volume carries what is above
    double loudest = -96.0;
    for (auto& z : instrument.zones)
        loudest = juce::jmax(loudest, z.volumeDb);
    const double gainAbove = juce::jlimit(0.0, 12.0, loudest - 2.1);

    juce::XmlElement top("tal");
    top.setAttribute("curprogram", "0");
    top.setAttribute("version", "12");
    auto* program = top.createNewChildElement("programs")->createNewChildElement("program");
    program->setAttribute("programname", instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension());
    program->setAttribute("numvoices", "1.0");
    program->setAttribute("volume", juce::String(std::pow(10.0, gainAbove / 40.0) / 2.0, 6));

    for (int layer = 0; layer < juce::jmin(4, groupNames.size()); ++layer)
    {
        const juce::String l = layers[layer];
        program->setAttribute("sampleenabled" + l, "1.0");
        auto* multisamples = program->createNewChildElement("samplelayer" + juce::String(layer))->createNewChildElement("multisamples");
        bool fineSet = false;
        for (auto& z : instrument.zones)
        {
            // Groups beyond the fourth join the last layer
            const int g = groupNames.indexOf(z.group);
            if (juce::jmin(g, 3) != layer)
                continue;
            auto* s = multisamples->createNewChildElement("multisample");
            s->setAttribute("url", folderName + "/" + set.nameOf(z));
            s->setAttribute("volume", juce::String(juce::jlimit(0.0, 1.0, 0.7843 * std::pow(10.0, (z.volumeDb - gainAbove) / 20.0)), 6));
            s->setAttribute("pan", juce::String((z.pan + 1.0) / 2.0, 4));
            s->setAttribute("startsample", 0);
            s->setAttribute("reverse", 0);
            const double tune = z.tuneCents / 100.0;
            const int semitones = (int) std::round(tune);
            const int transpose = juce::jlimit(-24, 24, semitones);
            const int detune = juce::jlimit(-24, 24, semitones - transpose);
            s->setAttribute("transpose", juce::String((transpose + 24.0) / 48.0, 4));
            s->setAttribute("detune", juce::String((detune + 24.0) / 48.0, 4));
            if (! fineSet && std::abs(tune - semitones) > 0.004)
            {
                // The fine tuning belongs to the layer (its first zone's)
                program->setAttribute("samplefinetune" + l, juce::String((tune - semitones + 1.0) / 2.0, 4));
                fineSet = true;
            }
            s->setAttribute("track", 1);
            s->setAttribute("rootkey", z.root);
            s->setAttribute("lowkey", z.keyLow);
            s->setAttribute("highkey", z.keyHigh);
            s->setAttribute("velocitystart", z.velLow);
            s->setAttribute("velocityend", z.velHigh);
            s->setAttribute("loopenabled", z.hasLoop() ? 1 : 0);
            if (z.hasLoop())
            {
                s->setAttribute("loopstartsample", z.loopStart);
                s->setAttribute("loopendsample", z.loopEnd);
                s->setAttribute("pingpongloop", z.loopType == 1 ? 1 : 0);
            }
            s->setAttribute("fadeinsamples", "0.0");
            s->setAttribute("isromsample", 0);
            s->setAttribute("slice", 0);
            s->setAttribute("phaseinverse", 0);
            s->setAttribute("stereoinverse", 1);
            s->setAttribute("mutegroup", 0);
        }
    }

    if (! destination.replaceWithText(xmlText(top, true)))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

//==============================================================================
// 1010music blackbox: a preset folder with preset.xml and the samples

juce::Result writeBlackbox(const Instrument& instrument, const juce::File& destination)
{
    // The preset is a folder (named as chosen) with preset.xml in it
    const auto presetName = safeName(destination.getFileNameWithoutExtension());
    const auto folder = destination.getParentDirectory().getChildFile(presetName);
    if (! folder.createDirectory().wasOk())
        return juce::Result::fail("Could not create " + folder.getFullPathName());

    // The samples, with their pitch and loop in the WAV (the blackbox reads
    // them there): one WAV per sample and pitch, so zones which play a sample
    // at different tunings each get theirs
    const SampleSet set(instrument);
    std::map<juce::String, juce::String> wavOf;   // sample|pitch|loop -> file name
    std::set<juce::String> usedNames;
    std::vector<juce::String> zoneWav;
    for (auto& z : instrument.zones)
    {
        const auto key = z.sample.getFullPathName() + "|" + juce::String(z.root * 100 - z.tuneCents)
                         + "|" + juce::String(z.loopStart) + "|" + juce::String(z.loopEnd) + "|" + juce::String(z.loopType);
        if (wavOf.count(key) == 0)
        {
            const auto base = juce::File::createFileWithoutCheckingPath(set.nameOf(z)).getFileNameWithoutExtension();
            auto name = base + ".wav";
            for (int n = 2; usedNames.count(name.toLowerCase()) != 0; ++n)
                name = base + " " + juce::String(n) + ".wav";
            usedNames.insert(name.toLowerCase());
            auto result = writeWavWithZone(z.sample, z, folder.getChildFile(name));
            if (result.failed())
                return result;
            wavOf[key] = name;
        }
        zoneWav.push_back(wavOf[key]);
    }

    static const char* multisampleParams[][2] = {
        { "gaindb", "0" }, { "pitch", "0" }, { "panpos", "0" }, { "samtrigtype", "1" }, { "loopmode", "0" },
        { "loopmodes", "0" }, { "lfowave", "4" }, { "lforate", "845" }, { "lfoamount", "0" }, { "reverse", "0" },
        { "cellmode", "0" }, { "envattack", "0" }, { "envdecay", "0" }, { "envsus", "1000" }, { "envrel", "103" },
        { "samstart", "0" }, { "samlen", "0" }, { "loopstart", "0" }, { "loopend", "0" }, { "quantsize", "3" },
        { "synctype", "5" }, { "actslice", "1" }, { "outputbus", "0" }, { "polymode", "5" }, { "slicestepmode", "0" },
        { "chokegrp", "0" }, { "dualfilcutoff", "0" }, { "rootnote", "0" }, { "beatcount", "0" }, { "fx1send", "0" },
        { "fx2send", "0" }, { "multisammode", "1" }, { "playthru", "0" }, { "slicerquantsize", "13" },
        { "slicersync", "0" }, { "padnote", "0" }, { "loopfadeamt", "0" }, { "grainsize", "0" }, { "graincount", "3" },
        { "gainspreadten", "0" }, { "grainreadspeed", "1000" }, { "recpresetlen", "0" }, { "recquant", "3" },
        { "recinput", "0" }, { "recusethres", "0" }, { "recthresh", "-20000" }, { "recmonoutbus", "0" }, { "midimode", "1" },
        { "interpqual", "1" } };
    static const char* emptyParams[][2] = {
        { "gaindb", "0" }, { "reverse", "0" }, { "cellmode", "0" }, { "envattack", "0" }, { "envdecay", "0" },
        { "envsus", "1000" }, { "envrel", "200" }, { "velamount", "0" }, { "samstart", "0" }, { "samlen", "0" },
        { "quantsize", "3" }, { "synctype", "5" }, { "slicersync", "0" }, { "slicestepmode", "0" }, { "beatcount", "0" },
        { "fx1send", "0" }, { "fx2send", "0" }, { "playthru", "0" }, { "slicerquantsize", "13" }, { "deftemplate", "1" },
        { "recpresetlen", "0" }, { "recquant", "3" }, { "recinput", "0" }, { "recusethres", "0" },
        { "recthresh", "-20000" }, { "recmonoutbus", "0" }, { "mute", "0" }, { "pitch", "0" }, { "dualfilcutoff", "0" },
        { "res", "500" }, { "panpos", "0" }, { "samtrigtype", "0" }, { "polymode", "0" }, { "polymodeslice", "0" },
        { "chokegrp", "0" }, { "midimode", "0" }, { "midioutchan", "0" }, { "padnote", "0" }, { "rootnote", "0" },
        { "interpqual", "1" } };

    juce::XmlElement top("document");
    auto* session = top.createNewChildElement("session");
    session->setAttribute("version", "1");
    const auto presetPath = "\\Presets\\" + presetName;
    for (int slot = 0; slot < 16; ++slot)
    {
        auto* cell = session->createNewChildElement("cell");
        cell->setAttribute("row", slot / 4);
        cell->setAttribute("column", slot % 4);
        cell->setAttribute("layer", 0);
        cell->setAttribute("filename", slot == 0 ? presetPath : juce::String());
        cell->setAttribute("type", slot == 0 ? "sample" : "samtempl");
        auto* params = cell->createNewChildElement("params");
        if (slot == 0)
            for (auto& kv : multisampleParams) params->setAttribute(kv[0], kv[1]);
        else
            for (auto& kv : emptyParams) params->setAttribute(kv[0], kv[1]);
    }
    int row = 0;
    for (size_t zi = 0; zi < instrument.zones.size(); ++zi)
    {
        const auto& z = instrument.zones[zi];
        auto* cell = session->createNewChildElement("cell");
        cell->setAttribute("filename", presetPath + "\\" + zoneWav[zi]);
        cell->setAttribute("row", row++);
        cell->setAttribute("type", "asset");
        auto* p = cell->createNewChildElement("params");
        p->setAttribute("asssrcrow", 0);
        p->setAttribute("asssrccol", 0);
        p->setAttribute("reverse", 0);
        p->setAttribute("rootnote", z.root);
        p->setAttribute("keyrangebottom", z.keyLow);
        p->setAttribute("keyrangetop", z.keyHigh);
        p->setAttribute("velrangebottom", z.velLow);
        p->setAttribute("velrangetop", z.velHigh);
        if (! z.hasLoop())
            p->setAttribute("samtrigtype", 0);
    }

    auto presetFile = folder.getChildFile("preset.xml");
    if (! presetFile.replaceWithText(xmlText(top, true)))
        return juce::Result::fail("Could not write " + presetFile.getFullPathName());
    return juce::Result::ok();
}

//==============================================================================
// Synthstrom Deluge: a synth (SYNTHS/name.xml) with the samples in SAMPLES/name

juce::Result writeDeluge(const Instrument& instrument, const juce::File& destination)
{
    // The samples go to SAMPLES on the card: next to SYNTHS (or KITS) when
    // the preset is saved there, else next to the preset
    const auto presetFolder = destination.getParentDirectory();
    const bool inPresetFolder = presetFolder.getFileName().equalsIgnoreCase("SYNTHS") || presetFolder.getFileName().equalsIgnoreCase("KITS");
    const auto cardRoot = inPresetFolder ? presetFolder.getParentDirectory() : presetFolder;
    const auto name = safeName(destination.getFileNameWithoutExtension());
    const auto relativeFolder = "SAMPLES/" + name;

    // One sample per key: the loudest velocity layer, first in a round robin
    std::vector<const Zone*> zones;
    for (auto& z : instrument.zones)
        if (z.roundRobin <= 1)
            zones.push_back(&z);
    std::sort(zones.begin(), zones.end(), [](const Zone* a, const Zone* b)
              { return a->keyLow != b->keyLow ? a->keyLow < b->keyLow : a->velHigh > b->velHigh; });
    std::vector<const Zone*> ranges;
    for (auto* z : zones)
        if (ranges.empty() || z->keyLow > ranges.back()->keyHigh)
            ranges.push_back(z);
    if (ranges.empty())
        return juce::Result::fail("The instrument has no zones.");

    SampleSet set(instrument);
    auto result = copySamples(set, cardRoot.getChildFile(relativeFolder));
    if (result.failed())
        return result;

    auto hex = [](juce::int64 v) { return "0x" + juce::String::toHexString((juce::uint32) (v & 0xFFFFFFFF)).toUpperCase().paddedLeft('0', 8); };
    auto text = [](juce::XmlElement* parent, const juce::String& tag, const juce::String& value)
    {
        parent->createNewChildElement(tag)->addTextElement(value);
    };

    juce::XmlElement sound("sound");
    sound.setAttribute("firmwareVersion", "4.1.0-alpha");
    sound.setAttribute("earliestCompatibleFirmware", "4.1.0-alpha");
    auto* osc1 = sound.createNewChildElement("osc1");
    bool anyLoop = false;
    for (auto* z : ranges)
        anyLoop |= z->hasLoop();
    text(osc1, "type", "sample");
    text(osc1, "loopMode", anyLoop ? "2" : "0");
    text(osc1, "reversed", "0");
    text(osc1, "timeStretchEnable", "0");
    text(osc1, "timeStretchAmount", "0");

    auto writeZone = [&](juce::XmlElement* parent, const Zone& z, int topNote)
    {
        if (topNote >= 0)
            text(parent, "rangeTopNote", juce::String(topNote));
        text(parent, "fileName", relativeFolder + "/" + set.nameOf(z));
        const double semitones = 60.0 - (z.root + z.tuneCents / 100.0);
        int transpose = (int) semitones;
        int cents = juce::roundToInt((semitones - transpose) * 100.0);
        if (cents <= -100) { transpose -= 1; cents += 100; }
        if (cents >= 100) { transpose += 1; cents -= 100; }
        text(parent, "transpose", juce::String(transpose));
        text(parent, "cents", juce::String(cents));
        auto* zone = parent->createNewChildElement("zone");
        text(zone, "startSamplePos", "0");
        text(zone, "endSamplePos", juce::String(lengthOf(z.sample)));
        if (z.hasLoop())
        {
            text(zone, "startLoopPos", juce::String(z.loopStart));
            text(zone, "endLoopPos", juce::String(z.loopEnd + 1));
        }
    };
    if (ranges.size() == 1)
        writeZone(osc1, *ranges.front(), -1);
    else
    {
        auto* sampleRanges = osc1->createNewChildElement("sampleRanges");
        for (size_t i = 0; i < ranges.size(); ++i)
        {
            // A range reaches up to the next one's start; the last one to the top
            const int topNote = i + 1 < ranges.size() ? ranges[i + 1]->keyLow - 1 : -1;
            writeZone(sampleRanges->createNewChildElement("sampleRange"), *ranges[i], topNote);
        }
    }
    text(sound.createNewChildElement("osc2"), "type", "square");
    text(&sound, "polyphonic", "poly");
    text(&sound, "voicePriority", "1");
    text(&sound, "mode", "subtractive");
    text(&sound, "lpfMode", "24dB");
    auto* unison = sound.createNewChildElement("unison");
    text(unison, "num", "1");
    text(unison, "detune", "8");
    auto* params = sound.createNewChildElement("defaultParams");
    text(params, "oscAVolume", hex(0x7FFFFFFF));
    text(params, "oscBVolume", hex(0x80000000LL));
    text(params, "volume", hex(0x3504F334));
    text(params, "pan", hex(0));
    text(params, "lpfFrequency", hex(0x7FFFFFFF));
    text(params, "lpfResonance", hex(0x80000000LL));
    text(params, "hpfFrequency", hex(0x80000000LL));
    text(params, "hpfResonance", hex(0x80000000LL));
    auto* envelope = params->createNewChildElement("envelope1");
    text(envelope, "attack", hex(0x80000000LL));
    text(envelope, "decay", hex(0xE6666654LL));
    text(envelope, "sustain", hex(0x7FFFFFFF));
    text(envelope, "release", hex(0x80000000LL));
    auto* cable = params->createNewChildElement("patchCables")->createNewChildElement("patchCable");
    text(cable, "source", "velocity");
    text(cable, "destination", "volume");
    text(cable, "amount", hex(0x3FFFFFE8));

    if (! destination.replaceWithText(xmlText(sound, false)))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

//==============================================================================
// Bliss: a .zbp zip with program.xml and each zone as FLAC at 44.1 kHz

juce::Result writeBliss(const Instrument& instrument, const juce::File& destination)
{
    constexpr double kRate = 44100.0;
    const int rrLength = instrument.roundRobinLength();
    juce::ZipFile::Builder zip;

    juce::XmlElement program("program");
    program.setAttribute("version", 0x31400);
    program.setAttribute("name", instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension());
    auto* zonesEl = program.createNewChildElement("zones");

    std::map<juce::String, std::pair<juce::AudioBuffer<float>, double>> audioCache;
    int index = 0;
    for (auto& z : instrument.zones)
    {
        auto key = z.sample.getFullPathName();
        if (audioCache.count(key) == 0)
        {
            juce::AudioBuffer<float> audio;
            double rate = 0;
            if (! loadAudio(z.sample, audio, rate))
                return juce::Result::fail("The sample " + z.sample.getFullPathName() + " cannot be read.");
            audioCache[key] = { resample(audio, rate, kRate), rate };
        }
        const auto& [audio, sourceRate] = audioCache[key];
        const double scale = kRate / sourceRate;

        // The zone's audio as FLAC
        juce::MemoryBlock flacData;
        {
            juce::FlacAudioFormat flac;
            auto out = std::make_unique<juce::MemoryOutputStream>(flacData, false);
            std::unique_ptr<juce::OutputStream> stream(out.release());
            auto writer = flac.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(kRate)
                                                           .withNumChannels(audio.getNumChannels()).withBitsPerSample(24));
            if (writer == nullptr || ! writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()))
                return juce::Result::fail("Could not encode " + z.sample.getFileName() + " as FLAC.");
        }
        zip.addEntry(new juce::MemoryInputStream(flacData, true), 0,
                     juce::String::formatted("program_000/zone_%03d.flac", index), juce::Time::getCurrentTime());

        auto* zel = zonesEl->createNewChildElement("zone");
        zel->setAttribute("name", z.sample.getFileNameWithoutExtension() + ".wav");
        zel->setAttribute("path", "");
        zel->setAttribute("num_samples", audio.getNumSamples());
        zel->setAttribute("sample_rate", (int) kRate);
        zel->setAttribute("mp_gain", juce::roundToInt(z.volumeDb));
        zel->setAttribute("vel_amp", "1.00");
        zel->setAttribute("vel_mod", "0.0");
        zel->setAttribute("mp_pan", juce::roundToInt(z.pan * 100.0));
        zel->setAttribute("midi_trigger", 0);
        zel->setAttribute("midi_root_key", z.root);
        if (z.roundRobin > 0 && rrLength > 1)
        {
            zel->setAttribute("seq_length", rrLength);
            zel->setAttribute("seq_position", z.roundRobin);
        }
        zel->setAttribute("res_group", 0);
        const int coarse = (int) (z.tuneCents / 100);
        zel->setAttribute("midi_coarse_tune", coarse);
        zel->setAttribute("midi_fine_tune", z.tuneCents - coarse * 100);
        zel->setAttribute("midi_keycents", 100);
        if (z.hasLoop())
        {
            zel->setAttribute("loop_mode", z.loopType == 1 ? 2 : 1);
            zel->setAttribute("loop_start", juce::roundToInt(z.loopStart * scale));
            zel->setAttribute("loop_end", juce::jmin(audio.getNumSamples() - 1, juce::roundToInt(z.loopEnd * scale)));
            zel->setAttribute("loop_crossfade_len", "0.00");
        }
        else
            zel->setAttribute("loop_mode", 0);
        auto* low = zel->createNewChildElement("lo_input_range");
        low->setAttribute("midi_key", z.keyLow);
        low->setAttribute("midi_vel", z.velLow);
        auto* high = zel->createNewChildElement("hi_input_range");
        high->setAttribute("midi_key", z.keyHigh);
        high->setAttribute("midi_vel", z.velHigh);
        ++index;
    }
    program.setAttribute("num_zones", index);

    const auto xml = xmlText(program, false);
    juce::MemoryBlock xmlData(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    zip.addEntry(new juce::MemoryInputStream(xmlData, true), 0, "program.xml", juce::Time::getCurrentTime());

    destination.deleteFile();
    juce::FileOutputStream out(destination);
    if (! out.openedOk() || ! zip.writeToStream(out, nullptr))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

} // namespace sampleworks::instrument::writers

#include "MoreTemplates.h"

namespace sampleworks::instrument::writers
{

bool more::encodeFlac(const juce::AudioBuffer<float>& audio, double sampleRate, int bits, juce::MemoryBlock& out)
{
    out.reset();
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream>(out, false);
    auto writer = flac.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(sampleRate)
                                                   .withNumChannels(audio.getNumChannels()).withBitsPerSample(bits));
    return writer != nullptr && writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples());
}

namespace
{
    juce::MemoryBlock fromHex(const char* hex)
    {
        juce::MemoryBlock block;
        block.loadFromHexString(hex);
        return block;
    }

    void putInt(juce::MemoryBlock& b, size_t offset, juce::int64 value)
    {
        auto* p = static_cast<juce::uint8*>(b.getData()) + offset;
        for (int i = 0; i < 4; ++i)
            p[i] = (juce::uint8) ((juce::uint64) value >> (8 * i));
    }

    void putFloat(juce::MemoryBlock& b, size_t offset, float value)
    {
        juce::uint32 bits;
        std::memcpy(&bits, &value, 4);
        putInt(b, offset, bits);
    }

    int getInt(const juce::MemoryBlock& b, size_t offset)
    {
        auto* p = static_cast<const juce::uint8*>(b.getData()) + offset;
        return (int) ((juce::uint32) p[0] | ((juce::uint32) p[1] << 8) | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24));
    }

    void writeChunk(juce::MemoryOutputStream& out, int tag, const void* data, size_t size)
    {
        out.writeInt(tag);
        out.writeInt((int) size);
        out.writeInt(0);
        out.write(data, size);
    }

    void writeChunk(juce::MemoryOutputStream& out, int tag, const juce::MemoryBlock& b) { writeChunk(out, tag, b.getData(), b.getSize()); }
    void writeChunk(juce::MemoryOutputStream& out, int tag, const juce::String& text) { writeChunk(out, tag, text.toRawUTF8(), text.getNumBytesAsUTF8()); }

    juce::String renoiseFloat(double v) { return juce::String(v, 9); }

    /** The zones without the later positions of a round robin (formats which have none). */
    std::vector<const Zone*> firstOfRoundRobins(const Instrument& instrument)
    {
        std::vector<const Zone*> zones;
        for (auto& z : instrument.zones)
            if (z.roundRobin <= 1)
                zones.push_back(&z);
        return zones;
    }
}

//==============================================================================
// Renoise instrument: a zip with Instrument.xml and the samples as FLAC

juce::Result writeRenoise(const Instrument& instrument, const juce::File& destination)
{
    juce::ZipFile::Builder zip;
    juce::XmlElement top("RenoiseInstrument");
    top.setAttribute("doc_version", "33");
    auto text = [](juce::XmlElement* parent, const juce::String& tag, const juce::String& value)
    {
        parent->createNewChildElement(tag)->addTextElement(value);
    };
    const auto name = instrument.name.isNotEmpty() ? instrument.name : destination.getFileNameWithoutExtension();
    text(&top, "Name", name);
    auto* global = top.createNewChildElement("GlobalProperties");
    global->setAttribute("type", "InstrumentGlobalProperties");
    text(global, "Volume", "1.0");
    auto* generator = top.createNewChildElement("SampleGenerator");
    auto* samples = generator->createNewChildElement("Samples");
    samples->setAttribute("type", "SampleList");

    const int width = juce::jmax(2, juce::String(juce::jmax(0, (int) instrument.zones.size() - 1)).length());
    bool hasRoundRobin = false;
    std::map<juce::String, std::pair<juce::AudioBuffer<float>, double>> audioCache;
    int index = 0;
    for (auto& z : instrument.zones)
    {
        hasRoundRobin |= z.roundRobin > 0;
        const auto key = z.sample.getFullPathName();
        if (audioCache.count(key) == 0)
        {
            juce::AudioBuffer<float> audio;
            double rate = 0;
            if (! loadAudio(z.sample, audio, rate))
                return juce::Result::fail("The sample " + z.sample.getFullPathName() + " cannot be read.");
            audioCache[key] = { std::move(audio), rate };
        }
        const auto& [audio, rate] = audioCache[key];
        // Sample files sort in play order: "Sample00 (name)"
        const auto baseName = "Sample" + juce::String(index).paddedLeft('0', width) + " (" + safeName(z.sample.getFileNameWithoutExtension()) + ")";
        juce::MemoryBlock flac;
        if (! encodeFlac(audio, rate, 24, flac))
            return juce::Result::fail("Could not encode " + z.sample.getFileName() + " as FLAC.");
        zip.addEntry(new juce::MemoryInputStream(flac, true), 0, "SampleData/" + baseName + ".flac", juce::Time::getCurrentTime());

        auto* s = samples->createNewChildElement("Sample");
        text(s, "Name", z.name.isNotEmpty() ? z.name : z.sample.getFileNameWithoutExtension());
        text(s, "FileName", baseName);
        text(s, "Volume", renoiseFloat(z.volumeDb == 0.0 ? 1.0 : juce::jlimit(0.0, 4.0, std::pow(10.0, z.volumeDb / 20.0))));
        text(s, "Panning", renoiseFloat(juce::jlimit(0.0, 1.0, z.pan / 2.0 + 0.5)));
        const double tune = z.tuneCents / 100.0;
        const int transpose = (int) std::round(tune);
        text(s, "Transpose", juce::String(transpose));
        text(s, "Finetune", juce::String(juce::jlimit(-127, 127, (int) std::round((tune - transpose) * 127.0))));
        text(s, "NewNoteAction", "NoteOff");
        text(s, "InterpolationMode", "Cubic");
        text(s, "LoopMode", ! z.hasLoop() ? "Off" : z.loopType == 1 ? "PingPong" : "Forward");
        text(s, "LoopRelease", "false");
        text(s, "LoopStart", juce::String(z.hasLoop() ? z.loopStart : 0));
        text(s, "LoopEnd", juce::String(z.hasLoop() ? z.loopEnd : 0));
        text(s, "ModulationSetIndex", "0");
        auto* mapping = s->createNewChildElement("Mapping");
        text(mapping, "Layer", "Note-On Layer");
        text(mapping, "BaseNote", juce::String(juce::jlimit(0, 119, z.root)));
        text(mapping, "NoteStart", juce::String(juce::jlimit(0, 119, z.keyLow)));
        text(mapping, "NoteEnd", juce::String(juce::jlimit(0, 119, z.keyHigh)));
        text(mapping, "MapKeyToPitch", "true");
        text(mapping, "VelocityStart", juce::String(z.velLow));
        text(mapping, "VelocityEnd", juce::String(z.velHigh));
        text(mapping, "MapVelocityToVolume", "true");
        ++index;
    }

    // One modulation set (the mixer: volume, pan, pitch, an open filter)
    auto* sets = generator->createNewChildElement("ModulationSets");
    auto* set = sets->createNewChildElement("ModulationSet");
    text(set, "SelectedPresetName", "Init");
    text(set, "SelectedPresetLibrary", "Bundled Content");
    text(set, "SelectedPresetIsModified", "true");
    auto* mixer = set->createNewChildElement("Devices")->createNewChildElement("SampleMixerModulationDevice");
    mixer->setAttribute("type", "SampleMixerModulationDevice");
    auto parameter = [&](const char* tag, double value)
    {
        auto* p = mixer->createNewChildElement(tag);
        text(p, "Value", renoiseFloat(value));
        text(p, "Visualization", "Device only");
    };
    parameter("IsActive", 1.0);
    parameter("Volume", 1.0);
    parameter("Panning", 0.0);
    parameter("Pitch", 0.0);
    text(mixer, "PitchModulationRange", "12");
    parameter("Cutoff", 64.0);
    parameter("Resonance", 64.0);
    parameter("Drive", 0.0);
    text(set, "FilterType", "0");
    text(set, "FilterBankVersion", "3");
    text(generator, "KeyzoneOverlappingMode", hasRoundRobin ? "Cycle" : "Play All");

    const auto xml = xmlText(top, false);
    juce::MemoryBlock xmlData(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    zip.addEntry(new juce::MemoryInputStream(xmlData, true), 0, "Instrument.xml", juce::Time::getCurrentTime());
    destination.deleteFile();
    juce::FileOutputStream out(destination);
    if (! out.openedOk() || ! zip.writeToStream(out, nullptr))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

//==============================================================================
// FL Studio DirectWave: a program (.dwp) with the samples embedded as FLAC,
// built from the program and zone templates of ConvertWithMoss

namespace
{
    juce::Result directWaveContainer(const Zone& zone, const juce::String& instrumentName, const juce::String& sampleName,
                                     juce::MemoryBlock& container)
    {
        juce::AudioBuffer<float> audio;
        double rate = 0;
        if (! loadAudio(zone.sample, audio, rate))
            return juce::Result::fail("The sample " + zone.sample.getFullPathName() + " cannot be read.");
        constexpr int block = 512;
        const int frames = (audio.getNumSamples() + block - 1) / block * block;
        // The audio with half a block of silence before and after
        juce::AudioBuffer<float> padded(audio.getNumChannels(), block / 2 + frames + block / 2);
        padded.clear();
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            padded.copyFrom(ch, block / 2, audio, ch, 0, audio.getNumSamples());
        juce::MemoryBlock flac;
        if (! encodeFlac(padded, rate, 24, flac))
            return juce::Result::fail("Could not encode " + zone.sample.getFileName() + " as FLAC.");

        const double tune = zone.tuneCents / 100.0;
        const int semitones = (int) std::round(tune);
        const int root = juce::jlimit(0, 127, zone.root - semitones);   // the whole semitones move the root

        const auto templ = fromHex(templates::dwContainer);
        juce::MemoryOutputStream out;
        size_t cursor = 0;
        auto* data = static_cast<const juce::uint8*>(templ.getData());
        while (cursor + 12 <= templ.getSize())
        {
            const int tag = getInt(templ, cursor);
            const int length = getInt(templ, cursor + 4);
            juce::MemoryBlock payload(data + cursor + 12, (size_t) length);
            cursor += 12 + (size_t) length;
            switch (tag)
            {
                case 0x01F4:   // mapping
                {
                    auto* m = static_cast<juce::uint8*>(payload.getData());
                    m[0] = (juce::uint8) root;
                    m[1] = (juce::uint8) juce::jlimit(0, 127, zone.keyLow);
                    m[2] = (juce::uint8) juce::jlimit(0, 127, zone.keyHigh);
                    m[3] = (juce::uint8) (zone.velLow <= 1 ? 0 : zone.velLow);
                    m[4] = (juce::uint8) juce::jlimit(1, 127, zone.velHigh);
                    putFloat(payload, 9, (float) juce::jlimit(0.0, 1.0, std::pow(10.0, zone.volumeDb / 20.0)));
                    putFloat(payload, 13, (float) juce::jlimit(0.0, 1.0, zone.pan / 2.0 + 0.5));
                    writeChunk(out, tag, payload);
                    break;
                }
                case 0x01F5: writeChunk(out, tag, sampleName); break;
                case 0x01F6: writeChunk(out, tag, "D:\\" + instrumentName + "\\" + sampleName + ".wav"); break;
                case 0x01F7:   // audio format and loop
                {
                    putInt(payload, 0, frames);
                    putInt(payload, 8, audio.getNumChannels());
                    const int blocks = (frames + 8191) / 8192;
                    int stride = juce::nextPowerOfTwo(juce::jmax(1, blocks));
                    putInt(payload, 12, juce::jmax(4, stride));
                    putFloat(payload, 16, (float) rate);
                    if (zone.hasLoop())
                    {
                        putInt(payload, 20, zone.loopType == 1 ? 4 : 2);
                        putInt(payload, 24, juce::jlimit(0, frames, zone.loopStart));
                        putInt(payload, 28, juce::jlimit(0, frames, zone.loopEnd));
                    }
                    else
                    {
                        putInt(payload, 20, 0);
                        putInt(payload, 24, 0);
                        putInt(payload, 28, 0);
                    }
                    writeChunk(out, tag, payload);
                    break;
                }
                case 0x01F8:   // tuning: the cents (the semitones are in the root)
                {
                    auto* p = static_cast<juce::int8*>(payload.getData());
                    p[5] = (juce::int8) juce::jlimit(-50, 50, (int) std::round((tune - semitones) * 100.0));
                    p[6] = 100;   // key tracking
                    writeChunk(out, tag, payload);
                    break;
                }
                case 0x0004:   // end of the zone: the embedded audio before it
                {
                    juce::MemoryBlock embedded(8 + flac.getSize(), true);
                    putInt(embedded, 0, (juce::int64) flac.getSize());
                    std::memcpy(static_cast<char*>(embedded.getData()) + 8, flac.getData(), flac.getSize());
                    writeChunk(out, 0x0206, embedded);
                    writeChunk(out, tag, payload);
                    break;
                }
                default:
                    writeChunk(out, tag, payload);
                    break;
            }
        }
        container = out.getMemoryBlock();
        return juce::Result::ok();
    }

    juce::Result directWaveProgram(const Instrument* instrument, const juce::String& name, const juce::String& path, juce::MemoryBlock& content)
    {
        juce::MemoryOutputStream out;
        writeChunk(out, 0x66, name);
        writeChunk(out, 0x67, path);
        writeChunk(out, 0x68, juce::MemoryBlock(10, true));
        writeChunk(out, 0x69, fromHex(templates::dwProgram1));
        writeChunk(out, 0x6A, fromHex(templates::dwProgram2));
        writeChunk(out, 0x6B, fromHex(templates::dwProgram3));
        writeChunk(out, 0x6C, fromHex(templates::dwProgram4));
        writeChunk(out, 0x6C, fromHex(templates::dwProgram4));
        for (int i = 0; i < 4; ++i)
            writeChunk(out, 0x6D, juce::MemoryBlock(4, true));
        for (int i = 0; i < 100; ++i)
        {
            juce::MemoryBlock slot(13, true);
            putInt(slot, 0, i);
            putFloat(slot, 5, 1.0f);
            writeChunk(out, 0x6E, slot);
        }
        int count = 0;
        if (instrument != nullptr)
        {
            std::set<juce::String> used;
            for (auto* z : firstOfRoundRobins(*instrument))
            {
                // Sample names after DirectWave's convention: name_note_velocity
                const auto base = name + "_" + juce::String(z->root) + "_" + juce::String(z->velHigh);
                auto sampleName = base;
                for (int n = 2; ! used.insert(sampleName).second; ++n)
                    sampleName = base + "_" + juce::String(n);
                juce::MemoryBlock container;
                auto result = directWaveContainer(*z, name, sampleName, container);
                if (result.failed())
                    return result;
                writeChunk(out, 0x0003, container);
                ++count;
            }
        }
        writeChunk(out, 0x0002, nullptr, 0);

        content = fromHex(templates::dwPreamble);
        content.append(out.getData(), out.getDataSize());
        putInt(content, 0x28, (juce::int64) content.getSize() - 48);
        putInt(content, 0x4A, count);
        return juce::Result::ok();
    }
}

juce::Result writeDirectWave(const Instrument& instrument, const juce::File& destination)
{
    const auto name = safeName(destination.getFileNameWithoutExtension());
    juce::MemoryBlock content;
    auto result = directWaveProgram(&instrument, name, "D:\\" + name + ".dwp", content);
    if (result.failed())
        return result;
    destination.deleteFile();
    if (! destination.replaceWithData(content.getData(), content.getSize()))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

juce::Result writeDirectWaveBank(const Instrument& instrument, const juce::File& destination)
{
    // A bank of 128 programs: this instrument in the first, on MIDI channel 1
    const auto name = safeName(destination.getFileNameWithoutExtension());
    juce::MemoryOutputStream out;
    const auto header = fromHex(templates::dwBankHeader);
    out.write(header.getData(), header.getSize());
    writeChunk(out, 0x0206, fromHex(templates::dwBankSettings));
    for (int channel = 0; channel < 16; ++channel)
    {
        auto block = fromHex(templates::dwBankChannel);
        putInt(block, 0, channel);
        putInt(block, 520, channel);
        writeChunk(out, 0x0005, block);
    }
    for (int slot = 0; slot < 128; ++slot)
    {
        juce::MemoryBlock program;
        auto result = slot == 0 ? directWaveProgram(&instrument, name, "D:\\" + name + ".dwp", program)
                                : directWaveProgram(nullptr, "---", "", program);
        if (result.failed())
            return result;
        juce::MemoryBlock payload(static_cast<const char*>(program.getData()) + 48, program.getSize() - 48);
        putInt(payload, 0x0C, slot);
        writeChunk(out, 0x0001, payload);
    }
    destination.deleteFile();
    if (! destination.replaceWithData(out.getData(), out.getDataSize()))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

//==============================================================================
// Omnisphere soundsource: the .zmap, a .db per zone (its WAV and descriptions)
// and a patch (.prt_omn) which plays it

namespace
{
    juce::String omniHex(double value)
    {
        const float f = (float) value;
        juce::uint32 bits;
        std::memcpy(&bits, &f, 4);
        return juce::String::toHexString((juce::int64) bits);
    }

    const char* const kOmniHeader = "<?xml version=\"1.0\"  encoding=\"ISO-8859-1\"  standalone=\"no\"?>\n"
                                    "<!DOCTYPE s1 SYSTEM \"sbk:/style/dtd/document.dtd\">\n";

    juce::String omniAttribute(const juce::String& name, const juce::String& value, bool first)
    {
        return juce::String(first ? " " : "  ") + name + "=\""
             + value.replace("&", "&amp;").replace("\"", "&quot;").replace("<", "&lt;").replace(">", "&gt;") + "\"";
    }
}

juce::Result writeOmnisphere(const Instrument& instrument, const juce::File& destination)
{
    const auto folder = destination.getParentDirectory();
    const auto name = safeName(destination.getFileNameWithoutExtension());

    juce::String zmap = kOmniHeader;
    juce::int64 totalSize = 0;
    zmap << "<InstrumentMultisample" << omniAttribute("ATTRIB_VALUE_DATA", "%SIZE%", true) << " >\n";
    std::set<juce::String> used;
    for (auto& z : instrument.zones)
    {
        // A .db per zone, named after its sample
        const auto base = safeName(z.sample.getFileNameWithoutExtension());
        auto zoneName = base;
        for (int n = 2; ! used.insert(zoneName.toLowerCase()).second; ++n)
            zoneName = base + " " + juce::String(n);

        juce::MemoryBlock wav;
        {
            const auto temp = juce::File::createTempFile(".wav");
            auto result = writeWavWithZone(z.sample, z, temp);
            if (result.failed())
                return result;
            temp.loadFileAsData(wav);
            temp.deleteFile();
        }
        const auto wavName = zoneName + ".wav";
        juce::String hitBundle = kOmniHeader;
        hitBundle << "<HitBundle" << omniAttribute("BundleKind", juce::String(z.root), true) << omniAttribute("Level", "3f800000", false) << " >\n</HitBundle>\n ";
        juce::String layer = kOmniHeader;
        layer << "<LayerHitStack" << omniAttribute("Level", "3f800000", true) << " >\n"
              << "<HitVelocity" << omniAttribute("Level", "3f800000", true) << omniAttribute("Minimum", "0", false)
              << omniAttribute("Maximum", juce::String(z.velHigh), false) << " >\n"
              << "<SampleWaveform" << omniAttribute("RoundRobinSequenceNum", "0", true) << omniAttribute("BaseNote", juce::String(z.root), false)
              << omniAttribute("AudioFilePath", wavName, false) << omniAttribute("Level", "3f800000", false)
              << omniAttribute("A440", "3f800000", false) << " >\n</SampleWaveform>\n</HitVelocity>\n</LayerHitStack>\n ";
        juce::String sampled = kOmniHeader;
        sampled << "<SampledInstrument" << omniAttribute("ATTRIB_VALUE_DATA", "", true) << omniAttribute("PitchedInstr", "1", false)
                << omniAttribute("Level", "3f800000", false) << " >\n</SampledInstrument>\n ";

        // The FileSystem index, then the files
        std::vector<std::pair<juce::String, juce::MemoryBlock>> files;
        files.push_back({ wavName, wav });
        files.push_back({ "HitBundle.xml", juce::MemoryBlock(hitBundle.toRawUTF8(), hitBundle.getNumBytesAsUTF8()) });
        files.push_back({ "Layer.xml", juce::MemoryBlock(layer.toRawUTF8(), layer.getNumBytesAsUTF8()) });
        files.push_back({ "SampledInstrument.xml", juce::MemoryBlock(sampled.toRawUTF8(), sampled.getNumBytesAsUTF8()) });
        juce::String index = "<FileSystem>\n";
        juce::String dir;
        juce::int64 offset = 0;
        for (auto& [fileName, data] : files)
        {
            const auto entry = "<FILE name=\"" + fileName + "\" offset=\"" + juce::String(offset) + "\" size=\"" + juce::String((juce::int64) data.getSize()) + "\"/>\n";
            if (fileName == "HitBundle.xml" || fileName == "Layer.xml")
                dir << entry;
            else
                index << entry;
            if (fileName == "HitBundle.xml")
                index << "%DIR%";
            offset += (juce::int64) data.getSize();
        }
        index = index.replace("%DIR%", "<DIR name=\"Pitch 0-127\">\n" + dir + "</DIR>\n") + "</FileSystem>\n";
        juce::MemoryOutputStream db;
        db << index;
        for (auto& [fileName, data] : files)
            db.write(data.getData(), data.getSize());
        totalSize += (juce::int64) db.getDataSize() - index.getNumBytesAsUTF8();
        const auto dbFile = folder.getChildFile(zoneName + ".db");
        dbFile.deleteFile();
        if (! dbFile.replaceWithData(db.getData(), db.getDataSize()))
            return juce::Result::fail("Could not write " + dbFile.getFullPathName());

        zmap << "<MultisampleZone" << omniAttribute("MinPitch", juce::String(z.keyLow), true)
             << omniAttribute("MaxPitch", juce::String(z.keyHigh), false)
             << omniAttribute("MinVelocity", juce::String(z.velLow), false)
             << omniAttribute("MaxVelocity", juce::String(z.velHigh), false)
             << omniAttribute("HitKind", juce::String(z.root), false)
             << omniAttribute("Volume", omniHex(std::pow(10.0, z.volumeDb / 20.0)), false)
             << omniAttribute("Pitch", omniHex(std::pow(2.0, -z.tuneCents / 1200.0)), false) << " >\n"
             << "<SoundGroupWithNames" << omniAttribute("UnderKitSession", "0", true) << omniAttribute("LibraryName", ".", false)
             << omniAttribute("SampledInstrumentName", zoneName, false) << " >\n</SoundGroupWithNames>\n</MultisampleZone>\n";
    }
    zmap << "</InstrumentMultisample>\n ";
    zmap = zmap.replace("%SIZE%", "Size=" + juce::String(totalSize) + ";");
    if (! destination.replaceWithText(zmap, false, false, "\n"))
        return juce::Result::fail("Could not write " + destination.getFullPathName());

    // The patch which plays the soundsource (no filter, the default envelopes)
    juce::String patch;
    for (auto* piece : templates::omnispherePatch)
        patch << juce::String::fromUTF8(piece);
    const std::pair<const char*, juce::String> values[] = {
        { "%PRESET_NAME%", name }, { "%PRESET_METADATA%", "Osc Type=Sample Only;Soundsource=" + name + ";" },
        { "%PITCHBEND_UP%", omniHex(0.04) }, { "%PITCHBEND_DOWN%", omniHex(0.04) }, { "%SOUND_SOURCE%", name },
        { "%AMP_TRIM%", omniHex(0.75) }, { "%KEY_TRACKING%", "3f800000" },
        { "%FILTER_TYPE%", "0" }, { "%FILTER_IS_ACTIVE%", "0" }, { "%FILTER_FREQ%", "3f800000" }, { "%FILTER_RES%", "0" },
        { "%FENV_ATTACK_SEC%", "0" }, { "%FENV_DECAY_SEC%", "0" }, { "%FENV_RELEASE_SEC%", "0" }, { "%FENV_ATTACK%", "0" },
        { "%FENV_HOLD%", "3e8fb823" }, { "%FENV_DECAY%", "3e8fb823" }, { "%FENV_SUSTAIN%", "3f800000" }, { "%FENV_RELEASE%", "3d5794a3" },
        { "%FENV_ATTACK_SLOPE%", "3f000000" }, { "%FENV_DECAY_SLOPE%", "3f000000" }, { "%FENV_RELEASE_SLOPE%", "3f000000" },
        { "%FENV_VEL_SENS%", "3f000000" }, { "%FENV_DEPTH%", "3f800000" }, { "%FILTER_KEY%", "0" }, { "%FILTER_KEY_INV%", "0" },
        { "%AMP_ATTACK_SEC%", "0" }, { "%AMP_DECAY_SEC%", "0" }, { "%AMP_RELEASE_SEC%", omniHex(0.002) },
        { "%AMP_ATTACK%", "0" }, { "%AMP_HOLD%", "0" }, { "%AMP_DECAY%", "0" }, { "%AMP_SUSTAIN%", "3f800000" },
        { "%AMP_RELEASE%", omniHex(std::sqrt(0.2 / 20.0)) }, { "%AMP_ATTACK_SLOPE%", "3f000000" }, { "%AMP_DECAY_SLOPE%", "3f000000" },
        { "%AMP_RELEASE_SLOPE%", "3f000000" }, { "%AMP_VEL_SENS%", "3f800000" },
        { "%PITCH_MOD_SOURCE%", "off" }, { "%PITCH_MOD_TARGET%", "off" }, { "%PITCH_MOD_AMOUNT%", omniHex(0.5) }, { "%PITCH_MOD_INTENSITY%", "0" },
        { "%MOD_ATTACK_SEC%", "0" }, { "%MOD_DECAY_SEC%", "0" }, { "%MOD_RELEASE_SEC%", "0" }, { "%MOD_ATTACK_SLOPE%", "3f000000" },
        { "%MOD_DECAY_SLOPE%", "3f000000" }, { "%MOD_RELEASE_SLOPE%", "3f000000" }, { "%MOD_ATTACK%", "0" }, { "%MOD_HOLD%", "0" },
        { "%MOD_DECAY%", "0" }, { "%MOD_SUSTAIN%", "3f800000" }, { "%MOD_RELEASE%", "0" },
        { "%LFO1_TYPE%", "0" }, { "%LFO1_DEPTH%", "3f800000" }, { "%LFO1_RATE%", "3e3851ea" },
        { "%LFO2_TYPE%", "0" }, { "%LFO2_DEPTH%", "3f800000" }, { "%LFO2_RATE%", "3e28f5c3" },
        { "%LFO3_TYPE%", "0" }, { "%LFO3_DEPTH%", "3f800000" }, { "%LFO3_RATE%", "3e333333" } };
    for (auto& [key, value] : values)
        patch = patch.replace(key, value);
    const auto patchFile = folder.getChildFile(name + ".prt_omn");
    if (! patchFile.replaceWithText(patch, false, false, "\n"))
        return juce::Result::fail("Could not write " + patchFile.getFullPathName());
    return juce::Result::ok();
}

} // namespace sampleworks::instrument::writers
