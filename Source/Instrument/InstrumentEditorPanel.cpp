/*
  ==============================================================================

    InstrumentEditorPanel.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "InstrumentEditorPanel.h"
#include "../Utils/InstrumentImporter.h"
#include "../Utils/Settings.h"
#include "SamplerEngine.h"
#include "../UI/ThemeManager.h"
#include "../UI/ChannelColours.h"

#include <set>

namespace sampleworks::instrument
{



namespace
{
    const sampleworks::Theme& theme() { return sampleworks::ThemeManager::getInstance().getCurrent(); }

    juce::String noteName(int note)
    {
        // C3 = MIDI note 60, as on most samplers (Akai, E-mu, Ableton)
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        return juce::String(names[note % 12]) + juce::String(note / 12 - 2);
    }

    /** A key typed as a name ("C#3", "c-1"; sharps, no flats) or a MIDI number;
        -1 when it is neither. C3 = 60, as noteName. */
    int parseNoteName(const juce::String& textIn)
    {
        const auto text = textIn.trim().toLowerCase().removeCharacters(" ");
        if (text.isEmpty())
            return -1;
        if (text.containsOnly("0123456789"))
            return juce::jlimit(0, 127, text.getIntValue());
        static const int semis[] = { 9, 11, 0, 2, 4, 5, 7 };   // a b c d e f g
        const auto letter = text[0];
        if (letter < 'a' || letter > 'g')
            return -1;
        int note = semis[letter - 'a'];
        int i = 1;
        if (text[i] == '#') { ++note; ++i; }   // sharps only, as the names shown
        const auto octave = text.substring(i);
        if (octave.isEmpty() || ! octave.containsOnly("0123456789-") || octave.getLastCharacter() == '-')
            return -1;
        note += (octave.getIntValue() + 2) * 12;
        return note >= 0 && note <= 127 ? note : -1;
    }

    bool isBlackKey(int note)
    {
        const int n = note % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }

    /** A colour per group: the four channel colours first, then spread hues. */
    juce::Colour groupColour(const juce::StringArray& groups, const juce::String& group)
    {
        const int index = juce::jmax(0, groups.indexOf(group));
        if (index < 4)
            return sampleworks::channelColour(index);
        return juce::Colour::fromHSV(std::fmod(0.13f + (float) index * 0.381966f, 1.0f), 0.55f, 0.85f, 1.0f);
    }
}

//==============================================================================
/** Keys across, velocity up: the zones, and a playable keyboard strip below. */
class ZoneMap final : public juce::Component, private juce::Timer
{
public:
    ZoneMap(Instrument& instrument, SamplerEngine& engine) : m_instrument(instrument), m_engine(engine)
    {
        startTimerHz(30);
        setWantsKeyboardFocus(true);
    }

    std::function<void()> onSelectionChanged;
    std::function<void(bool finished)> onZonesChanged;
    std::function<void(int zone)> onOpenZone;

    int selected = -1;

