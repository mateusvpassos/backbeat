// Vários clipes de uma vez, cruzamento nos cortes, faixas separadas e MP3.
#include "TestHelpers.h"
#include "timeline/ClipEditing.h"
#include "timeline/ClipEnvelope.h"
#include "timeline/Mp3Encoder.h"
#include "timeline/TimelineExporter.h"

#include <cmath>

namespace bb
{

using namespace tl;

class ClipEditingTests final : public juce::UnitTest
{
public:
    ClipEditingTests() : juce::UnitTest ("Editar clipes", "Backbeat") {}

    static Clip clip (const char* id, SamplePos start, SamplePos length, SamplePos offset = 0, SamplePos fileLength = 100000)
    {
        Clip c;
        c.id = id;
        c.file = "a.wav";
        c.start = start;
        c.length = length;
        c.offset = offset;
        c.fileLength = fileLength;
        return c;
    }

    static Project three()
    {
        Project p;
        for (const char* n : { "A", "B", "C" })
            addTrack (p, {}, n);
        placeClip (p, p.tracks[0].id, clip ("a", 1000, 500));
        placeClip (p, p.tracks[0].id, clip ("x", 3000, 500));
        placeClip (p, p.tracks[1].id, clip ("b", 1200, 800));
        return p;
    }

    static juce::AudioBuffer<float> read (const juce::File& f)
    {
        juce::AudioFormatManager m;
        m.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (m.createReaderFor (f));
        juce::AudioBuffer<float> b;
        if (r != nullptr)
        {
            b.setSize (2, (int) r->lengthInSamples);
            r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
        }
        return b;
    }

