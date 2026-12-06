// InstrumentRack sem VST3: fábrica falsa conta os plugins abertos e destruídos.

#include <juce_core/juce_core.h>

#include "engine/InstrumentRack.h"
#include "instruments/DrumKitInstrument.h"
#include "instruments/SonsInstrument.h"
#include "ui/ShellModel.h"
#include "TestHelpers.h"
#include "timeline/ProjectEditor.h"
#include "timeline/ProjectJson.h"
#include "timeline/ProjectSession.h"

namespace bb
{

namespace
{
    using namespace tl;

    // Instrumento da faixa (cada faixa de teste tem o seu).
    Instrument& instOf (Project& p, const juce::String& trackId) { return *trackInstrument (p, *findTrack (p, trackId)); }
    const Instrument& instOf (const Project& p, const juce::String& trackId) { return *trackInstrument (p, *findTrack (p, trackId)); }

    struct Counters
    {
        int created = 0, destroyed = 0;
        juce::StringArray opened;      // caminhos pedidos à fábrica
        juce::String lastStateSet;     // estado aplicado ao abrir
    };

    class FakeInstrument final : public juce::AudioPluginInstance
    {
    public:
        FakeInstrument (Counters& c, const juce::String& n)
            : juce::AudioPluginInstance (BusesProperties().withOutput ("Saida", juce::AudioChannelSet::stereo(), true)),
              counters (c), name (n)
        {
            ++counters.created;
        }
        ~FakeInstrument() override { ++counters.destroyed; }

        void fillInPluginDescription (juce::PluginDescription& d) const override { d.name = name; d.isInstrument = true; }
        const juce::String getName() const override { return name; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { b.clear(); }
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock& m) override { m.append (state.toRawUTF8(), state.getNumBytesAsUTF8()); }
        void setStateInformation (const void* data, int size) override
        {
            state = juce::String::fromUTF8 ((const char*) data, size);
            counters.lastStateSet = state;
        }

        juce::String state;

    private:
        Counters& counters;
        juce::String name;
    };

    InstrumentRack::Factory fakeFactory (Counters& c)
    {
        return [&c] (const juce::File& f, juce::String& error) -> std::unique_ptr<juce::AudioPluginInstance>
        {
            c.opened.add (f.getFullPathName());
            if (f.getFileName().startsWith ("quebrado"))
            {
                error = "falhou";
                return nullptr;
            }
            return std::make_unique<FakeInstrument> (c, f.getFileNameWithoutExtension());
        };
    }

    juce::String base64Of (const juce::String& text)
    {
        juce::MemoryBlock m (text.toRawUTF8(), text.getNumBytesAsUTF8());
        return m.toBase64Encoding();
    }

    juce::String pluginPath (const char* name)
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name).getFullPathName();
    }

    Project withInstrument (const juce::String& path, juce::String* id = nullptr)
    {
        Project p;
        const auto t = addTrack (p, instrumentSource ("pc"), "Bateria");
        instOf (p, t).plugin.path = path;
        if (id != nullptr)
            *id = t;
        return p;
    }
}

class InstrumentRackTests final : public juce::UnitTest
{
public:
    InstrumentRackTests() : juce::UnitTest ("Instrumentos (rack)", "engine") {}

    void runTest() override
    {
        const auto data = juce::File::createTempFile ("bb-rack");
        data.createDirectory();

        beginTest ("faixa sem plugin: nada carrega e nada falha");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            rack.sync (withInstrument ({}));
            rack.loadAllPending();
            expectEquals (c.opened.size(), 0);
            expect (! rack.isLoaded (0));
            expect (rack.loadError (0).isEmpty());
            expect (! rack.isLoading());
        }

        beginTest ("mesmo caminho em duas chamadas: carrega uma vez, com o estado salvo");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            auto p = withInstrument (pluginPath ("Kit.vst3"));
            instOf (p, p.tracks[0].id).plugin.stateBase64 = base64Of ("kit 1");

