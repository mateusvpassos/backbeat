// InstrumentRack sem VST3: fábrica falsa conta os plugins abertos e destruídos.

#include <juce_core/juce_core.h>

#include "LegacySourceHelpers.h"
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
        juce::StringArray roles;       // papel pedido à fábrica: "i" instrumento, "e" efeito
        juce::String lastStateSet;     // estado aplicado ao abrir
    };

    class FakeInstrument final : public juce::AudioPluginInstance
    {
    public:
        FakeInstrument (Counters& c, const juce::String& n, bool instrument = true)
            : juce::AudioPluginInstance (instrument ? BusesProperties().withOutput ("Saida", juce::AudioChannelSet::stereo(), true)
                                                    : BusesProperties().withInput ("Entrada", juce::AudioChannelSet::stereo(), true)
                                                                       .withOutput ("Saida", juce::AudioChannelSet::stereo(), true)),
              counters (c), name (n), isInstrument (instrument)
        {
            ++counters.created;
        }
        ~FakeInstrument() override { ++counters.destroyed; }

        void fillInPluginDescription (juce::PluginDescription& d) const override { d.name = name; d.isInstrument = isInstrument; }
        const juce::String getName() const override { return name; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { if (isInstrument) b.clear(); }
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
        bool isInstrument;
    };

    InstrumentRack::Factory fakeFactory (Counters& c)
    {
        return [&c] (const juce::File& f, bool instrument, juce::String& error) -> std::unique_ptr<juce::AudioPluginInstance>
        {
            c.opened.add (f.getFullPathName());
            c.roles.add (instrument ? "i" : "e");
            if (f.getFileName().startsWith ("quebrado"))
            {
                error = "falhou";
                return nullptr;
            }
            return std::make_unique<FakeInstrument> (c, f.getFileNameWithoutExtension(), instrument);
        };
    }

    const juce::String& id0 (const Project& p) { return p.instruments[0].id; }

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
            const auto p = withInstrument ({});
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.opened.size(), 0);
            expect (! rack.isLoaded (id0 (p)));
            expect (rack.loadError (id0 (p)).isEmpty());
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
            expect (! rack.isLoaded (id0 (p)), "carrega so no loadNext");
            rack.loadAllPending();
            rack.sync (p);
            rack.loadAllPending();

            expectEquals (c.opened.size(), 1);
            expect (rack.isLoaded (id0 (p)));
            expectEquals (rack.pluginName (id0 (p)), juce::String ("Kit"));
            expectEquals (c.lastStateSet, juce::String ("kit 1"));
            expectEquals (rack.captureState (id0 (p)), base64Of ("kit 1"));
        }

        beginTest ("emprestar: canal vazio e rack congelado ate devolver; o mesmo plugin volta, sem reabrir");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            auto p = withInstrument (pluginPath ("Kit.vst3"));
            rack.sync (p);
            InstrumentRack::Borrowed b;
            juce::String error;
            expect (! rack.borrow (id0 (p), true, b, error) && error.isNotEmpty(), "ainda carregando");
            rack.loadAllPending();
            expect (! rack.borrow (id0 (p), false, b, error), "sem efeito ligado");
            auto* plugin = engine.getInstrumentPlugin (0);
            expect (rack.borrow (id0 (p), true, b, error), error);
            expect (b.chain().size() == 1 && b.chain()[0] == plugin && engine.getInstrumentPlugin (0) == nullptr && rack.isLending());
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.opened.size(), 1, "emprestado nao reabre");
            rack.giveBack (std::move (b));
            expect (engine.getInstrumentPlugin (0) == plugin && ! rack.isLending());

            // Instrumento apagado enquanto estava emprestado: destrói, não volta para o canal.
            InstrumentRack::Borrowed again;
            expect (rack.borrow (id0 (p), true, again, error), error);
            Project empty;
            rack.sync (empty);
            expectEquals (c.destroyed, 0);
            rack.giveBack (std::move (again));
            expectEquals (c.destroyed, 1);
            expect (engine.getInstrumentPlugin (0) == nullptr);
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
            expectEquals (rack.pluginName (id0 (p)), juce::String ("B"));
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

            const auto idB = p.instruments[0].id;
            removeInstrument (p, idB);
            rack.sync (p);
            expectEquals (c.destroyed, 2);
            expect (! rack.isLoaded (idB));
            expect (engine.getInstrumentPlugin (0) == nullptr);
        }

        beginTest ("trocar a ordem dos instrumentos: os plugins trocam de canal sem recarregar");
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
            auto* pluginA = engine.getInstrumentPlugin (0);
            auto* pluginB = engine.getInstrumentPlugin (1);
            expect (pluginA != nullptr && pluginB != nullptr && pluginA != pluginB);

            std::swap (p.instruments[0], p.instruments[1]);
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.created, 2, "nada recarrega");
            expectEquals (c.destroyed, 0);
            expect (engine.getInstrumentPlugin (0) == pluginB);
            expect (engine.getInstrumentPlugin (1) == pluginA);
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
            expect (! rack.isLoaded (id0 (p)));
            expectEquals (rack.loadError (id0 (p)), juce::String ("falhou"));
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
            expectEquals (rack.pluginName (id0 (ed.project())), juce::String ("A"));
            expectEquals (c.lastStateSet, juce::String ("A mexido"));
            expect (ed.redo());
            rack.sync (ed.project());
            rack.loadAllPending();
            expectEquals (rack.pluginName (id0 (ed.project())), juce::String ("B"));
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
            auto p = withInstrument ({});
            rack.sync (p);
            expect (same (rack.mappingFor (id0 (p)), identity), "sem perfil");
            expect (same (rack.mappingFor ("outro"), identity), "instrumento desconhecido");
            p.instruments[0].profile = "nao existe";
            rack.sync (p);
            expect (same (rack.mappingFor (id0 (p)), identity));
            p.instruments[0].profile = MappingProfile::defaultNexusGm().name;
            rack.sync (p);
            expect (same (rack.mappingFor (id0 (p)), MappingProfile::defaultNexusGm().compile()), "perfil do instrumento");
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
            expect (rack.isLoaded (id0 (p)) && rack.loadError (id0 (p)).isEmpty());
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

            expectEquals (sourceCaption (instrumentSource ("usb-1", "EDRUM"), {}, rack.pluginName (id0 (p))),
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
            expectEquals (rack.pluginName (id0 (p)), juce::String ("Bateria Backbeat"));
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

namespace
{
    // Instrumento MIDI "Teclado" (Synth) com dois efeitos (Eco, Reverb), cada um com um estado salvo.
    Project withChain (juce::String& iid)
    {
        Project p;
        InstrumentInput midi;
        midi.kind = InputKind::midi;
        midi.midiInput = "pc";
        iid = addInstrument (p, midi, "Teclado");
        auto& inst = *findInstrument (p, iid);
        inst.plugin = { pluginPath ("Synth.vst3"), base64Of ("synth") };
        inst.effects = { { pluginPath ("Eco.vst3"), base64Of ("eco") }, { pluginPath ("Reverb.vst3"), base64Of ("rev") } };
        return p;
    }

    FakeInstrument* fakeAt (AudioEngine& e, int c, int index)
    {
        return dynamic_cast<FakeInstrument*> (index < 0 ? e.getInstrumentPlugin (c) : e.getInstrumentEffect (c, index));
    }
}

class InstrumentChainTests final : public juce::UnitTest
{
public:
    InstrumentChainTests() : juce::UnitTest ("Instrumentos (cadeia de efeitos)", "engine") {}

    void runTest() override
    {
        const auto data = juce::File::createTempFile ("bb-rack-cadeia");
        data.createDirectory();

        beginTest ("instrumento com plugin e 2 efeitos carrega 3, na ordem, com o estado salvo; tipo aprendido ao carregar");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            const auto p = withChain (iid);
            rack.sync (p);
            expect (rack.kindOf (pluginPath ("Eco.vst3")) == InstrumentRack::PluginKind::unknown, "sem abrir: desconhecido");
            expect (rack.kindOf ("builtin:sons") == InstrumentRack::PluginKind::instrument);
            rack.loadAllPending();

            expectEquals (c.created, 3);
            expectEquals (c.roles.joinIntoString (","), juce::String ("i,e,e"));
            expectEquals (rack.pluginName (iid), juce::String ("Synth"));
            expectEquals (rack.pluginName (iid, 0), juce::String ("Eco"));
            expectEquals (rack.pluginName (iid, 1), juce::String ("Reverb"));
            expect (rack.isLoaded (iid, 0) && rack.isLoaded (iid, 1) && ! rack.isLoaded (iid, 2));
            expect (fakeAt (engine, 0, 0) != nullptr && fakeAt (engine, 0, 0)->state == "eco");
            expect (fakeAt (engine, 0, 1) != nullptr && fakeAt (engine, 0, 1)->state == "rev");
            expect (rack.kindOf (pluginPath ("Eco.vst3")) == InstrumentRack::PluginKind::effect);
            expect (rack.kindOf (pluginPath ("Synth.vst3")) == InstrumentRack::PluginKind::instrument);
            expectEquals (rack.captureState (iid, 1), base64Of ("rev"));

            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.created, 3, "nada muda: nada recarrega");
        }

        beginTest ("mover efeito: nao recarrega, so troca de posicao (entre dois iguais, segue o estado)");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            auto p = withChain (iid);
            rack.sync (p);
            rack.loadAllPending();
            auto* eco = fakeAt (engine, 0, 0);
            auto* reverb = fakeAt (engine, 0, 1);

            auto& fx = findInstrument (p, iid)->effects;
            std::swap (fx[0], fx[1]);
            rack.sync (p);
            expect (! rack.isLoading());
            expectEquals (c.created, 3);
            expectEquals (c.destroyed, 0);
            expect (fakeAt (engine, 0, 0) == reverb && fakeAt (engine, 0, 1) == eco);

            // Dois Eco com estados diferentes: o de estado "2" sobe.
            AudioEngine engine2;
            InstrumentRack rack2 (engine2, profiles, fakeFactory (c));
            fx = { { pluginPath ("Eco.vst3"), base64Of ("1") }, { pluginPath ("Eco.vst3"), base64Of ("2") } };
            rack2.sync (p);
            rack2.loadAllPending();
            auto* one = fakeAt (engine2, 0, 0);
            auto* two = fakeAt (engine2, 0, 1);
            expect (one != nullptr && one->state == "1" && two != nullptr && two->state == "2");
            const int created = c.created;
            std::swap (fx[0], fx[1]);
            rack2.sync (p);
            expectEquals (c.created, created);
            expect (fakeAt (engine2, 0, 0) == two && fakeAt (engine2, 0, 1) == one);
        }

        beginTest ("remover efeito descarrega so ele; o seguinte sobe sem recarregar");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            auto p = withChain (iid);
            rack.sync (p);
            rack.loadAllPending();
            auto* synth = fakeAt (engine, 0, -1);
            auto* reverb = fakeAt (engine, 0, 1);

            auto& fx = findInstrument (p, iid)->effects;
            fx.erase (fx.begin());
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.destroyed, 1);
            expectEquals (c.created, 3);
            expect (fakeAt (engine, 0, -1) == synth);
            expect (fakeAt (engine, 0, 0) == reverb);
            expect (engine.getInstrumentEffect (0, 1) == nullptr);
            expect (! rack.isLoaded (iid, 1));
        }

        beginTest ("estado ao vivo do efeito sobrevive a desfazer a remocao");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            ProjectEditor ed;
            ed.reset (withChain (iid));
            rack.sync (ed.project());
            rack.loadAllPending();
            auto* eco = fakeAt (engine, 0, 0);
            if (auto* f = fakeAt (engine, 0, 1))
                f->state = "rev mexido";

            expect (ed.apply ("Remover efeito", [&] (Project& pr)
            {
                auto& fx = findInstrument (pr, iid)->effects;
                fx.erase (fx.begin() + 1);
                return true;
            }));
            rack.sync (ed.project());
            expectEquals (c.destroyed, 1);
            expect (ed.undo());
            rack.sync (ed.project());
            rack.loadAllPending();
            expectEquals (c.created, 4, "so o Reverb reabre");
            expect (fakeAt (engine, 0, 0) == eco);
            expect (fakeAt (engine, 0, 1) != nullptr && fakeAt (engine, 0, 1)->state == "rev mexido");

            // Efeito novo no lugar com o mesmo caminho: forgetLiveState faz valer o estado do projeto.
            expect (ed.apply ("Remover efeito", [&] (Project& pr)
            {
                auto& fx = findInstrument (pr, iid)->effects;
                fx.erase (fx.begin() + 1);
                return true;
            }));
            rack.sync (ed.project());
            rack.forgetLiveState (iid, 1, pluginPath ("Reverb.vst3"));
            expect (ed.apply ("Adicionar efeito", [&] (Project& pr)
            {
                findInstrument (pr, iid)->effects.push_back ({ pluginPath ("Reverb.vst3"), {} });
                return true;
            }));
            rack.sync (ed.project());
            rack.loadAllPending();
            expect (fakeAt (engine, 0, 1) != nullptr && fakeAt (engine, 0, 1)->state.isEmpty());
        }

        beginTest ("instrumento apagado descarrega plugin e efeitos; o seguinte sobe de canal com a cadeia");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String a;
            auto p = withChain (a);
            InstrumentInput guitar;
            guitar.kind = InputKind::audio;
            guitar.left = 0;
            const auto b = addInstrument (p, guitar, "Guitarra");
            findInstrument (p, b)->effects = { { pluginPath ("Drive.vst3"), {} } };
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.created, 4);
            auto* drive = fakeAt (engine, 1, 0);
            expect (drive != nullptr && engine.getInstrumentPlugin (1) == nullptr, "entrada de audio: so efeitos");

            removeInstrument (p, a);
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.destroyed, 3);
            expectEquals (c.created, 4);
            expect (engine.getInstrumentPlugin (0) == nullptr);
            expect (fakeAt (engine, 0, 0) == drive);
            expect (engine.getInstrumentEffect (0, 1) == nullptr && engine.getInstrumentEffect (1, 0) == nullptr);
            expect (! rack.isLoaded (a) && ! rack.isLoaded (a, 0));
            expect (rack.isLoaded (b, 0));
        }

        beginTest ("trocar a entrada para audio descarrega o plugin de instrumento e mantem os efeitos");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            auto p = withChain (iid);
            rack.sync (p);
            rack.loadAllPending();
            auto* eco = fakeAt (engine, 0, 0);
            findInstrument (p, iid)->input = {};
            findInstrument (p, iid)->input.kind = InputKind::audio;
            rack.sync (p);
            expectEquals (c.destroyed, 1);
            expect (engine.getInstrumentPlugin (0) == nullptr && fakeAt (engine, 0, 0) == eco);
        }

        beginTest ("efeito desligado: o motor pula (latencia); o desligado segue o efeito ao mover");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            auto p = withChain (iid);
            rack.sync (p);
            rack.loadAllPending();
            fakeAt (engine, 0, 0)->setLatencySamples (32);
            fakeAt (engine, 0, 1)->setLatencySamples (10);
            expectEquals (engine.getInstrumentLatency (0), 42);

            auto& fx = findInstrument (p, iid)->effects;
            fx[0].bypass = true;
            rack.sync (p);
            expectEquals (engine.getInstrumentLatency (0), 10);
            std::swap (fx[0], fx[1]);
            rack.sync (p);
            expectEquals (engine.getInstrumentLatency (0), 10);
            fx[1].bypass = false;
            rack.sync (p);
            expectEquals (engine.getInstrumentLatency (0), 42);
        }

        beginTest ("cadeia travada (gravando): efeitos e carregamentos esperam; destravar aplica");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            ProjectEditor ed;
            ed.reset (withChain (iid));

            rack.setChainLocked (true);
            rack.sync (ed.project());
            expect (rack.isLoading());
            expect (! rack.loadNext(), "travada: nada carrega");
            rack.setChainLocked (false);
            rack.loadAllPending();
            expectEquals (c.created, 3);
            auto* eco = fakeAt (engine, 0, 0);
            auto* reverb = fakeAt (engine, 0, 1);
            eco->setLatencySamples (32);
            expectEquals (engine.getInstrumentLatency (0), 32);

            rack.setChainLocked (true);
            ed.apply ("efeitos", [&] (Project& pr)
            {
                auto& fx = findInstrument (pr, iid)->effects;
                fx.erase (fx.begin());   // tira o Eco (latencia 32)
                fx[0].bypass = true;
                fx.push_back ({ pluginPath ("Chorus.vst3"), {} });
                return true;
            });
            rack.sync (ed.project());
            rack.loadAllPending();
            expectEquals (c.destroyed, 0);
            expectEquals (c.created, 3);
            expect (fakeAt (engine, 0, 0) == eco && fakeAt (engine, 0, 1) == reverb);
            expectEquals (engine.getInstrumentLatency (0), 32, "latencia do take nao muda");

            // O projeto já está à frente: capturar não grava o estado do Eco no lugar do Reverb.
            eco->state = "eco mexido";
            rack.captureStates (ed);
            expectEquals (findInstrument (ed.project(), iid)->effects[0].stateBase64, base64Of ("rev"));

            rack.setChainLocked (false);
            expectEquals (c.destroyed, 1);
            expect (fakeAt (engine, 0, 0) == reverb);
            expectEquals (engine.getInstrumentLatency (0), 0, "Reverb desligado");
            rack.loadAllPending();
            expectEquals (rack.pluginName (iid, 1), juce::String ("Chorus"));
        }

        beginTest ("cadeia travada (gravando): o plugin de instrumento tambem fica como esta");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            auto p = withChain (iid);
            rack.sync (p);
            rack.loadAllPending();
            auto* synth = fakeAt (engine, 0, -1);
            expect (synth != nullptr);

            rack.setChainLocked (true);
            findInstrument (p, iid)->plugin = { pluginPath ("Outro.vst3"), {} };
            rack.sync (p);
            rack.loadAllPending();
            expect (fakeAt (engine, 0, -1) == synth, "instrumento nao troca no take");
            expectEquals (c.destroyed, 0);

            rack.setChainLocked (false);
            rack.loadAllPending();
            expectEquals (rack.pluginName (iid), juce::String ("Outro"));
            expectEquals (c.destroyed, 1);
        }

        beginTest ("captureStateOf grava instrumento e efeitos no projeto, sem desfazer");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            ProjectEditor ed;
            ed.reset (withChain (iid));
            rack.sync (ed.project());
            rack.loadAllPending();
            fakeAt (engine, 0, -1)->state = "s2";
            fakeAt (engine, 0, 1)->state = "r2";
            rack.captureStateOf (ed, "outro");
            rack.captureStateOf (ed, iid);
            const auto& inst = *findInstrument (ed.project(), iid);
            expectEquals (inst.plugin.stateBase64, base64Of ("s2"));
            expectEquals (inst.effects[0].stateBase64, base64Of ("eco"));
            expectEquals (inst.effects[1].stateBase64, base64Of ("r2"));
            expect (! ed.canUndo());
        }

        beginTest ("erro ao abrir um efeito: erro na posicao dele, os outros carregam, sem nova tentativa");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            auto p = withChain (iid);
            findInstrument (p, iid)->effects[0].path = pluginPath ("quebrado.vst3");
            rack.sync (p);
            rack.loadAllPending();
            rack.sync (p);
            rack.loadAllPending();
            expectEquals (c.opened.size(), 3);
            expectEquals (rack.loadError (iid, 0), juce::String ("falhou"));
            expect (rack.loadError (iid, 1).isEmpty() && rack.isLoaded (iid, 1) && rack.isLoaded (iid));
            expectEquals (rack.pluginName (iid, 0), juce::String ("quebrado"));
        }

        beginTest ("unloadAll descarrega instrumento e efeitos");
        {
            AudioEngine engine;
            ProfileManager profiles (data);
            Counters c;
            InstrumentRack rack (engine, profiles, fakeFactory (c));
            juce::String iid;
            rack.sync (withChain (iid));
            rack.loadAllPending();
            rack.unloadAll();
            expectEquals (c.destroyed, 3);
            expect (engine.getInstrumentPlugin (0) == nullptr && engine.getInstrumentEffect (0, 0) == nullptr
                    && engine.getInstrumentEffect (0, 1) == nullptr);
            expect (! rack.isLoaded (iid, 0));
        }

        data.deleteRecursively();
    }
};

static InstrumentChainTests instrumentChainTests;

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
            expect (setTrackInstrumentState (ed, t, "estadoA2"));
            expect (! ed.canUndo());

            expect (ed.apply ("renomear", [&] (Project& pr) { findTrack (pr, t)->name = "X"; return true; }));
            expect (setTrackInstrumentState (ed, t, "estadoA3"));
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
            expect (setTrackInstrumentState (ed, t, "estadoB"));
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
                session.beforeSave = [&] { ++calls; setTrackInstrumentState (ed, id, "salvo"); };
                expect (session.saveNow (error), error);
                expectEquals (calls, 1);

                // Trocar de projeto salva o anterior mesmo sem mudança pendente (o estado do plugin pode ter mudado).
                session.beforeSave = [&] { ++calls; setTrackInstrumentState (ed, id, "ao trocar"); };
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
