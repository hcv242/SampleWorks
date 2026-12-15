/*
  ==============================================================================

    TempoInfo.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "TempoInfo.h"

namespace sampleworks
{

namespace
{
    constexpr double kMinBpm = 20.0, kMaxBpm = 400.0;

    bool plausible(double bpm) { return bpm >= kMinBpm && bpm <= kMaxBpm; }

    juce::uint32 le32(const juce::uint8* p) { return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8) | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24); }
    juce::uint32 be32(const juce::uint8* p) { return (juce::uint32) p[3] | ((juce::uint32) p[2] << 8) | ((juce::uint32) p[1] << 16) | ((juce::uint32) p[0] << 24); }
    int le16(const juce::uint8* p) { return p[0] | (p[1] << 8); }
    int be16(const juce::uint8* p) { return p[1] | (p[0] << 8); }

    /** A number in a text tag such as <BPM>120</BPM> or BPM=120. */
    double numberAfter(const juce::String& text, const juce::String& key)
    {
        const int at = text.indexOfIgnoreCase(key);
        if (at < 0)
            return 0.0;
        return text.substring(at + key.length()).trimStart().initialSectionContainingOnly("0123456789.").getDoubleValue();
    }

    double tempoInXml(const juce::String& xml)
    {
        for (auto key : { "<BPM>", "<TEMPO>", "<MUSICAL_TEMPO>" })
        {
            const double bpm = numberAfter(xml, key);
            if (plausible(bpm))
                return bpm;
        }
        return 0.0;
    }

    /** WAV (RIFF, RF64, BW64): the ACID chunk, else iXML. */
    TempoInfo readWav(juce::FileInputStream& in, double lengthSeconds)
    {
        TempoInfo info;
        juce::int64 rf64DataSize = -1;
        in.setPosition(12);
        while (! in.isExhausted())
        {
            char id[5] = {};
            if (in.read(id, 4) != 4)
                break;
            auto size = (juce::int64) (juce::uint32) in.readInt();
            const auto start = in.getPosition();
            const juce::String tag(id);
            if (tag == "ds64" && size >= 16)
            {
                in.readInt64();
                rf64DataSize = in.readInt64();
            }
            if (tag == "data" && size == 0xFFFFFFFF && rf64DataSize >= 0)
                size = rf64DataSize;
            if (tag == "acid" && size >= 24)
            {
                juce::uint8 d[24];
                in.read(d, 24);
                float tempo;
                const auto bits = le32(d + 20);
                std::memcpy(&tempo, &bits, 4);
                const auto beats = le32(d + 12);
                const int numerator = le16(d + 18);
                if (numerator > 0 && numerator <= 32)
                    info.beatsPerBar = numerator;
                if (plausible(tempo))
                {
                    info.bpm = tempo;
                    info.source = "ACID";
                    return info;
                }
                if (beats > 0 && lengthSeconds > 0.0 && plausible(beats * 60.0 / lengthSeconds))
                {
                    info.bpm = beats * 60.0 / lengthSeconds;
                    info.source = "ACID beats";
                    return info;
                }
            }
            else if (tag == "iXML" && size > 0 && size < 4 * 1024 * 1024)
            {
                juce::MemoryBlock xml;
                in.readIntoMemoryBlock(xml, (juce::pointer_sized_int) size);
                const double bpm = tempoInXml(xml.toString());
                if (plausible(bpm))
                {
                    info.bpm = bpm;
                    info.source = "iXML";
                }
            }
            if (size == 0xFFFFFFFF)   // an RF64 size without its ds64 table
                break;
            in.setPosition(start + size + (size & 1));
        }
        return info;
    }

    /** AIFF: an Apple Loops basc chunk (beats), the tempo from the length. */
    TempoInfo readAiff(juce::FileInputStream& in, double lengthSeconds)
    {
        TempoInfo info;
        in.setPosition(12);
        while (! in.isExhausted())
        {
            char id[5] = {};
            if (in.read(id, 4) != 4)
                break;
            const auto size = (juce::int64) (juce::uint32) in.readIntBigEndian();
            const auto start = in.getPosition();
            if (juce::String(id) == "basc" && size >= 16)
            {
                juce::uint8 d[16];
                in.read(d, 16);
                const auto beats = be32(d + 4);
                const int numerator = be16(d + 12);
                if (numerator > 0 && numerator <= 32)
                    info.beatsPerBar = numerator;
                if (beats > 0 && lengthSeconds > 0.0 && plausible(beats * 60.0 / lengthSeconds))
                {
                    info.bpm = beats * 60.0 / lengthSeconds;
                    info.source = "Apple Loops";
                }
                return info;
            }
            in.setPosition(start + size + (size & 1));
        }
        return info;
    }

    /** MP3: an ID3v2 TBPM frame. */
    double readId3(juce::FileInputStream& in)
    {
        juce::uint8 h[10];
        in.setPosition(0);
        if (in.read(h, 10) != 10 || std::memcmp(h, "ID3", 3) != 0)
            return 0.0;
        const int version = h[3];
        const auto tagSize = (juce::int64) ((h[6] & 0x7F) << 21 | (h[7] & 0x7F) << 14 | (h[8] & 0x7F) << 7 | (h[9] & 0x7F));
        juce::MemoryBlock tag;
        in.readIntoMemoryBlock(tag, (juce::pointer_sized_int) juce::jmin<juce::int64>(tagSize, 1 << 20));
        const auto* d = (const juce::uint8*) tag.getData();
        const size_t end = tag.getSize();
        const size_t idLength = version == 2 ? 3 : 4, headerLength = version == 2 ? 6 : 10;
        for (size_t pos = 0; pos + headerLength <= end;)
        {
            if (d[pos] == 0)
                break;
            size_t frameSize;
            if (version == 2)
                frameSize = (size_t) (d[pos + 3] << 16 | d[pos + 4] << 8 | d[pos + 5]);
            else if (version == 4)
                frameSize = (size_t) ((d[pos + 4] & 0x7F) << 21 | (d[pos + 5] & 0x7F) << 14 | (d[pos + 6] & 0x7F) << 7 | (d[pos + 7] & 0x7F));
            else
                frameSize = be32(d + pos + 4);
            const juce::String id((const char*) d + pos, idLength);
            const size_t body = pos + headerLength;
            if (body + frameSize > end)
                break;
            if ((id == "TBPM" || id == "TBP") && frameSize > 1)
            {
                juce::String text;
                for (size_t i = body + 1; i < body + frameSize; ++i)
                    if (d[i] != 0)
                        text << (juce::juce_wchar) d[i];   // the digits, whatever the text encoding
                return text.trim().getDoubleValue();
            }
            pos = body + frameSize;
        }
        return 0.0;
    }

    /** FLAC or Ogg: a BPM / TEMPO comment, looked for in the start of the file. */
    double readComments(juce::FileInputStream& in)
    {
        in.setPosition(0);
        juce::MemoryBlock head;
        in.readIntoMemoryBlock(head, 256 * 1024);
        const auto* d = (const char*) head.getData();
        for (auto key : { "BPM=", "TEMPO=", "bpm=", "tempo=" })
        {
            const auto length = std::strlen(key);
            for (size_t i = 0; i + length < head.getSize(); ++i)
                if (std::memcmp(d + i, key, length) == 0)
                {
                    juce::String digits;
                    for (size_t k = i + length; k < head.getSize() && k < i + length + 8 && (std::isdigit((unsigned char) d[k]) || d[k] == '.'); ++k)
                        digits << d[k];
                    const double bpm = digits.getDoubleValue();
                    if (plausible(bpm))
                        return bpm;
                }
        }
        return 0.0;
    }
}

