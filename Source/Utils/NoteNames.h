/*
  ==============================================================================

    NoteNames.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_core/juce_core.h>

namespace sampleworks
{

/** A MIDI note's name, with sharps: C3 = 60, as on most samplers (Akai,
    E-mu, Ableton) and the Instrument Editor's keyboard. */
inline juce::String noteName(int note)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    note = juce::jlimit(0, 127, note);
    return juce::String(names[note % 12]) + juce::String(note / 12 - 2);
}

/** A note typed as a name ("C#3", "c-1"; sharps, no flats) or a MIDI
    number; -1 when it is neither. */
inline int parseNoteName(const juce::String& textIn)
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
    if (text[i] == '#') { ++note; ++i; }
    const auto octave = text.substring(i);
    if (octave.isEmpty() || ! octave.containsOnly("0123456789-") || octave.getLastCharacter() == '-')
        return -1;
    note += (octave.getIntValue() + 2) * 12;
    return note >= 0 && note <= 127 ? note : -1;
}

/** The note a sample's file name gives ("VOX-C1", "Piano F#3 soft", "Pad_Db2",
    "Bass Cs2", "ChoirA3"), C3 = 60; the last one when there are several, -1
    when there is none. It must stand on its own: not inside a word or number. */
inline int noteFromFileName(const juce::String& name)
{
    using CF = juce::CharacterFunctions;
    static const int semis[] = { 9, 11, 0, 2, 4, 5, 7 };   // a b c d e f g
    int found = -1;
    const int length = name.length();
    for (int start = 0; start < length; ++start)
    {
        const auto letter = CF::toLowerCase(name[start]);
        if (letter < 'a' || letter > 'g')
            continue;
        const auto before = start > 0 ? name[start - 1] : juce::juce_wchar(' ');
        const bool newWord = CF::isUpperCase(name[start]) && CF::isLowerCase(before);   // "ChoirA3"
        if (CF::isLetterOrDigit(before) && ! newWord)
            continue;
        int note = semis[letter - 'a'];
        int i = start + 1;
        if (name[i] == '#' || name[i] == 's') { ++note; ++i; }
        else if (name[i] == 'b') { --note; ++i; }
        const bool negative = name[i] == '-';
        if (negative)
            ++i;
        if (! CF::isDigit(name[i]) || CF::isLetterOrDigit(name[i + 1]))
            continue;
        const int octave = (int) (name[i] - '0') * (negative ? -1 : 1);
        note += (octave + 2) * 12;
        if (note >= 0 && note <= 127)
            found = note;
    }
    return found;
}

} // namespace sampleworks
