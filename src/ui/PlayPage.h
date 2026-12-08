#pragma once

#include "engine/AudioEngine.h"
#include "engine/InstrumentRack.h"
#include "timeline/ProjectEditor.h"
#include "ui/Knob.h"
#include "ui/OnScreenKeyboard.h"
#include "ui/PlayModel.h"
#include "ui/TransportBar.h"
#include "util/Settings.h"

#include <array>
#include <functional>
#include <map>
#include <vector>

namespace bb
{

// O que a tela Tocar usa do resto do app.
struct PlayContext
{
    AudioEngine& engine;
    InstrumentRack& rack;
    tl::ProjectEditor& editor;
    Settings& settings;
    TransportControl& transport;
    std::function<void()> createInstrument;                       // "Criar instrumento" (Sons Backbeat, ouvindo)
    std::function<void (int mainSlot, int padSlot)> instrumentStateChanged;   // capturar o estado só desses instrumentos (índices; -1 = nenhum) e agendar o salvamento
    std::function<void (const juce::String&, bool isError)> setStatus;
    std::function<bool()> metronomeOn;
    std::function<int (const tl::Instrument&)> midiDeviceOf;      // índice do dispositivo MIDI do instrumento (-1 = nenhum)
};

// Tela Tocar: toca o instrumento MIDI escolhido (notas vão direto ao canal dele, sem passar pela entrada MIDI).
// Sons (lista), 8 knobs, pads (Bateria / Acordes / Funções), teclado na tela e teclado do PC.
class PlayPage final : public juce::Component, private juce::Timer
{
public:
    explicit PlayPage (PlayContext);
    ~PlayPage() override;

    void refresh();                                    // projeto, rack ou instrumento mudou (também pelo timer, 4x/s)
    bool handleKeyPressed (const juce::KeyPress&);     // teclado do PC: só com a tela aberta
    void handleKeyStateChanged();
    void handleController (int device, int cc, int value);   // CC70-77 do dispositivo do instrumento -> knobs (qualquer tela)
    void handleMidiPad (int device, int channel, int note, int velocity);   // canal 10 do teclado MIDI -> pads (tela aberta)
    void releaseAll();                                 // solta notas, pads e sustain (trocou de instrumento ou saiu da tela)

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    class PadButton;
    class SoundList;
    struct Stepper;
    struct Held { juce::String instrId; std::vector<int> notes; int litNote = -1; };   // soltar resolve o id de novo (instrumento sumiu: nada)

    using PadMode = play::PadMode;
    static constexpr int numKnobs = 8;

    void timerCallback() override;

    // instrumentos (slot = canal do motor = índice em Project::instruments)
    struct InstItem { juce::String id, name, path; int slot = -1; bool listening = false; };
    std::vector<InstItem> midiInstruments() const;
    int channelOfInstrument (const juce::String& id) const;             // -1 = não existe (ou não é MIDI)
    const tl::Instrument* instrumentById (const juce::String& id) const;
    void migrateTrackSettings();
    bool trackSettingsMigrated = false;   // roda uma vez por sessão (as chaves antigas são zeradas)
    int mainSlot() const { return channelOfInstrument (instrId); }
    int padSlot() const { return channelOfInstrument (padsInstrId); }
    int channelOf (int slot) const;                 // slot válido = canal; senão -1
    juce::String instrumentIdOf (int slot) const;   // id do instrumento no slot ("" fora do projeto)
    template <class T> T* instrumentAt (int slot) const;
    void selectInstrument (const juce::String& id);
    void selectPadsInstrument (const juce::String& id);

    // sons e knobs
    void rebuildSounds();
    void chooseSound (int row);
    void stepSound (int delta);
    void applyKnobsToInstrument();
    void commitVolume();
    void markDirty();
    void flushDirty();
    void updateKnobs();

