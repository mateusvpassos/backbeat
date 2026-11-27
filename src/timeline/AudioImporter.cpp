#include "timeline/AudioImporter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bb::tl
{

namespace
{
    constexpr int chunkSize = 16384;

    ImportResult fail (const juce::String& message)
    {
        ImportResult r;
        r.error = message;
        return r;
    }

    juce::File uniqueTarget (const juce::File& dir, const juce::String& stem)
    {
        auto f = dir.getChildFile (stem + ".wav");
        for (int n = 2; f.exists(); ++n)
            f = dir.getChildFile (stem + " (" + juce::String (n) + ").wav");
        return f;
    }

    // Le n amostras (estereo; mono duplica) a partir de pos. Alem do fim: zeros.
    void readStereo (juce::AudioFormatReader& reader, juce::AudioBuffer<float>& scratch, juce::AudioBuffer<float>& out,
                     int offset, int n, juce::int64 pos)
    {
        const auto avail = (int) juce::jlimit<juce::int64> (0, n, reader.lengthInSamples - pos);
        if (avail > 0)
        {
            reader.read (&scratch, 0, avail, pos, true, true);
            const int right = (int) reader.numChannels > 1 ? 1 : 0;
            out.copyFrom (0, offset, scratch, 0, 0, avail);
            out.copyFrom (1, offset, scratch, right, 0, avail);
        }
        if (avail < n)
            for (int c = 0; c < 2; ++c)
                out.clear (c, offset + avail, n - avail);
    }
}

ImportResult convertToProjectWav (const juce::File& source, const juce::File& destDir, int projectRate,
                                  const std::function<bool (float)>& progress)
{
    if (! source.existsAsFile())
        return fail (L"Arquivo não encontrado.");
    if (projectRate <= 0 || ! destDir.createDirectory())
        return fail (L"Pasta de destino inválida.");

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));
    if (reader == nullptr || reader->numChannels == 0 || reader->sampleRate <= 0.0)
        return fail (L"Formato de áudio não suportado.");

    const auto temp = destDir.getNonexistentChildFile (".importando", ".tmp", false);
    std::unique_ptr<juce::AudioFormatWriter> writer;
    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (temp);
        if (auto* fos = dynamic_cast<juce::FileOutputStream*> (stream.get()); fos == nullptr || fos->failedToOpen())
            return fail (L"Não foi possível criar o arquivo na pasta do projeto.");
        juce::WavAudioFormat wav;
        writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                  .withSampleRate ((double) projectRate)
                                                  .withNumChannels (2)
                                                  .withBitsPerSample (24));
    }
    if (writer == nullptr)
    {
        temp.deleteFile();
        return fail (L"Não foi possível criar o WAV.");
    }

    const bool resample = std::abs (reader->sampleRate - (double) projectRate) > 1e-6;
    const double speed = reader->sampleRate / (double) projectRate;
    const auto total = reader->lengthInSamples;
    const auto expected = resample ? (juce::int64) std::llround ((double) total / speed) : total;

    juce::AudioBuffer<float> scratch ((int) reader->numChannels, chunkSize);
    bool cancelled = false, writeFailed = false;
    juce::int64 written = 0;

    if (! resample)
    {
        juce::AudioBuffer<float> buf (2, chunkSize);
        for (juce::int64 pos = 0; pos < total && ! cancelled && ! writeFailed; pos += chunkSize)
        {
            const auto n = (int) std::min<juce::int64> (chunkSize, total - pos);
            readStereo (*reader, scratch, buf, 0, n, pos);
            writeFailed = ! writer->writeFromAudioSampleBuffer (buf, 0, n);
            written += n;
            cancelled = progress && ! progress ((float) pos / (float) std::max<juce::int64> (1, total));
        }
    }
    else
    {
        juce::LagrangeInterpolator interp[2];
        juce::AudioBuffer<float> in (2, chunkSize * 2 + 8), out (2, chunkSize);
        int held = 0;               // amostras de entrada ainda nao consumidas
        juce::int64 readPos = 0;

        while (written < expected && ! cancelled && ! writeFailed)
        {
            // Garante entrada suficiente (alem do fim do arquivo entram zeros).
            while (held < chunkSize + 8)
            {
                readStereo (*reader, scratch, in, held, chunkSize, readPos);
                readPos += chunkSize;
                held += chunkSize;
                if (held + chunkSize > in.getNumSamples())
                    break;
            }

            const auto numOut = std::max (1, std::min ((int) std::min<juce::int64> (chunkSize, expected - written),
                                                       (int) ((held - 8) / speed)));
            int used = 0;
            for (int c = 0; c < 2; ++c)
                used = interp[c].process (speed, in.getReadPointer (c), out.getWritePointer (c), numOut);

            writeFailed = ! writer->writeFromAudioSampleBuffer (out, 0, numOut);
            written += numOut;

            held -= used;
            for (int c = 0; c < 2; ++c)
                std::memmove (in.getWritePointer (c), in.getReadPointer (c) + used, (size_t) held * sizeof (float));

            cancelled = progress && ! progress ((float) written / (float) std::max<juce::int64> (1, expected));
        }
    }

    writer.reset();   // fecha e grava o cabecalho
    if (cancelled || writeFailed)
    {
        temp.deleteFile();
        return fail (cancelled ? juce::String (L"Importação cancelada.") : juce::String (L"Falha ao gravar o WAV."));
    }

    const auto target = uniqueTarget (destDir, source.getFileNameWithoutExtension());
    if (! temp.moveFileTo (target))
    {
        temp.deleteFile();
        return fail (L"Não foi possível salvar o arquivo importado.");
    }

    ImportResult r;
    r.ok = true;
    r.file = target;
    r.length = (SamplePos) written;
    return r;
}

} // namespace bb::tl