    void runTest() override
    {
        beginTest ("Mover em grupo: mesma distancia, para na borda e sobrescreve so quem nao foi junto");
        {
            auto p = three();
            expect (moveClips (p, { "a", "b" }, 1700, 1));
            expectEquals ((int) p.tracks[0].clips.size(), 1);
            expect (findClip (p, "a")->start == 2700 && findClip (p, "b")->start == 2900);
            expect (p.tracks[1].clips[0].id == "a" && p.tracks[2].clips[0].id == "b");
            expect (moveClips (p, { "a", "b" }, -99999, 5));   // zero e última faixa
            expect (findClip (p, "a")->start == 0 && findClip (p, "b")->start == 200);
            expect (p.tracks[2].clips[0].id == "b");
            expect (! moveClips (p, { "a", "b" }, -10, 1));

            auto q = three();
            expect (moveClips (q, { "a" }, 1900, 0));   // 2900..3400 cobre o começo do x (3000..3500)
            expect (findClip (q, "x")->start == 3400 && findClip (q, "x")->offset == 400 && findClip (q, "x")->length == 100);
        }

        beginTest ("Copiar, colar e apagar");
        {
            auto p = three();
            const auto board = copyClips (p, { "b", "a" });
            expect (board.size() == 2 && clipboardLength (board) == 1000);
            const auto ids = pasteClips (p, board, 10000, 1);
            expectEquals ((int) ids.size(), 2);
            expect (findClip (p, ids[0])->start == 10000 && findClip (p, ids[1])->start == 10200);
            expect (p.tracks[1].clips.back().id == ids[0] && p.tracks[2].clips.back().id == ids[1]);
            expect (ids[0] != "a" && findClip (p, "a")->start == 1000);
            expect (pasteClips (p, board, 0, 2).empty() && p.tracks[2].clips.size() == 1);
            expect (deleteClips (p, { "a", ids[1] }) && findClip (p, "a") == nullptr && p.tracks[2].clips.empty());
            expect (! deleteClips (p, { "a" }) && firstTrackOf (p, { "b" }) == 1 && firstTrackOf (p, { "a" }) == -1);
        }

        beginTest ("Fades: limitados ao clipe e sem se cruzar");
        {
            auto p = three();
            expect (setClipFades (p, "a", 400, 400));
            expect (findClip (p, "a")->fadeIn == 400 && findClip (p, "a")->fadeOut == 100);
            expect (! setClipFades (p, "a", 400, 100));
        }

        beginTest ("Cortes: comeco/fim de arquivo e corte continuo intactos; corte no meio ganha 3 ms");
        {
            std::vector<Clip> whole { clip ("w", 0, 100000) };
            expect (soundingClip (whole, 0, 48000).envelope.isFlat());
            std::vector<Clip> split { clip ("l", 0, 5000), clip ("r", 5000, 95000, 5000) };
            expect (soundingClip (split, 0, 48000).envelope.isFlat() && soundingClip (split, 1, 48000).envelope.isFlat());
            split[1].start = 9000;   // moveu: os dois lados viram corte
            const auto l = soundingClip (split, 0, 48000), r = soundingClip (split, 1, 48000);
            expect (l.envelope.fadeOut == 144 && l.length == 5000);
            expect (r.start == 9000 - 144 && r.offset == 5000 - 144 && r.envelope.fadeIn == 144);
            expectEquals (r.envelope.at (144, r.length), 1.0f);   // a primeira amostra do clipe toca inteira
        }

        const auto dir = juce::File::createTempFile ("bb_editar");
        dir.createDirectory();

        beginTest ("Corte cruzado na exportacao: sem salto e sem buraco");
        {
            // Dois trechos do mesmo seno emendados fora de fase.
            juce::AudioBuffer<float> b (2, 48000);
            for (int i = 0; i < 48000; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    b.setSample (ch, i, 0.5f * std::sin ((float) i * 0.02f));
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> s = std::make_unique<juce::FileOutputStream> (dir.getChildFile ("a.wav"));
            wav.createWriterFor (s, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24))
                ->writeFromAudioSampleBuffer (b, 0, 48000);
            Project p;
            addTrack (p, {}, "A");
            placeClip (p, p.tracks[0].id, clip ("1", 0, 10000, 0, 48000));
            placeClip (p, p.tracks[0].id, clip ("2", 10000, 10000, 20150, 48000));
            expect (exportProject (p, dir, dir.getChildFile ("mix.wav"), 1.0f).ok);
            const auto out = read (dir.getChildFile ("mix.wav"));
            float jump = 0.0f;
            for (int i = 9000; i < 11000; ++i)
                jump = juce::jmax (jump, std::abs (out.getSample (0, i) - out.getSample (0, i - 1)));
            expect (jump < 0.03f, "salto " + juce::String (jump));   // o seno anda 0,01 por amostra
        }

        beginTest ("Uma faixa por arquivo: mesmo tamanho, mudas fora, soma = mixagem, todas abaixam igual");
        {
            testing::writeConstantWav (dir.getChildFile ("b.wav"), 2, 4000, 0.4f, 0.4f, 48000.0);
            Project p;
            for (const char* n : { "Voz: 1?", "Baixo", "Muda" })
            {
                const auto id = addTrack (p, {}, n);
                auto c = clip ("c", 0, 4000, 0, 4000);
                c.id = n;
                c.file = "b.wav";
                placeClip (p, id, c);
            }
            p.tracks[1].clips[0].start = 2000;
            p.tracks[2].mute = true;
            const auto folder = dir.getChildFile ("faixas");
            auto r = exportTracks (p, dir, folder);
            expect (r.ok && r.tracksUsed == 2, r.error);
            const auto one = read (folder.getChildFile ("01 Voz 1.wav")), two = read (folder.getChildFile ("02 Baixo.wav"));
            expect (one.getNumSamples() == 6000 && two.getNumSamples() == 6000);
            expectEquals (folder.getNumberOfChildFiles (juce::File::findFiles), 2);
            if (one.getNumSamples() == 6000 && two.getNumSamples() == 6000)
            {
                expectWithinAbsoluteError (one.getSample (0, 3000), 0.4f, 1.0e-4f);
                expectEquals (one.getSample (0, 5000), 0.0f);
                expectWithinAbsoluteError (two.getSample (0, 5000), 0.4f, 1.0e-4f);
            }
            p.tracks[0].clips[0].gainDb = 12.0f;   // 1,6: passa de 0 dBFS
            r = exportTracks (p, dir, folder);
            const auto loud = read (folder.getChildFile ("01 Voz 1.wav")), soft = read (folder.getChildFile ("02 Baixo.wav"));
            expect (r.ok && r.appliedGain < 1.0f && loud.getMagnitude (0, 6000) < 1.0f);
            if (loud.getNumSamples() == 6000 && soft.getNumSamples() == 6000)
                expectWithinAbsoluteError (loud.getSample (0, 1000) / soft.getSample (0, 5000), juce::Decibels::decibelsToGain (12.0f), 0.01f);
        }

        beginTest ("MP3 pelo Windows: abre de volta com a duracao e o volume certos; cancelar apaga");
        {
            const auto mp3 = dir.getChildFile ("mix.mp3");
            juce::String error;
            if (! encodeMp3 (dir.getChildFile ("a.wav"), mp3, error))
            {
                expect (false, error);
            }
            else
            {
                const auto b = read (mp3);
                expect (b.getNumSamples() > 47000 && b.getNumSamples() < 52000, juce::String (b.getNumSamples()));
                if (b.getNumSamples() > 30000)
                    expectWithinAbsoluteError (b.getRMSLevel (0, 10000, 20000), 0.5f / std::sqrt (2.0f), 0.02f);
            }
            expect (! encodeMp3 (dir.getChildFile ("a.wav"), mp3, error, [] (float) { return false; }) && error.isEmpty() && ! mp3.exists());
        }
        dir.deleteRecursively();
    }
};

static ClipEditingTests clipEditingTests;

} // namespace bb
