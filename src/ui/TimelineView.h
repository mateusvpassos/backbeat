#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "timeline/ClipEditing.h"
#include "timeline/ProjectEditor.h"
#include "timeline/WaveformPeaks.h"

#include <functional>
#include <memory>
#include <vector>

namespace bb
{

// Nome mostrado no clipe: "take-3/bateria.wav" -> "Take 3"; "importados/Piano.wav" -> "Piano".
juce::String clipDisplayName (const tl::Clip&);

// Timeline da página Gravar, estilo Audacity: régua com compassos e loop, uma linha por faixa (cabeçalho
// à esquerda, clipes com forma de onda à direita) e o cursor. Só lê o modelo; toda edição vai por
// ProjectEditor::apply. Repinta pelo tick() (timer de 30 Hz do MainComponent), só quando o cursor andou ou
// o modelo/visual mudou.
//
// Arquivos: TimelineView.cpp (cabeçalhos, modelo, teclado, pintura) e TimelineInteraction.cpp (mouse, roda,
// arrastar e soltar arquivos).
class TimelineView final : public juce::Component,
                           public juce::FileDragAndDropTarget,
                           private juce::ChangeListener
{
public:
    static constexpr int headerWidth = 260, rulerHeight = 28, rowHeight = 92;

    TimelineView (tl::ProjectEditor&, tl::PeakCache&);
    ~TimelineView() override;

    std::function<tl::SamplePos()> getPlayhead;
    std::function<void (tl::SamplePos)> onSeek;
    std::function<void (juce::StringArray)> onFilesDropped;
    std::function<void (int trackIndex)> onArmChanged;
    std::function<void (const juce::String&)> onStatus;

    // "Novo instrumento..." no menu de instrumento do cabeçalho: o app leva à tela Instrumentos (trackId = a faixa).
    std::function<void (const juce::String& trackId)> onNewInstrument;
    std::function<juce::String (const tl::Instrument&)> instrumentNote;      // aviso neutro (ex.: carregando)
    std::function<juce::String (const tl::Instrument&)> instrumentProblem;   // texto do problema (vazio = usável): nome em vermelho + dica
    // Volume arrastado no cabeçalho: só o motor (o projeto muda ao soltar, com desfazer).
    std::function<void (int trackIndex, double gainDb)> onGainPreview;
    std::function<void (int trackIndex, float pan)> onPanPreview;
    // Menu do clipe: passar o áudio dele pelos efeitos do instrumento (o app processa e troca o arquivo do clipe).
    std::function<void (const juce::String& clipId, const juce::String& instrumentId)> onApplyEffects;
    std::function<void (const juce::String& clipId)> onEditNotes, onNotesToAudio;   // clipe de notas

    void setAudioDir (const juce::File&);     // pasta audio/ do projeto; File() = nenhum projeto aberto
    void setTrackLevel (int trackIndex, float linearPeak, bool clipped);
    void zoomToFit();
    void revealPlayhead();                     // rola no tempo até o cursor aparecer (voltar ao início)
    void refreshTrackCaptions() { syncHeaders(); }   // nome ou tipo do instrumento mudou
    // Tocando ou gravando: instrumento da faixa, apagar faixa e desfazer/refazer ficam travados (o slot de um programa não
    // pode mudar no meio de um take, e o player tocando seguiria o plano velho).
    void setEditLocked (bool locked);
    void tick();
    void markDirty() noexcept { dirty = true; }

    juce::String getSelectedTrackId() const { return selectedTrackId; }

    // Home (voltar ao início); S (dividir no cursor) e Delete só com um clipe selecionado; Ctrl+Z / Ctrl+Y (ou Ctrl+Shift+Z).
    // false = a tecla não é da timeline (ou um campo de texto tem o foco).
    bool handleShortcut (const juce::KeyPress&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

private:
    class TrackHeader;
    friend class TrackHeader;

    enum class Drag { none, pendingClip, move, trimStart, trimEnd, fadeIn, fadeOut, pendingRuler, loop, pendingMarquee, marquee };
    enum class Hit { none, body, startEdge, endEdge, fadeInHandle, fadeOutHandle };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void syncHeaders();
    void layoutHeaders();
    void selectTrack (const juce::String& trackId);

    // Edições vindas dos cabeçalhos
    void toggleArm (const juce::String& trackId);
    void toggleMute (const juce::String& trackId);
    void toggleSolo (const juce::String& trackId);
    void setTrackGain (const juce::String& trackId, double gainDb);
    void setTrackPan (const juce::String& trackId, float pan);
    void changeTrackInstrument (const juce::String& trackId, const juce::String& instrumentId);   // "" = nenhum
    void renameTrack (const juce::String& trackId, const juce::String& name);
    void deleteTrack (const juce::String& trackId);
    int trackIndexOf (const juce::String& trackId) const;

    // Geometria
    juce::Rectangle<int> laneArea() const;      // à direita dos cabeçalhos, abaixo da régua
    juce::Rectangle<int> rulerArea() const;
    float sampleToX (tl::SamplePos) const;
    tl::SamplePos xToSample (float x) const;
    int rowTop (int trackIndex) const;
    int trackIndexAt (int y) const;             // -1 fora das faixas
    // Faixas que existem no modelo e já têm cabeçalho (o aviso de mudança do editor é assíncrono).
    int visibleTrackCount() const { return (int) juce::jmin (headers.size(), editor.project().tracks.size()); }
    juce::Rectangle<float> clipBounds (const tl::Clip&, int trackIndex) const;
    Hit hitClip (juce::Point<int>, juce::String& clipId, int& trackIndex) const;
    tl::SamplePos snap (tl::SamplePos, const juce::ModifierKeys&) const;
    void showRulerMenu();
    void showClipMenu (const juce::String& clipId);
    void normalizeSelection();
    void createNotesClip (const juce::String& trackId, tl::SamplePos at);   // abre o editor
    void convertToNotes (const std::vector<juce::String>& ids);
    void toggleRecordNotes (const juce::String& trackId);
    void paintNotes (juce::Graphics&, const tl::Clip&, juce::Colour, juce::Rectangle<float>);
    void clampView();
    void scrollTracksBy (int pixels);
    void followPlayhead (tl::SamplePos now);
    void showPosition (tl::SamplePos);

    // Pintura
    void paintRuler (juce::Graphics&);
    void paintLanes (juce::Graphics&);
    void paintClip (juce::Graphics&, const tl::Clip&, juce::Colour trackColour, juce::Rectangle<float>, bool selected);
    void paintWaveform (juce::Graphics&, const tl::Clip&, juce::Colour, juce::Rectangle<float>);
    void paintPlayhead (juce::Graphics&);

    tl::ProjectEditor& editor;
    tl::PeakCache& peaks;
    juce::File audioDir;

    std::vector<std::unique_ptr<TrackHeader>> headers;
    juce::Component headerStrip;                // recorta os cabeçalhos abaixo da régua
    juce::TextButton snapButton;

    // Vista
    double samplesPerPixel = 400.0;
    tl::SamplePos viewStart = 0;
    int scrollY = 0;
    bool needsFit = true;

    // Seleção
    juce::String selectedClipId, selectedTrackId;      // o último clipe clicado (sempre dentro da seleção)
    std::vector<juce::String> selection;                // clipes selecionados
    tl::ClipClipboard clipboard;
    std::vector<juce::String> marqueeBase;              // seleção de antes do retângulo (Ctrl soma)
    juce::Point<int> marqueeEnd;
    bool isSelected (const juce::String& clipId) const { return std::find (selection.begin(), selection.end(), clipId) != selection.end(); }
    void selectOnly (const juce::String& clipId);       // "" = nada
    void setSelection (std::vector<juce::String> ids);
    void toggleSelected (const juce::String& clipId);
    juce::Rectangle<int> marqueeArea() const { return juce::Rectangle<int> (dragOrigin, marqueeEnd); }
    void copySelection();
    void pasteAt (tl::SamplePos at, int trackIndex, const juce::String& actionName);
    void duplicateSelection();
    void deleteSelection();
    float fadeHandleX (const tl::Clip&, juce::Rectangle<float> bounds, bool fadeOut) const;

    // Arrasto
    Drag drag = Drag::none;
    juce::Point<int> dragOrigin;
    tl::SamplePos dragSampleOrigin = 0;
    juce::String dragClipId;
    tl::Clip dragOriginal;                      // o clipe como estava no mouseDown
    int dragFromTrack = 0, dragToTrack = 0;
    tl::SamplePos previewStart = 0, previewEnd = 0;     // clipe (move/apara) ou loop
    juce::MouseCursor currentCursor;

    tl::SamplePos lastPlayhead = -1;
    bool dirty = true;
    bool editLocked = false;


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineView)
};

} // namespace bb