    void paint(juce::Graphics& g) override
    {
        const auto& t = theme();
        g.fillAll(t.waveformBackground);
        const auto map = mapArea();

        // Velocity grid and labels
        g.setFont(10.0f);
        for (int v : { 32, 64, 96, 127 })
        {
            const float y = velToY(v);
            g.setColour(t.gridLine);
            g.drawHorizontalLine((int) y, (float) map.getX(), (float) map.getRight());
            g.setColour(t.textMuted);
            g.drawText(juce::String(v), 0, (int) y - 6, kGutter - 4, 12, juce::Justification::centredRight);
        }
        // Octave lines
        for (int n = 0; n < 128; n += 12)
        {
            g.setColour(t.gridLine);
            g.drawVerticalLine((int) noteToX(n), (float) map.getY(), (float) map.getBottom());
        }

        // Zones, in order (later ones on top); the selected one last
        juce::StringArray groups;
        for (auto& z : m_instrument.zones)
            groups.addIfNotAlreadyThere(z.group);
        auto drawZone = [&](int i, bool isSelected)
        {
            const auto& z = m_instrument.zones[(size_t) i];
            const auto r = zoneRect(z);
            const auto c = groupColour(groups, z.group);
            // Zones with the same area (layers, round robin) list their names one below the other
            int layer = 0;
            for (int k = 0; k < i; ++k)
                if (zoneRect(m_instrument.zones[(size_t) k]) == r)
                    ++layer;
            g.setColour(c.withAlpha(isSelected ? 0.45f : 0.22f));
            g.fillRect(r);
            g.setColour(isSelected ? t.text : c.withAlpha(0.9f));
            g.drawRect(r, isSelected ? 2.0f : 1.0f);
            // Root marker
            const float rx = noteToX(z.root) + keyWidth() * 0.5f;
            if (z.root >= z.keyLow && z.root <= z.keyHigh)
            {
                juce::Path tri;
                tri.addTriangle(rx - 4, r.getBottom(), rx + 4, r.getBottom(), rx, r.getBottom() - 6);
                g.setColour(isSelected ? t.text : c);
                g.fillPath(tri);
            }
            if (r.getWidth() > 40 && r.getHeight() > (float) (14 * (layer + 1)))
            {
                g.setColour(t.text.withAlpha(isSelected ? 1.0f : 0.75f));
                g.setFont(11.0f);
                g.drawText(z.name + (z.roundRobin > 0 ? "  (RR " + juce::String(z.roundRobin) + ")" : juce::String()),
                           r.reduced(4, 2).withTrimmedTop(13.0f * (float) layer).withHeight(13.0f).toNearestInt(),
                           juce::Justification::topLeft, true);
            }
        };
        for (int i = 0; i < (int) m_instrument.zones.size(); ++i)
            if (i != selected)
                drawZone(i, false);
        if (selected >= 0 && selected < (int) m_instrument.zones.size())
            drawZone(selected, true);

        // Keyboard strip, with the octaves named below it (C3 = MIDI note 60)
        const auto kb = keyboardArea();
        const auto keys = kb.withTrimmedBottom(kLabelHeight);
        for (int n = 0; n < 128; ++n)
        {
            const juce::Rectangle<float> key(noteToX(n), (float) keys.getY(), keyWidth(), (float) keys.getHeight());
            const bool down = m_engine.isNoteDown(n) || n == m_mouseNote;
            g.setColour(down ? t.accent : isBlackKey(n) ? juce::Colour(0xff202020) : juce::Colour(0xffe8e8e8));
            g.fillRect(key.reduced(0.5f, 0.0f));
            if (n % 12 == 0)
            {
                g.setColour(t.textMuted);
                g.setFont(10.0f);
                g.drawText(noteName(n), juce::Rectangle<float>(key.getX(), (float) keys.getBottom(), 40.0f, (float) kLabelHeight).toNearestInt(),
                           juce::Justification::centredLeft);
            }
        }
        g.setColour(t.border);
        g.drawRect(map);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (keyboardArea().contains(e.getPosition()))
        {
            playNoteAt(e.position);
            return;
        }

        // Several zones can be under the mouse (layers): clicking again picks the next one
        // Zones the click is inside; only when there are none, zones whose
        // edge it is just outside of (narrow neighbours must not steal the click)
        std::vector<int> hits;
        for (const float slack : { 0.0f, 3.0f })
        {
            for (int i = (int) m_instrument.zones.size(); --i >= 0;)
                if (zoneRect(m_instrument.zones[(size_t) i]).expanded(slack).contains(e.position))
                    hits.push_back(i);
            if (! hits.empty())
                break;
        }
        if (hits.empty())
            selected = -1;
        else
        {
            const auto it = std::find(hits.begin(), hits.end(), selected);
            const bool sameSpot = e.position.getDistanceFrom(m_lastClick) < 3.0f;
            selected = it != hits.end() && sameSpot ? hits[(size_t) ((std::distance(hits.begin(), it) + 1) % (long) hits.size())]
                     : it != hits.end() ? selected : hits.front();
        }
        m_lastClick = e.position;
        if (onSelectionChanged)
            onSelectionChanged();

        m_mode = Mode::none;
        if (selected >= 0)
        {
            m_dragStart = m_instrument.zones[(size_t) selected];
            const auto r = zoneRect(m_dragStart);
            const float edge = juce::jmin(6.0f, r.getWidth() / 4.0f);
            if (std::abs(e.position.x - r.getX()) < edge) m_mode = Mode::left;
            else if (std::abs(e.position.x - r.getRight()) < edge) m_mode = Mode::right;
            else if (std::abs(e.position.y - r.getY()) < edge) m_mode = Mode::top;
            else if (std::abs(e.position.y - r.getBottom()) < edge) m_mode = Mode::bottom;
            else m_mode = Mode::move;
        }
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (m_mouseNote >= 0)
        {
            playNoteAt(e.position);
            return;
        }
        if (selected < 0 || m_mode == Mode::none)
            return;
        const int dk = juce::roundToInt((float) e.getDistanceFromDragStartX() / keyWidth());
        const int dv = -juce::roundToInt((float) e.getDistanceFromDragStartY() / velHeight());
        auto z = m_dragStart;
        switch (m_mode)
        {
            case Mode::move:
            {
                const int k = juce::jlimit(-z.keyLow, 127 - z.keyHigh, dk);
                const int v = juce::jlimit(1 - z.velLow, 127 - z.velHigh, dv);
                z.keyLow += k; z.keyHigh += k; z.root = juce::jlimit(0, 127, z.root + k);
                z.velLow += v; z.velHigh += v;
                break;
            }
            case Mode::left:   z.keyLow = juce::jlimit(0, z.keyHigh, z.keyLow + dk); break;
            case Mode::right:  z.keyHigh = juce::jlimit(z.keyLow, 127, z.keyHigh + dk); break;
            case Mode::top:    z.velHigh = juce::jlimit(z.velLow, 127, z.velHigh + dv); break;
            case Mode::bottom: z.velLow = juce::jlimit(1, z.velHigh, z.velLow + dv); break;
            case Mode::none:   break;
        }
        m_instrument.zones[(size_t) selected] = z;
        if (onZonesChanged)
            onZonesChanged(false);
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        if (m_mouseNote >= 0)
        {
            m_engine.noteOff(m_mouseNote);
            m_mouseNote = -1;
            repaint();
            return;
        }
        if (selected >= 0 && selected < (int) m_instrument.zones.size() && m_mode != Mode::none && onZonesChanged)
        {
            // A click that did not move or resize the zone changes nothing
            const auto& z = m_instrument.zones[(size_t) selected];
            if (z.keyLow != m_dragStart.keyLow || z.keyHigh != m_dragStart.keyHigh || z.velLow != m_dragStart.velLow
                || z.velHigh != m_dragStart.velHigh || z.root != m_dragStart.root)
                onZonesChanged(true);
        }
        m_mode = Mode::none;
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (selected >= 0 && mapArea().contains(e.getPosition()) && onOpenZone)
            onOpenZone(selected);
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        auto cursor = juce::MouseCursor::NormalCursor;
        if (selected >= 0 && mapArea().contains(e.getPosition()))
        {
            const auto r = zoneRect(m_instrument.zones[(size_t) selected]);
            if (r.expanded(3).contains(e.position))
            {
                if (std::abs(e.position.x - r.getX()) < 6 || std::abs(e.position.x - r.getRight()) < 6)
                    cursor = juce::MouseCursor::LeftRightResizeCursor;
                else if (std::abs(e.position.y - r.getY()) < 6 || std::abs(e.position.y - r.getBottom()) < 6)
                    cursor = juce::MouseCursor::UpDownResizeCursor;
                else
                    cursor = juce::MouseCursor::DraggingHandCursor;
            }
        }
        setMouseCursor(cursor);
    }