double tempoFromFileName(const juce::String& name)
{
    // "120bpm", "120 BPM", "120_bpm"
    const auto lower = name.toLowerCase();
    for (int at = lower.indexOf("bpm"); at >= 0; at = lower.indexOf(at + 3, "bpm"))
    {
        int end = at;
        while (end > 0 && (lower[end - 1] == ' ' || lower[end - 1] == '_' || lower[end - 1] == '-'))
            --end;
        int begin = end;
        while (begin > 0 && (juce::CharacterFunctions::isDigit(lower[begin - 1]) || lower[begin - 1] == '.'))
            --begin;
        const double bpm = lower.substring(begin, end).getDoubleValue();
        if (begin < end && plausible(bpm))
            return bpm;
        // "BPM 120"
        const double after = lower.substring(at + 3).trimCharactersAtStart(" _-").initialSectionContainingOnly("0123456789.").getDoubleValue();
        if (plausible(after))
            return after;
    }

    // A lone number from 60 to 200 between separators: "Loop_120_Am"
    juce::StringArray tokens;
    tokens.addTokens(name, " _-.()[]", {});
    for (const auto& token : tokens)
        if (token.length() >= 2 && token.length() <= 3 && token.containsOnly("0123456789"))
        {
            const int value = token.getIntValue();
            if (value >= 60 && value <= 200)
                return value;
        }
    return 0.0;
}

