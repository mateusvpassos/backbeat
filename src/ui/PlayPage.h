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
    std::function<void()> createTrack;                            // "Criar faixa de instrumento"
    std::function<void (int mainSlot, int padSlot)> instrumentStateChanged;   // capturar o estado só desses slots (-1 = nenhum) e agendar o salvamento
    std::function<void (const juce::String&, bool isError)> setStatus;
    std::function<bool()> metronomeOn;
    std::function<int (const tl::Track&)> midiDeviceOf;           // índice do dispositivo MIDI da faixa (-1 = nenhum)
};

// Tela Tocar: toca a faixa de instrumento escolhida (notas vão direto ao slot dela, sem passar pela entrada MIDI).
// Sons (lista), 8 knobs, pads (Bateria / Acordes / Funções), teclado na tela e teclado do PC.
class PlayPage final : public juce::Component, private juce::Timer
{
public:
    explicit PlayPage (PlayContext);
    ~PlayPage() override;

    void refresh();                                    // projeto, rack ou instrumento mudou (também pelo timer, 4x/s)
    bool handleKeyPressed (const juce::KeyPress&);     // teclado do PC: só com a tela aberta
    void handleKeyStateChanged();
    void handleController (int device, int cc, int value);   // CC70-77 do dispositivo da faixa -> knobs (qualquer tela)
    void handleMidiPad (int device, int channel, int note, int velocity);   // canal 10 do teclado MIDI -> pads (tela aberta)
    void releaseAll();                                 // solta notas, pads e sustain (trocou de faixa ou saiu da tela)

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    class PadButton;
    class SoundList;
    struct Stepper;
    struct Held { juce::String trackId; std::vector<int> notes; int litNote = -1; };   // soltar resolve o id de novo (faixa sumiu: nada)

    enum class PadMode { bateria, acordes, funcoes };
    static constexpr int numKnobs = 8;

    void timerCallback() override;

    // faixas
    struct TrackItem { juce::String id, name, path; int slot = -1; bool listening = false; };
    std::vector<TrackItem> instrumentTracks() const;
    int slotOfTrack (const juce::String& id) const;             // -1 = a faixa não existe mais
    const tl::Track* trackById (const juce::String& id) const;
    int mainSlot() const { return slotOfTrack (trackId); }
    int padSlot() const { return slotOfTrack (padsTrackId); }
    // Provisório (Task 5: o seletor passa a ser o instrumento): canal de instrumento do motor da faixa no slot.
    int channelOf (int slot) const;
    juce::String instrumentIdOf (int slot) const;   // id do instrumento da faixa no slot ("" sem faixa)
    template <class T> T* instrumentAt (int slot) const;
    void selectTrack (const juce::String& id);
    void selectPadsTrack (const juce::String& id);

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
    int padsMidiDevice() const;          // dispositivo cujo canal 10 vira pads (o da faixa; sem ele, o da faixa dos pads); -1 = nenhum
    void updatePadsMidiMask();           // slots desse dispositivo ignoram as notas do canal 10 enquanto os pads as recebem
    void updatePadsMidiButtons();
    void ensureCommitTimer();            // salvar knobs mexidos pelo MIDI com a tela fechada

    // configurações
    int settingInt (const char* key, int fallback) const;
    void setSetting (const char* key, const juce::var& v);

    void paintHead (juce::Graphics&, juce::Rectangle<int> panel, const char* icon, const juce::String& title) const;

    PlayContext ctx;

    juce::String trackId, padsTrackId;
    int octave = 0, transpose = 0, curve = 1, keyboardKeys = 25, chordKey = 0;
    bool chordMinor = false, sustainOn = false;
    PadMode padMode = PadMode::bateria;
    std::array<juce::String, play::numPads> padSounds;

    // topo
    juce::Label trackLabel, warnLabel, noTrackLabel;
    juce::ComboBox trackCombo;
    juce::TextButton createTrackButton { "Criar faixa de instrumento" }, listenButton { "Ligar ouvir" };
    juce::StringArray trackComboIds, padTrackIds;
    juce::String trackSignature, listenTrackId;   // listenTrackId: faixa que o botao "Ligar ouvir" liga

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
    juce::Label padTrackLabel, keyLabel;
    juce::ComboBox padTrackCombo, kitCombo, keyCombo;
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
    bool stateDirty = false, volumeDirty = false, hasTrack = false;
    juce::uint32 commitAt = 0;
    int refreshTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PlayPage)
};

} // namespace bb