    juce::String getTooltipFor(juce::Point<float> p) const
    {
        for (int i = (int) m_instrument.zones.size(); --i >= 0;)
            if (zoneRect(m_instrument.zones[(size_t) i]).contains(p))
                return m_instrument.zones[(size_t) i].name;
        return {};
    }

private:
    enum class Mode { none, move, left, right, top, bottom };
    static constexpr int kGutter = 30;
    static constexpr int kKeyboardHeight = 60;
    static constexpr int kLabelHeight = 14;

    juce::Rectangle<int> mapArea() const { return getLocalBounds().withTrimmedLeft(kGutter).withTrimmedBottom(kKeyboardHeight + 4).reduced(0, 6); }
    juce::Rectangle<int> keyboardArea() const { return getLocalBounds().withTrimmedLeft(kGutter).removeFromBottom(kKeyboardHeight); }
    float keyWidth() const { return (float) mapArea().getWidth() / 128.0f; }
    float velHeight() const { return (float) mapArea().getHeight() / 127.0f; }
    float noteToX(int note) const { return (float) mapArea().getX() + (float) note * keyWidth(); }
    float velToY(int vel) const { return (float) mapArea().getBottom() - (float) vel * velHeight(); }

    juce::Rectangle<float> zoneRect(const Zone& z) const
    {
        return juce::Rectangle<float>::leftTopRightBottom(noteToX(z.keyLow), velToY(z.velHigh),
                                                          noteToX(z.keyHigh + 1), velToY(z.velLow - 1));
    }

