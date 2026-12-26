/*
  ==============================================================================

    InstrumentReaders.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The GigaStudio, DLS, SoundFont 2, Akai S1000/S3000, E-mu, Ableton and
    Bitwig readers are C++ ports of the corresponding parts of ConvertWithMoss
    by Jürgen Moßgraber (https://github.com/git-moss/ConvertWithMoss,
    LGPL-3.0): file/gig/GigFile, GigSample, GigDecompressor, GigChunk;
    file/sf2; format/akai/diskformat and format/akai/s1000;
    format/emu/emulator4 (incl. Emu3DiskImage), emulator3, emulatorx;
    format/ableton/AbletonDetector; format/bitwig/BitwigMultisampleDetector;
    format/akai/akp (AkpDetector, AkpFile, riff/AkpKeygroup, AkpZone, AkmPart). Only what is needed to take the samples out is ported
    (names, audio, root note, tuning, loop); the instrument mapping is not.

  ==============================================================================
*/

#include "InstrumentReaders.h"
#include "../Audio/LegacyAudioFormat.h"

#include <map>
#include <unordered_map>
#include <set>

namespace sampleworks::instruments
{

namespace
{
    using juce::uint8;
    using juce::uint16;
    using juce::uint32;
    using juce::int64;

    constexpr int64 kMaxSampleBytes = 1024LL * 1024 * 1024;   // 1 GB per sample

    constexpr uint32 fcc(const char (&s)[5])
    {
        return (uint32) (uint8) s[0] << 24 | (uint32) (uint8) s[1] << 16
             | (uint32) (uint8) s[2] << 8  | (uint32) (uint8) s[3];
    }

    uint16 le16(const uint8* p) { return (uint16) (p[0] | p[1] << 8); }
    uint32 le32(const uint8* p) { return (uint32) p[0] | (uint32) p[1] << 8 | (uint32) p[2] << 16 | (uint32) p[3] << 24; }
    int s16(const uint8* p)     { return (int16_t) le16(p); }
    int s24(const uint8* p)     { const int v = p[0] | p[1] << 8 | p[2] << 16; return (v << 8) >> 8; }

    bool readAt(juce::InputStream& in, int64 pos, void* dest, int64 bytes)
    {
        if (bytes < 0 || ! in.setPosition(pos))
            return false;
        return in.read(dest, (int) bytes) == (int) bytes;
    }

    /** Zero-padded text field (Latin-1). */
    juce::String asciiField(const uint8* p, int maxLen)
    {
        juce::String s;
        for (int i = 0; i < maxLen && p[i] != 0; ++i)
            s += (juce::juce_wchar) p[i];
        return s.trim();
    }

    //==========================================================================
    // RIFF (after GigChunk.java)

    struct Chunk
    {
        uint32 id = 0, type = 0;
        int64 position = 0;   // start of the data (after the list type for lists)
        int64 size = 0;       // data size (without the list type for lists)
        std::vector<Chunk> subs;

        bool isList(uint32 listType) const { return id == fcc("LIST") && type == listType; }

        const Chunk* sub(uint32 chunkId) const
        {
            for (auto& c : subs) if (c.id == chunkId) return &c;
            return nullptr;
        }
        const Chunk* subList(uint32 listType) const
        {
            for (auto& c : subs) if (c.isList(listType)) return &c;
            return nullptr;
        }
        std::vector<const Chunk*> subLists(uint32 listType) const
        {
            std::vector<const Chunk*> r;
            for (auto& c : subs) if (c.isList(listType)) r.push_back(&c);
            return r;
        }
    };

    void readChunks(juce::InputStream& in, int64 start, int64 end, std::vector<Chunk>& out, int depth)
    {
        uint8 header[12];
        int64 pos = start;
        while (pos + 8 <= end && depth < 16)
        {
            if (! readAt(in, pos, header, 8))
                break;
            Chunk c;
            c.id = (uint32) header[0] << 24 | (uint32) header[1] << 16 | (uint32) header[2] << 8 | header[3];
            // Some files have a wrong size in the last chunk: limit it to the range
            const int64 size = std::min<int64>(le32(header + 4), end - pos - 8);

            if (c.id == fcc("RIFF") || c.id == fcc("LIST"))
            {
                if (size < 4 || ! readAt(in, pos + 8, header + 8, 4))
                    break;
                c.type = (uint32) header[8] << 24 | (uint32) header[9] << 16 | (uint32) header[10] << 8 | header[11];
                c.position = pos + 12;
                c.size = size - 4;
                readChunks(in, pos + 12, pos + 8 + size, c.subs, depth + 1);
            }
            else
            {
                c.position = pos + 8;
                c.size = size;
            }
            out.push_back(std::move(c));
            pos += 8 + size + (size & 1);   // chunks are aligned to 2 bytes
        }
    }

    bool readTop(juce::InputStream& in, Chunk& top)
    {
        std::vector<Chunk> chunks;
        readChunks(in, 0, in.getTotalLength(), chunks, 0);
        if (chunks.empty() || chunks[0].id != fcc("RIFF"))
            return false;
        top = std::move(chunks[0]);
        return true;
    }

    std::vector<uint8> chunkData(juce::InputStream& in, const Chunk& c, int64 maxBytes = 1 << 20)
    {
        std::vector<uint8> d;
        if (c.size <= 0 || c.size > maxBytes)
            return d;
        d.resize((size_t) c.size);
        if (! readAt(in, c.position, d.data(), c.size))
            d.clear();
        return d;
    }

    juce::String infoName(juce::InputStream& in, const Chunk& list)
    {
        if (auto* info = list.subList(fcc("INFO")))
            if (auto* inam = info->sub(fcc("INAM")))
            {
                auto d = chunkData(in, *inam, 4096);
                if (! d.empty())
                    return asciiField(d.data(), (int) d.size());
            }
        return {};
    }

    /** Interleaved little-endian PCM to float channels. */
    void pcmToBuffer(const uint8* pcm, int64 frames, int channels, int bits, bool isFloat,
                     juce::AudioBuffer<float>& out)
    {
        out.setSize(channels, (int) frames);
        const int bytes = bits / 8;
        for (int64 f = 0; f < frames; ++f)
            for (int ch = 0; ch < channels; ++ch)
            {
                const uint8* p = pcm + (f * channels + ch) * bytes;
                float v = 0.0f;
                if (isFloat && bits == 32)       { uint32 u = le32(p); std::memcpy(&v, &u, 4); }
                else if (bits == 8)              v = ((int) p[0] - 128) / 128.0f;   // WAV 8-bit is unsigned
                else if (bits == 16)             v = s16(p) / 32768.0f;
                else if (bits == 24)             v = s24(p) / 8388608.0f;
                else if (bits == 32)             v = (float) ((int32_t) le32(p) / 2147483648.0);
                out.setSample(ch, (int) f, v);
            }
    }
}

//==============================================================================
// GigaStudio compression (port of GigDecompressor.java)

namespace
{
    constexpr int kBytesPerFrame[]      = { 4096, 2052, 768, 524, 396, 268 };
    constexpr int kBytesPerFrameNoHdr[] = { 4096, 2048, 768, 512, 384, 256 };
    constexpr int kHeaderSize[]         = { 0, 4, 0, 12, 12, 12 };
    constexpr int kBitsPerSample[]      = { 16, 8, 24, 16, 12, 8 };

    struct GigData { const uint8* d; size_t n; };

    bool gigMode(const GigData& g, size_t pos, int& mode)
    {
        if (pos >= g.n) return false;
        mode = g.d[pos];
        return mode <= 5;
    }

    bool gigFrameSize(const GigData& g, size_t pos, int channels, size_t& size)
    {
        size = (size_t) channels;
        for (int i = 0; i < channels; ++i)
        {
            int m; if (! gigMode(g, pos + (size_t) i, m)) return false;
            size += (size_t) kBytesPerFrame[m];
        }
        return true;
    }

    /** Samples in the frame at pos if it is the last one, else -1. */
    bool gigLastFrameSamples(const GigData& g, size_t pos, int channels, int& result)
    {
        int frameSize = 0, headerSize = 0, bits = 0;
        for (int i = 0; i < channels; ++i)
        {
            int m; if (! gigMode(g, pos + (size_t) i, m)) return false;
            frameSize += kBytesPerFrame[m]; headerSize += kHeaderSize[m]; bits += kBitsPerSample[m];
        }
        const int64 remaining = (int64) g.n - (int64) pos - channels;
        if (remaining > frameSize) { result = -1; return true; }
        result = (int) std::max<int64>(0, (remaining - headerSize) * 8 / bits);
        return true;
    }

    bool gigCountFrames(const GigData& g, int channels, int bits, int64& frames)
    {
        const int perFrame = bits == 24 ? 256 : 2048;
        frames = 0;
        size_t pos = 0;
        while (pos + (size_t) channels <= g.n)
        {
            int last; if (! gigLastFrameSamples(g, pos, channels, last)) return false;
            if (last >= 0) { frames += last; return true; }
            frames += perFrame;
            size_t fs; if (! gigFrameSize(g, pos, channels, fs)) return false;
            pos += fs;
        }
        return true;
    }

    bool inRange(const GigData& g, int64 offset, int64 bytes) { return offset >= 0 && offset + bytes <= (int64) g.n; }

    bool gigDecompress16(int mode, const GigData& g, int64 params, int64 src, int srcStep, int numSamples,
                         uint8* result, int64 dstIndex, int dstStep)
    {
        int64 dst = dstIndex * 2;
        if (mode == 0)
        {
            if (! inRange(g, src, (int64) (numSamples - 1) * srcStep + 2)) return false;
            for (int i = 0; i < numSamples; ++i)
            {
                result[dst] = g.d[src]; result[dst + 1] = g.d[src + 1];
                src += srcStep; dst += dstStep * 2;
            }
            return true;
        }
        if (! inRange(g, params, 4) || ! inRange(g, src, (int64) (numSamples - 1) * srcStep + 1)) return false;
        int y = s16(g.d + params);
        int dy = s16(g.d + params + 2);
        for (int i = 0; i < numSamples; ++i)
        {
            dy -= (int8_t) g.d[src];
            y -= dy;
            result[dst] = (uint8) y; result[dst + 1] = (uint8) (y >> 8);
            src += srcStep; dst += dstStep * 2;
        }
        return true;
    }

    void store24(uint8* r, int64 o, int v) { r[o] = (uint8) v; r[o + 1] = (uint8) (v >> 8); r[o + 2] = (uint8) (v >> 16); }

    bool gigDecompress24(int mode, const GigData& g, int64 params, int64 src, int numSamples, int truncated,
                         uint8* result, int64 dstIndex, int dstStep)
    {
        int64 dst = dstIndex * 3;
        if (mode == 2)
        {
            if (! inRange(g, src, (int64) numSamples * 3)) return false;
            for (int i = 0; i < numSamples; ++i)
            {
                store24(result, dst, s24(g.d + src + i * 3) * (1 << truncated));
                dst += dstStep * 3;
            }
            return true;
        }
        if (! inRange(g, params, 12)) return false;
        // 12-bit pairs share 3 bytes; an odd last sample only uses 2 of them
        const int64 needed = mode == 3 ? (int64) numSamples * 2
                           : mode == 4 ? ((numSamples & 1) == 0 ? (int64) numSamples / 2 * 3 : (int64) (numSamples - 1) / 2 * 3 + 2)
                           : (int64) numSamples;
        if (mode < 3 || mode > 5 || ! inRange(g, src, needed)) return false;

        int y = s24(g.d + params);
        int dy = y - s24(g.d + params + 3);
        int ddy = s24(g.d + params + 6);
        int dddy = s24(g.d + params + 9);
        for (int i = 0; i < numSamples; ++i)
        {
            int delta;
            if (mode == 3)
                delta = s16(g.d + src + 2 * i);
            else if (mode == 4)
            {
                const uint8* p = g.d + src + 3 * (i / 2);
                const int v = (i & 1) == 0 ? (p[0] | (p[1] & 0x0F) << 8) : (p[1] >> 4 | p[2] << 4);
                delta = (v << 20) >> 20;
            }
            else
                delta = (int8_t) g.d[src + i];
            dddy -= delta;
            ddy -= dddy;
            dy = -dy - ddy;
            y += dy;
            store24(result, dst, y * (1 << truncated));
            dst += dstStep * 3;
        }
        return true;
    }
}

bool decompressGig(const uint8* data, size_t size, int channels, int bits, int truncated,
                   std::vector<uint8>& pcm)
{
    if ((channels != 1 && channels != 2) || (bits != 16 && bits != 24))
        return false;
    const GigData g { data, size };
    int64 numFrames;
    if (! gigCountFrames(g, channels, bits, numFrames) || numFrames * channels * (bits / 8) > kMaxSampleBytes)
        return false;

    const int perFrame = bits == 24 ? 256 : 2048;
    pcm.assign((size_t) (numFrames * channels * (bits / 8)), 0);
    uint8* result = pcm.data();

    size_t pos = 0;
    int64 frameOffset = 0;
    while (frameOffset < numFrames && pos + (size_t) channels <= size)
    {
        int last; if (! gigLastFrameSamples(g, pos, channels, last)) return false;
        const int numSamples = (int) std::min<int64>(last >= 0 ? last : perFrame, numFrames - frameOffset);

        const int modeLeft = data[pos];
        const int modeRight = channels == 2 ? data[pos + 1] : 0;
        const int64 paramsLeft = (int64) pos + channels;
        const int64 paramsRight = paramsLeft + kHeaderSize[modeLeft];
        const int64 audioStart = paramsRight + (channels == 2 ? kHeaderSize[modeRight] : 0);

        bool ok;
        if (bits == 24)
        {
            ok = gigDecompress24(modeLeft, g, paramsLeft, audioStart, numSamples, truncated, result, frameOffset * channels, channels);
            if (ok && channels == 2)
            {
                // Not interleaved: the right channel follows the left one
                int64 rightOffset = kBytesPerFrameNoHdr[modeLeft];
                if (last >= 0)
                {
                    const int samples = modeLeft == 4 && (numSamples & 1) != 0 ? numSamples + 1 : numSamples;
                    rightOffset = (int64) samples * kBitsPerSample[modeLeft] >> 3;
                }
                ok = gigDecompress24(modeRight, g, paramsRight, audioStart + rightOffset, numSamples, truncated, result, frameOffset * channels + 1, channels);
            }
        }
        else if (channels == 2)
        {
            if (modeLeft > 1 || modeRight > 1) return false;
            const int step = 2 - modeLeft + 2 - modeRight;   // interleaved
            ok = gigDecompress16(modeLeft, g, paramsLeft, audioStart, step, numSamples, result, frameOffset * channels, channels)
              && gigDecompress16(modeRight, g, paramsRight, audioStart + 2 - modeLeft, step, numSamples, result, frameOffset * channels + 1, channels);
        }
        else
        {
            if (modeLeft > 1) return false;
            ok = gigDecompress16(modeLeft, g, paramsLeft, audioStart, 2 - modeLeft, numSamples, result, frameOffset, 1);
        }
        if (! ok)
            return false;

        frameOffset += numSamples;
        size_t fs; if (! gigFrameSize(g, pos, channels, fs)) return false;
        pos += fs;
    }
    return true;
}

//==============================================================================
// DLS and GigaStudio (port of GigFile.java / GigSample.java)

namespace
{
    void applyLoopChunks(juce::InputStream& in, const Chunk& wave, ExtractedSample& s)
    {
        // GigaStudio keeps the loop in a WAV-style smpl chunk ...
        if (auto* smpl = wave.sub(fcc("smpl")))
        {
            auto d = chunkData(in, *smpl);
            if (d.size() >= 36)
            {
                s.rootNote = (int) le32(d.data() + 12);
                s.fineTuneCents = juce::roundToInt(le32(d.data() + 16) / 4294967296.0 * 100.0);
                if (le32(d.data() + 28) > 0 && d.size() >= 52)
                {
                    const int type = (int) le32(d.data() + 40);
                    s.loopType = type == 1 ? 1 : type == 2 ? 2 : 0;
                    s.loopStart = (int) le32(d.data() + 44);
                    s.loopEnd = (int) le32(d.data() + 48);
                }
                return;
            }
        }
        // ... DLS in its wave-sample chunk
        if (auto* wsmp = wave.sub(fcc("wsmp")))
        {
            auto d = chunkData(in, *wsmp);
            if (d.size() >= 20)
            {
                const uint32 cbSize = le32(d.data());
                s.rootNote = le16(d.data() + 4);
                // sFineTune (cents) is applied on playback, so the recording is
                // that much the other way
                s.fineTuneCents = juce::jlimit(-99, 99, -s16(d.data() + 6));
                if (le32(d.data() + 16) > 0 && d.size() >= cbSize + 16)
                {
                    const uint8* loop = d.data() + cbSize;
                    const uint32 start = le32(loop + 8), length = le32(loop + 12);
                    if (length > 0)
                    {
                        s.loopStart = (int) start;
                        s.loopEnd = (int) (start + length - 1);
                    }
                }
            }
        }
    }

