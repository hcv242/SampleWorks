/*
  ==============================================================================

    SamplerEditor.cpp
    Sampler (SampleWorks' multisampler plugin)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "SamplerEditor.h"
#include "SamplerExport.h"
#include "../DSP/LoopFinder.h"
#include "../Utils/NoteNames.h"

namespace sampler
{

using namespace palette;

namespace
{
    // The panel's size at scale 1: with the keyzones shown, and without them
    constexpr int kWidth = 1240, kHeight = 860, kKeysHeight = 280;
    constexpr float kMinScale = 0.65f, kMaxScale = 1.6f;
    const juce::String minus = juce::String::fromUTF8("\xe2\x88\x92");

    juce::String signedNumber(double v, int decimals, const juce::String& unit)
    {
        const auto text = juce::String(std::abs(v), decimals);
        return (text.getDoubleValue() == 0.0 ? juce::String() : v < 0 ? minus : juce::String("+")) + text + unit;
    }

    double typedNumber(const juce::String& t) { return t.replace(minus, "-").retainCharacters("0123456789.-+").getDoubleValue(); }
}

SamplerEditor::SamplerEditor(SamplerProcessor& p)
    : juce::AudioProcessorEditor(p), m_processor(p),
      m_keyboard(p.keyboardState),
      m_zoneMap(m_keyboard),
      m_routing(p.getParameters(), id::routing, "Routing"),
      m_drivePosition(p.getParameters(), id::drivePosition, "Drive"),
      m_balance(p.getParameters(), id::balance, "Balance", true),
      m_pitchAmount(p.getParameters(), id::pitchEnvPitch, "To Pitch", true),
      m_positionAmount(p.getParameters(), id::positionEnvAmount, "To Position", true),
      m_speedSync(p.getParameters(), id::speedSync, "Sync to Tempo"),
      m_legato(p.getParameters(), id::legato, "Legato"),
      m_bendUp(p.getParameters(), id::bendUp, "Up"),
      m_bendDown(p.getParameters(), id::bendDown, "Down"),
      m_stretchMode(p.getParameters(), id::stretchMode, "Stretch"),
      m_unisonVoices(p.getParameters(), id::unisonVoices, "Voices"),
      m_unisonDetune(p.getParameters(), id::unisonDetune, "Detune"),
      m_unisonSpread(p.getParameters(), id::unisonSpread, "Spread"),
      m_unisonMode(p.getParameters(), id::unisonMode, juce::String()),
      m_fmView(p.getParameters()),
      m_fmRatio(p.getParameters(), id::fmRatio, "Ratio"),
      m_fmFine(p.getParameters(), id::fmFine, "Fine", true),
      m_fmAmount(p.getParameters(), id::fmAmount, "Amount"),
      m_fmFeedback(p.getParameters(), id::fmFeedback, "Feedback"),
      m_fmEnv(p.getParameters(), id::fmEnv, "Envelope"),
      m_position(p.getParameters(), id::position, "Position"),
      m_grainSize(p.getParameters(), id::grainSize, "Grain"),
      m_startPhase(p.getParameters(), id::startPhase, "Phase"),
      m_positionMode(p.getParameters(), id::positionMode, juce::String()),
      m_meter(p.outputPeak)
{
    setLookAndFeel(&m_look);
    auto& state = p.getParameters();

    // Program bar
    for (auto* b : { &m_prevProgram, &m_nextProgram, &m_programButton, &m_load, &m_addSamples, &m_clear, &m_export })
        addAndMakeVisible(*b);
    m_prevProgram.onClick = [this] { selectProgram((currentSlot() + 127) % 128); };
    m_nextProgram.onClick = [this] { selectProgram((currentSlot() + 1) % 128); };
    m_programButton.onClick = [this] { showProgramMenu(); };
    m_load.onClick = [this] { chooseFiles(false); };
    m_export.onClick = [this] { exportProgram(); };
    m_export.setTooltip("Export this program as an instrument (SFZ, SoundFont, Ableton, Bitwig, DecentSampler, ...)");
    m_addSamples.onClick = [this] { chooseFiles(true); };
    addAndMakeVisible(m_brand);
    m_brand.setTooltip("Colour scheme");
    m_brand.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    m_brand.onClick = [this] { showThemeMenu(); };
    m_keysButton.setClickingTogglesState(true);
    m_keysButton.setTooltip("Show or hide the keyzones: the zone map and the keyboard");
    m_keysButton.onClick = [this] { setKeysShown(m_keysButton.getToggleState()); };
    addAndMakeVisible(m_keysButton);
    m_clear.onClick = [this]
    {
        m_processor.setProgram(currentSlot(), nullptr);
        m_selectedZone = 0;
    };

    // Sample and zone
    addAndMakeVisible(m_wave);
    m_wave.onLoopChanged = [this](const LoopEdit::State& s) { editZone([&s](Zone& z) { z.loop = s; }); };
    m_wave.onContextMenu = [this](juce::int64 frame) { showSampleMenu(frame); };
    m_wave.onCyclePlay = [this](int cycle) { playCycle(cycle); };
    m_wave.getPlayheads = [this]
    {
        std::vector<std::pair<int, float>> heads;
        for (auto& h : m_processor.getEngine().playheads)
            if (const int zone = h.zone.load(); zone >= 0)
                heads.emplace_back(zone, h.position.load());
        return heads;
    };
    for (auto* b : { &m_zoomOut, &m_zoomIn, &m_zoomAll })
        addAndMakeVisible(*b);
    m_zoomOut.onClick = [this] { m_wave.zoom(0.5); };
    m_zoomIn.onClick = [this] { m_wave.zoom(2.0); };
    m_zoomAll.onClick = [this] { m_wave.resetZoom(); };
    m_zoomOut.setTooltip("Zoom out of the sample (or pinch, or scroll down over it)");
    m_zoomIn.setTooltip("Zoom in on the sample (or pinch, or scroll up over it: zooms at the pointer). Swipe sideways, Shift-scroll or drag the bar under the waveform to move along it");
    m_zoomAll.setTooltip("Show the whole sample");
    m_wave.onViewChanged = [this] { updateZoomButtons(); };
    updateZoomButtons();
    for (auto* b : { &m_prevFile, &m_nextFile })
    {
        addAndMakeVisible(*b);
        b->onClick = [this, b] { stepFile(b == &m_prevFile ? -1 : 1); };
    }
    m_prevFile.setTooltip("Load the previous sample or instrument in the loaded file's folder (with several zones: only the selected zone's sample changes)");
    m_nextFile.setTooltip("Load the next sample or instrument in the loaded file's folder (with several zones: only the selected zone's sample changes)");
    for (auto* b : { &m_prevZone, &m_nextZone, &m_findLoop, &m_deleteZone, &m_cutLoop, &m_resetLoop, &m_seam })
        addAndMakeVisible(*b);
    m_findLoop.setTooltip("Find the best loop in the selection (drag over the waveform); with none, around the current loop or in the second half of the sample. Press again for the next one");
    m_cutLoop.setTooltip("Set the sample end to the loop end");
    m_resetLoop.setTooltip("Back to the start, end and loop the zone was loaded with");
    m_seam.setTooltip("Show the loop's seam: its end joined to its start, zoomed in (wheel zooms)");
    m_seam.setClickingTogglesState(true);
    m_seam.onClick = [this] { m_wave.setSeamView(m_seam.getToggleState()); updateZoomButtons(); };
    m_cutLoop.onClick = [this] { editZone([](Zone& z) { if (z.loop.loopOn) LoopEdit::cutToLoopEnd(z.loop); }); };
    m_resetLoop.onClick = [this] { editZone([](Zone& z) { z.loop = z.original; }); };
    m_prevZone.onClick = [this] { if (m_program && ! m_program->zones.empty()) { m_selectedZone = (m_selectedZone + (int) m_program->zones.size() - 1) % (int) m_program->zones.size(); refresh(); } };
    m_nextZone.onClick = [this] { if (m_program && ! m_program->zones.empty()) { m_selectedZone = (m_selectedZone + 1) % (int) m_program->zones.size(); refresh(); } };
    m_findLoop.onClick = [this] { findLoop(); };
    m_deleteZone.onClick = [this]
    {
        if (m_program == nullptr || selectedZone() == nullptr)
            return;
        auto program = std::make_shared<Program>(*m_program);
        program->zones.erase(program->zones.begin() + m_selectedZone);
        m_selectedZone = juce::jmax(0, m_selectedZone - 1);
        m_processor.setProgram(currentSlot(), program);
    };

    auto keyField = [this](ValueField* f, int Zone::* member, int lo, int hi)
    {
        f->getText = [this, member] { auto* z = selectedZone(); return z ? sampleworks::noteName(z->*member) : juce::String(); };
        f->onDrag = [this, member, lo, hi](int steps, bool fine) { editZone([=](Zone& z) { z.*member = juce::jlimit(lo, hi, z.*member + steps * (fine ? 1 : 1)); }); };
        f->onTyped = [this, member](const juce::String& t)
        {
            const int note = sampleworks::parseNoteName(t);
            if (note >= 0)
                editZone([=](Zone& z) { z.*member = note; });
        };
    };
    auto intField = [this](ValueField* f, int Zone::* member, int lo, int hi, std::function<juce::String(int)> text)
    {
        f->getText = [this, member, text] { auto* z = selectedZone(); return z ? text(z->*member) : juce::String(); };
        f->onDrag = [this, member, lo, hi](int steps, bool fine) { editZone([=](Zone& z) { z.*member = juce::jlimit(lo, hi, z.*member + steps * (fine ? 1 : (hi - lo > 300 ? 5 : 1))); }); };
        f->onTyped = [this, member, lo, hi](const juce::String& t) { editZone([=](Zone& z) { z.*member = juce::jlimit(lo, hi, (int) std::round(typedNumber(t))); }); };
    };

    m_root = addField("Root");
    keyField(m_root, &Zone::root, 0, 127);
    m_tune = addField("Tune");
    intField(m_tune, &Zone::tuneCents, -2400, 2400, [](int v) { return signedNumber(v, 0, " ct"); });
    m_keyLow = addField("Key Low");
    keyField(m_keyLow, &Zone::keyLow, 0, 127);
    m_keyHigh = addField("Key High");
    keyField(m_keyHigh, &Zone::keyHigh, 0, 127);
    m_velLow = addField("Vel Low");
    intField(m_velLow, &Zone::velLow, 1, 127, [](int v) { return juce::String(v); });
    m_velHigh = addField("Vel High");
    intField(m_velHigh, &Zone::velHigh, 1, 127, [](int v) { return juce::String(v); });

    m_volume = addField("Volume");
    m_volume->getText = [this] { auto* z = selectedZone(); return z ? signedNumber(z->volumeDb, 1, " dB") : juce::String(); };
    m_volume->onDrag = [this](int steps, bool fine) { editZone([=](Zone& z) { z.volumeDb = juce::jlimit(-60.0f, 24.0f, z.volumeDb + (float) steps * (fine ? 0.1f : 0.5f)); }); };
    m_volume->onTyped = [this](const juce::String& t) { editZone([v = (float) typedNumber(t)](Zone& z) { z.volumeDb = juce::jlimit(-60.0f, 24.0f, v); }); };

    m_pan = addField("Pan");
    m_pan->getText = [this]
    {
        auto* z = selectedZone();
        if (z == nullptr) return juce::String();
        const int v = juce::roundToInt(z->pan * 100.0f);
        return v == 0 ? juce::String("C") : v < 0 ? "L" + juce::String(-v) : "R" + juce::String(v);
    };
    m_pan->onDrag = [this](int steps, bool) { editZone([=](Zone& z) { z.pan = juce::jlimit(-1.0f, 1.0f, z.pan + (float) steps * 0.02f); }); };
    m_pan->onTyped = [this](const juce::String& t)
    {
        float v = (float) typedNumber(t) / 100.0f;
        if (t.trim().startsWithIgnoreCase("l")) v = -std::abs(v);
        editZone([=](Zone& z) { z.pan = juce::jlimit(-1.0f, 1.0f, v); });
    };

    m_rr = addField("Round Robin");
    intField(m_rr, &Zone::roundRobin, 0, 16, [](int v) { return v == 0 ? juce::String("Always") : "#" + juce::String(v); });

    m_loopOn = addField("Loop");
    m_loopOn->getText = [this] { auto* z = selectedZone(); return z ? juce::String(z->loop.loopOn ? "On" : "Off") : juce::String(); };
    m_loopOn->onClick = [this] { editZone([](Zone& z)
    {
        z.loop.loopOn = ! z.loop.loopOn;
        if (z.loop.loopOn && z.loop.loopLength() < LoopEdit::kMinLoopLength)
        {
            z.loop.loopStart = z.loop.sampleStart;
            z.loop.loopEnd = z.loop.sampleEnd;
        }
    }); };

    m_loopMode = addField("Loop Mode");
    m_loopMode->getText = [this] { auto* z = selectedZone(); return z ? juce::String(z->loopMode == LoopMode::Forward ? "Forward" : "Ping-Pong") : juce::String(); };
    m_loopMode->onClick = [this] { editZone([](Zone& z) { z.loopMode = z.loopMode == LoopMode::Forward ? LoopMode::PingPong : LoopMode::Forward; }); };

    m_crossfade = addField("Crossfade");
    m_crossfade->getText = [this]
    {
        auto* z = selectedZone();
        if (z == nullptr || z->sample == nullptr) return juce::String();
        const double ms = (double) z->loop.crossfade / z->sample->sampleRate * 1000.0;
        return z->loop.crossfade == 0 ? juce::String("Off") : ms < 1000.0 ? juce::String(ms, 1) + " ms" : juce::String(ms / 1000.0, 2) + " s";
    };
    m_crossfade->onDrag = [this](int steps, bool fine)
    {
        editZone([=](Zone& z)
        {
            const auto unit = (juce::int64) juce::jmax(1.0, z.sample->sampleRate * (fine ? 0.001 : 0.005));
            LoopEdit::setCrossfade(z.loop, juce::jmax<juce::int64>(0, z.loop.crossfade + steps * unit));
        });
    };
    m_crossfade->onTyped = [this](const juce::String& t)
    {
        const double ms = typedNumber(t) * (t.containsIgnoreCase("ms") || ! t.containsIgnoreCase("s") ? 1.0 : 1000.0);
        editZone([=](Zone& z) { LoopEdit::setCrossfade(z.loop, (juce::int64) (ms / 1000.0 * z.sample->sampleRate)); });
    };

    m_curve = addField("XF Curve");
    m_curve->getText = [this]
    {
        auto* z = selectedZone();
        if (z == nullptr) return juce::String();
        switch (z->loop.curve)
        {
            case LoopRecipe::CrossfadeCurve::Linear: return juce::String("Linear");
            case LoopRecipe::CrossfadeCurve::EqualPower: return juce::String("Equal Power");
            default: return juce::String("S-Curve");
        }
    };
    m_curve->onClick = [this] { editZone([](Zone& z) { z.loop.curve = (LoopRecipe::CrossfadeCurve) (((int) z.loop.curve + 1) % 3); }); };

    m_lengthLock = addField("Length Lock");
    m_lengthLock->getText = [this] { return juce::String(m_lockLength ? "On" : "Off"); };
    m_lengthLock->onClick = [this] { m_lockLength = ! m_lockLength; m_wave.setLengthLock(m_lockLength); };

    m_stretch = addField("Time Stretch");
    m_stretch->getText = [this] { auto* z = selectedZone(); return z ? juce::String(z->stretch ? "On" : "Off") : juce::String(); };
    m_stretch->onClick = [this] { editZone([](Zone& z) { z.stretch = ! z.stretch; }); };

    m_formant = addField("Formants");
    m_formant->getText = [this] { auto* z = selectedZone(); return z ? juce::String(z->formant ? "Keep" : "Shift") : juce::String(); };
    m_formant->onClick = [this] { editZone([](Zone& z) { z.formant = ! z.formant; }); };

    m_bpm = addField("Sample BPM");
    m_bpm->getText = [this] { auto* z = selectedZone(); return z ? (z->bpm > 0.0f ? juce::String(z->bpm, 2).trimCharactersAtEnd("0").trimCharactersAtEnd(".") : juce::String::fromUTF8("\xe2\x80\x94")) : juce::String(); };
    m_bpm->onDrag = [this](int steps, bool fine) { editZone([=](Zone& z) { z.bpm = juce::jlimit(0.0f, 400.0f, (z.bpm > 0.0f ? z.bpm : 120.0f) + (float) steps * (fine ? 0.1f : 1.0f)); }); };
    m_bpm->onTyped = [this](const juce::String& t) { editZone([v = (float) typedNumber(t)](Zone& z) { z.bpm = juce::jlimit(0.0f, 400.0f, v); }); };

    m_wavetable = addField("Wavetable");
    m_wavetable->getText = [this] { auto* z = selectedZone(); return z ? (z->isSingleCycle() ? juce::String("1 Cycle") : z->wavetableFrame > 0 ? juce::String(z->wavetableFrame) : juce::String("Off")) : juce::String(); };
    m_wavetable->onClick = [this]
    {
        // Off, then the frame sizes that fit the sample (256 to 4096) and the whole of it, a single cycle, in turn
        editZone([](Zone& z)
        {
            const int length = z.numFrames();
            int next = length <= Wavetable::kMaxFrameSize && length >= Wavetable::kMinFrameSize && length > z.wavetableFrame ? length : 0;
            for (int size : wavetableFrameSizes())
                if (size > z.wavetableFrame && size <= length && (next == 0 || size < next))
                    next = size;
            z.wavetableFrame = next;
        });
    };
    m_wavetable->setTooltip("Plays the sample as an oscillator: a wavetable of single-cycle frames this long, moved through by Position "
                            "(found in the file for Serum, Vital, Bitwig and Surge wavetables), or 1 Cycle, the whole sample");

    // Keys
    m_keyboard.onViewChanged = [this] { m_zoneMap.repaint(); };
    addAndMakeVisible(m_keyboard);
    addAndMakeVisible(m_zoneMap);
    m_zoneMap.onSelect = [this](int index) { m_selectedZone = index; refresh(); };
    m_zoneMap.onZoneChanged = [this](int index, const Zone& changed)
    {
        m_selectedZone = index;
        editZone([&changed](Zone& z)
        {
            z.keyLow = changed.keyLow; z.keyHigh = changed.keyHigh;
            z.velLow = changed.velLow; z.velHigh = changed.velHigh;
            z.root = changed.root;
        });
    };
    m_zoneMap.onFilesDropped = [this](const juce::StringArray& files, int key) { loadFiles(files, key); };
    m_zoneMap.onZoneMenu = [this](int zone, const std::vector<int>& stacked, int key, int vel) { showZoneMenu(zone, stacked, key, vel); };
    m_zoneMap.getSoundingZones = [this]
    {
        std::vector<int> zones;
        for (auto& h : m_processor.getEngine().playheads)
            if (const int z = h.zone.load(); z >= 0)
                zones.push_back(z);
        return zones;
    };

    // Filters
    const char* filterParams[6][2] = { { "Cutoff", "Cutoff" }, { "Resonance", "Resonance" }, { "Drive", "Drive" },
                                       { "KeyTrack", "Key Track" }, { "EnvAmount", "Env" }, { "Shape", "Shape" } };
    for (int f = 0; f < 2; ++f)
    {
        m_filterType[(size_t) f] = std::make_unique<ParamChoice>(state, id::filter(f, "Type"), juce::String());
        addAndMakeVisible(*m_filterType[(size_t) f]);
        for (int k = 0; k < 6; ++k)
        {
            m_filterKnobs[(size_t) f][(size_t) k] = std::make_unique<ParamKnob>(state, id::filter(f, filterParams[k][0]), filterParams[k][1], k == 4);
            addAndMakeVisible(*m_filterKnobs[(size_t) f][(size_t) k]);
        }
    }
    addAndMakeVisible(m_routing);
    addAndMakeVisible(m_drivePosition);
    addAndMakeVisible(m_balance);

    // Modulation
    const char* tabNames[] = { "Amp", "Filter", "Pitch", "Position", "LFO 1", "LFO 2", "LFO 3", "FM" };
    for (juce::Component* c : std::initializer_list<juce::Component*> { &m_fmView, &m_fmRatio, &m_fmFine, &m_fmAmount, &m_fmFeedback, &m_fmEnv })
        addChildComponent(c);
    m_fmEnv.box().setTooltip("The envelope that shapes the FM depth over each note (None: the Amount as it is)");
    for (int t = 0; t < (int) m_tabs.size(); ++t)
    {
        m_tabs[(size_t) t].setButtonText(tabNames[t]);
        m_tabs[(size_t) t].setClickingTogglesState(false);
        m_tabs[(size_t) t].onClick = [this, t] { showTab(t); };
        addAndMakeVisible(m_tabs[(size_t) t]);
    }
    const char* envKeys[] = { "amp", "filter", "pitch", "position" };
    const char* stages[4][2] = { { "Attack", "Attack" }, { "Decay", "Decay" }, { "Sustain", "Sustain" }, { "Release", "Release" } };
    for (int e = 0; e < kNumEnvs; ++e)
    {
        m_envViews[(size_t) e] = std::make_unique<EnvelopeView>(state, envKeys[e]);
        addChildComponent(*m_envViews[(size_t) e]);
        for (int k = 0; k < 4; ++k)
        {
            m_envKnobs[(size_t) e][(size_t) k] = std::make_unique<ParamKnob>(state, id::env(envKeys[e], stages[k][0]), stages[k][1]);
            addChildComponent(*m_envKnobs[(size_t) e][(size_t) k]);
        }
    }
    addChildComponent(m_pitchAmount);
    addChildComponent(m_positionAmount);
    for (int l = 0; l < kNumLfos; ++l)
    {
        auto& c = m_lfos[(size_t) l];
        c.view = std::make_unique<LfoView>(state, l, [this, l] { return m_processor.getEngine().lfoValues[(size_t) l].load(); });
        c.shape = std::make_unique<ParamChoice>(state, id::lfo(l, "Shape"), "Shape");
        c.dest = std::make_unique<ParamChoice>(state, id::lfo(l, "Dest"), "Destination", modDestGroups());
        c.division = std::make_unique<ParamChoice>(state, id::lfo(l, "Division"), "Length");
        c.rate = std::make_unique<ParamKnob>(state, id::lfo(l, "Rate"), "Rate");
        c.phase = std::make_unique<ParamKnob>(state, id::lfo(l, "Phase"), "Phase");
        c.amount = std::make_unique<ParamKnob>(state, id::lfo(l, "Amount"), "Amount", true);
        c.sync = std::make_unique<ParamToggle>(state, id::lfo(l, "Sync"), "Tempo Sync");
        c.songPos = std::make_unique<ParamToggle>(state, id::lfo(l, "SongPos"), "Song Position");
        c.retrigger = std::make_unique<ParamToggle>(state, id::lfo(l, "Retrigger"), "Retrigger");
        for (juce::Component* comp : std::initializer_list<juce::Component*> { c.view.get(), c.shape.get(), c.dest.get(), c.division.get(), c.rate.get(),
                                                                              c.phase.get(), c.amount.get(), c.sync.get(), c.songPos.get(), c.retrigger.get() })
            addChildComponent(comp);
    }

    // Modulation matrix (in the zone box, by its Matrix button)
    for (int m = 0; m < kMatrixSlots; ++m)
    {
        auto& row = m_matrix[(size_t) m];
        row.source = std::make_unique<ParamChoice>(state, id::matrix(m, "Source"), juce::String());
        row.dest = std::make_unique<ParamChoice>(state, id::matrix(m, "Dest"), juce::String(), modDestGroups());
        row.amount = std::make_unique<ParamField>(state, id::matrix(m, "Amount"), juce::String(m + 1));
        row.source->box().setTooltip("Slot " + juce::String(m + 1) + ": the source");
        row.dest->box().setTooltip("Slot " + juce::String(m + 1) + ": what it moves");
        row.amount->setTooltip("How far (and which way) the source moves it: drag, double-click to type, alt-click for 0");
        for (juce::Component* comp : std::initializer_list<juce::Component*> { row.source.get(), row.dest.get(), row.amount.get() })
            addChildComponent(comp);
    }
    m_zoneButton.setTooltip("The selected zone's settings");
    m_zoneButton.onClick = [this] { setMatrixShown(false); };
    m_zoneButton.setToggleState(true, juce::dontSendNotification);
    addAndMakeVisible(m_zoneButton);
    m_matrixButton.setTooltip("The modulation matrix: sources to destinations");
    m_matrixButton.onClick = [this] { setMatrixShown(true); };
    addAndMakeVisible(m_matrixButton);

    // Master
    struct M { const juce::String& paramId; const char* label; bool bipolar; };
    for (auto m : { M { id::volume, "Volume", false }, M { id::tune, "Tune", true }, M { id::fine, "Fine", true },
                    M { id::velocity, "Velocity", false }, M { id::glide, "Glide", false },
                    M { id::polyphony, "Polyphony", false }, M { id::speed, "Speed", false } })
    {
        m_master.push_back(std::make_unique<ParamKnob>(state, m.paramId, m.label, m.bipolar));
        addAndMakeVisible(*m_master.back());
    }
    addAndMakeVisible(m_speedSync);
    for (auto* f : { &m_bendUp, &m_bendDown })
        addAndMakeVisible(f);
    m_bendUp.setTooltip("Pitch bend up: semitones with the wheel fully up (drag, scroll or double-click to type; alt-click: 2 st)");
    m_bendDown.setTooltip("Pitch bend down: semitones with the wheel fully down (drag, scroll or double-click to type; alt-click: 2 st)");
    for (auto& c : m_lfos)
        c.phase->setFullCircle();
    addAndMakeVisible(m_legato);
    m_legato.setTooltip("Legato: one note at a time. A note played while another is held carries on the sounding one "
                        "(no new attack), gliding by Glide; letting go goes back to the key still held.");
    for (juce::Component* c : std::initializer_list<juce::Component*> { &m_stretchMode, &m_unisonVoices, &m_unisonDetune, &m_unisonSpread, &m_unisonMode, &m_position, &m_positionMode, &m_grainSize, &m_startPhase })
        addAndMakeVisible(c);
    m_startPhase.setFullCircle();

    addAndMakeVisible(m_meter);
    m_meter.setTooltip("Output level (click to clear the peaks)");
    m_prevProgram.setButtonText(juce::String::fromUTF8("\xe2\x80\xb9"));
    m_nextProgram.setButtonText(juce::String::fromUTF8("\xe2\x80\xba"));
    m_prevZone.setButtonText(juce::String::fromUTF8("\xe2\x80\xb9"));
    m_nextZone.setButtonText(juce::String::fromUTF8("\xe2\x80\xba"));
    for (auto& t : m_tabs)
        t.setClickingTogglesState(false);
    applyAccents();

    // Move every control onto the canvas, which is drawn scaled to the window
    m_canvas.onPaint = [this](juce::Graphics& g) { paintCanvas(g); };
    for (auto* child : juce::Array<juce::Component*>(getChildren()))
        m_canvas.addChildComponent(child);   // keeps whether it is visible
    addAndMakeVisible(m_canvas);

    m_processor.addChangeListener(this);
    const bool keys = m_processor.showKeyzones.load();
    m_keysButton.setToggleState(keys, juce::dontSendNotification);
    m_keyboard.setVisible(keys);
    m_zoneMap.setVisible(keys);
    const float scale = juce::jlimit(kMinScale, kMaxScale, m_processor.editorScale.load());
    setSize(juce::roundToInt((float) kWidth * scale), juce::roundToInt((float) logicalHeight() * scale));
    setResizable(true, true);
    applySizeLimits();
    showTab(AmpTab);
    showTab(Lfo1Tab);
    refresh();
    startTimerHz(15);

    m_modKnobs[ModKnob::Volume] = m_master[0].get();
    m_modKnobs[ModKnob::Tune] = m_master[1].get();
    m_modKnobs[ModKnob::Position] = &m_position;
    m_modKnobs[ModKnob::FmAmount] = &m_fmAmount;
    for (size_t k = 0; k < 6; ++k)
    {
        m_modKnobs[ModKnob::Filter1 + k] = m_filterKnobs[0][k].get();
        m_modKnobs[ModKnob::Filter2 + k] = m_filterKnobs[1][k].get();
    }
    for (size_t k = 0; k < 16; ++k)
        m_modKnobs[ModKnob::Envelopes + k] = m_envKnobs[k / 4][k % 4].get();
    m_modTimer.startTimerHz(60);
}

SamplerEditor::~SamplerEditor()
{
    m_modTimer.stopTimer();
    m_processor.removeChangeListener(this);
    setLookAndFeel(nullptr);
}

ValueField* SamplerEditor::addField(const juce::String& label)
{
    m_fields.push_back(std::make_unique<ValueField>(label));
    addAndMakeVisible(*m_fields.back());
    return m_fields.back().get();
}

//==============================================================================

int SamplerEditor::logicalHeight() const
{
    return m_keysButton.getToggleState() ? kHeight : kHeight - kKeysHeight;
}

void SamplerEditor::applySizeLimits()
{
    // Any size between the smallest and the largest scale, the panel's shape kept
    const double aspect = (double) kWidth / (double) logicalHeight();
    getConstrainer()->setFixedAspectRatio(aspect);
    setResizeLimits(juce::roundToInt(kWidth * kMinScale), juce::roundToInt(logicalHeight() * kMinScale),
                    juce::roundToInt(kWidth * kMaxScale), juce::roundToInt(logicalHeight() * kMaxScale));
}

void SamplerEditor::setMatrixShown(bool shown)
{
    m_matrixButton.setToggleState(shown, juce::dontSendNotification);
    m_zoneButton.setToggleState(! shown, juce::dontSendNotification);
    for (auto& f : m_fields)
        f->setVisible(! shown);
    for (auto* b : { &m_prevZone, &m_nextZone, &m_findLoop, &m_deleteZone, &m_cutLoop, &m_resetLoop, &m_seam })
        b->setVisible(! shown);
    for (auto& row : m_matrix)
    {
        row.source->setVisible(shown);
        row.dest->setVisible(shown);
        row.amount->setVisible(shown);
    }
    repaint();
}

void SamplerEditor::setKeysShown(bool shown)
{
    m_processor.showKeyzones.store(shown);
    m_keysButton.setToggleState(shown, juce::dontSendNotification);
    m_keyboard.setVisible(shown);
    m_zoneMap.setVisible(shown);
    // The window grows or shrinks by the keyzones, at the same scale
    const float scale = m_scale;
    setSize(juce::roundToInt((float) kWidth * scale), juce::roundToInt((float) logicalHeight() * scale));
    applySizeLimits();
    resized();
    repaint();
}

void SamplerEditor::paint(juce::Graphics& g)
{
    g.fillAll(chassis);
}

void SamplerEditor::paintCanvas(juce::Graphics& g)
{
    g.fillAll(chassis);

    // The program box (its arrows and name are buttons over it)
    SamplerLook::drawField(g, m_programPill.toFloat());
    g.setColour(panelEdge);
    g.drawVerticalLine(m_programButton.getX() - 3, (float) m_programPill.getY() + 4.0f, (float) m_programPill.getBottom() - 4.0f);

    // Status: loading, messages, the number of zones
    {
        juce::String text = m_processor.isLoading()
            ? "Loading " + juce::String(juce::roundToInt(m_processor.getLoadProgress() * 100.0f)) + " %"
            : m_message;
        if (text.isEmpty() && m_program != nullptr)
            text = juce::String((int) m_program->zones.size()) + ((int) m_program->zones.size() == 1 ? " zone" : " zones");
        g.setFont(SamplerLook::valueFont(12.0f));
        g.setColour(engraved);
        g.drawFittedText(text, m_barArea.withLeft(m_export.getRight() + 16).withRight(m_meter.getX() - 16), juce::Justification::centredRight, 1, 0.8f);
    }

    SamplerLook::drawSection(g, m_sampleArea.toFloat(), "Sample");
    SamplerLook::drawSection(g, m_zoneArea.toFloat(), " ");   // (its title strip holds the Zone / Matrix tabs)
    SamplerLook::drawSection(g, m_filterAreas[0].toFloat(), "Filter 1");
    SamplerLook::drawSection(g, m_filterAreas[1].toFloat(), "Filter 2");
    SamplerLook::drawSection(g, m_envArea.toFloat(), "Envelope");
    SamplerLook::drawSection(g, m_lfoArea.toFloat(), "LFO");
    SamplerLook::drawSection(g, m_routingArea.toFloat(), "Routing");
    SamplerLook::drawSection(g, m_masterArea.toFloat(), "Play");
    // Bend's name, like a knob's (its two fields below)
    g.setColour(silk);
    g.setFont(SamplerLook::valueFont(12.0f));
    g.drawFittedText("Bend", m_bendLabel, juce::Justification::centred, 1, 0.7f);
    SamplerLook::drawSection(g, m_unisonArea.toFloat(), "Unison");
    SamplerLook::drawSection(g, m_stretchArea.toFloat(), "Time Stretch");
    // In the sample's title strip: the file the arrows step from
    if (m_program != nullptr && m_program->sourceFile.isNotEmpty())
    {
        g.setFont(SamplerLook::valueFont(11.0f));
        g.setColour(engraved);
        g.drawFittedText(juce::File(m_program->sourceFile).getFileName(),
                         m_sampleArea.withHeight(22).withLeft(m_sampleArea.getX() + 90).withRight(m_zoomOut.getX() - 8),
                         juce::Justification::centredRight, 1, 0.9f);
    }
    if (m_keysButton.getToggleState())
        SamplerLook::drawSection(g, m_keysArea.toFloat(), "Keyzones");
    SamplerLook::drawGrain(g, m_canvas.getLocalBounds());
}

void SamplerEditor::BrandMark::paintButton(juce::Graphics& g, bool highlighted, bool)
{
    // SAMPLER in spaced capitals, then SampleWorks (brighter while the mouse is over it)
    auto mark = getLocalBounds().toFloat().withTrimmedLeft(2.0f);
    g.setFont(juce::Font(juce::FontOptions(15.0f, juce::Font::bold)).withExtraKerningFactor(0.18f));
    g.setColour(brand);
    const float textW = juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), "SAMPLER");
    g.drawText("SAMPLER", mark, juce::Justification::centredLeft, false);
    g.setFont(SamplerLook::valueFont(11.5f));
    g.setColour(highlighted ? silk : engraved);
    g.drawText("SampleWorks", mark.withTrimmedLeft(textW + 10.0f), juce::Justification::centredLeft, false);
}

void SamplerEditor::showThemeMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader("Colour Scheme");
    for (int t = 0; t < palette::numThemes; ++t)
        menu.addItem(t + 1, palette::themeName((palette::Theme) t), true, palette::theme == (palette::Theme) t);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&m_brand),
                       [safe = juce::Component::SafePointer<SamplerEditor>(this)](int result)
                       {
                           if (safe != nullptr && result > 0)
                               safe->setTheme((palette::Theme) (result - 1));
                       });
}

void SamplerEditor::setTheme(palette::Theme t)
{
    // For every Sampler on this computer from now on (the ones open now change when redrawn)
    palette::setTheme(t);
    palette::saveTheme(t);
    m_look.applyTheme();
    applyAccents();
    sendLookAndFeelChange();
    repaint();
}

void SamplerEditor::applyAccents()
{
    // One accent for most things; the envelopes lavender (their shape in the envelope colour), the LFOs in the loop colour
    for (int e = 0; e < kNumEnvs; ++e)
    {
        SamplerLook::setAccent(*m_envViews[(size_t) e], envelope);
        for (auto& k : m_envKnobs[(size_t) e])
            SamplerLook::setAccent(*k, lavender);
    }
    SamplerLook::setAccent(m_pitchAmount, lavender);
    SamplerLook::setAccent(m_positionAmount, lavender);
    for (int t = 0; t < (int) m_tabs.size(); ++t)
        SamplerLook::setAccent(m_tabs[(size_t) t], t < kNumEnvs ? lavender : t == FmTab ? amber : loop);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &m_fmView, &m_fmRatio, &m_fmFine, &m_fmAmount, &m_fmFeedback, &m_fmEnv })
        SamplerLook::setAccent(*c, amber);
    for (auto& c : m_lfos)
        for (juce::Component* comp : std::initializer_list<juce::Component*> { c.view.get(), c.shape.get(), c.dest.get(), c.division.get(), c.rate.get(),
                                                                              c.phase.get(), c.amount.get(), c.sync.get(), c.songPos.get(), c.retrigger.get() })
            SamplerLook::setAccent(*comp, loop);
    SamplerLook::setAccent(m_seam, loop);
    SamplerLook::setAccent(m_zoneMap, amber);
    // Large fills: in Print, the darker orange of the envelope's line (its name in cream, to stay readable)
    const bool print = palette::theme == palette::Theme::Print;
    SamplerLook::setAccent(m_keysButton, print ? envelope.darker(0.2f) : amber);
    m_keysButton.getProperties().set("lightText", print);
    SamplerLook::setAccent(m_legato, print ? envelope.darker(0.2f) : amber);
    // The zone box's tabs: a deep blue when selected, its name white
    for (auto* b : { &m_zoneButton, &m_matrixButton })
    {
        SamplerLook::setAccent(*b, (palette::theme == palette::Theme::Print ? palette::loop : palette::lavender).darker(0.7f));
        b->getProperties().set("lightText", true);
    }
    for (auto& row : m_matrix)
        for (juce::Component* comp : std::initializer_list<juce::Component*> { row.source.get(), row.dest.get(), row.amount.get() })
            SamplerLook::setAccent(*comp, amber);
}

void SamplerEditor::resized()
{
    // Scale the canvas to the window's width (the constrainer keeps the shape)
    m_scale = juce::jlimit(kMinScale, kMaxScale, (float) getWidth() / (float) kWidth);
    m_processor.editorScale.store(m_scale);
    const int height = juce::jmax(logicalHeight(), juce::roundToInt((float) getHeight() / m_scale));
    m_canvas.setTransform({});
    m_canvas.setBounds(0, 0, kWidth, height);
    m_canvas.setTransform(juce::AffineTransform::scale(m_scale));
    layout(m_canvas.getLocalBounds());
}

void SamplerEditor::layout(juce::Rectangle<int> bounds)
{
    // One grid of 16 equal columns across the panel: every knob takes one
    // column, every section starts and ends on a column, so the knobs line up
    // from section to section. Extra height goes to the sample and the keyzones.
    constexpr int margin = 12, header = 22, columns = 16;
    constexpr int knobRowH = 104, fieldH = 24, buttonH = 24, choiceH = 38;
    auto r = bounds.reduced(margin, 0);
    const bool keysShown = m_keysButton.getToggleState();
    m_barArea = r.removeFromTop(40);
    r.removeFromBottom(margin);

    const int colW = r.getWidth() / columns;
    r = r.withWidth(colW * columns);
    auto colX = [&](int c) { return r.getX() + c * colW; };
    auto span = [&](juce::Rectangle<int> row, int from, int count) { return juce::Rectangle<int>(colX(from), row.getY(), colW * count, row.getHeight()); };
    auto cell = [&](juce::Rectangle<int> section, int column, int rowIndex = 0)   // a knob cell (column of the whole grid)
    {
        return juce::Rectangle<int>(colX(column), section.getY() + header + 6 + rowIndex * ParamKnob::cellHeight, colW, ParamKnob::cellHeight);
    };

    const int zoneH = header + 8 + 6 * fieldH + 6 + buttonH + 8;
    const int keysMin = keysShown ? header + 8 + 170 + 4 + 60 + 8 : 0;
    const int spare = juce::jmax(0, r.getHeight() - (zoneH + 3 * knobRowH + keysMin));
    auto rowA = r.removeFromTop(zoneH + (keysShown ? spare / 3 : spare));
    auto rowB = r.removeFromTop(knobRowH);
    auto rowC = r.removeFromTop(knobRowH);
    auto rowD = r.removeFromTop(knobRowH);
    m_keysArea = keysShown ? r : juce::Rectangle<int>();

    // Top bar: the name, program box (arrows, name), the file buttons, status
    m_brand.setBounds(m_barArea.withWidth(190).reduced(0, 8));
    {
        auto bar = m_barArea.reduced(0, 8).withX(colX(3)).withWidth(colW * 13);
        m_programPill = bar.removeFromLeft(colW * 5);
        auto pill = m_programPill.reduced(3, 2);
        m_prevProgram.setBounds(pill.removeFromLeft(24));
        pill.removeFromLeft(2);
        m_nextProgram.setBounds(pill.removeFromLeft(24));
        pill.removeFromLeft(8);
        m_programButton.setBounds(pill);
        bar.removeFromLeft(10);
        m_load.setButtonText("Load");
        m_clear.setButtonText("Clear");
        m_load.setBounds(bar.removeFromLeft(colW - 10));
        bar.removeFromLeft(6);
        m_addSamples.setBounds(bar.removeFromLeft(colW + 30));
        bar.removeFromLeft(6);
        m_clear.setBounds(bar.removeFromLeft(colW - 10));
        bar.removeFromLeft(6);
        m_export.setBounds(bar.removeFromLeft(colW - 4));
    }

    // A: the sample (10 columns) | the zone (6)
    m_sampleArea = span(rowA, 0, 10);
    m_zoneArea = span(rowA, 10, 6);
    // The sample view, and at its right the wavetable position (one knob column)
    // (below it, sample zones: its mode, Start or Scan, and the scan's grain size;
    // wavetable zones: the oscillator's start phase)
    m_position.setBounds(juce::Rectangle<int>(colX(9), rowA.getY() + header + 6, colW, ParamKnob::cellHeight));
    m_positionMode.setBounds(juce::Rectangle<int>(colX(9), m_position.getBottom() + 4, colW, 20).reduced(6, 0));
    m_positionMode.box().setTooltip("Sample zones. Start: Position sets where each note starts in the sample. "
                                    "Scan: grains read the sample around Position while the note sounds, at the key's pitch "
                                    "(move Position, its envelope or an LFO to scrub through the sound). Wavetables: the frame either way.");
    m_grainSize.setBounds(juce::Rectangle<int>(colX(9), m_positionMode.getBottom() + 4, colW, ParamKnob::cellHeight));
    m_startPhase.setBounds(m_grainSize.getBounds());
    m_wave.setBounds(m_sampleArea.withTrimmedTop(header).withRight(colX(9)).reduced(8, 8));
    // In the sample's title strip, at the right: the file before / after the loaded one in its folder
    {
        auto head = m_sampleArea.withHeight(header).withTrimmedRight(6).reduced(0, 3);
        m_nextFile.setBounds(head.removeFromRight(24));
        head.removeFromRight(3);
        m_prevFile.setBounds(head.removeFromRight(24));
        // and left of them, the zoom
        head.removeFromRight(10);
        m_zoomAll.setBounds(head.removeFromRight(34));
        head.removeFromRight(3);
        m_zoomIn.setBounds(head.removeFromRight(24));
        head.removeFromRight(3);
        m_zoomOut.setBounds(head.removeFromRight(24));
    }
    {
        // The zone's title strip: its two tabs, Zone and Matrix
        {
            auto head = m_zoneArea.withHeight(header).reduced(0, 3).withTrimmedLeft(6);
            m_zoneButton.setBounds(head.removeFromLeft(56));
            head.removeFromLeft(4);
            m_matrixButton.setBounds(head.removeFromLeft(68));
        }
        auto z = m_zoneArea.withTrimmedTop(header).reduced(10, 8);
        {
            // The matrix: a slot per row (source, destination, amount)
            const int rowH = z.getHeight() / kMatrixSlots;
            const int amountW = 84, sourceW = (z.getWidth() - amountW - 12) * 9 / 20;
            for (int m = 0; m < kMatrixSlots; ++m)
            {
                auto row = juce::Rectangle<int>(z.getX(), z.getY() + m * rowH, z.getWidth(), juce::jmin(24, rowH - 2));
                auto& slot = m_matrix[(size_t) m];
                slot.source->setBounds(row.removeFromLeft(sourceW));
                row.removeFromLeft(6);
                slot.amount->setBounds(row.removeFromRight(amountW));
                row.removeFromRight(6);
                slot.dest->setBounds(row);
            }
        }
        auto buttons = z.removeFromBottom(buttonH);
        const int columnW = z.getWidth() / 3;
        for (size_t i = 0; i < m_fields.size(); ++i)
            m_fields[i]->setBounds(z.getX() + (int) (i % 3) * columnW, z.getY() + (int) (i / 3) * fieldH,
                                   columnW - 6, fieldH - 4);
        m_prevZone.setBounds(buttons.removeFromLeft(buttonH));
        buttons.removeFromLeft(3);
        m_nextZone.setBounds(buttons.removeFromLeft(buttonH));
        buttons.removeFromLeft(8);
        m_deleteZone.setBounds(buttons.removeFromRight(58));
        buttons.removeFromRight(8);
        const int w = (buttons.getWidth() - 3 * 4) / 4;
        for (auto* b : { &m_findLoop, &m_cutLoop, &m_resetLoop, &m_seam })
        {
            b->setBounds(buttons.removeFromLeft(w));
            buttons.removeFromLeft(4);
        }
    }

    // B: filter 1 | filter 2, each: its type (2 columns) and six knobs
    for (int i = 0; i < 2; ++i)
    {
        const int c0 = i * 8;
        m_filterAreas[(size_t) i] = span(rowB, c0, 8);
        m_filterType[(size_t) i]->setBounds(span(cell(rowB, c0), c0, 2).reduced(10, 0).withSizeKeepingCentre(colW * 2 - 20, 24));
        for (int k = 0; k < 6; ++k)
            m_filterKnobs[(size_t) i][(size_t) k]->setBounds(cell(rowB, c0 + 2 + k));
    }

    // C: envelope (a small graph, then the knobs) | LFO (graph, knobs, selectors, switches)
    m_envArea = span(rowC, 0, 8);
    {
        auto head = m_envArea.withHeight(header).withTrimmedRight(6).reduced(0, 3);
        for (int t = kNumEnvs - 1; t >= 0; --t)
        {
            m_tabs[(size_t) t].setBounds(head.removeFromRight(t == PositionTab ? 62 : 52));
            head.removeFromRight(3);
        }
        const auto graph = span(cell(rowC, 0), 0, 2).reduced(10, 6);
        for (int env = 0; env < kNumEnvs; ++env)
        {
            m_envViews[(size_t) env]->setBounds(graph);
            std::vector<juce::Component*> cells;
            for (auto& k : m_envKnobs[(size_t) env])
                cells.push_back(k.get());
            if (env == PitchTab)
                cells.push_back(&m_pitchAmount);
            if (env == PositionTab)
                cells.push_back(&m_positionAmount);
            for (size_t c = 0; c < cells.size(); ++c)
                cells[c]->setBounds(cell(rowC, 2 + (int) c));
        }
    }
    m_lfoArea = span(rowC, 8, 8);
    {
        auto head = m_lfoArea.withHeight(header).withTrimmedRight(6).reduced(0, 3);
        for (int t = (int) m_tabs.size() - 1; t >= kNumEnvs; --t)
        {
            m_tabs[(size_t) t].setBounds(head.removeFromRight(t == FmTab ? 40 : 52));
            head.removeFromRight(t == FmTab ? 8 : 3);   // FM a little apart from the LFOs
        }
        const auto graph = span(cell(rowC, 8), 8, 2).reduced(10, 6);
        // FM: picture, ratio, fine, amount, feedback, envelope
        m_fmView.setBounds(graph);
        m_fmRatio.setBounds(cell(rowC, 10));
        m_fmFine.setBounds(cell(rowC, 11));
        m_fmAmount.setBounds(cell(rowC, 12));
        m_fmFeedback.setBounds(cell(rowC, 13));
        m_fmEnv.setBounds(span(cell(rowC, 14), 14, 2).reduced(6, 0).withSizeKeepingCentre(colW * 2 - 12, choiceH));
        const auto selectors = span(cell(rowC, 13), 13, 2).reduced(6, 0);
        const auto switches = cell(rowC, 15).reduced(4, 0);
        for (auto& c : m_lfos)
        {
            c.view->setBounds(graph);
            c.rate->setBounds(cell(rowC, 10));
            c.division->setBounds(cell(rowC, 10).withSizeKeepingCentre(colW - 8, choiceH));
            c.phase->setBounds(cell(rowC, 11));
            c.amount->setBounds(cell(rowC, 12));
            auto sel = selectors.withSizeKeepingCentre(selectors.getWidth(), 2 * choiceH);
            c.shape->setBounds(sel.removeFromTop(choiceH));
            c.dest->setBounds(sel.removeFromTop(choiceH));
            auto sw = switches.withSizeKeepingCentre(switches.getWidth(), 3 * 20 + 2 * 3);
            for (auto* b : { c.sync.get(), c.songPos.get(), c.retrigger.get() })
            {
                b->setBounds(sw.removeFromTop(20));
                sw.removeFromTop(3);
            }
            c.sync->setButtonText("Sync");
            c.songPos->setButtonText("Song");
            c.retrigger->setButtonText("Retrig");
        }
    }

    // D: routing (selectors, balance) | play (volume ... speed, tempo sync) | output
    m_routingArea = span(rowD, 0, 3);
    {
        const auto selectors = span(cell(rowD, 0), 0, 2).reduced(10, 0);
        auto sel = selectors.withSizeKeepingCentre(selectors.getWidth(), 2 * choiceH);
        m_routing.setBounds(sel.removeFromTop(choiceH));
        m_drivePosition.setBounds(sel.removeFromTop(choiceH));
        m_balance.setBounds(cell(rowD, 2));
    }
    // Play: volume, tune, fine, bend (up and down), velocity, glide, voices
    m_masterArea = span(rowD, 3, 7);
    for (size_t i = 0; i < 6; ++i)
        m_master[i]->setBounds(cell(rowD, 3 + (int) i + (i >= 3 ? 1 : 0)));
    {
        // Bend: the two fields where a knob's dial would be, its name in line with the knobs' names
        auto b = cell(rowD, 6).reduced(4, 0);
        b = b.withSizeKeepingCentre(b.getWidth(), ParamKnob::dial + 1 + 14 + 13);
        m_bendUp.setBounds(b.removeFromTop(20));
        b.removeFromTop(ParamKnob::dial - 40);
        m_bendDown.setBounds(b.removeFromTop(20));
        b.removeFromTop(1);
        m_bendLabel = b.removeFromTop(14);
        // Legato: in the header, its switch (drawn 1 px in) flush with the bend fields' left edge
        m_legato.setBounds(m_masterArea.withHeight(header).withX(m_bendUp.getX() - 1).withWidth(84).reduced(0, 2));
    }
    // Unison: voices, detune, spread
    m_unisonArea = span(rowD, 10, 3);
    m_unisonVoices.setBounds(cell(rowD, 10));
    m_unisonDetune.setBounds(cell(rowD, 11));
    m_unisonSpread.setBounds(cell(rowD, 12));
    m_unisonMode.setBounds(m_unisonArea.withHeight(header).withTrimmedRight(4).removeFromRight(104).withSizeKeepingCentre(104, 20));
    m_unisonMode.box().setTooltip("Classic: the voices start together (a sweep at the start). Spread: each starts a little later, no sweep. "
                            "Random: detune and start new for each note. Octaves: stacked an octave apart.");
    // Time stretch: which zones, speed, sync to the host's tempo
    m_stretchArea = span(rowD, 13, 3);
    m_stretchMode.setBounds(cell(rowD, 13).withSizeKeepingCentre(colW - 8, choiceH));
    m_master[6]->setBounds(cell(rowD, 14));
    m_speedSync.setButtonText("Sync");
    m_speedSync.setBounds(cell(rowD, 15).withSizeKeepingCentre(colW - 12, 20));
    // The output meter: at the right of the top bar
    m_outputArea = {};
    // and at its far right the keyzones' switch
    m_keysButton.setBounds(m_barArea.withLeft(colX(16) - 74).withRight(colX(16)).withSizeKeepingCentre(74, 24));
    m_meter.setBounds(m_barArea.withX(colX(13)).withRight(colX(16) - 86).reduced(0, 2));

    // Keyzones: the zone map (key across, velocity up) over the keyboard
    if (keysShown)
    {
        auto k = m_keysArea.withTrimmedTop(header).reduced(8, 8);
        auto keys = k.removeFromBottom(60);
        m_keyboard.setBounds(keys);
        k.removeFromBottom(4);
        m_zoneMap.setBounds(k);
    }
    showTab(m_envTab);
    showTab(m_lfoTab);
}

//==============================================================================

void SamplerEditor::showTab(int tab)
{
    if (tab < Lfo1Tab) m_envTab = tab; else m_lfoTab = tab;
    for (int t = 0; t < (int) m_tabs.size(); ++t)
        m_tabs[(size_t) t].setToggleState(t == m_envTab || t == m_lfoTab, juce::dontSendNotification);
    for (int e = 0; e < kNumEnvs; ++e)
    {
        m_envViews[(size_t) e]->setVisible(m_envTab == e);
        for (auto& k : m_envKnobs[(size_t) e])
            k->setVisible(m_envTab == e);
    }
    m_pitchAmount.setVisible(m_envTab == PitchTab);
    m_positionAmount.setVisible(m_envTab == PositionTab);
    for (int l = 0; l < kNumLfos; ++l)
    {
        auto& c = m_lfos[(size_t) l];
        const bool shown = m_lfoTab == Lfo1Tab + l;
        const bool synced = c.sync->getToggleState();
        for (juce::Component* comp : std::initializer_list<juce::Component*> { c.view.get(), c.shape.get(), c.dest.get(), c.phase.get(),
                                                                              c.amount.get(), c.sync.get(), c.songPos.get(), c.retrigger.get() })
            comp->setVisible(shown);
        c.rate->setVisible(shown && ! synced);
        c.division->setVisible(shown && synced);
        c.songPos->setEnabled(synced);
    }
    for (juce::Component* c : std::initializer_list<juce::Component*> { &m_fmView, &m_fmRatio, &m_fmFine, &m_fmAmount, &m_fmFeedback, &m_fmEnv })
        c->setVisible(m_lfoTab == FmTab);
}

void SamplerEditor::showModulation()
{
    const auto& values = m_processor.getEngine().knobValues;
    for (size_t k = 0; k < values.size(); ++k)
        m_modKnobs[k]->setModulatedValue(values[k].load(std::memory_order_relaxed));
}

void SamplerEditor::timerCallback()
{
    // Filter knobs named for the type (Shape: Gain, Stages, Mix, Vowel)
    auto& state = m_processor.getParameters();
    for (int f = 0; f < 2; ++f)
    {
        const auto kind = (FilterKind) (int) state.getRawParameterValue(id::filter(f, "Type"))->load();
        auto& knobs = m_filterKnobs[(size_t) f];
        knobs[0]->setLabel(filterCutoffName(kind));
        knobs[1]->setLabel(filterResonanceName(kind));
        const auto shapeName = filterShapeName(kind);
        knobs[5]->setLabel(shapeName.isNotEmpty() ? shapeName : "Shape");
        knobs[5]->setEnabled(shapeName.isNotEmpty());
        for (size_t k = 0; k < 5; ++k)
            if (k != 2)   // the drive works with the filter off too
                knobs[k]->setEnabled(kind != FilterKind::Off);
        knobs[5]->refreshValue();
    }
    m_balance.setEnabled(state.getRawParameterValue(id::routing)->load() > 0.5f);
    m_master[6]->setEnabled(state.getRawParameterValue(id::speedSync)->load() < 0.5f);
    {
        // Position: the mode and grain size are for sample zones (the grain size in Scan
        // only), the start phase for wavetable zones; the selected zone's are shown
        const auto* zone = selectedZone();
        const bool oscillator = zone != nullptr && zone->isWavetable();
        m_positionMode.setVisible(! oscillator);
        m_grainSize.setVisible(! oscillator);
        m_startPhase.setVisible(oscillator);
        m_positionMode.setEnabled(zone != nullptr);
        m_grainSize.setEnabled(zone != nullptr && state.getRawParameterValue(id::positionMode)->load() > 0.5f);
        m_wave.setWavePosition(state.getRawParameterValue(id::position)->load());
    }
    const bool unison = state.getRawParameterValue(id::unisonVoices)->load() > 1.5f;
    m_unisonDetune.setEnabled(unison);
    m_unisonSpread.setEnabled(unison);
    m_unisonMode.setEnabled(unison);

    // LFO rate or length, as synced
    if (m_lfoTab != FmTab)
    {
        auto& c = m_lfos[(size_t) (m_lfoTab - Lfo1Tab)];
        const bool synced = c.sync->getToggleState();
        if (c.rate->isVisible() == synced)
            showTab(m_lfoTab);
    }

    m_zoneMap.repaint();
    if (m_processor.isLoading())
        repaint(m_barArea);
}

void SamplerEditor::refresh()
{
    if (m_processor.showKeyzones.load() != m_keysButton.getToggleState())   // a state restored with the panel open
        setKeysShown(m_processor.showKeyzones.load());
    m_program = m_processor.getProgram(currentSlot());
    if (m_program == nullptr || m_selectedZone >= (int) m_program->zones.size())
        m_selectedZone = 0;
    const auto name = m_program != nullptr && m_program->name.isNotEmpty() ? m_program->name : juce::String("Empty");
    m_programButton.setButtonText(juce::String(currentSlot() + 1).paddedLeft('0', 3) + juce::String::fromUTF8("  \xc2\xb7  ") + name);
    m_zoneMap.setProgram(m_program, m_selectedZone);
    m_wave.setZone(selectedZone(), m_selectedZone);
    const bool fromFile = m_program != nullptr
                          && (m_program->sourceFile.isNotEmpty() || (selectedZone() != nullptr && selectedZone()->sourceFile.isNotEmpty()));
    m_prevFile.setEnabled(fromFile);
    m_nextFile.setEnabled(fromFile);
    refreshZoneFields();
    repaint();
}

void SamplerEditor::refreshZoneFields()
{
    const bool has = selectedZone() != nullptr;
    for (auto& f : m_fields)
    {
        f->setEnabled(has);
        f->refresh();
    }
    const bool looped = has && selectedZone()->loop.loopOn;
    m_loopMode->setEnabled(looped);
    m_crossfade->setEnabled(looped);
    m_curve->setEnabled(looped);
    // The Auto Loop count only while the loop is the one it found
    {
        auto* z = selectedZone();
        const bool onCandidate = z != nullptr && m_candidateIndex >= 0 && m_candidateIndex < (int) m_candidates.size()
                                 && m_candidatesSample == z->sample.get() && z->loop.loopOn
                                 && z->loop.loopStart == m_candidates[(size_t) m_candidateIndex].startSample
                                 && z->loop.loopEnd == m_candidates[(size_t) m_candidateIndex].endSample;
        if (! onCandidate)
            m_findLoop.setButtonText("Auto Loop");
    }
    m_lengthLock->setEnabled(looped);
    m_cutLoop.setEnabled(looped);
    for (auto* b : { &m_prevZone, &m_nextZone, &m_findLoop, &m_deleteZone, &m_resetLoop, &m_seam })
        b->setEnabled(has);
}

const Zone* SamplerEditor::selectedZone() const
{
    if (m_program == nullptr || m_selectedZone < 0 || m_selectedZone >= (int) m_program->zones.size())
        return nullptr;
    return &m_program->zones[(size_t) m_selectedZone];
}

void SamplerEditor::editZone(const std::function<void(Zone&)>& change)
{
    if (selectedZone() == nullptr)
        return;
    auto program = std::make_shared<Program>(*m_program);
    auto& zone = program->zones[(size_t) m_selectedZone];
    change(zone);
    zone.keyLow = juce::jlimit(0, 127, zone.keyLow);
    zone.keyHigh = juce::jlimit(zone.keyLow, 127, zone.keyHigh);
    zone.velLow = juce::jlimit(1, 127, zone.velLow);
    zone.velHigh = juce::jlimit(zone.velLow, 127, zone.velHigh);
    zone.prepare();
    m_processor.setProgram(currentSlot(), program);
}

void SamplerEditor::editZones(const std::function<void(std::vector<Zone>&)>& change, int select)
{
    if (m_program == nullptr)
        return;
    auto program = std::make_shared<Program>(*m_program);
    change(program->zones);
    for (auto& zone : program->zones)
    {
        zone.keyLow = juce::jlimit(0, 127, zone.keyLow);
        zone.keyHigh = juce::jlimit(zone.keyLow, 127, zone.keyHigh);
        zone.velLow = juce::jlimit(1, 127, zone.velLow);
        zone.velHigh = juce::jlimit(zone.velLow, 127, zone.velHigh);
    }
    m_selectedZone = program->zones.empty() ? 0 : juce::jlimit(0, (int) program->zones.size() - 1, select);
    m_processor.setProgram(currentSlot(), program);
}

void SamplerEditor::showZoneMenu(int zoneIndex, const std::vector<int>& stacked, int key, int vel)
{
    if (m_program == nullptr || zoneIndex < 0 || zoneIndex >= (int) m_program->zones.size())
        return;
    const auto& zone = m_program->zones[(size_t) zoneIndex];
    auto rangeText = [](const Zone& z)
    {
        return sampleworks::noteName(z.keyLow) + "-" + sampleworks::noteName(z.keyHigh)
               + "  v" + juce::String(z.velLow) + "-" + juce::String(z.velHigh);
    };
    enum { duplicate = 1, duplicateUp, duplicateDown, remove, splitKey, splitVel, setRoot, allVels, allKeys,
           copySettings, pasteSettings, pasteSettingsAll, resetLoop, stackBase = 1000 };

    juce::PopupMenu menu;
    menu.addSectionHeader(zone.name.isNotEmpty() ? zone.name : juce::String("Zone ") + juce::String(zoneIndex + 1));
    if (stacked.size() > 1)
    {
        juce::PopupMenu here;
        for (int i : stacked)
        {
            const auto& z = m_program->zones[(size_t) i];
            here.addItem(stackBase + i, (z.name.isNotEmpty() ? z.name : "Zone " + juce::String(i + 1)) + "   " + rangeText(z), true, i == zoneIndex);
        }
        menu.addSubMenu("Select Zone Here (" + juce::String((int) stacked.size()) + " stacked)", here);
        menu.addSeparator();
    }
    menu.addItem(duplicate, "Duplicate");
    menu.addItem(duplicateUp, "Duplicate an Octave Up", zone.keyHigh + 12 <= 127);
    menu.addItem(duplicateDown, "Duplicate an Octave Down", zone.keyLow - 12 >= 0);
    menu.addItem(remove, "Delete");
    menu.addSeparator();
    menu.addItem(splitKey, "Split at " + sampleworks::noteName(key), key > zone.keyLow && key <= zone.keyHigh);
    menu.addItem(splitVel, "Split at Velocity " + juce::String(vel), vel > zone.velLow && vel <= zone.velHigh);
    menu.addItem(setRoot, "Set Root Key to " + sampleworks::noteName(key), key != zone.root);
    menu.addItem(allVels, "Span All Velocities", zone.velLow != 1 || zone.velHigh != 127);
    menu.addItem(allKeys, "Span All Keys", zone.keyLow != 0 || zone.keyHigh != 127);
    menu.addSeparator();
    menu.addItem(copySettings, "Copy Settings");
    menu.addItem(pasteSettings, "Paste Settings", m_zoneClipboard.has_value());
    menu.addItem(pasteSettingsAll, "Paste Settings to All Zones", m_zoneClipboard.has_value());
    menu.addItem(resetLoop, "Reset Loop to As Loaded");

    menu.showMenuAsync(juce::PopupMenu::Options().withMousePosition(),
        [safe = juce::Component::SafePointer<SamplerEditor>(this), zoneIndex, key, vel](int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            auto& ed = *safe;
            if (ed.m_program == nullptr || zoneIndex >= (int) ed.m_program->zones.size())
                return;
            const auto i = (size_t) zoneIndex;
            // Tune, level, pan and how it plays: not the sample, its keys or its loop points
            auto applySettings = [](Zone& to, const Zone& from)
            {
                to.tuneCents = from.tuneCents; to.volumeDb = from.volumeDb; to.pan = from.pan;
                to.roundRobin = from.roundRobin; to.group = from.group; to.loopMode = from.loopMode;
                to.stretch = from.stretch; to.formant = from.formant; to.bpm = from.bpm;
                to.prepare();   // (the formants, if they are now kept)
            };
            auto shifted = [&ed, i, zoneIndex](int semis)
            {
                ed.editZones([=](std::vector<Zone>& zones)
                {
                    auto copy = zones[i];
                    copy.keyLow += semis; copy.keyHigh += semis;
                    copy.root = juce::jlimit(0, 127, copy.root + semis);
                    zones.insert(zones.begin() + (std::ptrdiff_t) i + 1, copy);
                }, zoneIndex + 1);
            };
            switch (result)
            {
                case duplicate: shifted(0); break;
                case duplicateUp: shifted(12); break;
                case duplicateDown: shifted(-12); break;
                case remove:
                    ed.editZones([i](std::vector<Zone>& zones) { zones.erase(zones.begin() + (std::ptrdiff_t) i); }, zoneIndex - 1);
                    break;
                case splitKey:
                    ed.editZones([=](std::vector<Zone>& zones)
                    {
                        auto upper = zones[i];
                        zones[i].keyHigh = key - 1;
                        upper.keyLow = key;
                        zones.insert(zones.begin() + (std::ptrdiff_t) i + 1, upper);
                    }, zoneIndex + 1);
                    break;
                case splitVel:
                    ed.editZones([=](std::vector<Zone>& zones)
                    {
                        auto upper = zones[i];
                        zones[i].velHigh = vel - 1;
                        upper.velLow = vel;
                        zones.insert(zones.begin() + (std::ptrdiff_t) i + 1, upper);
                    }, zoneIndex + 1);
                    break;
                case setRoot: ed.editZones([=](std::vector<Zone>& zones) { zones[i].root = key; }, zoneIndex); break;
                case allVels: ed.editZones([=](std::vector<Zone>& zones) { zones[i].velLow = 1; zones[i].velHigh = 127; }, zoneIndex); break;
                case allKeys: ed.editZones([=](std::vector<Zone>& zones) { zones[i].keyLow = 0; zones[i].keyHigh = 127; }, zoneIndex); break;
                case copySettings:
                    ed.m_zoneClipboard = ed.m_program->zones[i];
                    ed.setMessage("Copied the settings of " + ed.m_program->zones[i].name);
                    break;
                case pasteSettings:
                    if (ed.m_zoneClipboard)
                        ed.editZones([&](std::vector<Zone>& zones) { applySettings(zones[i], *ed.m_zoneClipboard); }, zoneIndex);
                    break;
                case pasteSettingsAll:
                    if (ed.m_zoneClipboard)
                        ed.editZones([&](std::vector<Zone>& zones) { for (auto& z : zones) applySettings(z, *ed.m_zoneClipboard); }, zoneIndex);
                    break;
                case resetLoop:
                    ed.editZones([=](std::vector<Zone>& zones) { zones[i].loop = zones[i].original; zones[i].prepare(); }, zoneIndex);
                    break;
                default:
                    if (result >= stackBase)
                    {
                        ed.m_selectedZone = result - stackBase;
                        ed.refresh();
                    }
                    break;
            }
        });
}

void SamplerEditor::updateZoomButtons()
{
    const bool sample = selectedZone() != nullptr && selectedZone()->sample != nullptr;
    m_zoomIn.setEnabled(sample);
    m_zoomOut.setEnabled(sample && (m_wave.isSeamView() || m_wave.isZoomed()));
    m_zoomAll.setEnabled(m_zoomOut.isEnabled());
}

void SamplerEditor::editSample(const std::function<WaveView::Range(Zone&)>& edit)
{
    const auto view = m_wave.view();
    const bool all = selectedZone() != nullptr && view.getLength() >= (double) selectedZone()->numFrames();
    WaveView::Range selection;
    editZone([&](Zone& z) { selection = edit(z); });
    refresh();   // now, so the waveform shows the edited sample
    if (! all)   // all of it in view: all of the edited one too
        m_wave.setView(view);
    m_wave.setSelection(selection);
}

void SamplerEditor::showSampleMenu(juce::int64 frame)
{
    using Range = WaveView::Range;
    auto* zone = selectedZone();
    if (zone == nullptr || zone->sample == nullptr)
        return;
    if (zone->isWavetable())
    {
        showCycleMenu();
        return;
    }
    const auto selection = m_wave.selection();
    const Range whole { 0, (juce::int64) zone->numFrames() };
    const bool selected = ! selection.isEmpty();
    const bool copied = ! m_processor.sampleClipboard->isEmpty();
    const bool removable = sampleedit::canRemove(*zone, selection);
    const bool loopable = selection.getLength() >= LoopEdit::kMinLoopLength;
    const double sr = zone->sample->sampleRate;
    const juce::String target = selected ? "Selection" : "Whole Sample";

    enum { undo = 1, redo, autoLoop, loopSelection, trimSelection, cut, copy, pasteHere, pasteOver, mergeIn, duplicate, remove, crop,
           silence, fadeIn, fadeOut, reverse, normalize, selectAll, selectLoop, zoomSelection, showAll };
    juce::PopupMenu menu;
    menu.addSectionHeader(selected ? "Selection  " + LoopEdit::formatTime(selection.getLength(), sr) : zone->sample->name);
    menu.addItem(undo, zone->undo.empty() ? juce::String("Undo") : "Undo " + zone->undo.back().action, ! zone->undo.empty());
    menu.addItem(redo, zone->redo.empty() ? juce::String("Redo") : "Redo " + zone->redo.back().action, ! zone->redo.empty());
    menu.addSeparator();
    menu.addItem(autoLoop, selected ? "Auto Loop in Selection" : "Auto Loop");
    menu.addItem(loopSelection, "Loop Selection", loopable);
    menu.addItem(trimSelection, "Set Start and End to Selection", selected);
    menu.addSeparator();
    menu.addItem(cut, "Cut", removable);
    menu.addItem(copy, "Copy", selected);
    menu.addItem(pasteHere, "Paste Here", copied);
    menu.addItem(pasteOver, "Paste over Selection", copied && selected);
    menu.addItem(mergeIn, selected ? "Merge at Selection Start" : "Merge Here", copied);
    menu.addItem(duplicate, "Duplicate", selected);
    menu.addItem(remove, "Delete", removable);
    menu.addItem(crop, "Crop to Selection", loopable && selection != whole);
    menu.addSeparator();
    menu.addSectionHeader(target);
    menu.addItem(silence, "Silence", selected);
    menu.addItem(fadeIn, "Fade In");
    menu.addItem(fadeOut, "Fade Out");
    menu.addItem(reverse, "Reverse");
    menu.addItem(normalize, "Normalize");
    menu.addSeparator();
    menu.addItem(selectAll, "Select All", selection != whole);
    menu.addItem(selectLoop, "Select Loop", zone->hasLoop());
    menu.addItem(zoomSelection, "Zoom to Selection", selected);
    menu.addItem(showAll, "Show Whole Sample", m_wave.view().getLength() < (double) whole.getLength());

    menu.showMenuAsync(juce::PopupMenu::Options().withMousePosition(),
        [safe = juce::Component::SafePointer<SamplerEditor>(this), sample = zone->sample, selection, whole, frame](int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            auto& ed = *safe;
            auto* z = ed.selectedZone();
            if (z == nullptr || z->sample != sample)   // another one was loaded or chosen meanwhile
                return;
            auto& clipboard = *ed.m_processor.sampleClipboard;
            const auto range = selection.isEmpty() ? whole : selection;
            auto add = [&ed](const std::function<Range(Zone&)>& edit)
            {
                bool tooLong = false;
                ed.editSample([&](Zone& zone)
                {
                    const auto added = edit(zone);
                    tooLong = added.isEmpty();
                    return added;
                });
                if (tooLong)
                    ed.setMessage("TOO LONG TO ADD");
            };
            // Undo and redo keep the selection while it still marks the same audio
            auto step = [&](void (*move)(Zone&))
            {
                ed.editSample([&](Zone& zone) { move(zone); return zone.numFrames() == (int) whole.getLength() ? selection : Range(); });
            };
            switch (result)
            {
                case undo: step(sampleedit::undo); break;
                case redo: step(sampleedit::redo); break;
                case autoLoop: ed.findLoop(); break;
                case loopSelection:
                    ed.editZone([=](Zone& zone)
                    {
                        zone.loop.loopOn = true;
                        zone.loop.loopStart = selection.getStart();
                        zone.loop.loopEnd = selection.getEnd();
                    });
                    break;
                case trimSelection:
                    ed.editZone([=](Zone& zone)
                    {
                        // A loop that does not fit between them is switched off
                        auto& l = zone.loop;
                        l.loopOn = l.loopOn && l.loopStart >= selection.getStart() && l.loopEnd <= selection.getEnd();
                        l.sampleStart = selection.getStart();
                        l.sampleEnd = selection.getEnd();
                    });
                    break;
                case cut:
                    clipboard = sampleedit::copy(*z, selection);
                    ed.editSample([=](Zone& zone) { sampleedit::remove(zone, selection, "Cut"); return Range(); });
                    break;
                case copy:
                    clipboard = sampleedit::copy(*z, selection);
                    ed.setMessage("COPIED " + LoopEdit::formatTime(selection.getLength(), sample->sampleRate));
                    break;
                case pasteHere: add([&](Zone& zone) { return sampleedit::paste(zone, { frame, frame }, clipboard, "Paste"); }); break;
                case pasteOver: add([&](Zone& zone) { return sampleedit::paste(zone, selection, clipboard, "Paste"); }); break;
                case mergeIn: add([&](Zone& zone) { return sampleedit::merge(zone, selection.isEmpty() ? frame : selection.getStart(), clipboard); }); break;
                case duplicate:
                    add([&](Zone& zone)
                    {
                        return sampleedit::paste(zone, { selection.getEnd(), selection.getEnd() }, sampleedit::copy(zone, selection), "Duplicate");
                    });
                    break;
                case remove: ed.editSample([=](Zone& zone) { sampleedit::remove(zone, selection, "Delete"); return Range(); }); break;
                case crop:
                    ed.editSample([=](Zone& zone) { return sampleedit::crop(zone, selection); });
                    ed.m_wave.showAll();
                    break;
                case silence: case fadeIn: case fadeOut: case reverse: case normalize:
                {
                    auto edit = result == silence ? sampleedit::silence : result == fadeIn ? sampleedit::fadeIn : result == fadeOut ? sampleedit::fadeOut
                              : result == reverse ? sampleedit::reverse : sampleedit::normalize;
                    ed.editSample([=](Zone& zone) { edit(zone, range); return selection; });
                    break;
                }
                case selectAll: ed.m_wave.setSelection(whole); break;
                case selectLoop: ed.m_wave.setSelection({ z->loop.loopStart, z->loop.loopEnd }); break;
                case zoomSelection:
                {
                    const double margin = (double) selection.getLength() * 0.05;
                    ed.m_wave.setView({ (double) selection.getStart() - margin, (double) selection.getEnd() + margin });
                    break;
                }
                case showAll: ed.m_wave.showAll(); break;
                default: break;
            }
        });
}

void SamplerEditor::playCycle(int cycle)
{
    auto* zone = selectedZone();
    if (zone == nullptr || ! zone->isWavetable())
        return;
    auto* position = m_processor.getParameters().getParameter(id::position);
    position->beginChangeGesture();
    position->setValueNotifyingHost(position->convertTo0to1((float) cycle / (float) juce::jmax(1, zone->wavetable->numFrames - 1)));
    position->endChangeGesture();
    m_wave.setWavePosition(m_processor.getParameters().getRawParameterValue(id::position)->load());
}

void SamplerEditor::showCycleMenu()
{
    using namespace sampleedit;
    auto* zone = selectedZone();
    const auto cycles = m_wave.selectedCycles();
    if (cycles.isEmpty())
        return;
    const int count = zone->wavetable->numFrames, length = cycles.getLength();
    const int copied = cyclesIn(*zone, *m_processor.sampleClipboard);
    const bool several = length > 1, removable = canRemoveCycles(*zone, cycles);
    const auto frames = [](int n) { return n == 1 ? juce::String("Frame") : juce::String(n) + " Frames"; };

    enum { undoEdit = 1, redoEdit, play, cut, copyFrames, pasteBefore, pasteAfter, pasteOver, mergeIn, duplicate, removeFrames, keepOnly,
           moveLeft, moveRight, flip, morph, silent, backwards, invert, level, smooth, selectAll, zoomSelection, showAll };
    juce::PopupMenu menu;
    menu.addSectionHeader(several ? "Frames " + juce::String(cycles.getStart() + 1) + " to " + juce::String(cycles.getEnd()) + " of " + juce::String(count)
                                  : "Frame " + juce::String(cycles.getEnd()) + " of " + juce::String(count));
    menu.addItem(undoEdit, zone->undo.empty() ? juce::String("Undo") : "Undo " + zone->undo.back().action, ! zone->undo.empty());
    menu.addItem(redoEdit, zone->redo.empty() ? juce::String("Redo") : "Redo " + zone->redo.back().action, ! zone->redo.empty());
    menu.addSeparator();
    menu.addItem(play, several ? "Set Position to First Frame" : "Set Position to This Frame");
    menu.addSeparator();
    menu.addItem(cut, "Cut", removable);
    menu.addItem(copyFrames, "Copy");
    menu.addItem(pasteBefore, copied > 0 ? "Paste " + frames(copied) + " Before" : juce::String("Paste Before"), copied > 0);
    menu.addItem(pasteAfter, copied > 0 ? "Paste " + frames(copied) + " After" : juce::String("Paste After"), copied > 0);
    menu.addItem(pasteOver, "Paste over Selection", copied > 0);
    menu.addItem(mergeIn, "Merge into Selection", copied > 0);
    menu.addItem(duplicate, "Duplicate");
    menu.addItem(removeFrames, "Delete", removable);
    menu.addItem(keepOnly, several ? "Keep Only These" : "Keep Only This", length < count);
    menu.addSeparator();
    menu.addItem(moveLeft, "Move Left", cycles.getStart() > 0);
    menu.addItem(moveRight, "Move Right", cycles.getEnd() < count);
    menu.addItem(flip, "Reverse Order", several);
    menu.addItem(morph, "Morph First to Last", length > 2);
    menu.addSeparator();
    menu.addItem(silent, "Silence");
    menu.addItem(backwards, "Reverse");
    menu.addItem(invert, "Invert");
    menu.addItem(level, "Normalize");
    menu.addItem(smooth, "Smooth Ends");
    menu.addSeparator();
    menu.addItem(selectAll, "Select All", length < count);
    menu.addItem(zoomSelection, "Zoom to Selection");
    menu.addItem(showAll, "Show Whole Wavetable", m_wave.isZoomed());

    menu.showMenuAsync(juce::PopupMenu::Options().withMousePosition(),
        [safe = juce::Component::SafePointer<SamplerEditor>(this), sample = zone->sample, size = zone->wavetableFrame, cycles, count](int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            auto& ed = *safe;
            auto* z = ed.selectedZone();
            if (z == nullptr || z->sample != sample || z->wavetableFrame != size)   // changed meanwhile
                return;
            auto& clipboard = *ed.m_processor.sampleClipboard;
            // Makes the edit and selects the frames it returns
            auto edit = [&ed](const std::function<Cycles(Zone&)>& change)
            {
                Cycles after;
                ed.editSample([&](Zone& zone) { after = change(zone); return WaveView::Range(); });
                ed.m_wave.setSelectedCycles(after);
                return ! after.isEmpty();
            };
            auto add = [&](const std::function<Cycles(Zone&)>& change)
            {
                if (! edit(change))
                {
                    ed.m_wave.setSelectedCycles(cycles);
                    ed.setMessage("A WAVETABLE HOLDS " + juce::String(Wavetable::kMaxFrames) + " FRAMES AT MOST");
                }
            };
            auto paste = [&](Cycles at) { add([&, at](Zone& zone) { return pasteCycles(zone, at, clipboard, "Paste"); }); };
            auto apply = [&](Cycles (*change)(Zone&, Cycles)) { edit([=](Zone& zone) { return change(zone, cycles); }); };
            // Removes them and selects the frame that takes their place
            auto take = [&](const char* action)
            {
                edit([=](Zone& zone)
                {
                    removeCycles(zone, cycles, action);
                    return Cycles::withStartAndLength(juce::jmin(cycles.getStart(), zone.wavetable->numFrames - 1), 1);
                });
            };
            // Undo and redo keep the selection while it still marks the same frames
            auto step = [&](void (*move)(Zone&))
            {
                edit([=](Zone& zone) { move(zone); return zone.isWavetable() && zone.wavetable->numFrames == count ? cycles : Cycles(); });
            };
            switch (result)
            {
                case undoEdit: step(undo); break;
                case redoEdit: step(redo); break;
                case play: ed.playCycle(cycles.getStart()); break;
                case cut:
                    clipboard = copyCycles(*z, cycles);
                    take("Cut");
                    break;
                case copyFrames:
                    clipboard = copyCycles(*z, cycles);
                    ed.setMessage("COPIED " + juce::String(cycles.getLength()) + (cycles.getLength() == 1 ? " FRAME" : " FRAMES"));
                    break;
                case pasteBefore: paste(Cycles::emptyRange(cycles.getStart())); break;
                case pasteAfter: paste(Cycles::emptyRange(cycles.getEnd())); break;
                case pasteOver: paste(cycles); break;
                case mergeIn: edit([&](Zone& zone) { return mergeCycles(zone, cycles, clipboard); }); break;
                case duplicate:
                    add([=](Zone& zone) { return pasteCycles(zone, Cycles::emptyRange(cycles.getEnd()), copyCycles(zone, cycles), "Duplicate"); });
                    break;
                case removeFrames: take("Delete"); break;
                case keepOnly:
                    apply(cropCycles);
                    ed.m_wave.showAll();
                    break;
                case moveLeft: edit([=](Zone& zone) { return moveCycles(zone, cycles, -1); }); break;
                case moveRight: edit([=](Zone& zone) { return moveCycles(zone, cycles, 1); }); break;
                case flip: apply(flipCycles); break;
                case morph: apply(morphCycles); break;
                case silent: apply(silenceCycles); break;
                case backwards: apply(reverseCycles); break;
                case invert: apply(invertCycles); break;
                case level: apply(normalizeCycles); break;
                case smooth: apply(smoothCycles); break;
                case selectAll: ed.m_wave.setSelectedCycles({ 0, count }); break;
                case zoomSelection:
                {
                    const auto range = samplesOf(*z, cycles);
                    const double margin = (double) range.getLength() * 0.05;
                    ed.m_wave.setView({ (double) range.getStart() - margin, (double) range.getEnd() + margin });
                    break;
                }
                case showAll: ed.m_wave.showAll(); break;
                default: break;
            }
        });
}

void SamplerEditor::findLoop()
{
    // As SampleWorks' Loop Editor: search the selection for loops at least half
    // as long. With nothing selected, search around the current loop (one loop
    // length either side) for loops half to three times as long, or, with the
    // loop off, the second half of the sample (past the attack). Pressed again
    // on a loop it found: the next one.
    auto* zone = selectedZone();
    if (zone == nullptr || zone->sample == nullptr)
        return;
    auto s = zone->loop;
    const double sr = zone->sample->sampleRate;
    const auto selection = m_wave.selection();
    if (! selection.isEmpty())
    {
        // Selected past the sample's start or end: they make room for the loop
        s.sampleStart = juce::jmin(s.sampleStart, selection.getStart());
        s.sampleEnd = juce::jmax(s.sampleEnd, selection.getEnd());
    }
    const bool cycling = ! m_candidates.empty() && m_candidateIndex >= 0 && m_candidateIndex < (int) m_candidates.size()
                         && m_candidatesSample == zone->sample.get() && m_candidatesIn == selection && s.loopOn
                         && s.loopStart == m_candidates[(size_t) m_candidateIndex].startSample
                         && s.loopEnd == m_candidates[(size_t) m_candidateIndex].endSample
                         && s.sampleStart == m_candidatesFor.sampleStart && s.sampleEnd == m_candidatesFor.sampleEnd;
    if (cycling)
        m_candidateIndex = (m_candidateIndex + 1) % (int) m_candidates.size();
    else
    {
        LoopRecipe recipe;
        recipe.autoFindEnabled = true;
        juce::int64 from = s.sampleStart + (s.sampleEnd - s.sampleStart) / 2, to = s.sampleEnd;
        if (! selection.isEmpty())
        {
            from = selection.getStart();
            to = selection.getEnd();
        }
        else if (s.loopOn)
        {
            const juce::int64 len = s.loopLength();
            from = juce::jmax(s.sampleStart, s.loopStart - len);
            to = juce::jmin(s.sampleEnd, s.loopEnd + len);
            recipe.autoFindMinLengthPercent = (float) juce::jlimit(1.0, 99.0, 100.0 * 0.5 * (double) len / (double) juce::jmax<juce::int64>(1, to - from));
        }
        juce::MouseCursor::showWaitCursor();
        m_candidates = LoopFinder::findCandidates(zone->sample->audio, sr, from, to, recipe);
        juce::MouseCursor::hideWaitCursor();
        m_candidatesFor = s;
        m_candidatesIn = selection;
        m_candidatesSample = zone->sample.get();
        m_candidateIndex = 0;
        if (m_candidates.empty())
        {
            m_findLoop.setButtonText("Auto Loop");
            setMessage(selection.isEmpty() ? "NO LOOP FOUND" : "NO LOOP FOUND IN THE SELECTION");
            return;
        }
    }
    const auto c = m_candidates[(size_t) m_candidateIndex];
    editZone([&c, &s, sr](Zone& z)
    {
        z.loop.sampleStart = s.sampleStart;
        z.loop.sampleEnd = s.sampleEnd;
        z.loop.loopOn = true;
        z.loop.loopStart = c.startSample;
        z.loop.loopEnd = c.endSample;
        // A seamless match needs no crossfade; otherwise make sure there is one
        if (c.seamErrorDb <= LoopRecipe().seamlessThresholdDb)
            z.loop.crossfade = 0;
        else if (z.loop.crossfade == 0)
            z.loop.crossfade = (juce::int64) (0.01 * sr);
    });
    m_findLoop.setButtonText("Auto " + juce::String(m_candidateIndex + 1) + "/" + juce::String((int) m_candidates.size()));
    setMessage("LOOP " + juce::String(m_candidateIndex + 1) + " OF " + juce::String((int) m_candidates.size())
               + ": MATCH " + juce::String(juce::roundToInt(c.matchScore * 100.0f)) + " %, SEAM " + juce::String(c.seamErrorDb, 1) + " dB");
}

void SamplerEditor::setMessage(const juce::String& message)
{
    m_message = message;
    repaint(m_barArea);
}

//==============================================================================
// Programs and files

void SamplerEditor::selectProgram(int slot)
{
    m_processor.setCurrentProgram(slot);
    m_selectedZone = 0;
    refresh();
}

void SamplerEditor::showProgramMenu()
{
    juce::PopupMenu menu;
    for (int bankStart = 0; bankStart < 128; bankStart += 16)
    {
        juce::PopupMenu sub;
        bool any = false;
        for (int slot = bankStart; slot < bankStart + 16; ++slot)
        {
            const auto name = m_processor.getProgramName(slot);
            any = any || name.isNotEmpty();
            sub.addItem(slot + 1, juce::String(slot + 1).paddedLeft('0', 3) + "  " + (name.isNotEmpty() ? name : juce::String::fromUTF8("\xe2\x80\x94")),
                        true, slot == currentSlot());
        }
        menu.addSubMenu(juce::String(bankStart + 1).paddedLeft('0', 3) + "-" + juce::String(bankStart + 16).paddedLeft('0', 3)
                        + (any ? juce::String::fromUTF8("  \xe2\x80\xa2") : juce::String()), sub, true, nullptr,
                        currentSlot() >= bankStart && currentSlot() < bankStart + 16);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&m_programButton),
                       [safe = juce::Component::SafePointer<SamplerEditor>(this)](int result)
                       {
                           if (safe != nullptr && result > 0)
                               safe->selectProgram(result - 1);
                       });
}

void SamplerEditor::stepFile(int direction)
{
    if (m_program == nullptr || m_processor.isLoading())
        return;
    // Several zones, the selected one from an audio file: only that zone's
    // sample steps to the next (or previous) one in its folder, so the other
    // zones (a duplicate, a layer) stay as they are
    if (const auto* zone = selectedZone(); zone != nullptr && m_program->zones.size() > 1 && zone->sourceFile.isNotEmpty())
    {
        const auto next = siblingFile(juce::File(zone->sourceFile), direction);
        if (next == juce::File())
        {
            setMessage("No other sample in this folder");
            return;
        }
        m_processor.replaceZoneSample(next, currentSlot(), m_selectedZone, [this, name = next.getFileName()](juce::Result r)
        {
            setMessage(r.wasOk() ? "ZONE: " + name.toUpperCase() : r.getErrorMessage());
            refresh();
        });
        return;
    }
    // A program of a file that holds many: the next (or previous) one in it
    if (m_program->sourceCount > 1)
    {
        m_selectedZone = 0;
        m_processor.loadFile(juce::File(m_program->sourceFile), currentSlot(), [this](juce::Result r)
        {
            refresh();
            if (r.failed())
                setMessage(r.getErrorMessage());
            else if (m_program != nullptr)
                setMessage(juce::String::formatted("PROGRAM %d OF %d", m_program->sourceIndex + 1, m_program->sourceCount));
        }, m_program->sourceIndex + direction);
        return;
    }
    // Otherwise the program is replaced with the next (or previous) sample or
    // instrument beside the one it was loaded from
    if (m_program->sourceFile.isEmpty())
        return;
    const auto next = siblingFile(juce::File(m_program->sourceFile), direction);
    if (next == juce::File())
    {
        setMessage("No other file like it in this folder");
        return;
    }
    m_selectedZone = 0;
    m_processor.loadFile(next, currentSlot(), [this, name = next.getFileName()](juce::Result r)
    {
        setMessage(r.wasOk() ? "LOADED " + name.toUpperCase() : r.getErrorMessage());
        refresh();
    });
}

void SamplerEditor::chooseFiles(bool add)
{
    juce::StringArray patterns;
    for (auto& e : loadableExtensions())
        patterns.add("*." + e);
    m_chooser = std::make_unique<juce::FileChooser>(add ? "Add samples" : "Load an instrument or samples", juce::File(),
                                                    patterns.joinIntoString(";"));
    const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                    | (add ? juce::FileBrowserComponent::canSelectMultipleItems : 0);
    m_chooser->launchAsync(flags, [this, add](const juce::FileChooser& chooser)
    {
        juce::StringArray files;
        for (auto& f : chooser.getResults())
            files.add(f.getFullPathName());
        if (files.isEmpty())
            return;
        if (add)
        {
            juce::Array<juce::File> list;
            for (auto& f : files)
                list.add(juce::File(f));
            m_processor.addFiles(list, currentSlot(), [this](juce::Result r) { setMessage(r.wasOk() ? "SAMPLES ADDED" : r.getErrorMessage()); });
        }
        else
            loadFiles(files, -1);
    });
}

void SamplerEditor::loadFiles(const juce::StringArray& files, int key)
{
    // An instrument replaces the program; audio files are added as zones
    // (dropped on a key: rooted there)
    juce::Array<juce::File> audio;
    for (auto& path : files)
    {
        const juce::File file(path);
        if (! canLoad(file))
            continue;
        if (! isAudioFile(file))
        {
            m_selectedZone = 0;
            m_processor.loadFile(file, currentSlot(), [this, name = file.getFileName()](juce::Result r)
            {
                refresh();
                if (r.wasOk() && m_program != nullptr && m_program->sourceCount > 1)
                    setMessage(juce::String::formatted("PROGRAM 1 OF %d", m_program->sourceCount));
                else
                    setMessage(r.wasOk() ? "LOADED " + name.toUpperCase() : r.getErrorMessage());
            });
            return;
        }
        audio.add(file);
    }
    if (audio.isEmpty())
        return;
    const int before = m_program != nullptr ? (int) m_program->zones.size() : 0;
    m_processor.addFiles(audio, currentSlot(), [this, key, before](juce::Result r)
    {
        setMessage(r.wasOk() ? "SAMPLES ADDED" : r.getErrorMessage());
        auto program = m_processor.getProgram(currentSlot());
        if (r.wasOk() && key >= 0 && program != nullptr && before > 0 && (int) program->zones.size() > before)
        {
            // Dropped on a key: the new zones start there
            auto moved = std::make_shared<Program>(*program);
            for (int i = before; i < (int) moved->zones.size(); ++i)
            {
                auto& z = moved->zones[(size_t) i];
                const int k = juce::jlimit(0, 127, key + (i - before));
                z.keyLow = z.keyHigh = k;
                z.root = k;
            }
            m_processor.setProgram(currentSlot(), moved);
        }
        m_selectedZone = juce::jmax(0, before);
        refresh();
    });
}

bool SamplerEditor::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (auto& f : files)
        if (canLoad(juce::File(f)))
            return true;
    return false;
}

void SamplerEditor::filesDropped(const juce::StringArray& files, int, int)
{
    loadFiles(files, -1);
}

void SamplerEditor::exportProgram()
{
    // Choose a format, then where; the program as it is (zones, loops, samples as they play)
    auto program = m_program;
    if (program == nullptr || program->zones.empty())
    {
        setMessage("Nothing to export: this program is empty");
        return;
    }
    juce::PopupMenu menu;
    const auto formats = exportFormats();
    for (int i = 0; i < formats.size(); ++i)
        menu.addItem(i + 1, exportFormatDescription(formats[i]) + " (." + exportFormatExtension(formats[i]) + ")");
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&m_export), [this, formats, program](int result)
    {
        if (result <= 0)
            return;
        const auto format = formats[result - 1];
        const auto ext = exportFormatExtension(format);
        const auto name = program->name.isNotEmpty() ? program->name : juce::String("Sampler Program");
        const auto start = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile(name + "." + ext);
        m_chooser = std::make_unique<juce::FileChooser>("Export as " + exportFormatDescription(format), start, "*." + ext);
        m_chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                               [this, ext, format, program](const juce::FileChooser& fc)
        {
            auto file = fc.getResult();
            if (file == juce::File())
                return;
            if (! file.hasFileExtension(ext))
                file = file.withFileExtension(ext);
            const auto written = sampler::exportProgram(*program, file, format);
            setMessage(written.wasOk() ? "Exported " + file.getFileName() : written.getErrorMessage());
            if (written.failed())
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Could not export", written.getErrorMessage());
        });
    });
}

} // namespace sampler