    void playNoteAt(juce::Point<float> p)
    {
        const auto kb = keyboardArea();
        const int note = juce::jlimit(0, 127, (int) ((p.x - (float) kb.getX()) / keyWidth()));
        // Lower on the key plays louder
        const int velocity = juce::jlimit(1, 127, juce::roundToInt(20.0f + 107.0f * (p.y - (float) kb.getY()) / (float) kb.getHeight()));
        if (note == m_mouseNote)
            return;
        if (m_mouseNote >= 0)
            m_engine.noteOff(m_mouseNote);
        m_mouseNote = note;
        m_engine.noteOn(note, velocity);
        repaint();
    }

    void timerCallback() override
    {
        // The keys held on a MIDI keyboard light up
        bool any = false;
        for (int n = 0; n < 128 && ! any; ++n)
            any = m_engine.isNoteDown(n);
        if (any || m_hadNotes)
            repaint(keyboardArea());
        m_hadNotes = any;
    }

    Instrument& m_instrument;
    SamplerEngine& m_engine;
    Mode m_mode = Mode::none;
    Zone m_dragStart;
    juce::Point<float> m_lastClick;
    int m_mouseNote = -1;
    bool m_hadNotes = false;
};

//==============================================================================
/** The values of the selected zone. */
class ZoneProperties final : public juce::Component
{
public:
    ZoneProperties()
    {
        auto addLabel = [this](const juce::String& text)
        {
            auto* l = m_labels.add(new juce::Label({}, text));
            l->setColour(juce::Label::textColourId, theme().textMuted);
            addAndMakeVisible(l);
            return l;
        };
        auto addNumber = [this, addLabel](const juce::String& text, double lo, double hi, double step,
                                          std::function<void(Zone&, double)> set, std::function<double(const Zone&)> get)
        {
            addLabel(text);
            auto* s = m_numbers.add(new juce::Slider(juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft));
            s->setRange(lo, hi, step);
            s->setTextBoxStyle(juce::Slider::TextBoxLeft, false, 70, 22);
            s->onValueChange = [this, s, set]
            {
                if (m_zone != nullptr && ! m_refreshing)
                {
                    set(*m_zone, s->getValue());
                    changed();
                }
            };
            m_getters.push_back(std::move(get));
            addAndMakeVisible(s);
        };

        addLabel("Name");
        addAndMakeVisible(m_name);
        m_name.onTextChange = [this] { if (m_zone && ! m_refreshing) { m_zone->name = m_name.getText(); changed(); } };
        addLabel("Group");
        addAndMakeVisible(m_group);
        m_group.onTextChange = [this] { if (m_zone && ! m_refreshing) { m_zone->group = m_group.getText(); changed(); } };

        addNumber("Key low", 0, 127, 1, [](Zone& z, double v) { z.keyLow = (int) v; z.keyHigh = juce::jmax(z.keyHigh, z.keyLow); }, [](const Zone& z) { return (double) z.keyLow; });
        addNumber("Key high", 0, 127, 1, [](Zone& z, double v) { z.keyHigh = (int) v; z.keyLow = juce::jmin(z.keyLow, z.keyHigh); }, [](const Zone& z) { return (double) z.keyHigh; });
        addNumber("Root key", 0, 127, 1, [](Zone& z, double v) { z.root = (int) v; }, [](const Zone& z) { return (double) z.root; });
        // Keys show as names with sharps (C3 = 60); a name or a MIDI number can be typed
        for (auto* keySlider : { m_numbers[0], m_numbers[1], m_numbers[2] })
        {
            keySlider->textFromValueFunction = [](double v) { return noteName(juce::jlimit(0, 127, juce::roundToInt(v))); };
            keySlider->valueFromTextFunction = [keySlider](const juce::String& text)
            {
                const int note = parseNoteName(text);
                return note >= 0 ? (double) note : keySlider->getValue();
            };
            keySlider->updateText();
        }
        addNumber("Velocity low", 1, 127, 1, [](Zone& z, double v) { z.velLow = (int) v; z.velHigh = juce::jmax(z.velHigh, z.velLow); }, [](const Zone& z) { return (double) z.velLow; });
        addNumber("Velocity high", 1, 127, 1, [](Zone& z, double v) { z.velHigh = (int) v; z.velLow = juce::jmin(z.velLow, z.velHigh); }, [](const Zone& z) { return (double) z.velHigh; });
        addNumber("Tune (cents)", -4800, 4800, 1, [](Zone& z, double v) { z.tuneCents = (int) v; }, [](const Zone& z) { return (double) z.tuneCents; });
        addNumber("Volume (dB)", -60, 12, 0.1, [](Zone& z, double v) { z.volumeDb = v; }, [](const Zone& z) { return z.volumeDb; });
        addNumber("Pan", -100, 100, 1, [](Zone& z, double v) { z.pan = v / 100.0; }, [](const Zone& z) { return z.pan * 100.0; });
        addNumber("Round robin", 0, 16, 1, [](Zone& z, double v) { z.roundRobin = (int) v; }, [](const Zone& z) { return (double) z.roundRobin; });
        addLabel("Loop");
        m_loop.addItemList({ "Off", "Forward", "Alternating" }, 1);
        m_loop.onChange = [this]
        {
            if (m_zone == nullptr || m_refreshing)
                return;
            const int mode = m_loop.getSelectedItemIndex();
            if (mode == 0)
                m_zone->loopStart = m_zone->loopEnd = -1;
            else
            {
                if (! m_zone->hasLoop())
                {
                    m_zone->loopStart = 0;
                    m_zone->loopEnd = juce::jmax(1, m_sampleLength - 1);
                }
                m_zone->loopType = mode == 2 ? 1 : 0;
            }
            refresh();
            changed();
        };
        addAndMakeVisible(m_loop);
        addNumber("Loop start", 0, 1 << 30, 1, [](Zone& z, double v) { if (z.hasLoop()) z.loopStart = juce::jmin((int) v, z.loopEnd - 1); }, [](const Zone& z) { return (double) juce::jmax(0, z.loopStart); });
        addNumber("Loop end", 0, 1 << 30, 1, [](Zone& z, double v) { if (z.hasLoop()) z.loopEnd = juce::jmax((int) v, z.loopStart + 1); }, [](const Zone& z) { return (double) juce::jmax(0, z.loopEnd); });

        addLabel("Sample");
        m_sample.setColour(juce::Label::textColourId, theme().text);
        addAndMakeVisible(m_sample);
        m_showSample.setButtonText("Show in Editor");
        m_showSample.onClick = [this] { if (onShowSample) onShowSample(); };
        addAndMakeVisible(m_showSample);
        setZone(nullptr, 0);
    }