    bool readWave(juce::InputStream& in, const Chunk& wave, ExtractedSample& s, juce::String& error)
    {
        auto* fmt = wave.sub(fcc("fmt "));
        auto* data = wave.sub(fcc("data"));
        if (fmt == nullptr || data == nullptr)
        {
            error = "sample without format or data";
            return false;
        }
        auto f = chunkData(in, *fmt);
        if (f.size() < 16)
        {
            error = "broken format chunk";
            return false;
        }
        const int formatTag = le16(f.data());
        const int channels = le16(f.data() + 2);
        const int rate = (int) le32(f.data() + 4);
        const int bits = le16(f.data() + 14);

        s.name = infoName(in, wave);
        s.sampleRate = rate > 0 ? rate : 44100;
        s.bitsPerSample = bits;
        applyLoopChunks(in, wave, s);

        if (channels < 1 || channels > 8 || data->size > kMaxSampleBytes)
        {
            error = "unsupported sample (" + juce::String(channels) + " channels)";
            return false;
        }
        std::vector<uint8> raw((size_t) data->size);
        if (! raw.empty() && ! readAt(in, data->position, raw.data(), data->size))
        {
            error = "could not read the audio";
            return false;
        }

        // Compressed GigaStudio sample: the ewav chunk holds its parameters
        if (auto* ewav = wave.sub(fcc("ewav")))
        {
            int truncated = 0;
            if (bits == 24)
            {
                auto e = chunkData(in, *ewav);
                const size_t off = channels == 2 ? 84 : 64;
                if (e.size() >= off + 4 && le32(e.data()) > 2)
                    truncated = (int) (int32_t) le32(e.data() + off);
            }
            std::vector<uint8> pcm;
            if (formatTag != 1 || ! decompressGig(raw.data(), raw.size(), channels, bits, juce::jlimit(0, 8, truncated), pcm))
            {
                error = "unsupported compressed sample";
                return false;
            }
            raw.swap(pcm);
        }

        const bool isFloat = formatTag == 3;
        if (! (formatTag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32))
            && ! (isFloat && bits == 32))
        {
            error = "unsupported sample format " + juce::String(formatTag) + "/" + juce::String(bits) + " bit";
            return false;
        }
        const int64 frames = (int64) raw.size() / (channels * bits / 8);
        pcmToBuffer(raw.data(), frames, channels, bits, isFloat, s.audio);
        if (s.loopEnd >= frames || s.loopStart >= s.loopEnd)
            s.loopStart = s.loopEnd = -1;
        return true;
    }

    const Chunk* wavePool(const Chunk& top)
    {
        if (auto* p = top.subList(fcc("wvpl"))) return p;
        return top.subList(fcc("dwpl"));   // seen on some files instead of 'wvpl'
    }
}

juce::Result readDlsOrGig(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::FileInputStream in(file);
    Chunk top;
    if (! in.openedOk() || ! readTop(in, top) || top.type != fcc("DLS "))
        return juce::Result::fail("This is not a GigaStudio or DLS file.");

    // GigaStudio 3 can keep samples in extension files (.gx01, ...) next to it
    juce::Array<juce::File> files { file };
    juce::StringArray missing;
    if (auto* xfil = top.sub(fcc("xfil")))
    {
        auto d = chunkData(in, *xfil);
        if (d.size() >= 4)
        {
            const uint32 count = le32(d.data());
            for (uint32 i = 0; i < count && 4 + (i + 1) * 144 <= d.size(); ++i)
            {
                const auto name = asciiField(d.data() + 4 + i * 144, 128);
                const auto ext = file.getSiblingFile(name);
                if (ext.existsAsFile()) files.add(ext); else missing.add(name);
            }
        }
    }

    // The instruments' regions: key/velocity ranges and the sample (through the
    // pool table) they play. GigaStudio's dimensions are not read: a region
    // maps the sample of its 'wlnk' chunk where it has one.
    std::map<int64, std::vector<ZoneMapping>> zonesByWaveOffset;
    if (auto* lins = top.subList(fcc("lins")))
    {
        std::vector<int64> poolOffsets;
        if (auto* ptbl = top.sub(fcc("ptbl")))
        {
            auto d = chunkData(in, *ptbl, 16 << 20);
            if (d.size() >= 8)
            {
                const uint32 header = le32(d.data()), cues = le32(d.data() + 4);
                const bool is64 = d.size() - header == (size_t) cues * 8;
                for (uint32 c = 0; c < cues; ++c)
                {
                    const size_t off = header + c * (is64 ? 8 : 4);
                    if (off + (is64 ? 8 : 4) > d.size())
                        break;
                    // 64-bit entries: file index (upper) and offset; only the main file is mapped
                    poolOffsets.push_back(is64 ? (le32(d.data() + off) == 0 ? (int64) le32(d.data() + off + 4) : -1)
                                               : (int64) le32(d.data() + off));
                }
            }
        }
        for (auto* ins : lins->subLists(fcc("ins ")))
        {
            const auto instName = infoName(in, *ins);
            auto* lrgn = ins->subList(fcc("lrgn"));
            if (lrgn == nullptr)
                continue;
            for (auto& rgn : lrgn->subs)
            {
                if (! rgn.isList(fcc("rgn ")) && ! rgn.isList(fcc("rgn2")))
                    continue;
                auto* rgnh = rgn.sub(fcc("rgnh"));
                auto* wlnk = rgn.sub(fcc("wlnk"));
                if (rgnh == nullptr || wlnk == nullptr)
                    continue;
                auto h = chunkData(in, *rgnh), w = chunkData(in, *wlnk);
                if (h.size() < 8 || w.size() < 12)
                    continue;
                const uint32 cue = le32(w.data() + 8);
                if (cue >= poolOffsets.size() || poolOffsets[cue] < 0)
                    continue;
                ZoneMapping z;
                z.keyLow = juce::jlimit(0, 127, (int) le16(h.data()));
                z.keyHigh = juce::jlimit(z.keyLow, 127, (int) le16(h.data() + 2));
                z.velLow = juce::jlimit(1, 127, (int) le16(h.data() + 4));
                z.velHigh = juce::jlimit(z.velLow, 127, (int) le16(h.data() + 6));
                if (auto* wsmp = rgn.sub(fcc("wsmp")))
                {
                    auto ws = chunkData(in, *wsmp);
                    if (ws.size() >= 12)
                    {
                        z.root = juce::jlimit(0, 127, (int) le16(ws.data() + 4));
                        z.tuneCents = s16(ws.data() + 6);   // cents
                        // Gain: 200 * log10(v) * 65536, i.e. dB * 655360
                        z.volumeDb = (int32_t) le32(ws.data() + 8) / 655360.0;
                    }
                }
                z.group = instName;
                zonesByWaveOffset[poolOffsets[cue]].push_back(z);
            }
        }
    }

    int extracted = 0, failed = 0;
    juce::String lastError;
    for (int fileIndex = 0; fileIndex < files.size(); ++fileIndex)
    {
        std::unique_ptr<juce::FileInputStream> extStream;
        juce::InputStream* stream = &in;
        Chunk extTop;
        const Chunk* pool = nullptr;
        if (fileIndex == 0)
            pool = wavePool(top);
        else
        {
            extStream = std::make_unique<juce::FileInputStream>(files[fileIndex]);
            if (! extStream->openedOk() || ! readTop(*extStream, extTop)) { missing.add(files[fileIndex].getFileName()); continue; }
            stream = extStream.get();
            pool = wavePool(extTop);
        }
        if (pool == nullptr)
            continue;

        const auto waves = pool->subLists(fcc("wave"));
        for (size_t i = 0; i < waves.size(); ++i)
        {
            ExtractedSample s;
            juce::String error;
            if (readWave(*stream, *waves[i], s, error))
            {
                if (fileIndex == 0)
                {
                    // The position of a list is behind its type; the pool offset is its start
                    const int64 offset = waves[i]->position - 12 - pool->position;
                    auto z = zonesByWaveOffset.find(offset);
                    if (z != zonesByWaveOffset.end())
                    {
                        s.zones = z->second;
                        // The region's wsmp overrides the sample's: keep it relative
                        for (auto& m : s.zones)
                            m.tuneCents += s.fineTuneCents;
                    }
                }
                if (s.name.isEmpty())
                    s.name = "Sample " + juce::String(extracted + 1);
                ++extracted;
                if (! sink(s))
                    return juce::Result::ok();
            }
            else
            {
                ++failed;
                lastError = error;
            }
            if (progress)
                progress((fileIndex + (double) (i + 1) / (double) waves.size()) / files.size());
        }
    }

    if (extracted == 0)
        return juce::Result::fail(missing.isEmpty()
            ? "No samples could be read" + (lastError.isNotEmpty() ? " (" + lastError + ")." : juce::String("."))
            : "The samples are in extension files which are missing: " + missing.joinIntoString(", "));
    return juce::Result::ok();
}

//==============================================================================
// SoundFont 2 (after file/sf2: the sample headers and sample data)

