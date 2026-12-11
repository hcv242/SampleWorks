/*
  ==============================================================================

    LegacyAudioFormat.cpp
    SampleWorks (based on WaveEdit by ZQ SFX)
    Copyright (C) 2025 ZQ SFX

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

  ==============================================================================
*/

#include "LegacyAudioFormat.h"
#include "../Utils/Settings.h"

#if SAMPLEWORKS_HAVE_SNDFILE
 #include <sndfile.h>
#endif

namespace sampleworks
{

juce::StringArray legacyAudioExtensions()
{
   #if SAMPLEWORKS_HAVE_SNDFILE
    return { "voc", "au", "snd", "iff", "8svx", "svx", "sd2", "caf", "w64", "rf64",
             "avr", "wve", "paf", "sds", "xi", "sf", "ircam", "nist", "sph", "htk",
             "mat", "mat4", "mat5", "pvf", "aifc", "vox" };
   #else
    return {};
   #endif
}

double voxSampleRate()
{
    const double rate = static_cast<double>(
        Settings::getInstance().getSetting("import.voxSampleRate", 8000.0));
    return rate >= 1000.0 && rate <= 192000.0 ? rate : 8000.0;
}

#if SAMPLEWORKS_HAVE_SNDFILE

namespace
{
    SNDFILE* openWithSndfile(const juce::File& file, SF_INFO& info)
    {
        info = {};

        // Headerless Dialogic/OKI ADPCM: libsndfile needs to be told what it is.
        if (file.hasFileExtension("vox"))
        {
            info.format     = SF_FORMAT_RAW | SF_FORMAT_VOX_ADPCM;
            info.channels   = 1;
            info.samplerate = juce::roundToInt(voxSampleRate());
        }

       #if JUCE_WINDOWS
        return sf_wchar_open(file.getFullPathName().toWideCharPointer(), SFM_READ, &info);
       #else
        return sf_open(file.getFullPathName().toRawUTF8(), SFM_READ, &info);
       #endif
    }

    /** Bits per sample of the file's own encoding (for the info line and as
        the default bit depth when it is saved as WAV). */
    unsigned int bitsFor(int format)
    {
        switch (format & SF_FORMAT_SUBMASK)
        {
            case SF_FORMAT_PCM_S8: case SF_FORMAT_PCM_U8:
            case SF_FORMAT_ULAW:   case SF_FORMAT_ALAW:     return 8;
            case SF_FORMAT_PCM_24:                          return 24;
            case SF_FORMAT_PCM_32: case SF_FORMAT_FLOAT:    return 32;
            case SF_FORMAT_DOUBLE:                          return 64;
            default:                                        return 16;
        }
    }

    class LegacyReader final : public juce::AudioFormatReader
    {
    public:
        LegacyReader(juce::InputStream* in, SNDFILE* f, const SF_INFO& info)
            : juce::AudioFormatReader(in, "Legacy audio file"), m_file(f)
        {
            sampleRate            = info.samplerate;
            numChannels           = static_cast<unsigned int>(info.channels);
            lengthInSamples       = info.frames;
            bitsPerSample         = bitsFor(info.format);
            usesFloatingPointData = true;   // sf_readf_float fills floats
        }

        ~LegacyReader() override { sf_close(m_file); }

        bool readSamples(int* const* destChannels, int numDestChannels,
                         int startOffsetInDestBuffer, juce::int64 startSampleInFile,
                         int numSamples) override
        {
            const int channels = static_cast<int>(numChannels);
            auto clearFrom = [&](int done)
            {
                for (int ch = 0; ch < numDestChannels; ++ch)
                    if (destChannels[ch] != nullptr)
                        juce::FloatVectorOperations::clear(
                            reinterpret_cast<float*>(destChannels[ch]) + startOffsetInDestBuffer + done,
                            numSamples - done);
            };

            if (startSampleInFile < 0 || startSampleInFile >= lengthInSamples
                || sf_seek(m_file, startSampleInFile, SEEK_SET) < 0)
            {
                clearFrom(0);
                return true;
            }

            int done = 0;
            while (done < numSamples)
            {
                const int chunk = juce::jmin(numSamples - done, kChunkFrames);
                m_interleaved.resize(static_cast<size_t>(chunk * channels));
                const auto got = static_cast<int>(sf_readf_float(m_file, m_interleaved.data(), chunk));
                if (got <= 0)
                    break;

                for (int ch = 0; ch < numDestChannels; ++ch)
                {
                    if (destChannels[ch] == nullptr)
                        continue;
                    auto* dest = reinterpret_cast<float*>(destChannels[ch]) + startOffsetInDestBuffer + done;
                    if (ch >= channels)
                    {
                        juce::FloatVectorOperations::clear(dest, got);
                        continue;
                    }
                    for (int i = 0; i < got; ++i)
                        dest[i] = m_interleaved[static_cast<size_t>(i * channels + ch)];
                }
                done += got;
            }

            if (done < numSamples)
                clearFrom(done);
            return true;
        }

    private:
        static constexpr int kChunkFrames = 4096;
        SNDFILE* m_file;
        std::vector<float> m_interleaved;
    };

    class LegacyAudioFormat final : public juce::AudioFormat
    {
    public:
        LegacyAudioFormat()
            : juce::AudioFormat("Legacy audio (libsndfile)", extensionsWithDots()) {}

        juce::Array<int> getPossibleSampleRates() override { return {}; }
        juce::Array<int> getPossibleBitDepths() override  { return {}; }
        bool canDoStereo() override { return true; }
        bool canDoMono() override   { return true; }

        juce::AudioFormatReader* createReaderFor(juce::InputStream* in,
                                                 bool deleteStreamIfOpeningFails) override
        {
            // libsndfile opens the file by path; every reader SampleWorks
            // creates for a document comes from a file (AudioFormatManager /
            // AudioThumbnail use FileInputStream).
            auto* fileStream = dynamic_cast<juce::FileInputStream*>(in);
            SNDFILE* f = nullptr;
            SF_INFO info {};
            if (fileStream != nullptr)
                f = openWithSndfile(fileStream->getFile(), info);

            if (f == nullptr || info.channels <= 0 || info.frames <= 0 || info.samplerate <= 0)
            {
                if (f != nullptr)
                    sf_close(f);
                if (deleteStreamIfOpeningFails)
                    delete in;
                return nullptr;
            }
            return new LegacyReader(in, f, info);
        }

        std::unique_ptr<juce::AudioFormatWriter> createWriterFor(
            std::unique_ptr<juce::OutputStream>&, const juce::AudioFormatWriterOptions&) override
        {
            return nullptr;   // read only: edits are saved as WAV/AIFF/FLAC/...
        }

        using juce::AudioFormat::createWriterFor;

    private:
        static juce::StringArray extensionsWithDots()
        {
            juce::StringArray result;
            for (const auto& e : legacyAudioExtensions())
                result.add("." + e);
            return result;
        }
    };
}

void registerLegacyFormats(juce::AudioFormatManager& manager)
{
    manager.registerFormat(new LegacyAudioFormat(), false);
}

#else

void registerLegacyFormats(juce::AudioFormatManager&) {}

#endif

} // namespace sampleworks