    std::function<void()> onChanged;
    std::function<void()> onShowSample;

    void setZone(Zone* zone, int sampleLength)
    {
        m_zone = zone;
        m_sampleLength = sampleLength;
        for (auto* c : getChildren())
            c->setEnabled(zone != nullptr);
        refresh();
    }

    void refresh()
    {
        const juce::ScopedValueSetter<bool> guard(m_refreshing, true);
        if (m_zone == nullptr)
        {
            m_name.setText({}, false);
            m_group.setText({}, false);
            m_sample.setText("No zone selected", juce::dontSendNotification);
            return;
        }
        m_name.setText(m_zone->name, false);
        m_group.setText(m_zone->group, false);
        for (size_t i = 0; i < m_getters.size(); ++i)
            m_numbers[(int) i]->setValue(m_getters[i](*m_zone), juce::dontSendNotification);
        m_loop.setSelectedItemIndex(! m_zone->hasLoop() ? 0 : m_zone->loopType == 1 ? 2 : 1, juce::dontSendNotification);
        m_sample.setText(m_zone->sample.getFileName(), juce::dontSendNotification);
        // Loop positions are only editable with a loop
        m_numbers[(int) m_getters.size() - 2]->setEnabled(m_zone->hasLoop());
        m_numbers[(int) m_getters.size() - 1]->setEnabled(m_zone->hasLoop());
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(8);
        auto row = [&area]() { auto r = area.removeFromTop(26); area.removeFromTop(4); return r; };
        int label = 0, number = 0;
        auto place = [&](juce::Component& c)
        {
            auto r = row();
            m_labels[label++]->setBounds(r.removeFromLeft(100));
            c.setBounds(r);
        };
        place(m_name);
        place(m_group);
        for (int i = 0; i < 9; ++i)
            place(*m_numbers[number++]);
        place(m_loop);
        place(*m_numbers[number++]);
        place(*m_numbers[number++]);
        place(m_sample);
        m_showSample.setBounds(row().withTrimmedLeft(100));
    }

private:
    void changed()
    {
        if (onChanged)
            onChanged();
    }