juce::Result readSf2(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::FileInputStream in(file);
    Chunk top;
    if (! in.openedOk() || ! readTop(in, top) || top.type != fcc("sfbk"))
        return juce::Result::fail("This is not a SoundFont 2 file.");

    auto* sdta = top.subList(fcc("sdta"));
    auto* pdta = top.subList(fcc("pdta"));
    const Chunk* smpl = sdta != nullptr ? sdta->sub(fcc("smpl")) : nullptr;
    const Chunk* sm24 = sdta != nullptr ? sdta->sub(fcc("sm24")) : nullptr;
    const Chunk* shdr = pdta != nullptr ? pdta->sub(fcc("shdr")) : nullptr;
    if (smpl == nullptr || shdr == nullptr)
        return juce::Result::fail("The SoundFont has no samples.");

    auto headers = chunkData(in, *shdr, 64 << 20);
    constexpr size_t kHeader = 46;
    const int count = (int) (headers.size() / kHeader) - 1;   // the last one is the terminal 'EOS'
    if (count <= 0)
        return juce::Result::fail("The SoundFont has no samples.");

    struct Header { juce::String name; uint32 start, end, loopStart, loopEnd, rate; int pitch, correction, link, type; };
    std::vector<Header> h((size_t) count);
    for (int i = 0; i < count; ++i)
    {
        const uint8* p = headers.data() + (size_t) i * kHeader;
        h[(size_t) i] = { asciiField(p, 20), le32(p + 20), le32(p + 24), le32(p + 28), le32(p + 32), le32(p + 36),
                          p[40], (int8_t) p[41], le16(p + 42), le16(p + 44) };
    }

    const int64 totalSamples = smpl->size / 2;
    const bool use24 = sm24 != nullptr && sm24->size >= totalSamples;

    auto readChannel = [&](const Header& hd, float* dest) -> bool
    {
        const int64 n = (int64) hd.end - hd.start;
        std::vector<uint8> words((size_t) n * 2), low;
        if (! readAt(in, smpl->position + (int64) hd.start * 2, words.data(), n * 2))
            return false;
        if (use24)
        {
            low.resize((size_t) n);
            if (! readAt(in, sm24->position + hd.start, low.data(), n))
                low.clear();
        }
        for (int64 i = 0; i < n; ++i)
        {
            const int v16 = s16(words.data() + i * 2);
            dest[i] = low.empty() ? v16 / 32768.0f : (v16 * 256 + low[(size_t) i]) / 8388608.0f;
        }
        return true;
    };

    // The instrument zones: which keys and velocities play which sample
    std::vector<std::vector<ZoneMapping>> zonesBySample((size_t) count);
    {
        auto chunkBytes = [&](const char* id) -> std::vector<uint8>
        {
            char tagName[5] = {};
            std::memcpy(tagName, id, 4);
            for (auto& c : pdta->subs)
                if (c.id == ((uint32) (uint8) tagName[0] << 24 | (uint32) (uint8) tagName[1] << 16
                             | (uint32) (uint8) tagName[2] << 8 | (uint32) (uint8) tagName[3]))
                    return chunkData(in, c, 64 << 20);
            return {};
        };
        const auto inst = chunkBytes("inst"), ibag = chunkBytes("ibag"), igen = chunkBytes("igen");
        const int numInst = (int) (inst.size() / 22), numBags = (int) (ibag.size() / 4), numGens = (int) (igen.size() / 4);
        for (int k = 0; k + 1 < numInst; ++k)   // the last instrument is the terminal 'EOI'
        {
            const auto instName = asciiField(inst.data() + k * 22, 20);
            const int bagStart = le16(inst.data() + k * 22 + 20), bagEnd = le16(inst.data() + (k + 1) * 22 + 20);
            std::map<int, std::pair<int, int>> global;   // oper -> (amount, raw lo/hi)
            for (int b = bagStart; b < bagEnd && b + 1 < numBags; ++b)
            {
                const int genStart = le16(ibag.data() + b * 4), genEnd = le16(ibag.data() + (b + 1) * 4);
                std::map<int, std::pair<int, int>> gens = global;
                bool hasSample = false;
                for (int g = genStart; g < genEnd && g < numGens; ++g)
                {
                    const uint8* p = igen.data() + g * 4;
                    const int oper = le16(p);
                    gens[oper] = { s16(p + 2), p[2] | p[3] << 8 };
                    hasSample = hasSample || oper == 53;
                }
                if (! hasSample)
                {
                    if (b == bagStart)
                        global = gens;   // the global zone of the instrument
                    continue;
                }
                const int sampleId = gens[53].first;
                if (sampleId < 0 || sampleId >= count)
                    continue;
                ZoneMapping z;
                auto rangeOf = [&](int oper, int& lo, int& hi, int minimum)
                {
                    if (gens.count(oper) != 0)
                    {
                        lo = juce::jlimit(minimum, 127, gens[oper].second & 0xFF);
                        hi = juce::jlimit(lo, 127, gens[oper].second >> 8);
                    }
                };
                rangeOf(43, z.keyLow, z.keyHigh, 0);
                rangeOf(44, z.velLow, z.velHigh, 1);
                if (gens.count(58) != 0 && gens[58].first >= 0 && gens[58].first <= 127)
                    z.root = gens[58].first;
                z.tuneCents = (gens.count(51) != 0 ? gens[51].first * 100 : 0) + (gens.count(52) != 0 ? gens[52].first : 0);
                if (gens.count(48) != 0)
                    z.volumeDb = -juce::jmax(0, gens[48].first) / 10.0;   // centibels of attenuation
                if (gens.count(17) != 0)
                    z.pan = juce::jlimit(-1.0, 1.0, gens[17].first / 500.0);
                z.group = instName;
                zonesBySample[(size_t) sampleId].push_back(z);
            }
        }
    }

    std::set<int> used;
    int extracted = 0;
    for (int i = 0; i < count; ++i)
    {
        if (progress)
            progress((double) (i + 1) / count);
        const auto& hd = h[(size_t) i];
        if (used.count(i) != 0 || (hd.type & 0x8000) != 0        // ROM sample
            || hd.end <= hd.start || (int64) hd.end > totalSamples || hd.end - hd.start > (uint32) (kMaxSampleBytes / 4))
            continue;

        // A left sample linked to a right one of the same length becomes one stereo sample
        int partner = -1;
        if ((hd.type & 0x7FFF) == 4 && hd.link < count)
        {
            const auto& r = h[(size_t) hd.link];
            if ((r.type & 0x7FFF) == 2 && r.end - r.start == hd.end - hd.start && r.rate == hd.rate && used.count(hd.link) == 0)
                partner = hd.link;
        }
        if ((hd.type & 0x7FFF) == 2 && hd.link < count)
        {
            // A right sample whose left partner comes later: let the left one take it
            const auto& l = h[(size_t) hd.link];
            if ((l.type & 0x7FFF) == 4 && l.link == i && hd.link > i && l.end - l.start == hd.end - hd.start)
                continue;
        }

        ExtractedSample s;
        s.name = hd.name.isNotEmpty() ? hd.name : "Sample " + juce::String(i + 1);
        s.sampleRate = hd.rate > 0 ? hd.rate : 44100;
        s.bitsPerSample = use24 ? 24 : 16;
        s.rootNote = hd.pitch <= 127 ? hd.pitch : 60;
        // The correction is applied on playback: the recording is off the other way
        s.fineTuneCents = juce::jlimit(-99, 99, -hd.correction);
        const int n = (int) (hd.end - hd.start);
        s.audio.setSize(partner >= 0 ? 2 : 1, n);
        if (! readChannel(hd, s.audio.getWritePointer(0))
            || (partner >= 0 && ! readChannel(h[(size_t) partner], s.audio.getWritePointer(1))))
            continue;
        if (hd.loopStart > hd.start && hd.loopEnd > hd.loopStart && hd.loopEnd <= hd.end)
        {
            s.loopStart = (int) (hd.loopStart - hd.start);
            s.loopEnd = (int) (hd.loopEnd - hd.start) - 1;   // SF2's end is the first sample after it
        }
        s.zones = zonesBySample[(size_t) i];
        if (s.zones.empty() && partner >= 0)
            s.zones = zonesBySample[(size_t) partner];
        if (partner >= 0)
            for (auto& z : s.zones)
                z.pan = 0.0;   // the left/right pair plays as one stereo sample
        used.insert(i);
        if (partner >= 0)
            used.insert(partner);
        ++extracted;
        if (! sink(s))
            return juce::Result::ok();
    }
    return extracted > 0 ? juce::Result::ok() : juce::Result::fail("No samples could be read from the SoundFont.");
}

//==============================================================================
// Akai S1000/S3000 hard disk and CD images (port of format/akai/diskformat
// and AkaiS1000Volume/Sample/SampleLoop)

namespace
{
    constexpr int kAkaiBlock = 0x2000;

    struct AkaiImage
    {
        explicit AkaiImage(const juce::File& f) : in(f), size(in.getTotalLength()) {}

        juce::FileInputStream in;
        int64 size;

        bool bytes(int64 pos, uint8* dest, int n)
        {
            std::fill(dest, dest + n, (uint8) 0);   // past the end reads as zeros
            if (pos >= size || pos < 0) return true;
            in.setPosition(pos);
            in.read(dest, (int) std::min<int64>(n, size - pos));
            return true;
        }
        int i8(int64 pos)  { uint8 b; bytes(pos, &b, 1); return (int8_t) b; }
        int u8(int64 pos)  { uint8 b; bytes(pos, &b, 1); return b; }
        int i16(int64 pos) { uint8 b[2]; bytes(pos, b, 2); return s16(b); }
        int u16(int64 pos) { uint8 b[2]; bytes(pos, b, 2); return le16(b); }
        int i32(int64 pos) { uint8 b[4]; bytes(pos, b, 4); return (int32_t) le32(b); }

        juce::String text(int64 pos, int len = 12)
        {
            uint8 b[32]; bytes(pos, b, len);
            juce::String s;
            for (int i = 0; i < len; ++i)
            {
                const int c = b[i];
                if (c <= 9) s += (char) ('0' + c);
                else if (c == 10) s += ' ';
                else if (c <= 36) s += (char) ('A' + c - 11);
                else if (c == 37) s += '#';
                else if (c == 38) s += '+';
                else if (c == 39) s += '-';
                else if (c == 40) s += '.';
                else s += ' ';
            }
            return s.trim();
        }
    };

    struct AkaiEntry { juce::String name; int type = 0; int start = 0; };

    AkaiEntry akaiRootEntry(AkaiImage& img, int64 partition, int index)
    {
        const int64 p = partition + 0xCA + index * 16;
        return { img.text(p), img.i16(p + 12), img.u16(p + 14) };
    }

    AkaiEntry akaiFileEntry(AkaiImage& img, int64 partition, int block, int index)
    {
        int64 p;
        if (index < 341)
            p = partition + (int64) block * kAkaiBlock + index * 24;
        else
            p = partition + (int64) img.u16(partition + 0x70A + block * 2) * kAkaiBlock + (index - 341) * 24;
        return { img.text(p), img.u8(p + 16), img.u16(p + 20) };
    }

    bool readAkaiSample(AkaiImage& img, int64 pos, bool isS3000, ExtractedSample& s)
    {
        if (img.u8(pos) != 3)   // sample header id
            return false;
        const int rateIndex = img.u8(pos + 1);
        s.rootNote = img.u8(pos + 2);
        s.name = img.text(pos + 3);
        const int activeLoops = img.u8(pos + 16);
        const int firstLoop = img.u8(pos + 17);
        const int loopMode = img.u8(pos + 19);
        const int cents = img.i8(pos + 20);
        const int semis = img.i8(pos + 21);
        const int numSamples = img.i32(pos + 26);
        // 8 loops of 12 bytes from 38: end marker (4), fine length (2), coarse length (4), time (2)
        int rate = img.u16(pos + 38 + 8 * 12 + 4);
        if (rate == 0)
            rate = rateIndex == 0 ? 22050 : 44100;

        if (numSamples <= 0 || (int64) numSamples * 2 > kMaxSampleBytes)
            return false;
        s.sampleRate = rate;
        s.bitsPerSample = 16;
        // The tuning is applied on playback: the recording is off the other way
        s.rootNote = juce::jlimit(0, 127, s.rootNote - semis);
        s.fineTuneCents = juce::jlimit(-99, 99, -cents);

        if (activeLoops > 0 && firstLoop < 8 && loopMode < 2)   // 0 in release, 1 until release
        {
            const int64 loop = pos + 38 + firstLoop * 12;
            const int marker = img.i32(loop);
            const int coarse = img.i32(loop + 6);
            if (coarse > 0 && marker - coarse >= 0 && marker < numSamples)
            {
                s.loopStart = marker - coarse;
                s.loopEnd = marker;
            }
        }

        std::vector<uint8> data((size_t) numSamples * 2);
        img.bytes(pos + (isS3000 ? 192 : 150), data.data(), (int) data.size());
        s.audio.setSize(1, numSamples);
        auto* out = s.audio.getWritePointer(0);
        for (int i = 0; i < numSamples; ++i)
            out[i] = s16(data.data() + i * 2) / 32768.0f;
        return true;
    }
}

juce::Result readAkaiS1000(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    AkaiImage img(file);
    if (! img.in.openedOk() || img.size < 0x8010)
        return juce::Result::fail("This disk image is not from an Akai S1000/S3000 or an E-mu sampler.");

    uint8 head[8];
    img.bytes(0, head, 8);
    uint8 iso[5];
    img.bytes(0x8001, iso, 5);
    if (head[0] != 0 || std::memcmp(iso, "CD001", 5) == 0)
        return juce::Result::fail("This disk image is not from an Akai S1000/S3000 or an E-mu sampler "
                                  "(Akai floppy images and other samplers' images cannot be opened).");

    // Partitions follow each other; each starts with its size in blocks
    std::vector<int64> partitions;
    int64 offset = 0;
    int size = 0;
    while (size != (int16_t) 0x8000 && size != 0x0fff && size != (int16_t) 0xffff && size < 30720 && partitions.size() < 9)
    {
        partitions.push_back(offset);
        size = img.i16(offset);
        if (size <= 0)
            break;
        offset += (int64) kAkaiBlock * (size & 0xFFFF);
    }

    int extracted = 0;
    for (size_t pi = 0; pi < partitions.size(); ++pi)
    {
        const int64 partition = partitions[pi];
        const juce::String partName = juce::String::charToString((juce::juce_wchar) ('A' + (int) pi));
        for (int v = 0; v < 100; ++v)
        {
            if (progress)
                progress((pi + (v + 1) / 100.0) / partitions.size());
            const auto volume = akaiRootEntry(img, partition, v);
            const bool isS3000 = volume.type == 3 || volume.type == 7;
            if (volume.type != 1 && ! isS3000)
                continue;

            const int maxFiles = isS3000 ? 509 : 125;
            for (int f = 0; f < maxFiles; ++f)
            {
                const auto entry = akaiFileEntry(img, partition, volume.start, f);
                int type = entry.type;
                if (type >= 128 && isS3000)
                    type -= 128;
                if (type != 's')
                    continue;
                ExtractedSample s;
                if (! readAkaiSample(img, partition + (int64) entry.start * kAkaiBlock, isS3000, s))
                    continue;
                if (s.name.isEmpty())
                    s.name = entry.name;
                s.name = partName + " " + volume.name + " " + s.name;
                ++extracted;
                if (! sink(s))
                    return juce::Result::ok();
            }
        }
    }
    return extracted > 0 ? juce::Result::ok()
                         : juce::Result::fail("No Akai S1000/S3000 samples were found in this image.");
}