            rack.sync (p);
            expect (rack.isLoading());
            expectEquals (rack.loadingName(), juce::String ("Kit"));
            expect (! rack.isLoaded (0), "carrega so no loadNext");
            rack.loadAllPending();
            rack.sync (p);
            rack.loadAllPending();

            expectEquals (c.opened.size(), 1);
            expect (rack.isLoaded (0));
            expectEquals (rack.pluginName (0), juce::String ("Kit"));
            expectEquals (c.lastStateSet, juce::String ("kit 1"));
            expectEquals (rack.captureState (0), base64Of ("kit 1"));
        }

        beginTest ("trocar o caminho descarrega o antigo fora do audio e carrega o novo");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            auto p = withInstrument (pluginPath ("A.vst3"));
            rack.sync (p);
            rack.loadAllPending();

            instOf (p, p.tracks[0].id).plugin.path = pluginPath ("B.vst3");
            rack.sync (p);
            expectEquals (c.destroyed, 1, "antigo destruido no sync");
            expect (engine.getInstrumentPlugin (0) == nullptr);
            rack.loadAllPending();
            expect (engine.getInstrumentPlugin (0) != nullptr);   // o novo (o endereco pode repetir o do antigo)
            expectEquals (rack.pluginName (0), juce::String ("B"));
            expectEquals (c.opened.size(), 2);
        }

        beginTest ("apagar o instrumento descarrega; mudar de lugar nao recarrega");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            Project p;
            const auto a = addTrack (p, instrumentSource ("pc"), "A");
            const auto b = addTrack (p, instrumentSource ("pc"), "B");
            instOf (p, a).plugin.path = pluginPath ("A.vst3");
            instOf (p, b).plugin.path = pluginPath ("B.vst3");
            rack.sync (p);
            rack.loadAllPending();
            auto* pluginB = engine.getInstrumentPlugin (1);
            expectEquals (c.created, 2);

            removeTrack (p, a);   // o instrumento A continua no projeto: segue carregado
            rack.sync (p);
            expectEquals (c.destroyed, 0, "apagar a faixa nao apaga o instrumento");
            removeInstrument (p, p.instruments[0].id);   // B vai para o canal 0
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.created, 2, "B nao reabre");
            expectEquals (c.destroyed, 1);
            expect (engine.getInstrumentPlugin (0) == pluginB);
            expect (engine.getInstrumentPlugin (1) == nullptr);

            removeInstrument (p, p.instruments[0].id);
            rack.sync (p);
            expectEquals (c.destroyed, 2);
            expect (! rack.isLoaded (0));
        }

        beginTest ("falha ao abrir: erro por slot e sem nova tentativa para o mesmo caminho");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            const auto p = withInstrument (pluginPath ("quebrado.vst3"));
            rack.sync (p);
            rack.loadAllPending();
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.opened.size(), 1);
            expect (! rack.isLoaded (0));
            expectEquals (rack.loadError (0), juce::String ("falhou"));
        }

        beginTest ("captureStates poe o estado no projeto sem desfazer");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String id;
            ProjectEditor ed;
            ed.reset (withInstrument (pluginPath ("Kit.vst3"), &id));
            rack.sync (ed.project());
            rack.loadAllPending();
            auto* fake = dynamic_cast<FakeInstrument*> (engine.getInstrumentPlugin (0));
            expect (fake != nullptr);
            if (fake != nullptr)
                fake->state = "kit novo";

            rack.captureStates (ed);
            expectEquals (instOf (ed.project(), ed.project().tracks[0].id).plugin.stateBase64, base64Of ("kit novo"));
            expect (! ed.canUndo());
        }

        beginTest ("estado ao vivo: apagar e desfazer, trocar/desfazer/refazer voltam com o estado mexido");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            const auto tweak = [&engine] (int slot, const juce::String& state)
            {
                if (auto* f = dynamic_cast<FakeInstrument*> (engine.getInstrumentPlugin (slot)))
                    f->state = state;
            };
            juce::String id;
            ProjectEditor ed;
            ed.reset (withInstrument (pluginPath ("A.vst3"), &id));
            rack.sync (ed.project());
            rack.loadAllPending();
            tweak (0, "A mexido");

            const auto instrumentId = instOf (ed.project(), id).id;
            expect (ed.apply ("apagar", [&] (Project& pr) { return removeInstrument (pr, instrumentId); }));
            rack.sync (ed.project());
            expect (ed.undo());
            rack.sync (ed.project());
            rack.loadAllPending();
            expectEquals (c.lastStateSet, juce::String ("A mexido"));

            expect (ed.apply ("Trocar instrumento", [&] (Project& pr)
            {
                instOf (pr, id).plugin.path = pluginPath ("B.vst3");
                instOf (pr, id).plugin.stateBase64 = {};
                return true;
            }));
            rack.sync (ed.project());
            rack.loadAllPending();
            tweak (0, "B mexido");
            expect (ed.undo());
            rack.sync (ed.project());
            rack.loadAllPending();
            expectEquals (rack.pluginName (0), juce::String ("A"));
            expectEquals (c.lastStateSet, juce::String ("A mexido"));
            expect (ed.redo());
            rack.sync (ed.project());
            rack.loadAllPending();
            expectEquals (rack.pluginName (0), juce::String ("B"));
            expectEquals (c.lastStateSet, juce::String ("B mexido"));
        }

        beginTest ("forgetLiveStates: trocar de projeto esquece o estado ao vivo guardado");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String id;
            ProjectEditor ed;
            auto p = withInstrument (pluginPath ("A.vst3"), &id);
            instOf (p, id).plugin.stateBase64 = base64Of ("do projeto");
            ed.reset (p);
            rack.sync (ed.project());
            rack.loadAllPending();
            if (auto* f = dynamic_cast<FakeInstrument*> (engine.getInstrumentPlugin (0)))
                f->state = "A mexido";

            expect (ed.apply ("apagar", [&] (Project& pr) { return removeTrack (pr, id); }));
            rack.sync (ed.project());   // guarda "A mexido" no cache
            rack.forgetLiveStates();   // como o app: antes do reset do editor para o outro projeto
            ed.reset (p);               // outro projeto com a mesma faixa (mesmo id e caminho)
            rack.sync (ed.project());
            rack.loadAllPending();
            expectEquals (c.lastStateSet, juce::String ("do projeto"));
        }

        beginTest ("mappingFor: perfil vazio ou inexistente = identidade; perfil pelo nome");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            profiles.loadOrCreate ({});   // cria o perfil padrao (Nexus GM)
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            const auto identity = MappingTable::identity();
            const auto same = [] (const MappingTable& x, const MappingTable& y) { return std::memcmp (&x, &y, sizeof (x)) == 0; };
            expect (same (rack.mappingFor (0, {}), identity));
            expect (same (rack.mappingFor (0, "nao existe"), identity));
            const auto profileName = MappingProfile::defaultNexusGm().name;
            expect (same (rack.mappingFor (0, profileName), MappingProfile::defaultNexusGm().compile()));
        }

        beginTest ("catalogFor: SSD5 usa o kit; outros plugins, General MIDI");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            expect (rack.catalogFor (pluginPath ("SSDSampler5.vst3")).isSsd5);
            expect (! rack.catalogFor (pluginPath ("Outro.vst3")).isSsd5);
            expect (! rack.catalogFor ({}).isSsd5);
        }

        beginTest ("builtin:sons carrega sem PluginHost; preset e knobs voltam por salvar/reler o projeto");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            auto p = withInstrument ("builtin:sons");
            expect (isBuiltinPath ("builtin:sons") && isBuiltinPath ("builtin:bateria") && ! isBuiltinPath (pluginPath ("x.vst3")));

            rack.sync (p);
            expectEquals (rack.loadingName(), juce::String ("Sons Backbeat"));
            rack.loadAllPending();
            expectEquals (c.opened.size(), 0);
            expect (rack.isLoaded (0) && rack.loadError (0).isEmpty());
            auto* sons = dynamic_cast<inst::SonsInstrument*> (engine.getInstrumentPlugin (0));
            expect (sons != nullptr);
            if (sons == nullptr)
                return;
            inst::Knobs k;
            k.cutoff = .8f; k.delay = .55f;
            sons->setPreset ("strings");
            sons->setKnobs (k);

            ProjectEditor editor;
            editor.reset (p);
            rack.captureStates (editor);
            juce::String error;
            Project reread;
            expect (fromVar (toVar (editor.project()), reread, error), error);
            expectEquals (instOf (reread, reread.tracks[0].id).plugin.path, juce::String ("builtin:sons"));

            AudioEngine engine2;
            InstrumentRack rack2 (engine2, profiles, fakeFactory (c));
            rack2.sync (reread);
            rack2.loadAllPending();
            auto* again = dynamic_cast<inst::SonsInstrument*> (engine2.getInstrumentPlugin (0));
            expect (again != nullptr);
            if (again != nullptr)
            {
                expectEquals (again->getPresetId(), juce::String ("strings"));
                expectWithinAbsoluteError (again->getKnobs().cutoff, .8f, 1e-6f);
                expectWithinAbsoluteError (again->getKnobs().delay, .55f, 1e-6f);
            }
            expectEquals (c.opened.size(), 0);
        }

        beginTest ("som escolhido no menu da faixa vence o estado ao vivo guardado (forgetLiveState) e o pendente");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String id;
            ProjectEditor ed;
            ed.reset (withInstrument ("builtin:sons", &id));
            rack.sync (ed.project());
            rack.loadAllPending();
            if (auto* s = dynamic_cast<inst::SonsInstrument*> (engine.getInstrumentPlugin (0)))
                s->setPreset ("strings");

            // troca para um VST3: o Sons ao vivo ("strings") fica guardado no cache
            expect (ed.apply ("Trocar instrumento", [&] (Project& pr)
            {
                instOf (pr, id).plugin.path = pluginPath ("A.vst3");
                instOf (pr, id).plugin.stateBase64 = {};
                return true;
            }));
            rack.sync (ed.project());
            rack.loadAllPending();

            const auto chooseFlute = [&]
            {
                return ed.apply ("Trocar instrumento", [&] (Project& pr)
                {
                    instOf (pr, id).plugin.path = "builtin:sons";
                    instOf (pr, id).plugin.stateBase64 = inst::SonsInstrument::presetStateBase64 ("flute");
                    return true;
                });
            };
            rack.forgetLiveState (instOf (ed.project(), id).id, "builtin:sons");   // chave = id do instrumento
            expect (chooseFlute());
            rack.sync (ed.project());
            rack.loadAllPending();
            auto* sons = dynamic_cast<inst::SonsInstrument*> (engine.getInstrumentPlugin (0));
            expect (sons != nullptr && sons->getPresetId() == "flute", "o som escolhido vence o cache");
            if (sons != nullptr)
                expectWithinAbsoluteError (sons->getKnobs().cutoff, inst::Knobs().cutoff, 1e-6f);

            // sem esquecer o cache, o estado ao vivo ("flute", que acabou de sair) venceria o do projeto
            expect (ed.undo());
            rack.sync (ed.project());
            rack.loadAllPending();
            expect (ed.apply ("Trocar instrumento", [&] (Project& pr)
            {
                instOf (pr, id).plugin.path = "builtin:sons";
                instOf (pr, id).plugin.stateBase64 = inst::SonsInstrument::presetStateBase64 ("organ");
                return true;
            }));
            rack.sync (ed.project());
            rack.loadAllPending();
            sons = dynamic_cast<inst::SonsInstrument*> (engine.getInstrumentPlugin (0));
            expect (sons != nullptr && sons->getPresetId() == "flute", "cache sem forgetLiveState vence o projeto");

            // pendente: o estado novo vale ao abrir
            AudioEngine engine2;
            InstrumentRack rack2 (engine2, profiles, fakeFactory (c));
            const auto p2 = withInstrument ("builtin:sons", &id);
            const auto instrument2 = instOf (p2, id).id;
            rack2.sync (p2);
            expect (! rack2.setPendingState ("outra", "x"));
            expect (! rack2.setPendingState (id, "x"), "chave = id do instrumento, não da faixa");
            expect (rack2.setPendingState (instrument2, inst::SonsInstrument::presetStateBase64 ("marimba")));
            rack2.loadAllPending();
            expect (! rack2.setPendingState (instrument2, "x"), "carregado: não está mais pendente");
            sons = dynamic_cast<inst::SonsInstrument*> (engine2.getInstrumentPlugin (0));
            expect (sons != nullptr && sons->getPresetId() == "marimba");
        }

        beginTest ("builtin:bateria: kit salvo e relido; legenda e catalogo da Bateria Backbeat");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            auto p = withInstrument ("builtin:bateria");
            rack.sync (p);
            rack.loadAllPending();
            auto* kit = dynamic_cast<inst::DrumKitInstrument*> (engine.getInstrumentPlugin (0));
            expect (kit != nullptr);
            if (kit == nullptr)
                return;
            kit->setKit (inst::Kit::b808);

            ProjectEditor editor;
            editor.reset (p);
            rack.captureStates (editor);
            Project reread;
            juce::String error;
            expect (fromVar (toVar (editor.project()), reread, error), error);

            AudioEngine engine2;
            InstrumentRack rack2 (engine2, profiles, fakeFactory (c));
            rack2.sync (reread);
            rack2.loadAllPending();
            auto* again = dynamic_cast<inst::DrumKitInstrument*> (engine2.getInstrumentPlugin (0));
            expect (again != nullptr && again->getKit() == inst::Kit::b808);
            expectEquals (c.opened.size(), 0);

            expectEquals (sourceCaption (instrumentSource ("usb-1", "EDRUM"), {}, rack.pluginName (0)),
                          juce::String (L"EDRUM · Bateria Backbeat"));
            expectEquals (rack.catalogFor ("builtin:bateria").sourceDescription, juce::String ("Bateria Backbeat"));
            expect (! rack.catalogFor ("builtin:bateria").isSsd5);
            expectEquals (instrumentDefaultName (inputOf (instrumentSource()), { "builtin:sons" }), juce::String ("Sons"));
            expectEquals (instrumentDefaultName (inputOf (instrumentSource()), { "builtin:bateria" }), juce::String ("Bateria"));
        }

        beginTest ("trocar VST3 por embutido descarrega o antigo");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String id;
            auto p = withInstrument (pluginPath ("Kit.vst3"), &id);
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.created - c.destroyed, 1);
            instOf (p, id).plugin.path = "builtin:bateria";
            rack.sync (p);
            expectEquals (c.destroyed, 1);
            rack.loadAllPending();
            expect (dynamic_cast<inst::DrumKitInstrument*> (engine.getInstrumentPlugin (0)) != nullptr);
            expectEquals (rack.pluginName (0), juce::String ("Bateria Backbeat"));
        }

        beginTest ("motor entrega BPM, compasso e transporte ao instrumento (eco do Sons: 0,75 s a 60 BPM, 0,375 s a 120)");
        {
            const double sr = 48000.0;
            constexpr int block = 256;
            const auto echoSeconds = [&] (double bpm)
            {
                testing::FakeDevice device (sr, block);
                AudioEngine engine;
                engine.setTempo (bpm);
                engine.setBeatsPerBar (3);
                engine.audioDeviceAboutToStart (&device);
                ProfileManager profiles (data);
                Counters c;
                InstrumentRack rack (engine, profiles, fakeFactory (c));
                rack.sync (withInstrument ("builtin:sons"));
                rack.loadAllPending();
                auto* sons = dynamic_cast<inst::SonsInstrument*> (engine.getInstrumentPlugin (0));
                expect (sons != nullptr);
                if (sons == nullptr)
                    return -1.0;

                const auto* head = sons->getPlayHead();
                expect (head != nullptr);
                if (head != nullptr)
                {
                    const auto pos = head->getPosition();
                    expect (pos.hasValue());
                    if (pos.hasValue())
                    {
                        expectWithinAbsoluteError (*pos->getBpm(), bpm, 1e-9);
                        expectEquals (pos->getTimeSignature()->numerator, 3);
                        expect (! pos->getIsPlaying());
                    }
                }

                sons->setPreset ("chip");
                inst::Knobs k;
                k.reverb = 0; k.delay = 1; k.release = 0;
                sons->setKnobs (k);
                engine.setInstrumentInput (0, { SourceKind::instrument });
                engine.setInstrumentMidiInput (0, 0);
                engine.setInstrumentMonitor (0, true);

                MidiEvent on;
                on.size = 3; on.data[0] = 0x90; on.data[1] = 69; on.data[2] = 110;
                MidiEvent off = on;
                off.data[0] = 0x80; off.data[2] = 0;

                juce::AudioBuffer<float> out (2, block);
                std::vector<float> rendered;
                const int total = (int) (1.4 * sr) / block;
                for (int b = 0; b < total; ++b)
                {
                    if (b == 0) engine.pushUiMidi (on);
                    if (b == 4) engine.pushUiMidi (off);
                    out.clear();
                    engine.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, block, {});
                    for (int i = 0; i < block; ++i)
                        rendered.push_back (out.getSample (0, i));
                }
                engine.audioDeviceStopped();

                // RMS em janelas de 10 ms: o eco é a primeira janela com energia depois do som direto.
                const int win = (int) (0.01 * sr);
                float maxRms = 0;
                std::vector<float> rms;
                for (size_t s = 0; s + (size_t) win <= rendered.size(); s += (size_t) win)
                {
                    double sum = 0;
                    for (int i = 0; i < win; ++i)
                        sum += rendered[s + (size_t) i] * rendered[s + (size_t) i];
                    rms.push_back ((float) std::sqrt (sum / win));
                    maxRms = std::max (maxRms, rms.back());
                }
                for (size_t w = 20; w < rms.size(); ++w)   // 200 ms: o som direto já acabou
                    if (rms[w] > maxRms * 0.05f)
                        return (double) w * 0.01;
                return -1.0;
            };

            const double slow = echoSeconds (60.0), fast = echoSeconds (120.0);
            expectWithinAbsoluteError (slow, 0.75, 0.04);
            expectWithinAbsoluteError (fast, 0.375, 0.04);
        }

        data.deleteRecursively();
    }
};

