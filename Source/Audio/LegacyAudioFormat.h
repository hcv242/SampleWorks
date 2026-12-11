/*
  ==============================================================================

    LegacyAudioFormat.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace sampleworks
{
    /** Extensions (no dots) that only the legacy reader opens: old-school
        formats read through libsndfile -- Creative VOC, Sun/NeXT AU,
        Amiga IFF/8SVX, Sound Designer II, CAF, Wave64, RF64, AVR, Psion WVE,
        Ensoniq PARIS, MIDI Sample Dump, FastTracker XI, IRCAM, NIST Sphere,
        HTK, Matlab, PVF and headerless Dialogic/OKI VOX ADPCM.
        Empty when SampleWorks was built without libsndfile. */
    juce::StringArray legacyAudioExtensions();

    /** Sample rate used for headerless .vox files (they store none):
        the Settings key "import.voxSampleRate", 8000 Hz by default. */
    double voxSampleRate();

    /** Adds the legacy reader to a format manager. Register it AFTER
        registerBasicFormats(): JUCE asks formats in order, so WAV/AIFF/FLAC/
        OGG/MP3 keep their own readers and libsndfile only gets the rest
        (including compressed AIFC that JUCE's AIFF reader refuses). */
    void registerLegacyFormats(juce::AudioFormatManager& manager);
}