namespace
{
    juce::AudioFormatManager& sampleFormats()
    {
        static juce::AudioFormatManager formats;
        static const bool registered = []
        {
            formats.registerBasicFormats();
            registerLegacyFormats(formats);
            return true;
        }();
        juce::ignoreUnused(registered);
        return formats;
    }

    /** Reads an audio file (or stream) into an ExtractedSample, with the
        root note and loop the file itself carries. */
    bool loadSample(std::unique_ptr<juce::AudioFormatReader> reader, ExtractedSample& s)
    {
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->lengthInSamples > kMaxSampleBytes / 4
            || reader->numChannels < 1)
            return false;
        s.sampleRate = reader->sampleRate;
        s.bitsPerSample = (int) reader->bitsPerSample == 24 || reader->usesFloatingPointData ? 24 : 16;
        s.audio.setSize((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read(&s.audio, 0, (int) reader->lengthInSamples, 0, true, true);
        const auto& meta = reader->metadataValues;
        if (meta.containsKey("MidiUnityNote"))
            s.rootNote = meta["MidiUnityNote"].getIntValue();
        if (meta["NumSampleLoops"].getIntValue() > 0)
        {
            s.loopStart = meta["Loop0Start"].getIntValue();
            s.loopEnd = meta["Loop0End"].getIntValue();
        }
        return true;
    }

    bool loadSampleFile(const juce::File& f, ExtractedSample& s)
    {
        return loadSample(std::unique_ptr<juce::AudioFormatReader>(sampleFormats().createReaderFor(f)), s);
    }

    void validateLoop(ExtractedSample& s)
    {
        if (s.loopStart < 0 || s.loopEnd <= s.loopStart || s.loopEnd >= s.audio.getNumSamples())
            s.loopStart = s.loopEnd = -1;
    }
}

int rootNoteFromMetadata(const juce::StringPairArray& metadata)
{
    // smpl / inst (WAV) or INST (AIFF); 0 = left unset
    const int unity = metadata["MidiUnityNote"].getIntValue();
    if (unity > 0 && unity <= 127)
        return unity;
    // ACID (WAV) and Apple Loops (AIFF), when they say it is set
    const std::pair<const char*, const char*> loops[] = {
        { juce::WavAudioFormat::acidRootSet, juce::WavAudioFormat::acidRootNote },
        { juce::AiffAudioFormat::appleRootSet, juce::AiffAudioFormat::appleRootNote }
    };
    for (const auto& [set, note] : loops)
    {
        const int root = metadata[note].getIntValue();
        if (metadata[set].getIntValue() != 0 && root > 0 && root <= 127)
            return root;
    }
    return -1;
}

bool loadAudioFile(const juce::File& file, ExtractedSample& sample)
{
    if (file.hasFileExtension("ncw"))
    {
        juce::MemoryBlock data;
        return file.loadFileAsData(data) && readNcw(data.getData(), data.getSize(), sample);
    }
    std::unique_ptr<juce::AudioFormatReader> reader(sampleFormats().createReaderFor(file));
    if (reader == nullptr)
        return false;
    // The smpl pitch fraction, in cents above the root note
    const auto fraction = reader->metadataValues["MidiPitchFraction"];
    const int root = rootNoteFromMetadata(reader->metadataValues);
    if (! loadSample(std::move(reader), sample))
        return false;
    sample.rootNote = root;
    sample.fineTuneCents = juce::roundToInt((double) (juce::uint32) fraction.getLargeIntValue() / 4294967296.0 * 100.0);
    return true;
}

bool loadAudioData(juce::MemoryBlock data, ExtractedSample& sample)
{
    if (data.isEmpty())
        return false;
    if (isNcw(data.getData(), data.getSize()))
        return readNcw(data.getData(), data.getSize(), sample);
    std::unique_ptr<juce::AudioFormatReader> reader(sampleFormats().createReaderFor(
        std::make_unique<juce::MemoryInputStream>(std::move(data))));
    if (reader == nullptr)
        return false;
    const auto fraction = reader->metadataValues["MidiPitchFraction"];
    const int root = rootNoteFromMetadata(reader->metadataValues);
    if (! loadSample(std::move(reader), sample))
        return false;
    sample.rootNote = root;
    sample.fineTuneCents = juce::roundToInt((double) (juce::uint32) fraction.getLargeIntValue() / 4294967296.0 * 100.0);
    return true;
}

//==============================================================================
// SFZ

int parseSfzNote(const juce::String& textIn)
{
    const auto text = textIn.trim().toLowerCase();
    if (text.isEmpty())
        return -1;
    if (text.containsOnly("0123456789-"))
    {
        const int n = text.getIntValue();
        return n >= 0 && n <= 127 ? n : -1;
    }
    static const int semis[] = { 9, 11, 0, 2, 4, 5, 7 };   // a b c d e f g
    const auto letter = text[0];
    if (letter < 'a' || letter > 'g')
        return -1;
    int note = semis[letter - 'a'];
    int i = 1;
    if (text[i] == '#') { ++note; ++i; }
    else if (text[i] == 'b') { --note; ++i; }
    const auto octave = text.substring(i);
    if (octave.isEmpty() || ! octave.containsOnly("0123456789-"))
        return -1;
    note += (octave.getIntValue() + 1) * 12;   // c4 = 60, c-1 = 0
    return note >= 0 && note <= 127 ? note : -1;
}

namespace
{
    using Opcodes = std::map<juce::String, juce::String>;

    juce::String sfzPreprocess(const juce::File& file, std::map<juce::String, juce::String>& defines, int depth)
    {
        if (depth > 8)
            return {};
        auto text = file.loadFileAsString();
        juce::String out;
        for (auto line : juce::StringArray::fromLines(text))
        {
            // Comments: // to the end of the line
            const int comment = line.indexOf("//");
            if (comment >= 0)
                line = line.substring(0, comment);
            const auto trimmed = line.trim();
            if (trimmed.startsWith("#define"))
            {
                auto rest = trimmed.substring(7).trim();
                const auto name = rest.upToFirstOccurrenceOf(" ", false, false).trim();
                defines[name] = rest.fromFirstOccurrenceOf(" ", false, false).trim();
                continue;
            }
            if (trimmed.startsWith("#include"))
            {
                const auto path = trimmed.fromFirstOccurrenceOf("\"", false, false).upToLastOccurrenceOf("\"", false, false);
                out << sfzPreprocess(file.getParentDirectory().getChildFile(path.replaceCharacter('\\', '/')),
                                     defines, depth + 1) << "\n";
                continue;
            }
            for (const auto& d : defines)
                line = line.replace(d.first, d.second);
            out << line << "\n";
        }
        // Block comments
        int start;
        while ((start = out.indexOf("/*")) >= 0)
        {
            const int end = out.indexOf(start + 2, "*/");
            out = out.substring(0, start) + (end >= 0 ? out.substring(end + 2) : juce::String());
        }
        return out;
    }