    // notas
    void sendNote (int slot, int note, int velocity, bool on);
    void releaseHeld (const Held&);
    void noteFromKeyboard (int note, bool on);
    void padDown (int pad, int velocity = -1);   // -1 = força da curva da tela
    void padUp (int pad);
    void runFunction (int pad);
    void setSustain (bool on);
    void setOctave (int o);
    void setTranspose (int t);
    int currentVelocity() const { return play::applyVelocityCurve (play::defaultVelocity, curve); }
    int padNoteFor (int pad) const;
    void choosePadSound (int pad);
    void updatePads();
    void updateKeyboardRange();
    void layoutPadControls();
    int padsMidiDevice() const;          // dispositivo cujo canal 10 vira pads (o do instrumento; sem ele, o do instrumento dos pads); -1 = nenhum
    void updatePadsMidiMask();           // slots desse dispositivo ignoram as notas do canal 10 enquanto os pads as recebem
    void updatePadsMidiButtons();
    void ensureCommitTimer();            // salvar knobs mexidos pelo MIDI com a tela fechada

    // configurações
    int settingInt (const char* key, int fallback) const;
    void setSetting (const char* key, const juce::var& v);

    void paintHead (juce::Graphics&, juce::Rectangle<int> panel, const char* icon, const juce::String& title) const;

    PlayContext ctx;

    juce::String instrId, padsInstrId;
    int octave = 0, transpose = 0, curve = 1, keyboardKeys = 25, chordKey = 0;
    bool chordMinor = false, sustainOn = false;
    PadMode padMode = PadMode::bateria;
    bool padModeChosen = false;               // modo dos pads salvo ou escolhido; senão segue o tipo do instrumento
    std::array<juce::String, play::numPads> padSounds;

    // topo
    juce::Label instrLabel, warnLabel, noInstrLabel;
    juce::ComboBox instrCombo;
    juce::TextButton createInstrButton { "Criar instrumento" }, listenButton { "Ligar ouvir" };
    juce::StringArray instrComboIds, padInstrIds;
    juce::String instrSignature, listenInstrId;   // listenInstrId: instrumento que o botao "Ligar ouvir" liga

    // Sons
    std::unique_ptr<SoundList> sounds;
    juce::Label pluginCaption;
    juce::TextButton openPluginButton { "Abrir plugin" };
    std::unique_ptr<Stepper> octaveStepper, transposeStepper;
    juce::ComboBox curveCombo;
    juce::TextButton sustainButton { "Sustain" };

    // Knobs
    std::array<Knob, numKnobs> knobs;

    // Pads
    std::array<juce::TextButton, 3> modeButtons;
    std::array<std::unique_ptr<PadButton>, play::numPads> pads;
    juce::Label padInstrLabel, keyLabel;
    juce::ComboBox padInstrCombo, kitCombo, keyCombo;
    std::array<juce::TextButton, 2> scaleButtons;
    std::array<float, play::numPads> padFlash {};
    std::array<bool, play::numPads> padLit {};
    std::array<Held, play::numPads> padHeld;
    std::map<int, int> padKeys;              // teclas 1-8 seguradas -> pad
    bool padsFromMidi = true;                // tocar.padsTeclado
    std::vector<int> padsMidi;               // tocar.padsMidi: nota do canal 10 de cada pad, na ordem
    juce::TextButton padsMidiButton { "Pads do teclado MIDI" }, relearnButton { "Reaprender" };

    // Teclado
    OnScreenKeyboard keyboard;
    juce::ComboBox keyboardSizeCombo;
    std::map<int, Held> heldKeys;            // teclado do PC (por código da tecla)
    Held mouseHeld;                          // nota do mouse no teclado da tela

    juce::Rectangle<int> soundsPanel, knobsPanel, padsPanel, keyboardPanel;
    juce::String soundsSignature;
    bool stateDirty = false, volumeDirty = false, hasInstrument = false;
    juce::uint32 commitAt = 0;
    int refreshTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PlayPage)
};

} // namespace bb