static InstrumentRackTests instrumentRackTests;

class InstrumentUndoTests final : public juce::UnitTest
{
public:
    InstrumentUndoTests() : juce::UnitTest ("Instrumento no desfazer", "timeline") {}

    void runTest() override
    {
        beginTest ("perfil e estado ficam fora do desfazer; desfazer a troca de plugin volta o estado antigo");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource ("pc"), "Bateria");
            instOf (p, t).plugin = { "A.vst3", "estadoA" };
            instOf (p, t).profile = "perfil1";
            const auto iid = findTrack (p, t)->instrumentId;
            ProjectEditor ed;
            ed.reset (p);

            expect (ed.setInstrumentProfile (iid, "perfil2"));
            expect (! ed.setInstrumentProfile (iid, "perfil2"));
            expect (ed.setTrackInstrumentState (t, "estadoA2"));
            expect (! ed.canUndo());

            expect (ed.apply ("renomear", [&] (Project& pr) { findTrack (pr, t)->name = "X"; return true; }));
            expect (ed.setTrackInstrumentState (t, "estadoA3"));
            expect (ed.setInstrumentProfile (iid, "perfil3"));
            expect (ed.undo());
            expectEquals (ed.project().tracks[0].name, juce::String ("Bateria"));
            expectEquals (instOf (ed.project(), ed.project().tracks[0].id).plugin.stateBase64, juce::String ("estadoA3"));
            expectEquals (instOf (ed.project(), ed.project().tracks[0].id).profile, juce::String ("perfil3"));