    bool isOpcodeStart(const juce::String& t, int i, int& nameEnd)
    {
        int j = i;
        while (j < t.length() && (juce::CharacterFunctions::isLetterOrDigit(t[j]) || t[j] == '_' || t[j] == '$'))
            ++j;
        if (j > i && j < t.length() && t[j] == '=')
        {
            nameEnd = j;
            return true;
        }
        return false;
    }
}

juce::Result readSfz(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    std::map<juce::String, juce::String> defines;
    const auto text = sfzPreprocess(file, defines, 0);
    if (text.trim().isEmpty())
        return juce::Result::fail("The SFZ file is empty.");

    // Headers and opcodes, with <control>/<global>/<master>/<group> values
    // inherited by the regions below them
    Opcodes control, global, master, group, current;
    juce::String header;
    std::vector<Opcodes> regions;

    auto flush = [&]()
    {
        if (header == "control") control = current;
        else if (header == "global") global = current;
        else if (header == "master") master = current;
        else if (header == "group") group = current;
        else if (header == "region")
        {
            Opcodes r = global;
            for (auto& kv : master) r[kv.first] = kv.second;
            for (auto& kv : group) r[kv.first] = kv.second;
            for (auto& kv : current) r[kv.first] = kv.second;
            regions.push_back(std::move(r));
        }
        current.clear();
    };

    int i = 0;
    const int n = text.length();
    while (i < n)
    {
        const auto c = text[i];
        if (juce::CharacterFunctions::isWhitespace(c)) { ++i; continue; }
        if (c == '<')
        {
            const int close = text.indexOf(i, ">");
            if (close < 0) break;
            flush();
            header = text.substring(i + 1, close).trim().toLowerCase();
            if (header == "master") { group.clear(); }
            if (header == "global") { master.clear(); group.clear(); }
            i = close + 1;
            continue;
        }
        int nameEnd;
        if (! isOpcodeStart(text, i, nameEnd)) { ++i; continue; }
        const auto name = text.substring(i, nameEnd).toLowerCase();
        int v = nameEnd + 1;
        // The value runs to the end of the line, the next header or the next
        // opcode (sample names may contain spaces)
        int end = v;
        while (end < n && text[end] != '\n' && text[end] != '\r' && text[end] != '<')
        {
            if (juce::CharacterFunctions::isWhitespace(text[end]))
            {
                int k = end;
                while (k < n && (text[k] == ' ' || text[k] == '\t')) ++k;
                int ne;
                if (k < n && isOpcodeStart(text, k, ne))
                    break;
            }
            ++end;
        }
        current[name] = text.substring(v, end).trim();
        i = end;
    }
    flush();

    if (regions.empty())
        return juce::Result::fail("The SFZ file has no regions.");

    const auto defaultPath = control.count("default_path") != 0 ? control["default_path"] : juce::String();

    // Regions by sample (in order of first use): a sample can be mapped by
    // several regions. Regions that play a part of a file (offset=/end=, as
    // in SFZs with all the notes in one long recording) each get that part.
    struct SfzSample
    {
        juce::File file;
        juce::int64 offset = 0, end = -1;   // end inclusive; -1 = to the end of the file
        std::vector<Opcodes*> regions;
    };
    std::vector<SfzSample> bySample;
    std::map<juce::String, size_t> sampleIndex;
    std::map<juce::String, int> slicesPerFile;
    for (auto& op : regions)
    {
        auto samplePath = op.count("sample") != 0 ? op["sample"] : juce::String();
        if (samplePath.isEmpty() || samplePath.startsWith("*"))   // *sine etc. are generators
            continue;
        samplePath = (defaultPath + samplePath).replaceCharacter('\\', '/');
        const auto sampleFile = juce::File::isAbsolutePath(samplePath)
                                  ? juce::File(samplePath)
                                  : file.getParentDirectory().getChildFile(samplePath);
        const juce::int64 offset = op.count("offset") != 0 ? juce::jmax((juce::int64) 0, op["offset"].getLargeIntValue()) : 0;
        const juce::int64 end = op.count("end") != 0 ? op["end"].getLargeIntValue() : -1;
        const auto key = sampleFile.getFullPathName() + "|" + juce::String(offset) + "|" + juce::String(end);
        auto [it, isNew] = sampleIndex.insert({ key, bySample.size() });
        if (isNew)
        {
            bySample.push_back({ sampleFile, offset, end, {} });
            ++slicesPerFile[sampleFile.getFullPathName()];
        }
        bySample[it->second].regions.push_back(&op);
    }

    int extracted = 0;
    juce::StringArray missing;
    ExtractedSample cached;
    juce::String cachedPath;
    bool cachedOk = false;
    for (size_t r = 0; r < bySample.size(); ++r)
    {
        if (progress)
            progress((double) (r + 1) / (double) bySample.size());
        const auto& entry = bySample[r];
        const auto& sampleFile = entry.file;
        ExtractedSample s;
        s.name = sampleFile.getFileNameWithoutExtension();
        // The whole file, loaded once for all the parts cut from it
        if (cachedPath != sampleFile.getFullPathName())
        {
            cached = {};
            cachedOk = loadSampleFile(sampleFile, cached);
            cachedPath = sampleFile.getFullPathName();
        }
        if (! cachedOk)
        {
            missing.addIfNotAlreadyThere(sampleFile.getFileName());
            continue;
        }
        s.sampleRate = cached.sampleRate;
        s.bitsPerSample = cached.bitsPerSample;
        s.rootNote = cached.rootNote;
        const auto total = (juce::int64) cached.audio.getNumSamples();
        const auto from = juce::jlimit((juce::int64) 0, total - 1, entry.offset);
        const auto to = entry.end >= 0 ? juce::jlimit(from, total - 1, entry.end) : total - 1;
        const bool isPart = from > 0 || to < total - 1;
        if (isPart)
        {
            s.audio.setSize(cached.audio.getNumChannels(), (int) (to - from + 1));
            for (int ch = 0; ch < cached.audio.getNumChannels(); ++ch)
                s.audio.copyFrom(ch, 0, cached.audio, ch, (int) from, (int) (to - from + 1));
            // The file's own loop belongs to the whole recording
            s.loopStart = s.loopEnd = -1;
        }
        else
        {
            s.audio = cached.audio;
            s.loopStart = cached.loopStart;
            s.loopEnd = cached.loopEnd;
        }
        if (slicesPerFile[sampleFile.getFullPathName()] > 1)
        {
            // Several parts of one file: name each by its note
            const auto& first = *entry.regions.front();
            auto noteOf = [&](const char* nm) { return first.count(nm) != 0 ? parseSfzNote(first.at(nm)) : -1; };
            int n = noteOf("pitch_keycenter");
            if (n < 0) n = noteOf("key");
            if (n < 0) n = noteOf("lokey");
            static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            s.name += n >= 0 ? " " + juce::String(names[n % 12]) + juce::String(n / 12 - 2)
                             : " part " + juce::String((int) r + 1);
        }

        for (size_t k = 0; k < entry.regions.size(); ++k)
        {
            auto& op = *entry.regions[k];
            auto value = [&](std::initializer_list<const char*> names) -> juce::String
            {
                for (auto* nm : names)
                    if (op.count(nm) != 0)
                        return op[nm];
                return {};
            };
            auto note = [&](std::initializer_list<const char*> names, int fallback)
            {
                const int n = parseSfzNote(value(names));
                return n >= 0 ? n : fallback;
            };

            // The first region sets the sample's own root, tuning and loop
            const auto keycenter = value({ "pitch_keycenter", "key" });
            if (k == 0)
            {
                if (keycenter.isNotEmpty() && parseSfzNote(keycenter) >= 0)
                    s.rootNote = parseSfzNote(keycenter);
                // tune is applied on playback: the recording is off the other way
                if (auto tune = value({ "tune" }); tune.isNotEmpty())
                    s.fineTuneCents = juce::jlimit(-99, 99, -tune.getIntValue());
                const auto loopStart = value({ "loop_start", "loopstart" });
                const auto loopEnd = value({ "loop_end", "loopend" });
                if (loopStart.isNotEmpty() && loopEnd.isNotEmpty())
                {
                    // Loop points count from the start of the file
                    s.loopStart = (int) (loopStart.getLargeIntValue() - from);
                    s.loopEnd = (int) (loopEnd.getLargeIntValue() - from);
                }
                const auto mode = value({ "loop_mode", "loopmode" });
                if (mode == "no_loop" || mode == "one_shot")
                    s.loopStart = s.loopEnd = -1;
                if (value({ "loop_type", "loop_direction" }).startsWith("alt"))
                    s.loopType = 1;
                if (s.loopEnd >= s.audio.getNumSamples() || s.loopStart < 0 || s.loopStart >= s.loopEnd)
                    s.loopStart = s.loopEnd = -1;
            }

            ZoneMapping z;
            const int key = parseSfzNote(value({ "key" }));
            z.keyLow = note({ "lokey" }, key >= 0 ? key : 0);
            z.keyHigh = note({ "hikey" }, key >= 0 ? key : 127);
            z.velLow = juce::jlimit(1, 127, value({ "lovel" }).isNotEmpty() ? value({ "lovel" }).getIntValue() : 1);
            z.velHigh = juce::jlimit(1, 127, value({ "hivel" }).isNotEmpty() ? value({ "hivel" }).getIntValue() : 127);
            if (keycenter.isNotEmpty() && parseSfzNote(keycenter) >= 0)
                z.root = parseSfzNote(keycenter);
            // The sample's own tuning (from the first region) already covers -fineTuneCents;
            // the zone adds what its region differs by
            z.tuneCents = value({ "tune" }).getIntValue() + 100 * value({ "transpose" }).getIntValue() + s.fineTuneCents;
            z.volumeDb = value({ "volume" }).getDoubleValue();
            z.pan = juce::jlimit(-1.0, 1.0, value({ "pan" }).getDoubleValue() / 100.0);
            if (value({ "seq_length" }).getIntValue() > 1)
                z.roundRobin = juce::jmax(1, value({ "seq_position" }).getIntValue());
            z.group = value({ "group_label", "region_label" });
            s.zones.push_back(z);
        }

        ++extracted;
        if (! sink(s))
            return juce::Result::ok();
    }

    if (extracted == 0)
        return juce::Result::fail(missing.isEmpty() ? "The SFZ file references no samples."
                                                    : "The samples of the SFZ file are missing: "
                                                      + missing.joinIntoString(", "));
    return juce::Result::ok();
}

//==============================================================================
// Bitwig multisample (port of BitwigMultisampleDetector: a zip with
// multisample.xml and the samples)

juce::Result readBitwig(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::ZipFile zip(file);
    const int xmlIndex = zip.getIndexOfFileName("multisample.xml");
    if (xmlIndex < 0)
        return juce::Result::fail("This is not a Bitwig multisample (no multisample.xml).");

    std::unique_ptr<juce::InputStream> xmlStream(zip.createStreamForEntry(xmlIndex));
    auto top = xmlStream != nullptr ? juce::XmlDocument::parse(xmlStream->readEntireStreamAsString()) : nullptr;
    if (top == nullptr || ! top->hasTagName("multisample"))
        return juce::Result::fail("The multisample.xml of this file cannot be read.");

    // Samples at the top level and in the (deprecated) layers
    std::vector<juce::XmlElement*> samples;
    for (auto* e : top->getChildIterator())
    {
        if (e->hasTagName("sample"))
            samples.push_back(e);
        else if (e->hasTagName("layer"))
            for (auto* le : e->getChildWithTagNameIterator("sample"))
                samples.push_back(le);
    }

    // Group names by index
    juce::StringArray groupNames;
    for (auto* g : top->getChildWithTagNameIterator("group"))
        groupNames.add(g->getStringAttribute("name"));

    // Sample elements by file: one file can be mapped by several zones
    std::vector<std::pair<juce::String, std::vector<juce::XmlElement*>>> byFile;
    for (auto* el : samples)
    {
        const auto name = el->getStringAttribute("file");
        if (name.isEmpty())
            continue;
        auto it = std::find_if(byFile.begin(), byFile.end(), [&](auto& p) { return p.first == name; });
        if (it == byFile.end())
            byFile.push_back({ name, { el } });
        else
            it->second.push_back(el);
    }

    int extracted = 0;
    juce::StringArray missing;
    std::map<juce::String, int> roundRobinCounter;
    for (size_t i = 0; i < byFile.size(); ++i)
    {
        if (progress)
            progress((double) (i + 1) / (double) byFile.size());
        const auto& name = byFile[i].first;
        auto* el = byFile[i].second.front();

        const int index = zip.getIndexOfFileName(name);
        juce::MemoryBlock data;
        if (index >= 0)
            if (std::unique_ptr<juce::InputStream> in { zip.createStreamForEntry(index) })
                in->readIntoMemoryBlock(data);
        ExtractedSample s;
        s.name = juce::File::createFileWithoutCheckingPath(name).getFileNameWithoutExtension();
        if (data.isEmpty()
            || ! loadSample(std::unique_ptr<juce::AudioFormatReader>(sampleFormats().createReaderFor(
                   std::make_unique<juce::MemoryInputStream>(std::move(data))) ), s))
        {
            missing.add(name);
            continue;
        }

        if (auto* key = el->getChildByName("key"))
        {
            if (key->hasAttribute("root"))
                s.rootNote = juce::jlimit(0, 127, key->getIntAttribute("root"));
            // tune is applied on playback (semitones): the recording is off the other way
            s.fineTuneCents = juce::jlimit(-99, 99, -juce::roundToInt(key->getDoubleAttribute("tune") * 100.0));
        }
        if (auto* loop = el->getChildByName("loop"))
        {
            const auto mode = loop->getStringAttribute("mode");
            if (mode.isNotEmpty() && ! mode.equalsIgnoreCase("off"))
            {
                s.loopType = mode == "ping-pong" ? 1 : 0;
                s.loopStart = juce::roundToInt(loop->getDoubleAttribute("start", -1));
                s.loopEnd = juce::roundToInt(loop->getDoubleAttribute("stop", -1));
            }
            else
                s.loopStart = s.loopEnd = -1;
        }
        validateLoop(s);

        for (auto* zel : byFile[i].second)
        {
            ZoneMapping z;
            if (auto* key = zel->getChildByName("key"))
            {
                z.keyLow = juce::jlimit(0, 127, key->getIntAttribute("low", 0));
                z.keyHigh = juce::jlimit(0, 127, key->getIntAttribute("high", 127));
                if (key->hasAttribute("root"))
                    z.root = juce::jlimit(0, 127, key->getIntAttribute("root"));
                z.tuneCents = juce::roundToInt(key->getDoubleAttribute("tune") * 100.0) + s.fineTuneCents;
            }
            if (auto* vel = zel->getChildByName("velocity"))
            {
                z.velLow = juce::jlimit(1, 127, vel->getIntAttribute("low", 1));
                z.velHigh = juce::jlimit(1, 127, vel->getIntAttribute("high", 127));
            }
            z.volumeDb = zel->getDoubleAttribute("gain", 0.0);
            const int g = zel->getIntAttribute("group", -1);
            z.group = g >= 0 && g < groupNames.size() ? groupNames[g] : juce::String();
            if (zel->getStringAttribute("zone-logic") == "round-robin")
            {
                // Zones of the same key and velocity range take turns
                const auto slot = juce::String(z.keyLow) + "/" + juce::String(z.keyHigh) + "/"
                                + juce::String(z.velLow) + "/" + juce::String(z.velHigh);
                z.roundRobin = ++roundRobinCounter[slot];
            }
            s.zones.push_back(z);
        }

        ++extracted;
        if (! sink(s))
            return juce::Result::ok();
    }
    if (extracted == 0)
        return juce::Result::fail(missing.isEmpty() ? "The multisample has no samples."
                                                    : "These samples could not be read: " + missing.joinIntoString(", "));
    return juce::Result::ok();
}

//==============================================================================
// Ableton Sampler / Simpler presets (port of the sample parts of
// AbletonDetector: .adv / .adg, GZIP-compressed XML)

namespace
{
    juce::String abletonValue(const juce::XmlElement* parent, const char* tag)
    {
        if (parent == nullptr)
            return {};
        if (auto* e = parent->getChildByName(tag))
            return e->getStringAttribute("Value");
        return {};
    }

    /** Relative path: one text since Live 11, folder elements before. */
    juce::String abletonRelativePath(const juce::XmlElement& fileRef)
    {
        auto* rel = fileRef.getChildByName("RelativePath");
        if (rel == nullptr)
            return {};
        if (rel->getStringAttribute("Value").isNotEmpty())
            return rel->getStringAttribute("Value");
        const auto fileName = abletonValue(&fileRef, "Name");
        if (fileName.isEmpty())
            return {};
        juce::String path;
        for (auto* folder : rel->getChildWithTagNameIterator("RelativePathElement"))
        {
            const auto dir = folder->getStringAttribute("Dir");
            path << (dir.isEmpty() ? ".." : dir) << "/";
        }
        return path + fileName;
    }

    juce::String abletonAbsolutePath(const juce::XmlElement& fileRef)
    {
        const auto path = abletonValue(&fileRef, "Path");
        if (path.isNotEmpty())
            return path;
        const auto fileName = abletonValue(&fileRef, "Name");
        auto* hint = fileRef.getChildByName("SearchHint");
        auto* pathHint = hint != nullptr ? hint->getChildByName("PathHint") : nullptr;
        if (fileName.isEmpty() || pathHint == nullptr)
            return {};
        juce::StringArray parts;
        for (auto* folder : pathHint->getChildWithTagNameIterator("RelativePathElement"))
            parts.add(folder->getStringAttribute("Dir"));
        if (parts.isEmpty())
            return {};
        parts.add(fileName);
        const auto joined = parts.joinIntoString("/");
        return parts[0].endsWithChar(':') ? joined : "/" + joined;   // Windows drive or root
    }

    juce::File findAbletonSample(const juce::File& preset, const juce::XmlElement& fileRef)
    {
        const auto relative = abletonRelativePath(fileRef).replaceCharacter('\\', '/');
        if (relative.isNotEmpty())
        {
            // Relative to the preset (type 1), or to its project / library folder: try the
            // folders above the preset
            for (auto dir = preset.getParentDirectory(); ; dir = dir.getParentDirectory())
            {
                const auto f = dir.getChildFile(relative);
                if (f.existsAsFile())
                    return f;
                if (dir.isRoot() || dir.getParentDirectory() == dir)
                    break;
            }
        }
        const auto absolute = abletonAbsolutePath(fileRef);
        if (absolute.isNotEmpty() && juce::File::isAbsolutePath(absolute) && juce::File(absolute).existsAsFile())
            return juce::File(absolute);

        // Last resort: a file of that name in the preset's folder or the one above it
        auto name = relative.isNotEmpty() ? relative : absolute;
        name = name.fromLastOccurrenceOf("/", false, false);
        if (name.isNotEmpty())
            for (auto dir : { preset.getParentDirectory(), preset.getParentDirectory().getParentDirectory() })
                for (const auto& entry : juce::RangedDirectoryIterator(dir, true, name, juce::File::findFiles))
                    return entry.getFile();
        return {};
    }

