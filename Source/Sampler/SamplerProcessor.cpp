/*
  ==============================================================================

    SamplerProcessor.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerProcessor.h"
#include "SamplerEditor.h"

namespace sampler
{

struct SamplerProcessor::Raw
{
    std::atomic<float> *drivePosition, *volume, *tune, *fine, *bendUp, *bendDown, *velocity, *glide, *polyphony, *speed, *speedSync, *routing, *balance, *stretchMode, *unisonVoices, *unisonDetune, *unisonSpread, *unisonMode, *fmAmount, *fmRatio, *fmFine, *fmFeedback, *fmEnv, *legato, *wavePosition;
    struct F { std::atomic<float> *type, *cutoff, *resonance, *drive, *keyTrack, *envAmount, *shape; };
    std::array<F, 2> filters;
    struct E { std::atomic<float> *attack, *decay, *sustain, *release, *attackCurve, *decayCurve, *releaseCurve; };
    E amp, filterEnv, pitchEnv, positionEnv;
    std::atomic<float> *pitchEnvPitch, *positionEnvAmount;
    struct L { std::atomic<float> *shape, *sync, *rate, *division, *phase, *songPos, *retrigger, *dest, *amount; };
    std::array<L, kNumLfos> lfos;
    struct M { std::atomic<float> *source, *dest, *amount; };
    std::array<M, kMatrixSlots> matrix;
};

SamplerProcessor::SamplerProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      m_context(std::make_shared<ParamContext>()),
      m_parameters(*this, nullptr, "Parameters", createParameterLayout(m_context)),
      m_raw(std::make_unique<Raw>())
{
    auto get = [this](const juce::String& paramId)
    {
        auto* p = m_parameters.getRawParameterValue(paramId);
        jassert(p != nullptr);
        return p;
    };
    auto& r = *m_raw;
    r.volume = get(id::volume); r.tune = get(id::tune); r.fine = get(id::fine); r.bendUp = get(id::bendUp); r.bendDown = get(id::bendDown);
    r.velocity = get(id::velocity); r.glide = get(id::glide); r.polyphony = get(id::polyphony);
    r.speed = get(id::speed); r.speedSync = get(id::speedSync); r.stretchMode = get(id::stretchMode);
    r.unisonVoices = get(id::unisonVoices); r.unisonDetune = get(id::unisonDetune); r.unisonSpread = get(id::unisonSpread); r.unisonMode = get(id::unisonMode);
    r.fmAmount = get(id::fmAmount); r.fmRatio = get(id::fmRatio); r.fmFine = get(id::fmFine); r.fmFeedback = get(id::fmFeedback); r.fmEnv = get(id::fmEnv); r.legato = get(id::legato); r.wavePosition = get(id::wavePosition);
    r.drivePosition = get(id::drivePosition);
    r.routing = get(id::routing); r.balance = get(id::balance);
    for (int f = 0; f < 2; ++f)
        r.filters[(size_t) f] = { get(id::filter(f, "Type")), get(id::filter(f, "Cutoff")), get(id::filter(f, "Resonance")),
                                  get(id::filter(f, "Drive")), get(id::filter(f, "KeyTrack")), get(id::filter(f, "EnvAmount")),
                                  get(id::filter(f, "Shape")) };
    auto env = [&](const char* key) { return Raw::E { get(id::env(key, "Attack")), get(id::env(key, "Decay")),
                                                      get(id::env(key, "Sustain")), get(id::env(key, "Release")),
                                                      get(id::env(key, "AttackCurve")), get(id::env(key, "DecayCurve")),
                                                      get(id::env(key, "ReleaseCurve")) }; };
    r.amp = env("amp");
    r.filterEnv = env("filter");
    r.pitchEnv = env("pitch");
    r.pitchEnvPitch = get(id::pitchEnvPitch);
    r.positionEnv = env("position");
    r.positionEnvAmount = get(id::positionEnvAmount);
    for (int l = 0; l < kNumLfos; ++l)
        r.lfos[(size_t) l] = { get(id::lfo(l, "Shape")), get(id::lfo(l, "Sync")), get(id::lfo(l, "Rate")), get(id::lfo(l, "Division")),
                               get(id::lfo(l, "Phase")), get(id::lfo(l, "SongPos")), get(id::lfo(l, "Retrigger")),
                               get(id::lfo(l, "Dest")), get(id::lfo(l, "Amount")) };
    for (int f = 0; f < 2; ++f)
        m_context->filterKinds[(size_t) f].store((int) r.filters[(size_t) f].type->load());

    for (int m = 0; m < kMatrixSlots; ++m)
        r.matrix[(size_t) m] = { get(id::matrix(m, "Source")), get(id::matrix(m, "Dest")), get(id::matrix(m, "Amount")) };

    publishBank(std::make_shared<Bank>());
    startTimerHz(10);
}

SamplerProcessor::~SamplerProcessor()
{
    stopTimer();
    *m_alive = false;
    m_loader.removeAllJobs(true, 10000);
}

bool SamplerProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void SamplerProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    m_engine.prepare(sampleRate, samplesPerBlock);
}

void SamplerProcessor::readParameters(EngineParams& p) const
{
    const auto& r = *m_raw;
    p.volumeDb = r.volume->load(); p.tune = r.tune->load(); p.fine = r.fine->load();
    p.bendUp = r.bendUp->load(); p.bendDown = r.bendDown->load(); p.velocity = r.velocity->load(); p.glide = r.glide->load();
    p.polyphony = juce::jlimit(1, SamplerEngine::kMaxVoices, (int) r.polyphony->load());
    p.speed = r.speed->load(); p.speedSync = r.speedSync->load() > 0.5f;
    p.stretchAll = r.stretchMode->load() > 0.5f;
    p.unisonVoices = juce::jlimit(1, 8, (int) r.unisonVoices->load());
    p.unisonDetune = r.unisonDetune->load();
    p.unisonSpread = r.unisonSpread->load();
    p.fmAmount = r.fmAmount->load(); p.fmRatio = r.fmRatio->load(); p.fmFine = r.fmFine->load();
    p.fmFeedback = r.fmFeedback->load(); p.fmEnv = juce::jlimit(0, 3, (int) r.fmEnv->load());
    p.unisonMode = (UnisonMode) juce::jlimit(0, 3, (int) r.unisonMode->load());
    p.legato = r.legato->load() > 0.5f;
    p.wavePosition = r.wavePosition->load();
    p.parallel = r.routing->load() > 0.5f;
    p.driveAfterAmp = r.drivePosition->load() > 0.5f; p.balance = r.balance->load();
    for (size_t f = 0; f < 2; ++f)
    {
        auto& d = p.filters[f];
        const auto& s = r.filters[f];
        d.kind = (FilterKind) juce::jlimit(0, (int) FilterKind::Count - 1, (int) s.type->load());
        d.cutoff = s.cutoff->load(); d.resonance = s.resonance->load(); d.drive = s.drive->load();
        d.keyTrack = s.keyTrack->load(); d.envAmount = s.envAmount->load(); d.shape = s.shape->load();
    }
    auto env = [](const Raw::E& e) { return EngineParams::Env { e.attack->load(), e.decay->load(), e.sustain->load(), e.release->load(),
                                                                e.attackCurve->load(), e.decayCurve->load(), e.releaseCurve->load() }; };
    p.amp = env(r.amp);
    p.filterEnv = env(r.filterEnv);
    p.pitchEnv = env(r.pitchEnv);
    p.pitchEnvPitch = r.pitchEnvPitch->load();
    p.positionEnv = env(r.positionEnv);
    p.positionEnvAmount = r.positionEnvAmount->load();
    for (size_t l = 0; l < (size_t) kNumLfos; ++l)
    {
        auto& d = p.lfos[l];
        const auto& s = r.lfos[l];
        d.shape = (LfoShape) juce::jlimit(0, (int) LfoShape::Count - 1, (int) s.shape->load());
        d.sync = s.sync->load() > 0.5f; d.rate = s.rate->load(); d.division = (int) s.division->load();
        d.phase = s.phase->load(); d.songPosition = s.songPos->load() > 0.5f; d.retrigger = s.retrigger->load() > 0.5f;
        d.dest = (ModDest) juce::jlimit(0, (int) ModDest::Count - 1, (int) s.dest->load());
        d.amount = s.amount->load();
    }
    for (size_t m = 0; m < (size_t) kMatrixSlots; ++m)
    {
        auto& d = p.matrix[m];
        const auto& s = r.matrix[m];
        d.source = (ModSource) juce::jlimit(0, (int) ModSource::Count - 1, (int) s.source->load());
        d.dest = (ModDest) juce::jlimit(0, (int) ModDest::Count - 1, (int) s.dest->load());
        d.amount = s.amount->load();
    }
}

void SamplerProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    keyboardState.processNextMidiBuffer(midi, 0, buffer.getNumSamples(), true);

    {
        const juce::SpinLock::ScopedTryLockType lock(m_bankLock);
        if (lock.isLocked() && m_pendingBank != nullptr)
            m_engine.setBank(std::exchange(m_pendingBank, nullptr));
    }

    EngineParams params;
    readParameters(params);
    for (int f = 0; f < 2; ++f)
        m_context->filterKinds[(size_t) f].store((int) params.filters[(size_t) f].kind);

    Transport transport;
    if (auto* head = getPlayHead())
        if (auto position = head->getPosition())
        {
            if (auto bpm = position->getBpm())
                transport.bpm = *bpm;
            transport.playing = position->getIsPlaying();
            if (auto ppq = position->getPpqPosition())
            {
                transport.ppq = *ppq;
                transport.hasPosition = true;
            }
        }

    m_engine.process(buffer, midi, params, transport);

    // The output level, for the meter (the UI lets it fall)
    for (int ch = 0; ch < juce::jmin(2, buffer.getNumChannels()); ++ch)
    {
        const float peak = buffer.getMagnitude(ch, 0, buffer.getNumSamples());
        if (peak > outputPeak[(size_t) ch].load())
            outputPeak[(size_t) ch].store(peak);
    }
}

//==============================================================================
// Programs

std::shared_ptr<const Program> SamplerProcessor::getProgram(int slot) const
{
    return m_bank != nullptr ? m_bank->programs[(size_t) juce::jlimit(0, 127, slot)] : nullptr;
}

void SamplerProcessor::publishBank(std::shared_ptr<const Bank> bank)
{
    if (m_bank != nullptr)
    {
        m_retired.push_back(m_bank);
        for (auto& p : m_bank->programs)
            if (p != nullptr)
                m_retired.push_back(p);
    }
    m_bank = bank;
    const juce::SpinLock::ScopedLockType lock(m_bankLock);
    m_pendingBank = std::move(bank);
}

void SamplerProcessor::setProgram(int slot, std::shared_ptr<const Program> program)
{
    auto bank = std::make_shared<Bank>(*m_bank);
    bank->programs[(size_t) juce::jlimit(0, 127, slot)] = std::move(program);
    publishBank(bank);
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
    sendChangeMessage();
}

void SamplerProcessor::setCurrentProgram(int index)
{
    m_engine.currentProgram.store(juce::jlimit(0, 127, index));
    sendChangeMessage();
}

const juce::String SamplerProcessor::getProgramName(int index)
{
    auto program = getProgram(index);
    return program != nullptr ? program->name : juce::String();
}

void SamplerProcessor::changeProgramName(int index, const juce::String& newName)
{
    if (auto program = getProgram(index))
    {
        auto renamed = std::make_shared<Program>(*program);
        renamed->name = newName;
        setProgram(index, renamed);
    }
}

void SamplerProcessor::loadFile(const juce::File& file, int slot, std::function<void(juce::Result)> done)
{
    m_loading = true;
    m_loadProgress = 0.0f;
    m_loader.addJob([this, file, slot, done]
    {
        auto program = std::make_shared<Program>();
        auto result = loadProgram(file, *program, [this](double p) { m_loadProgress = (float) p; });
        program->sourceFile = file.getFullPathName();
        // A wave ROM holds many multisamples: one per slot from this one on
        auto programs = isWaveRom(file) ? splitByGroup(*program, 128 - juce::jlimit(0, 127, slot))
                                        : std::vector<std::shared_ptr<const Program>> { program };
        juce::MessageManager::callAsync([this, alive = m_alive, programs, slot, result, done]
        {
            if (! *alive)
                return;
            m_loading = false;
            if (result.wasOk())
            {
                auto bank = std::make_shared<Bank>(*m_bank);
                for (size_t i = 0; i < programs.size(); ++i)
                    bank->programs[(size_t) juce::jlimit(0, 127, slot) + i] = programs[i];
                publishBank(bank);
            }
            if (done)
                done(result);
        });
    });
}

void SamplerProcessor::addFiles(const juce::Array<juce::File>& files, int slot, std::function<void(juce::Result)> done)
{
    m_loading = true;
    auto existing = getProgram(slot);
    m_loader.addJob([this, files, slot, done, existing]
    {
        auto program = existing != nullptr ? std::make_shared<Program>(*existing) : std::make_shared<Program>();
        if (program->name.isEmpty() && ! files.isEmpty())
            program->name = files[0].getFileNameWithoutExtension();
        if (program->sourceFile.isEmpty() && ! files.isEmpty())
            program->sourceFile = files[0].getFullPathName();
        auto result = addAudioFiles(files, *program);
        juce::MessageManager::callAsync([this, alive = m_alive, program, slot, result, done]
        {
            if (! *alive)
                return;
            m_loading = false;
            if (result.wasOk())
                setProgram(slot, program);
            if (done)
                done(result);
        });
    });
}

void SamplerProcessor::replaceZoneSample(const juce::File& file, int slot, int zone, std::function<void(juce::Result)> done)
{
    m_loading = true;
    m_loader.addJob([this, file, slot, zone, done]
    {
        auto loaded = std::make_shared<Program>();
        auto result = addAudioFiles({ file }, *loaded);
        juce::MessageManager::callAsync([this, alive = m_alive, loaded, slot, zone, result, done]
        {
            if (! *alive)
                return;
            m_loading = false;
            auto current = getProgram(slot);
            auto outcome = result;
            if (outcome.wasOk() && (current == nullptr || zone < 0 || zone >= (int) current->zones.size() || loaded->zones.empty()))
                outcome = juce::Result::fail("The zone is gone");
            if (outcome.wasOk())
            {
                auto program = std::make_shared<Program>(*current);
                auto& z = program->zones[(size_t) zone];
                const auto& from = loaded->zones.front();
                // The new sample, its name, loop and tempo; the zone's mapping and settings stay
                z.sample = from.sample;
                z.name = from.name;
                z.sourceFile = from.sourceFile;
                z.loop = from.loop;
                z.original = from.original;
                z.bpm = from.bpm;
                z.wavetableFrame = from.wavetableFrame;
                z.crossfade = nullptr;
                z.wavetable = nullptr;
                z.prepare();
                setProgram(slot, program);
            }
            if (done)
                done(outcome);
        });
    });
}

void SamplerProcessor::timerCallback()
{
    // Programs and banks the audio thread no longer holds are freed here
    m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(),
                                   [](const std::shared_ptr<const void>& p) { return p.use_count() == 1; }),
                    m_retired.end());

    // A Program Change from MIDI: the editor follows
    const int current = m_engine.currentProgram.load();
    if (current != m_lastReportedProgram)
    {
        m_lastReportedProgram = current;
        sendChangeMessage();
    }
}

//==============================================================================
// State: the parameters, the current program and the 128 programs with their audio

void SamplerProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::ValueTree state("SamplerState");
    state.setProperty("version", 1, nullptr);
    state.setProperty("program", m_engine.currentProgram.load(), nullptr);
    state.setProperty("showKeyzones", showKeyzones.load(), nullptr);
    state.setProperty("editorScale", (double) editorScale.load(), nullptr);
    state.appendChild(m_parameters.copyState(), nullptr);
    juce::ValueTree bank("Bank");
    for (int slot = 0; slot < 128; ++slot)
        if (auto program = getProgram(slot))
        {
            auto tree = toValueTree(*program);
            tree.setProperty("slot", slot, nullptr);
            bank.appendChild(tree, nullptr);
        }
    state.appendChild(bank, nullptr);
    juce::MemoryOutputStream out(destData, false);
    out.writeString("SWSampler1");
    state.writeToStream(out);
}

void SamplerProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    juce::MemoryInputStream in(data, (size_t) sizeInBytes, false);
    if (in.readString() != "SWSampler1")
        return;
    auto state = juce::ValueTree::readFromStream(in);
    if (! state.hasType("SamplerState"))
        return;
    auto parameters = state.getChildWithName(m_parameters.state.getType());
    if (parameters.isValid())
    {
        // Before Bend Up/Down there was one Bend Range: it sets both
        parameters = parameters.createCopy();
        for (int i = parameters.getNumChildren(); --i >= 0;)
        {
            auto child = parameters.getChild(i);
            if (child["id"].toString() != id::legacyBendRange)
                continue;
            for (auto* newId : { &id::bendUp, &id::bendDown })
                if (! parameters.getChildWithProperty("id", *newId).isValid())
                {
                    juce::ValueTree p(child.getType());
                    p.setProperty("id", *newId, nullptr);
                    p.setProperty("value", child["value"], nullptr);
                    parameters.appendChild(p, nullptr);
                }
            parameters.removeChild(i, nullptr);
        }

        // Before the Position envelope the pitch envelope had a depth to position: when
        // it was in use, the position envelope takes the pitch envelope's shape and that depth
        for (int i = parameters.getNumChildren(); --i >= 0;)
        {
            auto child = parameters.getChild(i);
            if (child["id"].toString() != id::legacyPitchEnvPosition)
                continue;
            const float depth = child["value"];
            if (depth != 0.0f && ! parameters.getChildWithProperty("id", id::positionEnvAmount).isValid())
            {
                auto add = [&](const juce::String& newId, const juce::var& value)
                {
                    auto existing = parameters.getChildWithProperty("id", newId);
                    if (existing.isValid())
                        parameters.removeChild(existing, nullptr);
                    juce::ValueTree p(child.getType());
                    p.setProperty("id", newId, nullptr);
                    p.setProperty("value", value, nullptr);
                    parameters.appendChild(p, nullptr);
                };
                for (auto* stage : { "Attack", "Decay", "Sustain", "Release", "AttackCurve", "DecayCurve", "ReleaseCurve" })
                {
                    auto old = parameters.getChildWithProperty("id", id::env("pitch", stage));
                    if (old.isValid())
                        add(id::env("position", stage), old["value"]);
                }
                add(id::positionEnvAmount, depth);
            }
            parameters.removeChild(child, nullptr);
        }
        m_parameters.replaceState(parameters);
    }
    auto bank = std::make_shared<Bank>();
    for (auto tree : state.getChildWithName("Bank"))
    {
        const int slot = tree["slot"];
        if (slot >= 0 && slot < 128)
            bank->programs[(size_t) slot] = fromValueTree(tree);
    }
    publishBank(bank);
    m_engine.currentProgram.store(juce::jlimit(0, 127, (int) state["program"]));
    showKeyzones.store((bool) state.getProperty("showKeyzones", false));
    editorScale.store((float) (double) state.getProperty("editorScale", 1.0));
    sendChangeMessage();
}

juce::AudioProcessorEditor* SamplerProcessor::createEditor()
{
    return new SamplerEditor(*this);
}

} // namespace sampler

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new sampler::SamplerProcessor();
}