    Zone* m_zone = nullptr;
    int m_sampleLength = 0;
    bool m_refreshing = false;
    juce::OwnedArray<juce::Label> m_labels;
    juce::OwnedArray<juce::Slider> m_numbers;
    std::vector<std::function<double(const Zone&)>> m_getters;
    juce::TextEditor m_name, m_group;
    juce::ComboBox m_loop;
    juce::Label m_sample;
    juce::TextButton m_showSample;
};

//==============================================================================
class InstrumentEditorPanel::Content final : public juce::Component
{
public:
    Content(juce::AudioDeviceManager& deviceManager, Callbacks callbacks)
        : m_callbacks(std::move(callbacks)), m_engine(deviceManager), m_map(m_instrument, m_engine)
    {
        auto addButton = [this](juce::TextButton& b, const juce::String& text, std::function<void()> action)
        {
            b.setButtonText(text);
            b.onClick = std::move(action);
            addAndMakeVisible(b);
        };
        addButton(m_back, "Wave Editor", [this] { if (m_callbacks.close) m_callbacks.close(); });
        m_back.setTooltip("Back to the wave editor (Cmd+Shift+I)");
        addButton(m_saveAs, "Save As...", [this] { saveAs(); });
        addButton(m_addOpen, "Add Open Files", [this] { addOpenFiles(); });
        addButton(m_addFiles, "Add Files...", [this] { addFiles(); });
        addButton(m_autoMap, "Auto Map", [this] { autoMapAll(); });
        addButton(m_duplicate, "Duplicate Zone", [this] { duplicateZone(); });
        addButton(m_delete, "Delete Zone", [this] { deleteZone(); });

        m_name.setTextToShowWhenEmpty("Instrument name", theme().textMuted);
        m_name.onTextChange = [this] { m_instrument.name = m_name.getText(); m_modified = true; };
        addAndMakeVisible(m_name);

        m_status.setColour(juce::Label::textColourId, theme().textMuted);
        addAndMakeVisible(m_status);

        m_map.onSelectionChanged = [this] { selectionChanged(); };
        m_map.onZonesChanged = [this](bool finished)
        {
            m_properties.refresh();
            if (finished)
                zonesChanged();
        };
        m_map.onOpenZone = [this](int zone) { showSample(zone); };
        addAndMakeVisible(m_map);

        m_properties.onChanged = [this] { m_map.repaint(); zonesChanged(); };
        m_properties.onShowSample = [this] { showSample(m_map.selected); };
        addAndMakeVisible(m_properties);

        m_engine.onNotesChanged = [safe = juce::Component::SafePointer<Content>(this)]
        {
            if (safe != nullptr)
                safe->m_map.repaint();
        };
    }

    const Instrument& getInstrument() const { return m_instrument; }

    void setActive(bool active)
    {
        m_engine.allNotesOff();
        m_engine.setActive(active);
        if (active)
            m_map.grabKeyboardFocus();
    }