    void collectParts(juce::XmlElement& e, std::vector<juce::XmlElement*>& out)
    {
        for (auto* c : e.getChildIterator())
        {
            if (c->hasTagName("MultiSamplePart"))
                out.push_back(c);
            else
                collectParts(*c, out);
        }
    }
}

juce::Result readAbleton(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock content;
    if (! file.loadFileAsData(content) || content.getSize() < 4)
        return juce::Result::fail("The Ableton file cannot be read.");
    juce::String xmlText;
    auto* bytes = static_cast<const uint8*>(content.getData());
    if (bytes[0] == 0x1F && bytes[1] == 0x8B)
    {
        juce::GZIPDecompressorInputStream gz(new juce::MemoryInputStream(content, false), true,
                                             juce::GZIPDecompressorInputStream::gzipFormat);
        xmlText = gz.readEntireStreamAsString();
    }
    else
        xmlText = content.toString();

    auto top = juce::XmlDocument::parse(xmlText);
    if (top == nullptr)
        return juce::Result::fail("This Ableton preset is in the binary format of Live 8 or older, "
                                  "which is not supported. Re-save it in a newer Live.");

    std::vector<juce::XmlElement*> parts;
    collectParts(*top, parts);
    if (parts.empty())
        return juce::Result::fail("This Ableton preset has no Sampler or Simpler samples.");

    // Parts by sample file: one sample can be used by several parts
    std::vector<std::pair<juce::File, std::vector<juce::XmlElement*>>> byFile;
    juce::StringArray missing;
    for (auto* part : parts)
    {
        auto* sampleRef = part->getChildByName("SampleRef");
        auto* fileRef = sampleRef != nullptr ? sampleRef->getChildByName("FileRef") : nullptr;
        if (fileRef == nullptr)
            continue;
        const auto sampleFile = findAbletonSample(file, *fileRef);
        if (sampleFile == juce::File())
        {
            const auto label = abletonRelativePath(*fileRef).isNotEmpty() ? abletonRelativePath(*fileRef) : abletonAbsolutePath(*fileRef);
            missing.addIfNotAlreadyThere(label.fromLastOccurrenceOf("/", false, false));
            continue;
        }
        auto it = std::find_if(byFile.begin(), byFile.end(), [&](auto& p) { return p.first == sampleFile; });
        if (it == byFile.end())
            byFile.push_back({ sampleFile, { part } });
        else
            it->second.push_back(part);
    }

    auto range = [](const juce::XmlElement* part, const char* tag, int lo, int hi) -> std::pair<int, int>
    {
        if (auto* r = part->getChildByName(tag))
            return { juce::jlimit(lo, hi, abletonValue(r, "Min").isNotEmpty() ? abletonValue(r, "Min").getIntValue() : lo),
                     juce::jlimit(lo, hi, abletonValue(r, "Max").isNotEmpty() ? abletonValue(r, "Max").getIntValue() : hi) };
        return { lo, hi };
    };

    int extracted = 0;
    for (size_t i = 0; i < byFile.size(); ++i)
    {
        if (progress)
            progress((double) (i + 1) / (double) byFile.size());
        const auto& sampleFile = byFile[i].first;
        auto* part = byFile[i].second.front();

        ExtractedSample s;
        s.name = sampleFile.getFileNameWithoutExtension();
        if (! loadSampleFile(sampleFile, s))
        {
            missing.add(sampleFile.getFileName());
            continue;
        }
        if (abletonValue(part, "RootKey").isNotEmpty())
            s.rootNote = juce::jlimit(0, 127, abletonValue(part, "RootKey").getIntValue());
        // Detune is applied on playback (cents): the recording is off the other way
        s.fineTuneCents = juce::jlimit(-99, 99, -abletonValue(part, "Detune").getIntValue());
        if (auto* loop = part->getChildByName("SustainLoop"))
        {
            const int mode = abletonValue(loop, "Mode").getIntValue();
            if (mode > 0)
            {
                s.loopType = mode == 1 ? 0 : 1;
                s.loopStart = abletonValue(loop, "Start").getIntValue();
                s.loopEnd = abletonValue(loop, "End").getIntValue();
            }
        }
        validateLoop(s);

        for (auto* p : byFile[i].second)
        {
            ZoneMapping z;
            std::tie(z.keyLow, z.keyHigh) = range(p, "KeyRange", 0, 127);
            std::tie(z.velLow, z.velHigh) = range(p, "VelocityRange", 1, 127);
            if (abletonValue(p, "RootKey").isNotEmpty())
                z.root = juce::jlimit(0, 127, abletonValue(p, "RootKey").getIntValue());
            z.tuneCents = abletonValue(p, "Detune").getIntValue() + s.fineTuneCents;
            const double volume = abletonValue(p, "Volume").isNotEmpty() ? abletonValue(p, "Volume").getDoubleValue() : 1.0;
            // Live's convention (as ConvertWithMoss): 6 dB per doubling of the volume value
            z.volumeDb = volume > 0.0 ? std::log2(volume) * 6.0 : -100.0;
            z.pan = juce::jlimit(-1.0, 1.0, abletonValue(p, "Panorama").getDoubleValue());
            s.zones.push_back(z);
        }

        ++extracted;
        if (! sink(s))
            return juce::Result::ok();
    }
    if (extracted == 0)
        return juce::Result::fail(missing.isEmpty() ? "This Ableton preset references no samples."
                                                    : "The samples of this preset were not found: " + missing.joinIntoString(", "));
    return juce::Result::ok();
}

//==============================================================================
// E-mu (ports of format/emu/emulator4 incl. Emu3DiskImage, emulator3 and
// emulatorx)

namespace
{
    uint32 be32(const uint8* p) { return (uint32) p[0] << 24 | (uint32) p[1] << 16 | (uint32) p[2] << 8 | p[3]; }
    uint16 be16(const uint8* p) { return (uint16) (p[0] << 8 | p[1]); }
    bool tag(const uint8* d, size_t size, size_t pos, const char* t)
    {
        return pos + 4 <= size && std::memcmp(d + pos, t, 4) == 0;
    }
    juce::String emuName(const uint8* p, int len)
    {
        juce::String s;
        for (int i = 0; i < len && p[i] != 0; ++i)
            s += (juce::juce_wchar) (p[i] >= 32 && p[i] < 127 ? p[i] : ' ');
        return s.trim();
    }

    /** Fills a channel from 16-bit little-endian PCM. */
    void pcm16(const uint8* src, int frames, float* dest)
    {
        for (int i = 0; i < frames; ++i)
            dest[i] = s16(src + i * 2) / 32768.0f;
    }

    struct EmuContext
    {
        const SampleSink& sink;
        int extracted = 0;
        bool stopped = false;
        bool emit(ExtractedSample& s)
        {
            validateLoop(s);
            ++extracted;
            if (! sink(s))
                stopped = true;
            return ! stopped;
        }
    };

    //--- Emulator IV (.e4b: 'FORM E4B0', one E3S1 chunk per sample)

    bool isE4Bank(const uint8* d, size_t n) { return n >= 12 && tag(d, n, 0, "FORM") && tag(d, n, 8, "E4B0"); }

    void readE4Bank(const uint8* d, size_t n, const juce::String& prefix, EmuContext& ctx)
    {
        size_t pos = 12;
        while (pos + 8 <= n && ! ctx.stopped)
        {
            const uint32 size = be32(d + pos + 4);
            const size_t end = pos + 8 + size;
            if (end > n)
                break;
            if (tag(d, n, pos, "E3S1") && size >= 94)
            {
                const uint8* h = d + pos + 8;
                const auto displayName = emuName(h + 2, 16);
                const int rate = (int) le32(h + 54);
                const int pitchOffset = s16(h + 58);
                const int options = le16(h + 60);
                const bool hasLeft = (options & 0x20) != 0;
                const int64 loopStartOffset = le32(h + (hasLeft ? 38 : 42));
                const int64 loopEndOffset = le32(h + (hasLeft ? 46 : 50));
                const int frames = (int) ((size - 94) / 2);
                if (frames > 0 && rate > 0)
                {
                    ExtractedSample s;
                    s.sampleRate = rate;
                    s.bitsPerSample = 16;
                    s.audio.setSize(1, frames);
                    pcm16(h + 94, frames, s.audio.getWritePointer(0));

                    // The sampler plays at 44.1 kHz and compensates other rates with the pitch
                    // offset (768 units per octave); what is left is a fine tuning (playback)
                    const int compensation = juce::roundToInt(768.0 * std::log2(rate / 44100.0));
                    const double deviation = (pitchOffset - compensation) / 64.0;
                    if (std::abs(deviation) <= 1.0)
                        s.fineTuneCents = juce::jlimit(-99, 99, -juce::roundToInt(deviation * 100.0));

                    // The root note is appended to the name, e.g. 'Piano_C3' for note 60
                    s.name = displayName;
                    static const char* notes[] = { "C#", "D#", "F#", "G#", "A#", "C", "D", "E", "F", "G", "A", "B" };
                    static const int semis[] = { 1, 3, 6, 8, 10, 0, 2, 4, 5, 7, 9, 11 };
                    const int us = displayName.lastIndexOfChar('_');
                    if (us > 0)
                    {
                        const auto suffix = displayName.substring(us + 1);
                        for (int k = 0; k < 12; ++k)
                            if (suffix.startsWith(notes[k]))
                            {
                                const auto octave = suffix.substring((int) strlen(notes[k]));
                                if (octave.isNotEmpty() && octave.containsOnly("-0123456789"))
                                {
                                    const int note = (octave.getIntValue() + 2) * 12 + semis[k];
                                    if (note >= 0 && note <= 127)
                                        s.rootNote = note;
                                }
                                break;
                            }
                    }
                    if ((options & 0x01) != 0)
                    {
                        s.loopStart = (int) ((loopStartOffset - 92) / 2);
                        s.loopEnd = std::min((int) ((loopEndOffset - 92) / 2), frames - 1);
                    }
                    if (prefix.isNotEmpty())
                        s.name = prefix + " " + s.name;
                    ctx.emit(s);
                }
            }
            pos = end + (size & 1);
        }
    }

    //--- Emulator III / IIIX / ESI-32 banks

    struct E3Format
    {
        const char* identifier;
        bool compact;
        int presetTable() const     { return compact ? 0x6C : 0x17CA; }
        int sampleTable() const     { return compact ? 0x204 : 0x1BD2; }
        int presetArea() const      { return compact ? 0x74A : 0x2B72; }
        int presetBias() const      { return compact ? 0x1A6FE : 0; }
        int maxPresets() const      { return compact ? 100 : 256; }
        int maxSamples() const      { return compact ? 99 : 999; }
    };

    const E3Format* e3Format(const uint8* d, size_t n)
    {
        static const E3Format formats[] = { { "EMULATOR 3X    ", false }, { "EMU SI-32 v3   ", false },
                                            { "EMULATOR THREE ", true } };
        if (n < 16 || d[15] != 0)
            return nullptr;
        for (auto& f : formats)
            if (std::memcmp(d, f.identifier, 15) == 0)
                return &f;
        return nullptr;
    }

    void readE3Bank(const uint8* d, size_t n, const E3Format& fmt, const juce::String& prefix, EmuContext& ctx)
    {
        const size_t sampleTable = (size_t) fmt.sampleTable();
        if (sampleTable + (size_t) (fmt.maxSamples() + 1) * 4 > n
            || (size_t) fmt.presetTable() + (size_t) fmt.maxPresets() * 4 + 4 > n)
            return;
        const int64 presetAreaSize = (int64) le32(d + fmt.presetTable() + fmt.maxPresets() * 4) - fmt.presetBias();
        const int64 sampleAreaStart = fmt.presetArea() + 1 + presetAreaSize;

        for (int i = 0; i < fmt.maxSamples() && ! ctx.stopped; ++i)
        {
            const uint32 entry = le32(d + sampleTable + (size_t) i * 4);
            if (entry == 0)
                continue;   // deleted samples leave holes; keep walking
            const int64 address = sampleAreaStart + entry - 0x400000;
            if (address < 0 || address + 92 > (int64) n)
                continue;
            const uint8* h = d + address;
            const int options = le16(h + 0x3A);
            const bool stereo = (options & 0x60) == 0x60;
            const bool hasLeft = (options & 0x20) != 0;
            const int64 start = le32(h + (hasLeft ? 0x14 : 0x18));
            const int64 end = le32(h + (hasLeft ? 0x1C : 0x20));
            const int64 startRight = le32(h + 0x18), endRight = le32(h + 0x20);
            int64 frames = (end + 2 - start) / 2;
            if (stereo)
                frames = std::min(frames, (endRight + 2 - startRight) / 2);
            const int rate = (int) le32(h + 0x34);
            const bool badRight = stereo && (startRight < 92 || address + endRight + 2 > (int64) n);
            if (frames <= 0 || rate <= 0 || start < 92 || address + end + 2 > (int64) n || badRight
                || frames * 2 > kMaxSampleBytes)
                continue;

            ExtractedSample s;
            s.name = emuName(h, 16);
            if (s.name.isEmpty())
                s.name = "Sample " + juce::String(i + 1);
            if (prefix.isNotEmpty())
                s.name = prefix + " " + s.name;
            s.sampleRate = rate;
            s.bitsPerSample = 16;
            s.audio.setSize(stereo ? 2 : 1, (int) frames);
            pcm16(h + start, (int) frames, s.audio.getWritePointer(0));
            if (stereo)
                pcm16(h + startRight, (int) frames, s.audio.getWritePointer(1));
            const int loopType = options & 3;   // 0 none, 1 forward, 2 forward/backward
            if (loopType != 0)
            {
                s.loopType = loopType >= 2 ? 1 : 0;
                s.loopStart = (int) (((int64) le32(h + (hasLeft ? 0x24 : 0x28)) - start) / 2);
                s.loopEnd = std::min((int) (((int64) le32(h + (hasLeft ? 0x2C : 0x30)) - start) / 2), (int) frames - 1);
            }
            ctx.emit(s);
        }
    }

    //--- EMU3 disk images (E-III and E-IV CD-ROMs / hard disks), port of Emu3DiskImage