double estimateTempo(const juce::AudioBuffer<float>& audio, double sampleRate)
{
    const int total = audio.getNumSamples();
    if (sampleRate <= 0.0 || total < (int) (1.5 * sampleRate) || audio.getNumChannels() == 0)
        return 0.0;

    // Onset strength: the rise of the (log) energy of hops of ~10 ms, on the
    // signal and on its first difference (the highs: hats, consonants)
    const int hop = juce::jmax(1, (int) (sampleRate * 0.01));
    const int frames = total / hop;
    const double frameRate = sampleRate / hop;
    std::vector<float> energy((size_t) frames), highs((size_t) frames);
    for (int f = 0; f < frames; ++f)
    {
        // Over a window of 3 hops: faster level changes (tremolo, beating) average out
        double e = 0.0, h = 0.0;
        const int start = juce::jmax(0, f * hop - hop);
        const int length = juce::jmin(total - start, 3 * hop);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        {
            const float* d = audio.getReadPointer(ch) + start;
            float previous = start > 0 ? d[-1] : d[0];
            for (int i = 0; i < length; ++i)
            {
                e += d[i] * d[i];
                const float diff = d[i] - previous;
                h += diff * diff;
                previous = d[i];
            }
        }
        energy[(size_t) f] = (float) std::log(1.0e-9 + e);
        highs[(size_t) f] = (float) std::log(1.0e-9 + h);
    }
    std::vector<float> onset((size_t) frames, 0.0f);
    for (int f = 1; f < frames; ++f)
        onset[(size_t) f] = juce::jmax(0.0f, energy[(size_t) f] - energy[(size_t) f - 1])
                          + juce::jmax(0.0f, highs[(size_t) f] - highs[(size_t) f - 1]);
    // Steady sound (a pad, a drone): no level jumps of a few dB, no beat to find
    {
        auto sorted = onset;
        const auto at = sorted.begin() + (std::ptrdiff_t) (sorted.size() * 97 / 100);
        std::nth_element(sorted.begin(), at, sorted.end());
        if (*at < 0.5f)
            return 0.0;
    }
    float mean = 0.0f;
    for (float v : onset) mean += v;
    mean /= (float) frames;
    for (auto& v : onset) v = juce::jmax(0.0f, v - mean);

    // Autocorrelation over the beat periods of 60..200 BPM, weighted toward 120
    const int minLag = juce::jmax(2, (int) std::floor(frameRate * 60.0 / 200.0));
    const int maxLag = juce::jmin(frames / 2, (int) std::ceil(frameRate * 60.0 / 60.0));
    if (maxLag <= minLag + 2)
        return 0.0;
    std::vector<double> score((size_t) maxLag + 1, 0.0), raw((size_t) maxLag + 1, 0.0);
    double best = 0.0, sum = 0.0, zeroLag = 0.0;
    int bestLag = 0;
    for (float v : onset)
        zeroLag += (double) v * v;
    zeroLag /= (double) frames;
    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double c = 0.0;
        for (int f = lag; f < frames; ++f)
            c += (double) onset[(size_t) f] * onset[(size_t) f - lag];
        c /= (double) (frames - lag);
        raw[(size_t) lag] = c;
        const double bpm = 60.0 * frameRate / lag;
        const double prior = std::exp(-0.5 * std::pow(std::log2(bpm / 120.0) / 0.9, 2.0));
        score[(size_t) lag] = c * prior;
        sum += score[(size_t) lag];
        if (score[(size_t) lag] > best)
        {
            best = score[(size_t) lag];
            bestLag = lag;
        }
    }
    const double average = sum / (maxLag - minLag + 1);
    // No clear beat: the onsets barely repeat at the beat (a pad, a drone)
    if (bestLag == 0 || best < average * 1.6 || zeroLag <= 0.0 || raw[(size_t) bestLag] < zeroLag * 0.2)
        return 0.0;

    // The peak, between frames (parabolic)
    double lag = bestLag;
    if (bestLag > minLag && bestLag < maxLag)
    {
        const double a = score[(size_t) bestLag - 1], b = score[(size_t) bestLag], c = score[(size_t) bestLag + 1];
        const double denominator = a - 2.0 * b + c;
        if (std::abs(denominator) > 1.0e-12)
            lag += juce::jlimit(-0.5, 0.5, 0.5 * (a - c) / denominator);
    }
    double bpm = 60.0 * frameRate / lag;

    // A loop is usually a whole number of bars (or beats): snap to the
    // nearest such tempo when it is within 4 %
    const double seconds = total / sampleRate;
    double snapped = 0.0, closest = 1.0;
    for (int beats = 1; beats <= 256; ++beats)
    {
        const double candidate = beats * 60.0 / seconds;
        const double error = std::abs(candidate / bpm - 1.0);
        const bool wholeBars = beats % 4 == 0;
        if (error < (wholeBars ? 0.04 : 0.015) && error < closest)
        {
            closest = error;
            snapped = candidate;
        }
    }
    if (snapped > 0.0)
        bpm = snapped;
    return std::round(bpm * 100.0) / 100.0;
}

TempoInfo readTempoInfo(const juce::File& file, double lengthSeconds)
{
    TempoInfo info;
    juce::FileInputStream in(file);
    if (in.openedOk())
    {
        char magic[12] = {};
        in.read(magic, 12);
        const juce::String riff(magic, 4), type(magic + 8, 4);
        if ((riff == "RIFF" || riff == "RF64" || riff == "BW64") && type == "WAVE")
            info = readWav(in, lengthSeconds);
        else if (riff == "FORM" && (type == "AIFF" || type == "AIFC"))
            info = readAiff(in, lengthSeconds);
        else if (file.hasFileExtension("mp3"))
        {
            info.bpm = readId3(in);
            info.source = "ID3";
        }
        else if (file.hasFileExtension("flac;ogg;oga;opus"))
        {
            info.bpm = readComments(in);
            info.source = "tags";
        }
        if (! plausible(info.bpm))
            info.bpm = 0.0;
    }
    if (! info.isValid())
    {
        info.bpm = tempoFromFileName(file.getFileNameWithoutExtension());
        info.source = info.isValid() ? "file name" : juce::String();
    }
    return info;
}

} // namespace sampleworks
