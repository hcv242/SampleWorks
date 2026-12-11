/*
  ==============================================================================

    SamplerEngine.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerEngine.h"

namespace sampleworks::instrument
{

namespace
{
    constexpr float kAttackSeconds = 0.002f;
    constexpr float kReleaseSeconds = 0.12f;
}

SamplerEngine::SamplerEngine(juce::AudioDeviceManager& deviceManager)
    : m_deviceManager(deviceManager)
{
    for (auto& n : m_noteDown)
        n = 0;

    // Listen to every MIDI input; switch on the ones that are off (and back off later)
    for (const auto& device : juce::MidiInput::getAvailableDevices())
    {
        if (! m_deviceManager.isMidiInputDeviceEnabled(device.identifier))
        {
            m_deviceManager.setMidiInputDeviceEnabled(device.identifier, true);
            m_enabledMidiInputs.add(device.identifier);
        }
    }
    m_deviceManager.addMidiInputDeviceCallback({}, this);
    m_deviceManager.addAudioCallback(this);
}

SamplerEngine::~SamplerEngine()
{
    m_deviceManager.removeAudioCallback(this);
    m_deviceManager.removeMidiInputDeviceCallback({}, this);
    for (const auto& id : m_enabledMidiInputs)
        m_deviceManager.setMidiInputDeviceEnabled(id, false);
}

void SamplerEngine::setInstrument(const Instrument& instrument)
{
    auto snapshot = std::make_shared<Snapshot>();
    snapshot->roundRobinLength = instrument.roundRobinLength();

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::map<juce::String, std::pair<std::shared_ptr<const juce::AudioBuffer<float>>, double>> cache;
    for (const auto& zone : instrument.zones)
    {
        const auto key = zone.sample.getFullPathName() + "|" + juce::String(zone.sample.getLastModificationTime().toMilliseconds());
        auto it = cache.find(key);
        if (it == cache.end())
        {
            auto old = m_cache.find(key);
            if (old != m_cache.end())
                it = cache.insert(*old).first;
            else
            {
                std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(zone.sample));
                if (reader == nullptr || reader->lengthInSamples <= 0 || reader->lengthInSamples > (1 << 28))
                    continue;
                auto buffer = std::make_shared<juce::AudioBuffer<float>>(juce::jmin(2, (int) reader->numChannels),
                                                                         (int) reader->lengthInSamples);
                reader->read(buffer.get(), 0, (int) reader->lengthInSamples, 0, true, true);
                it = cache.insert({ key, { buffer, reader->sampleRate } }).first;
            }
        }
        snapshot->zones.push_back({ zone, it->second.first, it->second.second });
    }
    m_cache = std::move(cache);

    const juce::SpinLock::ScopedLockType lock(m_snapshotLock);
    m_snapshot = std::move(snapshot);
}

void SamplerEngine::noteOn(int note, int velocity)
{
    if (note < 0 || note > 127 || ! m_active)
        return;
    ++m_noteDown[(size_t) note];
    const juce::SpinLock::ScopedLockType lock(m_eventLock);
    m_events.push_back({ note, juce::jlimit(1, 127, velocity) });
}

void SamplerEngine::noteOff(int note)
{
    if (note < 0 || note > 127)
        return;
    if (m_noteDown[(size_t) note] > 0)
        --m_noteDown[(size_t) note];
    const juce::SpinLock::ScopedLockType lock(m_eventLock);
    m_events.push_back({ note, 0 });
}

void SamplerEngine::allNotesOff()
{
    for (int n = 0; n < 128; ++n)
    {
        m_noteDown[(size_t) n] = 0;
        const juce::SpinLock::ScopedLockType lock(m_eventLock);
        m_events.push_back({ n, 0 });
    }
}

void SamplerEngine::handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& m)
{
    if (! m_active)
        return;
    if (m.isNoteOn())
        noteOn(m.getNoteNumber(), m.getVelocity());
    else if (m.isNoteOff())
        noteOff(m.getNoteNumber());
    else if (m.isAllNotesOff() || m.isAllSoundOff())
        allNotesOff();
    else
        return;

    if (onNotesChanged)
        juce::MessageManager::callAsync([cb = onNotesChanged] { cb(); });
}

void SamplerEngine::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    m_deviceRate = device != nullptr && device->getCurrentSampleRate() > 0 ? device->getCurrentSampleRate() : 44100.0;
    m_monoScratch.reserve((size_t) juce::jmax(4096, device != nullptr ? device->getCurrentBufferSizeSamples() * 2 : 4096));
}

void SamplerEngine::startNote(int note, int velocity)
{
    std::shared_ptr<const Snapshot> snapshot;
    {
        const juce::SpinLock::ScopedLockType lock(m_snapshotLock);
        snapshot = m_snapshot;
    }
    if (snapshot == nullptr)
        return;

    // Round robin: the zones for this key and velocity which take turns; the cycle is as
    // long as their highest position, and only advances when there are such zones
    int rrLength = 0;
    for (const auto& lz : snapshot->zones)
    {
        const auto& z = lz.zone;
        if (z.roundRobin > 0 && note >= z.keyLow && note <= z.keyHigh && velocity >= z.velLow && velocity <= z.velHigh)
            rrLength = juce::jmax(rrLength, z.roundRobin);
    }
    const int rrStep = rrLength > 0 ? m_roundRobinCounter[(size_t) note]++ % rrLength + 1 : 0;

    for (const auto& lz : snapshot->zones)
    {
        const auto& z = lz.zone;
        if (note < z.keyLow || note > z.keyHigh || velocity < z.velLow || velocity > z.velHigh)
            continue;
        if (z.roundRobin > 0 && z.roundRobin != rrStep)
            continue;
        if (lz.audio == nullptr || lz.audio->getNumSamples() == 0)
            continue;

        // A free voice, else the oldest one
        Voice* voice = nullptr;
        for (auto& v : m_voices)
            if (! v.active) { voice = &v; break; }
        if (voice == nullptr)
            voice = &*std::min_element(m_voices.begin(), m_voices.end(),
                                       [](const Voice& a, const Voice& b) { return a.age < b.age; });

        const double semitones = note - z.root + z.tuneCents / 100.0;
        const float gain = juce::Decibels::decibelsToGain((float) z.volumeDb) * ((float) velocity / 127.0f);
        const float pan = (float) juce::jlimit(-1.0, 1.0, z.pan);
        voice->active = true;
        voice->note = note;
        voice->snapshot = snapshot;
        voice->zone = &lz;
        voice->position = 0.0;
        voice->increment = lz.sampleRate / m_deviceRate * std::pow(2.0, semitones / 12.0);
        voice->forward = true;
        voice->gainL = gain * (pan > 0 ? 1.0f - pan : 1.0f);
        voice->gainR = gain * (pan < 0 ? 1.0f + pan : 1.0f);
        voice->envelope = 0.0f;
        voice->envelopeStep = 1.0f / juce::jmax(1.0f, kAttackSeconds * (float) m_deviceRate);
        voice->releasing = false;
        voice->age = ++m_voiceCounter;
    }
}

void SamplerEngine::stopNote(int note)
{
    for (auto& v : m_voices)
        if (v.active && v.note == note && ! v.releasing)
        {
            v.releasing = true;
            v.envelopeStep = -v.envelope / juce::jmax(1.0f, kReleaseSeconds * (float) m_deviceRate);
        }
}

void SamplerEngine::render(float* left, float* right, int numSamples)
{
    for (auto& v : m_voices)
    {
        if (! v.active)
            continue;
        const auto& audio = *v.zone->audio;
        const auto& z = v.zone->zone;
        const int length = audio.getNumSamples();
        const float* l = audio.getReadPointer(0);
        const float* r = audio.getReadPointer(audio.getNumChannels() > 1 ? 1 : 0);
        const bool loops = z.hasLoop() && z.loopEnd < length;

        for (int i = 0; i < numSamples; ++i)
        {
            // Envelope: attack to 1, release to 0
            v.envelope += v.envelopeStep;
            if (! v.releasing && v.envelope >= 1.0f) { v.envelope = 1.0f; v.envelopeStep = 0.0f; }
            if (v.releasing && v.envelope <= 0.0f) { v.active = false; break; }

            const int index = (int) v.position;
            if (index >= length - 1 && ! loops) { v.active = false; break; }
            const float frac = (float) (v.position - index);
            const int next = loops && index + 1 > z.loopEnd ? z.loopStart : juce::jmin(index + 1, length - 1);
            const float sl = l[index] + (l[next] - l[index]) * frac;
            const float sr = r[index] + (r[next] - r[index]) * frac;
            left[i] += sl * v.gainL * v.envelope;
            right[i] += sr * v.gainR * v.envelope;

            // Advance; loops wrap while the voice sounds
            if (v.forward)
            {
                v.position += v.increment;
                if (loops && v.position > z.loopEnd + 1)
                {
                    if (z.loopType == 1)
                    {
                        v.forward = false;
                        v.position = 2.0 * (z.loopEnd + 1) - v.position;
                    }
                    else
                        v.position -= (z.loopEnd + 1 - z.loopStart);
                }
            }
            else
            {
                v.position -= v.increment;
                if (v.position < z.loopStart)
                {
                    v.forward = true;
                    v.position = 2.0 * z.loopStart - v.position;
                }
            }
            v.position = juce::jlimit(0.0, (double) (length - 1), v.position);
        }
        if (! v.active)
            v.snapshot.reset();
    }
}

void SamplerEngine::audioDeviceIOCallbackWithContext(const float* const*, int,
                                                     float* const* outputs, int numOutputs, int numSamples,
                                                     const juce::AudioIODeviceCallbackContext&)
{
    // The device manager mixes its callbacks itself: each one writes (not adds) its output
    std::vector<std::pair<int, int>> events;
    {
        const juce::SpinLock::ScopedTryLockType lock(m_eventLock);
        if (lock.isLocked())
            events.swap(m_events);
    }
    for (auto [note, velocity] : events)
    {
        if (velocity > 0)
            startNote(note, velocity);
        else
            stopNote(note);
    }

    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            juce::FloatVectorOperations::clear(outputs[ch], numSamples);
    if (numOutputs <= 0 || outputs[0] == nullptr)
        return;

    float* left = outputs[0];
    float* right = numOutputs > 1 && outputs[1] != nullptr ? outputs[1] : nullptr;
    if (right != nullptr)
    {
        render(left, right, numSamples);
        return;
    }
    // Mono output: mix both sides
    m_monoScratch.assign((size_t) numSamples, 0.0f);
    render(left, m_monoScratch.data(), numSamples);
    for (int i = 0; i < numSamples; ++i)
        left[i] = 0.5f * (left[i] + m_monoScratch[(size_t) i]);
}

} // namespace sampleworks::instrument