    void setInstrument(const Instrument& instrument)
    {
        m_engine.allNotesOff();
        m_instrument = instrument;
        m_name.setText(instrument.name, false);
        m_map.selected = m_instrument.zones.empty() ? -1 : 0;
        zonesChanged();
        selectionChanged();
        m_modified = false;
    }

    /** Changed since it was opened or last saved. */
    bool isModified() const { return m_modified && ! m_instrument.zones.empty(); }

    void showSaveMenu() { saveAs(); }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme().panel);
        g.setColour(theme().border);
        g.drawVerticalLine(m_properties.getX() - 1, 40.0f, (float) getHeight());
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto bar = area.removeFromTop(40).reduced(8, 6);
        m_back.setBounds(bar.removeFromLeft(juce::jmax(100, m_back.getBestWidthForHeight(bar.getHeight()))));
        bar.removeFromLeft(12);
        m_name.setBounds(bar.removeFromLeft(220));
        bar.removeFromLeft(8);
        for (auto* b : { &m_saveAs, &m_addOpen, &m_addFiles, &m_autoMap, &m_duplicate, &m_delete })
        {
            b->setBounds(bar.removeFromLeft(juce::jmax(90, b->getBestWidthForHeight(bar.getHeight()))));
            bar.removeFromLeft(6);
        }
        m_status.setBounds(bar);
        m_properties.setBounds(area.removeFromRight(300));
        m_map.setBounds(area.reduced(6));
    }

