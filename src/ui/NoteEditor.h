#pragma once

#include <juce_gui_extra/juce_gui_extra.h>

#include "timeline/MidiClip.h"
#include "timeline/ProjectEditor.h"

#include <functional>
#include <utility>
#include <vector>

namespace bb
{

// Editor das notas de um clipe: grade de notas (piano ou peças da bateria), força embaixo, quantizar em cima.
// Mostra o clipe na posição da timeline; toda edição vai por ProjectEditor::apply (Ctrl+Z desfaz) e soa na hora.
//
// Arrastar no vazio cria (o tamanho segue a grade), arrastar a nota move, a ponta direita estica, Ctrl+arrastar no
// vazio seleciona, botão direito apaga. Embaixo, arrastar muda a força.
class NoteEditor final : public juce::Component,
                         private juce::ChangeListener,
                         private juce::Timer
{
public:
    // drumPieces: nota e nome de cada peça (vazio = piano).
    NoteEditor (tl::ProjectEditor&, const juce::String& clipId, std::vector<std::pair<int, juce::String>> drumPieces);
    ~NoteEditor() override;

    std::function<tl::SamplePos()> getPlayhead;
    std::function<void (int note, int velocity, bool on)> onAudition;
    std::function<bool (const juce::KeyPress&)> onOtherKey;   // o que não é do editor (tocar, desfazer)
    std::function<void()> onClipGone;                         // clipe apagado ou virou áudio

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    enum class Drag { none, create, move, stretch, marquee, velocity, key };
    enum class Hit { none, body, end };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void reload();
    void rebuildRows();
    void commit (const juce::String& action);
    void quantize (float strength);
    void duplicateSelected();
    void deleteSelected();
    void nudge (int rowsUp, int gridSteps);
    void audition (int note, int velocity);
    void stopAudition();
    void updateInfo();
    void fitView();
    void clampView();

    const tl::Clip* clip() const { return tl::findClip (editor.project(), clipId); }
    double division() const;                          // passos por tempo (0 = livre)
    tl::SamplePos gridStep() const;                   // em amostras (livre = 1/16, só para criar)
    tl::SamplePos snapDown (tl::SamplePos) const;
    tl::SamplePos snapNear (tl::SamplePos) const;
    int keysWidth() const { return drums ? 150 : 64; }
    juce::Rectangle<int> grid() const;
    juce::Rectangle<int> velocityLane() const;
    float xOf (tl::SamplePos timelinePos) const;
    tl::SamplePos posAt (float x) const;
    int rowOf (int note) const;                       // -1 = fora
    int noteAt (float y) const;                       // -1 = fora
    float yOf (int row) const;
    juce::Rectangle<float> boundsOf (const tl::MidiNote&) const;
    Hit hitNote (juce::Point<float>, int& index) const;
    bool isPicked (int i) const { return i < (int) picked.size() && picked[(size_t) i]; }
    void pickOnly (int i);
    bool anyPicked() const;
    juce::String rowName (int note) const;

    static constexpr int toolbarHeight = 48, rulerHeight = 22, laneHeight = 84, rowHeight = 15;

    tl::ProjectEditor& editor;
    const juce::String clipId;
    const std::vector<std::pair<int, juce::String>> pieces;
    const bool drums;

    std::vector<int> rows;                // nota de cada linha, de cima para baixo
    tl::MidiNotes notes, dragBase;        // cópia de trabalho; a do começo do arrasto
    std::vector<bool> picked, marqueeBase;
    tl::SamplePos shift = 0, clipFrom = 0, clipTo = 0;   // nota -> timeline; trecho audível na timeline
    bool gone = false;

    double samplesPerPixel = 200.0;
    double viewStart = 0.0;
    int scrollY = 0;
    bool fitted = false;

    Drag drag = Drag::none;
    juce::Point<float> dragStart, dragNow;
    int dragIndex = -1, soundingNote = -1, lastVelocity = 100;
    tl::SamplePos lastPlayhead = -1;

    juce::ComboBox gridCombo;
    juce::TextButton quantizeButton { L"Quantizar" }, softButton { L"Quantizar 50%" };
    juce::Label gridLabel, info;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteEditor)
};

class NoteEditorWindow final : public juce::DocumentWindow
{
public:
    NoteEditorWindow (std::unique_ptr<NoteEditor>, const juce::String& title);
    std::function<void()> onClose;
    void closeButtonPressed() override { if (onClose) onClose(); }
};

} // namespace bb
