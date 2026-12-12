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
