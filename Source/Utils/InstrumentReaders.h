/*
  ==============================================================================

    InstrumentReaders.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The GigaStudio, DLS, SoundFont 2, Akai S1000/S3000, E-mu, Ableton and
    Bitwig readers are C++
    ports of the corresponding parts of ConvertWithMoss by Jürgen Moßgraber
    (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0), conveyed here
    under the GPL-3.0 as LGPL-3.0 section 2 allows.

  ==============================================================================
*/

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>

namespace sampleworks::instruments
{

/** Where an instrument maps a sample: one zone (a sample can have several). */
struct ZoneMapping
{
    int keyLow = 0, keyHigh = 127;
    int velLow = 1, velHigh = 127;
    int root = -1;              // -1 = the sample's own root note
    int tuneCents = 0;          // playback tuning on top of the sample's own (-fineTuneCents)
    double volumeDb = 0.0;
    double pan = 0.0;           // -1..1
    int roundRobin = 0;         // 0 = always, 1..n = position in the cycle
    juce::String group;
};

/** One sample taken out of a sampler instrument. */
struct ExtractedSample
{
    /** Zones which use this sample; empty if the format's mapping is not read
        (the importer then spreads the samples by their root notes). */
    std::vector<ZoneMapping> zones;

    juce::String name;
    juce::AudioBuffer<float> audio;
    double sampleRate = 44100.0;
    int bitsPerSample = 16;     // resolution of the source, used for the WAV
    int rootNote = -1;          // MIDI note, -1 = unknown
    int fineTuneCents = 0;      // -99..99
    int loopStart = -1;         // first sample of the loop, -1 = no loop
    int loopEnd = -1;           // last sample of the loop (inclusive)
    int loopType = 0;           // 0 forward, 1 alternating, 2 backward
    int loopCrossfade = 0;      // samples before the loop's end faded into those before its start
};

/** Receives each sample; return false to stop (cancel). */
using SampleSink = std::function<bool(ExtractedSample&)>;

/** Progress 0..1 while reading. */
using ProgressCallback = std::function<void(double)>;

/** Which program to read of a file that holds many (a sampler's bank or disk,
    a wave ROM). The readers of such files find one with it; without it they
    hand over every program, whose zones carry its name as their group. */
struct ProgramChoice
{
    int wanted = 0;             // its number from 0, wrapping around
    int index = 0;              // set by the reader: the one read,
    int count = 0;              // how many there are (0: the file is no such bank)
    juce::String name;          // and its name
};

/** File types the native readers open (no dots); the README lists them. */
juce::StringArray supportedExtensions();

/** Reads every sample of `file` and passes it to `sink`. The result says
    what went wrong if nothing could be read. */
juce::Result readInstrument(const juce::File& file, const SampleSink& sink,
                            const ProgressCallback& progress = nullptr,
                            ProgramChoice* choice = nullptr);

// The individual readers (exposed for tests).
juce::Result readSf2(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readDlsOrGig(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readSfz(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readAkaiS1000(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
/** Akai S5000/S6000, Z4/Z8, MPC4000 programs (.akp) and multis (.akm). */
juce::Result readAkaiProgram(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readBitwig(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readAbleton(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
/** E-mu banks (.e4b, .e3b/.e3x/.esi, .exb, .ebl) and EMU3 disk images. */
juce::Result readEmu(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);

/** GigaStudio's lossless sample compression (exposed for tests): decodes
    `data` to interleaved little-endian PCM of `bitsPerSample` (16 or 24). */
bool decompressGig(const juce::uint8* data, size_t size, int channels, int bitsPerSample,
                   int truncatedBits, std::vector<juce::uint8>& pcm);

/** Writes `sample` as a WAV file with its root note, tuning and loop in the
    smpl chunk (16 or 24 bit, matching the source). */
juce::Result writeSampleAsWav(const ExtractedSample& sample, const juce::File& destination);

/** The root note in an audio file's metadata: its smpl, inst or INST chunk,
    else its ACID or Apple Loops chunk; -1 when none is set. */
int rootNoteFromMetadata(const juce::StringPairArray& metadata);

/** Reads an audio file (WAV, AIFF, FLAC...) or its bytes into `sample`, with
    the root note and loop the file carries; fineTuneCents is the smpl pitch
    fraction (cents above the root). */
bool loadAudioFile(const juce::File& file, ExtractedSample& sample);
bool loadAudioData(juce::MemoryBlock data, ExtractedSample& sample);

// Readers of InstrumentReadersMore.cpp (ports of ConvertWithMoss as above)
juce::Result readDecentSampler(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readTalSampler(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readBlackbox(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readDeluge(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readBliss(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readRenoise(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readDirectWave(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readOmnisphere(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);

// Readers of InstrumentReadersBinary.cpp (ports of ConvertWithMoss as above)
juce::Result readNnxt(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readPolyend(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readSp404(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readMc707(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
juce::Result readZenCore(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);

// Reader of InstrumentReadersKontakt.cpp and InstrumentReadersKontakt5.cpp (ports of ConvertWithMoss as above)
/** Kontakt instruments (.nki, monoliths too) and multis (.nkm). */
juce::Result readKontakt(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);
/** Native Instruments' compressed samples (.ncw), which loadAudioFile opens too. */
bool isNcw(const void* data, size_t size);
bool readNcw(const void* data, size_t size, ExtractedSample& sample);

// Reader of InstrumentReadersExs.cpp (a port of ConvertWithMoss as above)
/** Logic EXS24 and Sampler instruments (.exs). */
juce::Result readExs(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);

// Reader of InstrumentReadersMpc.cpp (a port of ConvertWithMoss as above)
/** Akai MPC programs: .xpm of the current MPCs (and the .xty tracks and .xpj
    projects they save), .pgm of the MPC500/1000/2500 and MPC2000/XL/3000. */
juce::Result readMpc(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice = nullptr);

// Readers of InstrumentReadersKorg.cpp (ports of ConvertWithMoss as above)
/** Korg multisamples (.kmp, with its .ksf samples) and lists of them (.ksc). */
juce::Result readKorg(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice = nullptr);
/** Multisamples of Korg's Sample Builder for the wavestate and modwave. */
juce::Result readKorgMultisample(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress);

// Readers of InstrumentReadersDisks.cpp (ports of ConvertWithMoss as above)
/** Kurzweil K2000/K2500/K2600 files (.krz, .k25, .k26). */
juce::Result readKurzweil(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice = nullptr);
/** Disks of the Roland S-770, S-750 and S-760: hard disks, CD-ROMs, floppies. */
juce::Result readRolandS700(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice = nullptr);
bool isRolandS700Disk(const juce::File& file);
/** Disks of the Ensoniq EPS, EPS-16 Plus and ASR-10 (plain images, .gkh, .ede,
    .eda) and single instruments (.efe). */
juce::Result readEnsoniq(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice = nullptr);
bool isEnsoniqDisk(const juce::File& file);

// Reader of InstrumentReadersRoland.cpp
/** Roland SR-JV80 expansion board wave ROM dumps (.bin, .rom; scrambled or
    already descrambled): every sample, each multisample as a group. */
juce::Result readSrJv80(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice = nullptr);
/** A .bin or .rom file of whole 1 MB blocks (what an SR-JV80 dump is). */
bool isSrJv80Rom(const juce::File& file);
/** The ROM's address and data line scrambling (exposed for tests). */
std::vector<juce::uint8> descrambleSrJv80(const juce::uint8* rom, size_t size);
std::vector<juce::uint8> scrambleSrJv80(const juce::uint8* plain, size_t size);
/** Decodes `length` samples of differential PCM from `start` of a plain image. */
void decodeSrJv80(const std::vector<juce::uint8>& image, int start, int length, float* out);

/** A note given as a MIDI number or a name with sharps or flats (C3 = 60);
    -1 if it is neither. */
int parseNoteC3(const juce::String& text);

/** Note name or number as used by SFZ ("c4" = 60, "f#3", "60"); -1 if not one. */
int parseSfzNote(const juce::String& text);

} // namespace sampleworks::instruments