    bool readEmu3Image(const juce::File& file, EmuContext& ctx, const ProgressCallback& progress, juce::String& error)
    {
        juce::FileInputStream in(file);
        constexpr int kBlock = 512;
        uint8 super[kBlock];
        if (! in.openedOk() || ! readAt(in, 0, super, kBlock) || std::memcmp(super, "EMU3", 4) != 0)
        {
            error = "This is not an E-mu disk image.";
            return false;
        }
        const uint32 rootStart = le32(super + 0x08), rootBlocks = le32(super + 0x0C);
        const uint32 fatStart = le32(super + 0x18), fatBlocks = le32(super + 0x1C);
        const uint32 dataStart = le32(super + 0x20);
        const int clusterExtra = super[0x28];
        const int64 totalBlocks = in.getTotalLength() / kBlock;
        if (rootStart == 0 || rootBlocks == 0 || rootBlocks > 64 || fatStart == 0 || fatBlocks == 0 || fatBlocks > 64
            || dataStart == 0 || clusterExtra < 1 || clusterExtra > 12
            || rootStart + rootBlocks > totalBlocks || fatStart + fatBlocks > totalBlocks)
        {
            error = "The E-mu disk image is damaged.";
            return false;
        }
        const int64 clusterBytes = (int64) 1 << (15 + clusterExtra);
        const int64 blocksPerCluster = clusterBytes / kBlock;

        std::vector<uint8> fatData((size_t) fatBlocks * kBlock), root((size_t) rootBlocks * kBlock);
        readAt(in, (int64) fatStart * kBlock, fatData.data(), (int64) fatData.size());
        readAt(in, (int64) rootStart * kBlock, root.data(), (int64) root.size());

        std::vector<int> dirBlocks;
        for (size_t off = 0; off + 32 <= root.size(); off += 32)
        {
            const int folderType = root[off + 17];
            if (folderType != 0x40 && folderType != 0x80)
                continue;
            for (int i = 0; i < 7; ++i)
            {
                const int b = le16(root.data() + off + 18 + i * 2);
                if (b > 0 && b != 0xFFFF && b < totalBlocks)
                    dirBlocks.push_back(b);
            }
        }

        int banks = 0;
        for (size_t di = 0; di < dirBlocks.size() && ! ctx.stopped; ++di)
        {
            uint8 entries[kBlock];
            readAt(in, (int64) dirBlocks[di] * kBlock, entries, kBlock);
            for (int off = 0; off + 32 <= kBlock && ! ctx.stopped; off += 32)
            {
                if (progress)
                    progress((di + (off + 32.0) / kBlock) / dirBlocks.size());
                const int startCluster = le16(entries + off + 18);
                const int numClusters = le16(entries + off + 20);
                const int lastClusterBlocks = le16(entries + off + 22);
                const int lastBlockBytes = le16(entries + off + 24);
                const int fileType = entries[off + 26];
                if (fileType == 0 || fileType == 0x80 || startCluster < 1 || numClusters < 1
                    || (lastClusterBlocks < 1 && lastBlockBytes == 0))
                    continue;
                const int64 lastBytes = std::min<int64>((lastClusterBlocks - 1LL) * kBlock + (lastBlockBytes > 0 ? lastBlockBytes : kBlock), clusterBytes);
                const int64 size = (numClusters - 1LL) * clusterBytes + lastBytes;
                if (size <= 0 || size > kMaxSampleBytes)
                    continue;

                std::vector<uint8> content((size_t) size);
                std::set<int> visited;
                int cluster = startCluster;
                int64 position = 0;
                bool ok = true;
                for (int c = 0; c < numClusters && ok; ++c)
                {
                    if (cluster < 1 || (size_t) cluster >= fatData.size() / 2 || ! visited.insert(cluster).second)
                    { ok = false; break; }
                    const int64 imageOffset = ((int64) dataStart + (cluster - 1LL) * blocksPerCluster) * kBlock;
                    const int64 length = std::min(clusterBytes, size - position);
                    ok = readAt(in, imageOffset, content.data() + position, length);
                    position += length;
                    if (c < numClusters - 1)
                    {
                        const int next = le16(fatData.data() + cluster * 2);
                        cluster = next == 0x7FFF ? -1 : next;
                    }
                }
                if (! ok)
                    continue;

                const auto bankName = emuName(entries + off, 16);
                if (isE4Bank(content.data(), content.size()))
                {
                    ++banks;
                    readE4Bank(content.data(), content.size(), bankName, ctx);
                }
                else if (auto* fmt = e3Format(content.data(), content.size()))
                {
                    ++banks;
                    readE3Bank(content.data(), content.size(), *fmt, bankName, ctx);
                }
            }
        }
        if (banks == 0)
            error = "The E-mu disk image contains no sound banks.";
        return true;
    }

    //--- Emulator X (.exb bank + SamplePool/*.ebl, or a single .ebl)

    /** The table of contents of an Emulator X file: { payload offset, size }. */
    bool exTableOfContents(const uint8* d, size_t n, size_t& tocStart, size_t& tocEnd)
    {
        if (! tag(d, n, 0, "FORM") || ! tag(d, n, 8, "E5B0"))
            return false;
        size_t pos = 12;
        while (pos + 8 <= n)
        {
            const uint32 size = be32(d + pos + 4);
            const size_t payload = pos + 8;
            if (payload + size > n)
                return false;
            if (tag(d, n, pos, "TOC2"))
            {
                tocStart = payload;
                tocEnd = payload + size;
                return true;
            }
            pos = payload + size;
        }
        return false;
    }

    bool readExSample(const uint8* d, size_t n, size_t payload, size_t payloadSize, ExtractedSample& s)
    {
        const size_t payloadEnd = payload + payloadSize;
        if (payloadEnd > n || payload + 188 > payloadEnd)
            return false;
        const uint8* p = d + payload;
        // UTF-16LE name of up to 64 bytes
        juce::String name;
        for (int i = 0; i + 1 < 64; i += 2)
        {
            const int c = le16(p + 4 + i);
            if (c == 0) break;
            name += (juce::juce_wchar) c;
        }
        s.name = name.trim();
        const int rate = (int) le32(p + 104);
        if (rate <= 0)
            return false;
        const bool isFloat = p[115] == 4;
        const int bytes = isFloat ? 4 : 2;
        const int64 leftStart = (int32_t) le32(p + 72), leftEnd = (int32_t) le32(p + 80);
        const int64 rightStart = (int32_t) le32(p + 76), rightEnd = (int32_t) le32(p + 84);
        const int64 leftLength = leftEnd - leftStart, rightLength = rightEnd - rightStart;
        const bool stereo = rightStart != leftStart && rightLength > 0 && rightLength == leftLength;
        if (leftStart < 0 || leftLength <= 0 || (int64) payload + leftStart + leftLength > (int64) payloadEnd
            || (stereo && (rightStart < 0 || (int64) payload + rightStart + rightLength > (int64) payloadEnd))
            || leftLength > kMaxSampleBytes)
            return false;
        const int frames = (int) (leftLength / bytes);
        s.sampleRate = rate;
        s.bitsPerSample = isFloat ? 24 : 16;
        s.audio.setSize(stereo ? 2 : 1, frames);
        for (int ch = 0; ch < s.audio.getNumChannels(); ++ch)
        {
            const uint8* src = p + (ch == 0 ? leftStart : rightStart);
            auto* dest = s.audio.getWritePointer(ch);
            for (int i = 0; i < frames; ++i)
            {
                if (isFloat) { uint32 u = le32(src + i * 4); std::memcpy(&dest[i], &u, 4); }
                else dest[i] = s16(src + i * 2) / 32768.0f;
            }
        }
        if (le16(p + 110) > 0)
        {
            const int start = (int) (((int64) le32(p + 88) - leftStart) / bytes);
            const int end = (int) (((int64) le32(p + 96) - leftStart) / bytes);
            if (start >= 0 && end > start && start < frames)
            {
                s.loopStart = start;
                s.loopEnd = std::min(end, frames - 1);
            }
        }
        return true;
    }

    /** Every E5S1 sample listed in the table of contents of an .ebl file. */
    void readEbl(const juce::MemoryBlock& data, EmuContext& ctx, std::set<int>* onlyNumbers = nullptr)
    {
        auto* d = static_cast<const uint8*>(data.getData());
        const size_t n = data.getSize();
        size_t tocStart, tocEnd;
        if (! exTableOfContents(d, n, tocStart, tocEnd))
            return;
        for (size_t pos = tocStart; pos + 78 <= tocEnd && ! ctx.stopped; pos += 78)
        {
            if (! tag(d, n, pos, "E5S1"))
                continue;
            const uint32 size = be32(d + pos + 4), offset = be32(d + pos + 8);
            const int number = be16(d + pos + 12);
            if (onlyNumbers != nullptr && onlyNumbers->count(number) == 0)
                continue;
            if ((uint64_t) offset + 10 + size > n)
                continue;
            ExtractedSample s;
            if (readExSample(d, n, offset + 10, n - (offset + 10) < size ? n - (offset + 10) : size, s))
            {
                if (s.name.isEmpty())
                    s.name = "Sample " + juce::String(number);
                ctx.emit(s);
            }
        }
    }

    juce::Result readExb(const juce::File& file, EmuContext& ctx)
    {
        juce::MemoryBlock data;
        if (! file.loadFileAsData(data))
            return juce::Result::fail("The bank cannot be read.");
        auto* d = static_cast<const uint8*>(data.getData());
        const size_t n = data.getSize();
        size_t tocStart, tocEnd;
        if (! exTableOfContents(d, n, tocStart, tocEnd))
            return juce::Result::fail("This is not an Emulator X bank.");

        const auto pool = file.getSiblingFile("SamplePool");
        const auto bankName = file.getFileNameWithoutExtension();
        std::set<int> pooled;
        juce::StringArray missing;
        for (size_t pos = tocStart; pos + 78 <= tocEnd && ! ctx.stopped; pos += 78)
        {
            const uint32 size = be32(d + pos + 4), offset = be32(d + pos + 8);
            const int index = be16(d + pos + 12);
            if ((uint64_t) offset + 10 + size > n)
                continue;
            if (tag(d, n, pos, "E5SL"))
            {
                // One sample file per sample: <bank>SL<index>.ebl
                const auto f = pool.getChildFile(bankName + "SL" + juce::String(index).paddedLeft('0', 3) + ".ebl");
                juce::MemoryBlock sampleData;
                if (! f.existsAsFile() || ! f.loadFileAsData(sampleData))
                    missing.add(f.getFileName());
                else
                    readEbl(sampleData, ctx);
            }
            else if (tag(d, n, pos, "EXSL"))
                pooled.insert(size < 4 ? 0 : (int) be32(d + offset + 10));   // number in <bank>.ebl
        }
        if (! pooled.empty() && ! ctx.stopped)
        {
            const auto f = pool.getChildFile(bankName + ".ebl");
            juce::MemoryBlock poolData;
            if (! f.existsAsFile() || ! f.loadFileAsData(poolData))
                missing.add(f.getFileName());
            else
                readEbl(poolData, ctx, &pooled);
        }
        if (ctx.extracted == 0)
            return juce::Result::fail(missing.isEmpty()
                ? juce::String("The bank has no samples.")
                : "The samples are missing from the SamplePool folder next to the bank: "
                  + missing.joinIntoString(", "));
        return juce::Result::ok();
    }
}

juce::Result readEmu(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    EmuContext ctx { sink };

    if (file.hasFileExtension("exb"))
        return readExb(file, ctx);

    // Disk images: the EMU3 filesystem of the E-III and E-IV samplers
    {
        juce::FileInputStream in(file);
        uint8 magic[4] = {};
        if (in.openedOk() && in.read(magic, 4) == 4 && std::memcmp(magic, "EMU3", 4) == 0)
        {
            juce::String error;
            if (! readEmu3Image(file, ctx, progress, error))
                return juce::Result::fail(error);
            return ctx.extracted > 0 ? juce::Result::ok()
                                     : juce::Result::fail(error.isNotEmpty() ? error : "No samples were found in the E-mu disk image.");
        }
    }

    juce::MemoryBlock data;
    if (! file.loadFileAsData(data))
        return juce::Result::fail("The file cannot be read.");
    auto* d = static_cast<const uint8*>(data.getData());
    const size_t n = data.getSize();

    if (file.hasFileExtension("ebl"))
        readEbl(data, ctx);
    else if (isE4Bank(d, n))
        readE4Bank(d, n, {}, ctx);
    else if (auto* fmt = e3Format(d, n))
        readE3Bank(d, n, *fmt, {}, ctx);
    else
        return juce::Result::fail("This is not an E-mu bank.");

    if (progress)
        progress(1.0);
    return ctx.extracted > 0 ? juce::Result::ok() : juce::Result::fail("No samples were found in the E-mu bank.");
}

//==============================================================================
// Akai S5000/S6000, Z4/Z8, MPC4000 programs (.akp) and multis (.akm)
// (port of the sample parts of AkpDetector / AkpFile / AkpKeygroup /
// AkpZone / AkpKeygroupLocation / AkmPart). A program holds no audio: each
// zone names a WAV file next to it.

namespace
{
    /** The chunks of an Akai RIFF file; some files store 0 as the RIFF size. */
    std::vector<std::pair<juce::String, std::vector<uint8>>> akaiChunks(const juce::MemoryBlock& data, const char* type)
    {
        std::vector<std::pair<juce::String, std::vector<uint8>>> chunks;
        auto* d = static_cast<const uint8*>(data.getData());
        const size_t n = data.getSize();
        if (n < 12 || std::memcmp(d, "RIFF", 4) != 0 || std::memcmp(d + 8, type, 4) != 0)
            return chunks;
        size_t pos = 12;
        while (pos + 8 <= n)
        {
            const size_t size = std::min<size_t>(le32(d + pos + 4), n - pos - 8);
            chunks.push_back({ juce::String(reinterpret_cast<const char*>(d + pos), 4),
                               std::vector<uint8>(d + pos + 8, d + pos + 8 + size) });
            pos += 8 + size;   // Akai files do not pad their chunks
        }
        return chunks;
    }

    juce::String akaiName(const std::vector<uint8>& c, int maxLen)
    {
        if (c.size() < 2)
            return {};
        const int len = std::min<int>({ (int) c[1], maxLen, (int) c.size() - 2 });
        juce::String s;
        for (int i = 0; i < len; ++i)
            s += (juce::juce_wchar) c[(size_t) (2 + i)];
        return s.trim();
    }

    juce::File findIgnoreCase(const juce::File& dir, const juce::String& name)
    {
        const auto exact = dir.getChildFile(name);
        if (exact.existsAsFile())
            return exact;
        for (const auto& entry : juce::RangedDirectoryIterator(dir, false, "*", juce::File::findFiles))
            if (entry.getFile().getFileName().equalsIgnoreCase(name))
                return entry.getFile();
        return {};
    }

