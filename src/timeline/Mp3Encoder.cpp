#include "timeline/Mp3Encoder.h"

#include <juce_audio_formats/juce_audio_formats.h>

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#pragma comment (lib, "mfplat.lib")
#pragma comment (lib, "mfreadwrite.lib")
#pragma comment (lib, "mfuuid.lib")

namespace bb::tl
{

namespace
{
    using Microsoft::WRL::ComPtr;

    struct MediaFoundation
    {
        const HRESULT com = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
        const HRESULT started = MFStartup (MF_VERSION, MFSTARTUP_LITE);
        ~MediaFoundation()
        {
            if (SUCCEEDED (started))
                MFShutdown();
            if (SUCCEEDED (com))
                CoUninitialize();
        }
    };

    HRESULT openWriter (const juce::File& file, UINT32 rate, ComPtr<IMFSinkWriter>& writer, DWORD& stream)
    {
        ComPtr<IMFMediaType> out, in;
        HRESULT hr = MFCreateSinkWriterFromURL (file.getFullPathName().toWideCharPointer(), nullptr, nullptr, &writer);
        if (SUCCEEDED (hr)) hr = MFCreateMediaType (&out);
        if (SUCCEEDED (hr)) hr = out->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        if (SUCCEEDED (hr)) hr = out->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_MP3);
        if (SUCCEEDED (hr)) hr = out->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        if (SUCCEEDED (hr)) hr = out->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
        if (SUCCEEDED (hr)) hr = out->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 320000 / 8);
        if (SUCCEEDED (hr)) hr = writer->AddStream (out.Get(), &stream);
        if (SUCCEEDED (hr)) hr = MFCreateMediaType (&in);
        if (SUCCEEDED (hr)) hr = in->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        if (SUCCEEDED (hr)) hr = in->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
        if (SUCCEEDED (hr)) hr = in->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        if (SUCCEEDED (hr)) hr = in->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
        if (SUCCEEDED (hr)) hr = in->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        if (SUCCEEDED (hr)) hr = in->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        if (SUCCEEDED (hr)) hr = in->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * 4);
        if (SUCCEEDED (hr)) hr = writer->SetInputMediaType (stream, in.Get(), nullptr);
        if (SUCCEEDED (hr)) hr = writer->BeginWriting();
        return hr;
    }
}

bool encodeMp3 (const juce::File& wav, const juce::File& mp3, juce::String& error, const std::function<bool (float)>& progress)
{
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (new juce::FileInputStream (wav), true));
    if (reader == nullptr)
    {
        error = L"Não foi possível ler " + wav.getFileName() + ".";
        return false;
    }
    const auto rate = (UINT32) juce::roundToInt (reader->sampleRate);
    if (rate != 44100 && rate != 48000)
    {
        error = L"MP3 só em 44,1 ou 48 kHz (este projeto está em " + juce::String ((int) rate) + " Hz).";
        return false;
    }

    const MediaFoundation mf;
    ComPtr<IMFSinkWriter> writer;
    DWORD stream = 0;
    mp3.deleteFile();
    HRESULT hr = SUCCEEDED (mf.started) ? openWriter (mp3, rate, writer, stream) : mf.started;

    constexpr int chunk = 8192;
    juce::AudioBuffer<float> audio (2, chunk);
    juce::Random dither;
    for (juce::int64 pos = 0; SUCCEEDED (hr) && pos < reader->lengthInSamples; pos += chunk)
    {
        const int n = (int) juce::jmin<juce::int64> (chunk, reader->lengthInSamples - pos);
        reader->read (&audio, 0, n, pos, true, true);
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        BYTE* bytes = nullptr;
        const DWORD size = (DWORD) n * 4;
        hr = MFCreateMemoryBuffer (size, &buffer);
        if (SUCCEEDED (hr)) hr = buffer->Lock (&bytes, nullptr, nullptr);
        if (SUCCEEDED (hr))
        {
            auto* out = reinterpret_cast<juce::int16*> (bytes);
            for (int i = 0; i < n; ++i)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float noise = dither.nextFloat() - dither.nextFloat();
                    *out++ = (juce::int16) juce::jlimit (-32768, 32767, juce::roundToInt (audio.getSample (ch, i) * 32767.0f + noise));
                }
            hr = buffer->Unlock();
        }
        if (SUCCEEDED (hr)) hr = buffer->SetCurrentLength (size);
        if (SUCCEEDED (hr)) hr = MFCreateSample (&sample);
        if (SUCCEEDED (hr)) hr = sample->AddBuffer (buffer.Get());
        if (SUCCEEDED (hr)) hr = sample->SetSampleTime (pos * 10000000 / rate);
        if (SUCCEEDED (hr)) hr = sample->SetSampleDuration ((LONGLONG) n * 10000000 / rate);
        if (SUCCEEDED (hr)) hr = writer->WriteSample (stream, sample.Get());
        if (SUCCEEDED (hr) && progress && ! progress ((float) pos / (float) reader->lengthInSamples))
        {
            writer.Reset();
            mp3.deleteFile();
            error = {};
            return false;
        }
    }
    if (SUCCEEDED (hr)) hr = writer->Finalize();
    writer.Reset();
    if (FAILED (hr))
    {
        mp3.deleteFile();
        error = L"O Windows não conseguiu criar o MP3 (código " + juce::String::toHexString ((int) hr) + ").";
        return false;
    }
    return true;
}

} // namespace bb::tl
