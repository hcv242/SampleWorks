/*
  ==============================================================================

    InstrumentReaders.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    The GigaStudio, DLS, SoundFont 2 and Akai S1000/S3000 readers are C++
    ports of the corresponding parts of ConvertWithMoss by Jürgen Moßgraber
    (https://github.com/git-moss/ConvertWithMoss, LGPL-3.0): file/gig/GigFile,
    GigSample, GigDecompressor, GigChunk; file/sf2; format/akai/diskformat and
    format/akai/s1000. Only what is needed to take the samples out is ported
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
                // sFineTune is applied on playback (1/65536 semitone), so
                // the recording is that much the other way
                s.fineTuneCents = -juce::roundToInt(s16(d.data() + 6) / 65536.0 * 100.0);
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
        return juce::Result::fail("This is not an Akai S1000/S3000 disk image.");

    uint8 head[8];
    img.bytes(0, head, 8);
    uint8 iso[5];
    img.bytes(0x8001, iso, 5);
    if (head[0] != 0 || std::memcmp(iso, "CD001", 5) == 0)
        return juce::Result::fail("This is not an Akai S1000/S3000 disk image "
                                  "(only S1000/S3000 hard-disk and CD images can be opened).");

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

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    registerLegacyFormats(formats);

    const auto defaultPath = control.count("default_path") != 0 ? control["default_path"] : juce::String();
    std::set<juce::String> done;
    int extracted = 0;
    juce::StringArray missing;
    for (size_t r = 0; r < regions.size(); ++r)
    {
        if (progress)
            progress((double) (r + 1) / (double) regions.size());
        auto& op = regions[r];
        auto samplePath = op.count("sample") != 0 ? op["sample"] : juce::String();
        if (samplePath.isEmpty() || samplePath.startsWith("*"))   // *sine etc. are generators
            continue;
        samplePath = (defaultPath + samplePath).replaceCharacter('\\', '/');
        const auto sampleFile = juce::File::isAbsolutePath(samplePath)
                                  ? juce::File(samplePath)
                                  : file.getParentDirectory().getChildFile(samplePath);
        const auto key = sampleFile.getFullPathName();
        if (done.count(key) != 0)
            continue;
        done.insert(key);

        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(sampleFile));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->lengthInSamples > kMaxSampleBytes / 4)
        {
            missing.add(sampleFile.getFileName());
            continue;
        }

        ExtractedSample s;
        s.name = sampleFile.getFileNameWithoutExtension();
        s.sampleRate = reader->sampleRate;
        s.bitsPerSample = (int) reader->bitsPerSample == 24 || reader->usesFloatingPointData ? 24 : 16;
        s.audio.setSize((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read(&s.audio, 0, (int) reader->lengthInSamples, 0, true, true);

        // The file's own root note and loop, then what the SFZ says
        const auto& meta = reader->metadataValues;
        if (meta.containsKey("MidiUnityNote")) s.rootNote = meta["MidiUnityNote"].getIntValue();
        if (meta["NumSampleLoops"].getIntValue() > 0)
        {
            s.loopStart = meta["Loop0Start"].getIntValue();
            s.loopEnd = meta["Loop0End"].getIntValue();
        }
        auto value = [&](std::initializer_list<const char*> names) -> juce::String
        {
            for (auto* nm : names)
                if (op.count(nm) != 0)
                    return op[nm];
            return {};
        };
        const auto keycenter = value({ "pitch_keycenter", "key" });
        if (keycenter.isNotEmpty() && parseSfzNote(keycenter) >= 0)
            s.rootNote = parseSfzNote(keycenter);
        // tune is applied on playback: the recording is off the other way
        if (auto tune = value({ "tune" }); tune.isNotEmpty())
            s.fineTuneCents = juce::jlimit(-99, 99, -tune.getIntValue());
        const auto loopStart = value({ "loop_start", "loopstart" });
        const auto loopEnd = value({ "loop_end", "loopend" });
        if (loopStart.isNotEmpty() && loopEnd.isNotEmpty())
        {
            s.loopStart = loopStart.getIntValue();
            s.loopEnd = loopEnd.getIntValue();
        }
        const auto mode = value({ "loop_mode", "loopmode" });
        if (mode == "no_loop" || mode == "one_shot")
            s.loopStart = s.loopEnd = -1;
        if (s.loopEnd >= s.audio.getNumSamples() || s.loopStart < 0 || s.loopStart >= s.loopEnd)
            s.loopStart = s.loopEnd = -1;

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

juce::StringArray supportedExtensions()
{
    return { "gig", "dls", "sf2", "sfz", "iso", "img" };
}

juce::Result readInstrument(const juce::File& file, const SampleSink& sink, const ProgressCallback& progress)
{
    if (file.hasFileExtension("sf2"))          return readSf2(file, sink, progress);
    if (file.hasFileExtension("gig;dls"))      return readDlsOrGig(file, sink, progress);
    if (file.hasFileExtension("sfz"))          return readSfz(file, sink, progress);
    if (file.hasFileExtension("iso;img"))      return readAkaiS1000(file, sink, progress);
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