            expect (ed.apply ("Trocar instrumento", [&] (Project& pr)
            {
                instOf (pr, t).plugin.path = "B.vst3";
                instOf (pr, t).plugin.stateBase64 = {};
                return true;
            }));
            expect (ed.setTrackInstrumentState (t, "estadoB"));
            expect (ed.undo());
            expectEquals (instOf (ed.project(), ed.project().tracks[0].id).plugin.path, juce::String ("A.vst3"));
            expectEquals (instOf (ed.project(), ed.project().tracks[0].id).plugin.stateBase64, juce::String ("estadoA3"));
            expectEquals (instOf (ed.project(), ed.project().tracks[0].id).profile, juce::String ("perfil3"));
        }

        beginTest ("renomear perfil troca em todas as faixas que o usavam, sem desfazer; id MIDI sem desfazer");
        {
            Project p;
            const auto a = addTrack (p, instrumentSource ("pc"), "A");
            const auto b = addTrack (p, instrumentSource ("x"), "B");
            const auto c = addTrack (p, instrumentSource ("y"), "C");
            instOf (p, a).profile = "velho";
            instOf (p, b).profile = "velho";
            instOf (p, c).profile = "outro";
            ProjectEditor ed;
            ed.reset (p);
            expect (ed.renameInstrumentProfile ("velho", "novo"));
            expect (! ed.renameInstrumentProfile ("velho", "novo"), "nenhuma usa mais");
            expect (! ed.renameInstrumentProfile ({}, "novo"), "vazio fica vazio");
            expectEquals (instOf (ed.project(), a).profile, juce::String ("novo"));
            expectEquals (instOf (ed.project(), b).profile, juce::String ("novo"));
            expectEquals (instOf (ed.project(), c).profile, juce::String ("outro"));
            const auto bInst = findTrack (ed.project(), b)->instrumentId;
            expect (ed.setMidiInputId (bInst, "x2"));
            expect (! ed.setMidiInputId (bInst, "x2"));
            expectEquals (instOf (ed.project(), b).input.midiInput, juce::String ("x2"));
            expect (! ed.canUndo());
        }

        beginTest ("ProfileManager: rename avisa o nome antigo e o novo antes do onChanged");
        {
            const auto dir = juce::File::createTempFile ("bb-perfis-rename");
            dir.createDirectory();
            ProfileManager profiles (dir);
            profiles.loadOrCreate ({});
            const auto before = profiles.current().name;
            juce::String seenOld, seenNew;
            bool renamedFirst = false;
            profiles.onRenamed = [&] (const juce::String& o, const juce::String& n) { seenOld = o; seenNew = n; };
            profiles.onChanged = [&] { renamedFirst = seenNew.isNotEmpty(); };
            expect (profiles.rename ("Renomeado"));
            expectEquals (seenOld, before);
            expectEquals (seenNew, juce::String ("Renomeado"));
            expect (renamedFirst);
            dir.deleteRecursively();
        }

        beginTest ("ProjectSession: beforeSave antes de salvar e ao trocar de projeto");
        {
            const auto dir = juce::File::createTempFile ("bb-rack-sessao");
            const auto dir2 = juce::File::createTempFile ("bb-rack-sessao2");
            ProjectEditor ed;
            juce::String error;
            {
                ProjectSession session (ed);
                expect (session.create (dir, 48000, error), error);
                expect (ed.project().tracks.empty(), "projeto novo sem faixas");
                juce::String id;
                ed.apply ("faixa", [&id] (Project& pr) { id = addTrack (pr, instrumentSource(), "Bateria"); return true; });
                int calls = 0;
                session.beforeSave = [&] { ++calls; ed.setTrackInstrumentState (id, "salvo"); };
                expect (session.saveNow (error), error);
                expectEquals (calls, 1);

                // Trocar de projeto salva o anterior mesmo sem mudança pendente (o estado do plugin pode ter mudado).
                session.beforeSave = [&] { ++calls; ed.setTrackInstrumentState (id, "ao trocar"); };
                expect (session.create (dir2, 48000, error), error);
                expectEquals (calls, 2);
                session.beforeSave = nullptr;
            }
            Project loaded;
            expect (loadProject (dir.getChildFile ("projeto.json"), loaded, error), error);
            expectEquals (instOf (loaded, loaded.tracks[0].id).plugin.stateBase64, juce::String ("ao trocar"));
            dir.deleteRecursively();
            dir2.deleteRecursively();
        }
    }
};

static InstrumentUndoTests instrumentUndoTests;

} // namespace bb