    /** Root note stored by an Akai sampler in the WAV's smpl sampler data. */
    int akaiRootKey(const juce::File& wav)
    {
        juce::FileInputStream in(wav);
        Chunk top;
        if (! in.openedOk() || ! readTop(in, top))
            return -1;
        auto* smpl = top.sub(fcc("smpl"));
        if (smpl == nullptr)
            return -1;
        auto d = chunkData(in, *smpl);
        if (d.size() < 36 || le32(d.data()) != 0x01000047)   // manufacturer: Akai
            return -1;
        const size_t specific = 36 + (size_t) le32(d.data() + 28) * 24;
        if (le32(d.data() + 32) < 18 || d.size() < specific + 18)
            return -1;
        return juce::jlimit(0, 127, (int) d[specific + 2] - (int) (int8_t) d[specific + 3]);
    }

    struct AkpZoneInfo { juce::String sample; int lowNote, highNote; double tune; int playback; int velLow, velHigh; double pan; double levelDb; };

    std::vector<AkpZoneInfo> akpZones(const juce::MemoryBlock& data)
    {
        std::vector<AkpZoneInfo> zones;
        for (auto& [id, kgrp] : akaiChunks(data, "APRG"))
        {
            if (id != "kgrp")
                continue;
            int low = 0, high = 127;
            double keygroupTune = 0;
            size_t pos = 0;
            while (pos + 8 <= kgrp.size())
            {
                const juce::String sub(reinterpret_cast<const char*>(kgrp.data() + pos), 4);
                const size_t size = le32(kgrp.data() + pos + 4);
                const size_t start = pos + 8;
                if (start + size > kgrp.size())
                    break;
                std::vector<uint8> c(kgrp.begin() + (long) start, kgrp.begin() + (long) (start + size));
                if (sub == "kloc" && c.size() >= 8)
                {
                    low = c[4]; high = c[5];
                    keygroupTune = (int8_t) c[6] + (int8_t) c[7] / 100.0;
                }
                else if (sub == "zone" && c.size() >= 0x2C)
                {
                    const auto name = akaiName(c, 20);
                    if (name.isNotEmpty())
                        zones.push_back({ name, low, high,
                                          keygroupTune + (int8_t) c[0x25] + (int8_t) c[0x24] / 100.0, c[0x28],
                                          juce::jlimit(1, 127, (int) c[0x22]), juce::jlimit(1, 127, (int) c[0x23]),
                                          juce::jlimit(-1.0, 1.0, (int8_t) c[0x27] / 50.0),
                                          (int8_t) c[0x2A] / 100.0 * 6.0 });   // level -100..100 = -6..6 dB
                }
                pos = start + size;
            }
        }
        return zones;
    }

    juce::Result readAkpZones(const juce::File& program, const juce::MemoryBlock& data, std::set<juce::String>& done,
                              const SampleSink& sink, int& extracted, bool& stopped, juce::StringArray& missing)
    {
        const auto zones = akpZones(data);
        if (zones.empty())
            return juce::Result::fail(program.getFileName() + " is not an Akai program or has no samples.");
        const auto dir = program.getParentDirectory();

        // Zones by WAV file: a sample can be used by several zones
        std::vector<std::pair<juce::File, std::vector<const AkpZoneInfo*>>> byFile;
        for (const auto& z : zones)
        {
            auto wav = findIgnoreCase(dir, z.sample + ".wav");
            if (wav == juce::File())
            {
                // Some names have 1 space before the note name but the files 2 or more:
                // compare with runs of spaces collapsed
                auto collapse = [](juce::String t)
                {
                    while (t.contains("  "))
                        t = t.replace("  ", " ");
                    return t;
                };
                const auto wanted = collapse(z.sample + ".wav");
                for (const auto& entry : juce::RangedDirectoryIterator(dir, false, "*", juce::File::findFiles))
                    if (collapse(entry.getFile().getFileName()).equalsIgnoreCase(wanted))
                    {
                        wav = entry.getFile();
                        break;
                    }
            }
            if (wav == juce::File())
            {
                missing.addIfNotAlreadyThere(z.sample + ".wav");
                continue;
            }
            if (done.count(wav.getFullPathName()) != 0)
                continue;   // already taken by another program of the multi
            auto it = std::find_if(byFile.begin(), byFile.end(), [&](auto& p) { return p.first == wav; });
            if (it == byFile.end())
                byFile.push_back({ wav, { &z } });
            else
                it->second.push_back(&z);
        }

        for (auto& [wav, wavZones] : byFile)
        {
            done.insert(wav.getFullPathName());
            ExtractedSample s;
            s.name = wav.getFileNameWithoutExtension();
            if (! loadSampleFile(wav, s))
            {
                missing.addIfNotAlreadyThere(wav.getFileName());
                continue;
            }
            const auto& z = *wavZones.front();
            const int akaiRoot = akaiRootKey(wav);
            int root = akaiRoot >= 0 ? akaiRoot : s.rootNote >= 0 ? s.rootNote : z.lowNote;
            // The zone and key-group tuning is applied on playback: move the root by its whole
            // semitones (many programs keep C3 as root and transpose with the tuning) and keep
            // the rest as the recording's offset
            const int semis = juce::roundToInt(z.tune);
            s.rootNote = juce::jlimit(0, 127, root - semis);
            s.fineTuneCents = juce::jlimit(-99, 99, -juce::roundToInt((z.tune - semis) * 100.0));
            if (z.playback == 0 || z.playback == 1)   // no looping / one shot
                s.loopStart = s.loopEnd = -1;
            validateLoop(s);

            for (auto* zi : wavZones)
            {
                ZoneMapping m;
                m.keyLow = zi->lowNote;
                m.keyHigh = zi->highNote;
                m.velLow = zi->velLow;
                m.velHigh = juce::jmax(zi->velLow, zi->velHigh);
                // Same tuning as the first zone of the sample, plus the difference
                m.tuneCents = juce::roundToInt((zi->tune - z.tune) * 100.0);
                m.pan = zi->pan;
                m.volumeDb = zi->levelDb;
                m.group = program.getFileNameWithoutExtension();
                s.zones.push_back(m);
            }

            ++extracted;
            if (! sink(s))
            {
                stopped = true;
                break;
            }
        }
        return juce::Result::ok();
    }
}

juce::Result readAkaiProgram(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    juce::MemoryBlock data;
    if (! file.loadFileAsData(data))
        return juce::Result::fail("The file cannot be read.");

    std::set<juce::String> done;
    juce::StringArray missing;
    int extracted = 0;
    bool stopped = false;

    if (file.hasFileExtension("akm"))
    {
        // A multi: its parts name the programs (.akp next to it)
        juce::StringArray programs;
        for (auto& [id, c] : akaiChunks(data, "AMUL"))
            if (id == "part")
            {
                const auto name = akaiName(c, 32);
                if (name.isNotEmpty())
                    programs.addIfNotAlreadyThere(name);
            }
        if (programs.isEmpty())
            return juce::Result::fail("This is not an Akai multi or it uses no programs.");
        for (int i = 0; i < programs.size() && ! stopped; ++i)
        {
            if (progress)
                progress((i + 1.0) / programs.size());
            const auto akp = findIgnoreCase(file.getParentDirectory(), programs[i] + ".akp");
            juce::MemoryBlock programData;
            if (akp == juce::File() || ! akp.loadFileAsData(programData))
            {
                missing.add(programs[i] + ".akp");
                continue;
            }
            readAkpZones(akp, programData, done, sink, extracted, stopped, missing);
        }
    }
    else
    {
        auto result = readAkpZones(file, data, done, sink, extracted, stopped, missing);
        if (result.failed())
            return result;
        if (progress)
            progress(1.0);
    }

    if (extracted == 0)
        return juce::Result::fail(missing.isEmpty() ? "The program has no samples."
                                                    : "The samples were not found next to the program: "
                                                      + missing.joinIntoString(", "));
    return juce::Result::ok();
}

//==============================================================================

juce::StringArray supportedExtensions()
{
    return { "gig", "dls", "sf2", "sfz", "adv", "adg", "multisample", "akp", "akm",
             "e4b", "e3b", "e3x", "esi", "exb", "ebl", "iso", "img", "hda",
             "dspreset", "dslibrary", "talsmpl", "xml", "zbp", "zbb", "xrni", "dwp", "dwb", "zmap",
             "sxt", "pti", "svz", "svd", "bin", "rom", "smp", "mpj", "nki", "nkm", "exs",
             "xpm", "xpj", "xty", "pgm", "kmp", "ksc", "korgmultisample", "krz", "k25", "k26",
             "gkh", "ede", "eda", "efe" };
}

juce::Result readInstrument(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress, ProgramChoice* choice)
{
    if (file.hasFileExtension("sf2"))          return readSf2(file, sink, progress);
    if (file.hasFileExtension("gig;dls"))      return readDlsOrGig(file, sink, progress);
    if (file.hasFileExtension("sfz"))          return readSfz(file, sink, progress);
    if (file.hasFileExtension("adv;adg"))      return readAbleton(file, sink, progress);
    if (file.hasFileExtension("multisample"))  return readBitwig(file, sink, progress);
    if (file.hasFileExtension("akp;akm"))      return readAkaiProgram(file, sink, progress);
    if (file.hasFileExtension("e4b;e3b;e3x;esi;exb;ebl")) return readEmu(file, sink, progress);
    if (file.hasFileExtension("dspreset;dslibrary")) return readDecentSampler(file, sink, progress);
    if (file.hasFileExtension("talsmpl"))      return readTalSampler(file, sink, progress);
    if (file.hasFileExtension("zbp;zbb"))      return readBliss(file, sink, progress);
    if (file.hasFileExtension("xrni"))         return readRenoise(file, sink, progress);
    if (file.hasFileExtension("dwp;dwb"))      return readDirectWave(file, sink, progress);
    if (file.hasFileExtension("zmap"))         return readOmnisphere(file, sink, progress);
    if (file.hasFileExtension("sxt"))          return readNnxt(file, sink, progress);
    if (file.hasFileExtension("pti"))          return readPolyend(file, sink, progress);
    if (file.hasFileExtension("svz;svd"))      return readZenCore(file, sink, progress);
    if (isSrJv80Rom(file))                     return readSrJv80(file, sink, progress, choice);
    if (file.hasFileExtension("bin;smp"))      return readSp404(file, sink, progress);
    if (file.hasFileExtension("mpj"))          return readMc707(file, sink, progress);
    if (file.hasFileExtension("nki;nkm"))      return readKontakt(file, sink, progress);
    if (file.hasFileExtension("exs"))          return readExs(file, sink, progress);
    if (file.hasFileExtension("xpm;xpj;xty;pgm")) return readMpc(file, sink, progress, choice);
    if (file.hasFileExtension("kmp;ksc"))      return readKorg(file, sink, progress, choice);
    if (file.hasFileExtension("korgmultisample")) return readKorgMultisample(file, sink, progress);
    if (file.hasFileExtension("krz;k25;k26"))  return readKurzweil(file, sink, progress, choice);
    if (file.hasFileExtension("gkh;ede;eda;efe")) return readEnsoniq(file, sink, progress, choice);
    if (file.hasFileExtension("xml"))
    {
        // A 1010music preset (<document>) or a Deluge synth or kit
        const auto head = file.loadFileAsString().substring(0, 4096);
        if (head.contains("<document") && head.contains("<session"))
            return readBlackbox(file, sink, progress);
        return readDeluge(file, sink, progress);
    }
    if (file.hasFileExtension("iso;img;hda"))
    {
        // Disk images: Roland S-7xx, Ensoniq, E-mu (EMU3 filesystem) or Akai S1000/S3000
        if (isRolandS700Disk(file))
            return readRolandS700(file, sink, progress, choice);
        if (isEnsoniqDisk(file))
            return readEnsoniq(file, sink, progress, choice);
        juce::FileInputStream in(file);
        uint8 magic[4] = {};
        if (in.openedOk() && in.read(magic, 4) == 4 && std::memcmp(magic, "EMU3", 4) == 0)
            return readEmu(file, sink, progress);
        return readAkaiS1000(file, sink, progress);
    }
    return juce::Result::fail("Unsupported instrument file.");
}

juce::Result writeSampleAsWav(const ExtractedSample& sample, const juce::File& destination)
{
    std::unordered_map<juce::String, juce::String> meta;
    if (sample.rootNote >= 0 || sample.loopStart >= 0)
    {
        int root = sample.rootNote >= 0 ? sample.rootNote : 60;
        int cents = sample.fineTuneCents;
        if (cents < 0) { --root; cents += 100; }   // the fraction is upwards only
        meta["MidiUnityNote"] = (juce::String(juce::jlimit(0, 127, root)));
        meta["MidiPitchFraction"] = (juce::String((juce::uint32) (cents / 100.0 * 4294967296.0)));
        meta["SamplePeriod"] = (juce::String((juce::uint32) juce::roundToInt(1.0e9 / sample.sampleRate)));
        if (sample.loopStart >= 0 && sample.loopEnd > sample.loopStart)
        {
            meta["NumSampleLoops"] = ("1");
            meta["Loop0Type"] = (juce::String(sample.loopType));
            meta["Loop0Start"] = (juce::String(sample.loopStart));
            meta["Loop0End"] = (juce::String(sample.loopEnd));
        }
        else
            meta["NumSampleLoops"] = ("0");
    }

    destination.deleteFile();
    std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream>(destination);
    if (! static_cast<juce::FileOutputStream*>(out.get())->openedOk())
        return juce::Result::fail("Could not write " + destination.getFullPathName());

    juce::WavAudioFormat wav;
    const int bits = sample.bitsPerSample > 16 ? 24 : 16;
    auto writer = wav.createWriterFor(out, juce::AudioFormatWriterOptions{}
                                               .withSampleRate(sample.sampleRate)
                                               .withNumChannels(sample.audio.getNumChannels())
                                               .withBitsPerSample(bits)
                                               .withMetadataValues(meta));
    if (writer == nullptr
        || ! writer->writeFromAudioSampleBuffer(sample.audio, 0, sample.audio.getNumSamples()))
        return juce::Result::fail("Could not write " + destination.getFullPathName());
    return juce::Result::ok();
}

} // namespace sampleworks::instruments
