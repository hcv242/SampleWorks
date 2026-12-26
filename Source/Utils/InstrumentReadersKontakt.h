/*
  ==============================================================================

    InstrumentReadersKontakt.h
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    What the readers of Kontakt's XML files (1 to 4.1) and binary files
    (4.2 and up) share: the samples, and the instrument once read.

  ==============================================================================
*/

#pragma once

#include "InstrumentReadersMore.h"

namespace sampleworks::instruments::kontakt
{

struct Group
{
    juce::String name;
    double volume = 1.0, pan = 0.0;        // linear; -1..1
    double tune = 1.0;                     // a frequency ratio
    bool keyTracking = true, reverse = false;
    int roundRobin = 0;
    int switchLow = -1, switchHigh = -1;   // the keys that switch to it (-1: always on)
    bool plays = true;                     // when a key is pressed
};

struct Program
{
    double volume = 1.0, pan = 0.0, tune = 1.0;
    int transpose = 0;                     // moves the notes played
    int lowKey = 0, highKey = 127;
    int switchKey = -1;                    // the key switch on when it is loaded
    std::map<int, Group> groups;           // by their index
};

struct Zone
{
    int group = -1;
    int keyLow = 0, keyHigh = 127, velLow = 1, velHigh = 127, root = 60;
    double volume = 1.0, pan = 0.0, tune = 1.0;
};

/** Collects the zones of an instrument or a multi. */
class Collector
{
public:
    explicit Collector(const juce::File& folder) : finder(folder) {}

    /** Turns off the groups of key switches other than the one on at load (or
        the first, if none is). */
    static void applyKeySwitches(Program& program);

    /** The program's group of `zone`, or null if it does not play. */
    static const Group* playing(const Program& program, const Zone& zone);

    /** Sets where the region finds the sample of `path`. */
    void setSample(more::Region& region, const juce::String& path);

    /** Adds a zone; `region` has its sample, the part of it and the loop. */
    void add(const Program& program, const Zone& zone, more::Region region);

    std::map<juce::String, std::shared_ptr<juce::MemoryBlock>> monolith;   // its samples, by lower-case name
    std::vector<more::Region> regions;
    bool inLibrary = false;   // samples in a protected library were left out

private:
    more::SampleFinder finder;
};

/** Reads the preset data of Kontakt 4.2 and up. */
juce::Result readPreset(const juce::MemoryBlock& data, Collector& collector);
/** Reads the preset data FastLZ-compressed in a file of Kontakt 4.2. */
juce::Result readCompressedPreset(const juce::uint8* data, size_t size, size_t sizeUnpacked, Collector& collector);
/** Reads a file of Kontakt 5 and up: the container, or a monolith. */
juce::Result readContainerFile(const juce::File& file, Collector& collector);

constexpr const char* kDamaged = "The Kontakt file is damaged.";
constexpr const char* kProtected = "This instrument is from a protected Kontakt library, which cannot be opened.";

} // namespace sampleworks::instruments::kontakt