private:
    void selectionChanged()
    {
        const int s = m_map.selected;
        Zone* zone = s >= 0 && s < (int) m_instrument.zones.size() ? &m_instrument.zones[(size_t) s] : nullptr;
        m_properties.setZone(zone, zone != nullptr ? sampleLength(zone->sample) : 0);
        m_delete.setEnabled(zone != nullptr);
        m_duplicate.setEnabled(zone != nullptr);
        m_map.repaint();
    }

    void zonesChanged()
    {
        m_modified = true;
        m_engine.setInstrument(m_instrument);
        std::set<juce::String> samples;
        for (auto& z : m_instrument.zones)
            samples.insert(z.sample.getFullPathName());
        m_status.setText(juce::String((int) m_instrument.zones.size()) + " zones, " + juce::String((int) samples.size()) + " samples",
                         juce::dontSendNotification);
        m_status.setTooltip("Play with the keys under the map or a MIDI keyboard. Click a layered zone again to pick the one below it.");
    }

    int sampleLength(const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(f));
        return r != nullptr ? (int) r->lengthInSamples : 0;
    }

    /** New zones for files, mapped by their root note (from the WAV's smpl chunk). */
    void addSamples(const juce::Array<juce::File>& files)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::vector<Zone> added;
        for (const auto& f : files)
        {
            std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(f));
            if (r == nullptr)
                continue;
            Zone z;
            z.sample = f;
            z.name = f.getFileNameWithoutExtension();
            const auto& meta = r->metadataValues;
            z.root = meta.containsKey("MidiUnityNote") ? meta["MidiUnityNote"].getIntValue() : -1;
            if (meta["NumSampleLoops"].getIntValue() > 0)
            {
                z.loopStart = meta["Loop0Start"].getIntValue();
                z.loopEnd = meta["Loop0End"].getIntValue();
                z.loopType = meta["Loop0Type"].getIntValue() == 1 ? 1 : 0;
                if (! z.hasLoop() || z.loopEnd >= r->lengthInSamples)
                    z.loopStart = z.loopEnd = -1;
            }
            added.push_back(z);
        }
        if (added.empty())
            return;
        Instrument::autoMap(added);
        const int first = (int) m_instrument.zones.size();
        m_instrument.zones.insert(m_instrument.zones.end(), added.begin(), added.end());
        m_map.selected = first;
        zonesChanged();
        selectionChanged();
    }

    void addOpenFiles()
    {
        if (m_callbacks.openFiles)
            addSamples(m_callbacks.openFiles());
    }

    void addFiles()
    {
        m_chooser = std::make_unique<juce::FileChooser>("Add samples", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
        m_chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                   | juce::FileBrowserComponent::canSelectMultipleItems,
                               [this](const juce::FileChooser& fc) { addSamples(fc.getResults()); });
    }

    void autoMapAll()
    {
        Instrument::autoMap(m_instrument.zones);
        m_map.selected = -1;
        zonesChanged();
        selectionChanged();
    }

    void duplicateZone()
    {
        const int s = m_map.selected;
        if (s < 0 || s >= (int) m_instrument.zones.size())
            return;
        auto copy = m_instrument.zones[(size_t) s];
        m_instrument.zones.push_back(copy);
        m_map.selected = (int) m_instrument.zones.size() - 1;
        zonesChanged();
        selectionChanged();
    }

    void deleteZone()
    {
        const int s = m_map.selected;
        if (s < 0 || s >= (int) m_instrument.zones.size())
            return;
        m_instrument.zones.erase(m_instrument.zones.begin() + s);
        m_map.selected = juce::jmin(s, (int) m_instrument.zones.size() - 1);
        zonesChanged();
        selectionChanged();
    }

    void showSample(int zone)
    {
        if (zone >= 0 && zone < (int) m_instrument.zones.size() && m_callbacks.openSample)
            m_callbacks.openSample(m_instrument.zones[(size_t) zone].sample);
    }

    void saveAs()
    {
        juce::PopupMenu menu;
        const auto formats = savableFormats();
        for (int i = 0; i < formats.size(); ++i)
            menu.addItem(i + 1, formatDescription(formats[i]) + " (." + formats[i] + ")");
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&m_saveAs), [this, formats](int result)
        {
            if (result <= 0)
                return;
            const auto ext = formats[result - 1];
            auto name = m_instrument.name.isNotEmpty() ? m_instrument.name : juce::String("Instrument");
            // Next to the samples, unless they are the temporary ones extracted
            // from an instrument: then the folder last opened from
            auto start = m_instrument.zones.empty() || InstrumentImporter::isInCache(m_instrument.zones.front().sample)
                             ? Settings::getInstance().getLastFileDirectory()
                             : m_instrument.zones.front().sample.getParentDirectory().getParentDirectory();
            if (! start.isDirectory())
                start = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
            m_chooser = std::make_unique<juce::FileChooser>("Save instrument as " + formatDescription(ext),
                                                            start.getChildFile(name + "." + ext), "*." + ext);
            m_chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                   [this, ext](const juce::FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == juce::File())
                    return;
                if (! file.hasFileExtension(ext))
                    file = file.withFileExtension(ext);
                const auto saved = saveInstrument(m_instrument, file);
                if (saved.failed())
                    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                           "Could not save the instrument", saved.getErrorMessage());
                else
                {
                    m_modified = false;
                    m_status.setText("Saved " + file.getFileName(), juce::dontSendNotification);
                }
            });
        });
    }

    Callbacks m_callbacks;
    Instrument m_instrument;
    bool m_modified = false;
    SamplerEngine m_engine;
    ZoneMap m_map;
    ZoneProperties m_properties;
    juce::TextEditor m_name;
    juce::TextButton m_back, m_saveAs, m_addOpen, m_addFiles, m_autoMap, m_duplicate, m_delete;
    juce::Label m_status;
    std::unique_ptr<juce::FileChooser> m_chooser;
};

//==============================================================================

InstrumentEditorPanel::InstrumentEditorPanel(juce::AudioDeviceManager& deviceManager, Callbacks callbacks)
    : m_content(std::make_unique<Content>(deviceManager, std::move(callbacks)))
{
    addAndMakeVisible(*m_content);
    setOpaque(true);
}

InstrumentEditorPanel::~InstrumentEditorPanel() = default;

void InstrumentEditorPanel::setInstrument(const Instrument& instrument) { m_content->setInstrument(instrument); }
const Instrument& InstrumentEditorPanel::getInstrument() const { return m_content->getInstrument(); }
void InstrumentEditorPanel::setActive(bool active) { m_content->setActive(active); }
bool InstrumentEditorPanel::isModified() const { return m_content->isModified(); }
void InstrumentEditorPanel::showSaveMenu() { m_content->showSaveMenu(); }
void InstrumentEditorPanel::resized() { m_content->setBounds(getLocalBounds()); }

} // namespace sampleworks::instrument
