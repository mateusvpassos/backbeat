#include "ui/PracticeLibrary.h"

#include "practice/PlayerInstrument.h"
#include "ui/Icons.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace bb
{

using namespace practiceui;

namespace
{
constexpr int panelPad = 14;
constexpr int headerHeight = 104;
constexpr int footerHeight = 68;
constexpr int warnRowHeight = 44;
constexpr int boxPad = 14;
constexpr int rowH = 30;

struct DiffInfo
{
    practice::Difficulty id;
    const wchar_t* name;
    const wchar_t* keysDesc;
    const wchar_t* padsDesc;
    const wchar_t* tip;
};

const DiffInfo diffInfos[] {
    { practice::Difficulty::easy, L"Fácil", L"Uma nota por vez, só as principais",
      L"Bumbo, caixa, chimbal e prato (4 pads)", L"Uma nota por vez, só as principais" },
    { practice::Difficulty::medium, L"Médio", L"Até duas notas juntas",
      L"6 pads, sem palmas e cowbell", L"Até duas notas juntas" },
    { practice::Difficulty::hard, L"Difícil", L"Tudo; com 37+ teclas entra a mão esquerda",
      L"Os 8 pads, com notas fantasma", L"Tudo; com 37+ teclas entra a mão esquerda. Nota errada quebra o combo" },
    { practice::Difficulty::expert, L"Mestre", L"Tudo + dinâmica: notas ◆ pedem força",
      L"8 pads + dinâmica: ◆ pede força", L"Tudo + dinâmica: notas ◆ pedem força" },
};

const wchar_t* const kitNames[] { L"Acústico", L"Eletrônico", L"808", L"Lo-fi" };
const char* const kitIds[] { "acustico", "eletronico", "808", "lofi" };
const int loopChoices[] { 0, 2, 4, 8 };
const double speedChoices[] { 0.5, 0.75, 0.9, 1.0 };

int wrappedHeight (const juce::String& text, float size, int width)
{
    juce::AttributedString a;
    a.append (text, theme::font (size));
    a.setWordWrap (juce::AttributedString::byWord);
    juce::TextLayout layout;
    layout.createLayout (a, (float) juce::jmax (20, width));
    return (int) std::ceil (layout.getHeight()) + 2;
}

juce::String fmtNum (int v)
{
    auto s = juce::String (v);
    for (int i = s.length() - 3; i > 0; i -= 3)
        s = s.substring (0, i) + "." + s.substring (i);
    return s;
}

juce::String fmtTime (double sec)
{
    const int t = (int) sec;
    return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2);
}

juce::String noteName (int n)
{
    static const char* const names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (names[((n % 12) + 12) % 12]) + juce::String (n / 12 - 1);
}

float drawChip (juce::Graphics& g, float x, float y, const char* icon, const juce::String& text)
{
    const float w = 10.0f + (icon != nullptr ? 18.0f : 0.0f) + textWidth (text, 11.5f) + 8.0f;
    const auto r = juce::Rectangle<float> (x, y, w, 24.0f);
    g.setColour (theme::panel2);
    g.fillRoundedRectangle (r, 12.0f);
    g.setColour (theme::border);
    g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.0f);
    float tx = x + 10.0f;
    if (icon != nullptr)
    {
        icons::draw (g, icon, { tx, y + 6.0f, 12.0f, 12.0f }, theme::muted);
        tx += 18.0f;
    }
    g.setColour (theme::text);
    g.setFont (theme::font (11.5f));
    g.drawText (text, juce::Rectangle<float> (tx, y, w, 24.0f), juce::Justification::centredLeft, false);
    return w;
}

void styleControl (juce::Component& c)
{
    c.setWantsKeyboardFocus (false);
}

void styleCaption (juce::Label& l, const juce::String& text)
{
    theme::caption (l, text);
    l.setInterceptsMouseClicks (false, false);
}
} // namespace

// ---------------------------------------------------------------------------
// Componentes internos
// ---------------------------------------------------------------------------

struct PracticeLibrary::BodyHost final : public juce::Component
{
    std::function<void (juce::Graphics&)> paintFn;
    void paint (juce::Graphics& g) override { if (paintFn) paintFn (g); }
};

// ---------------------------------------------------------------------------
// Construção
// ---------------------------------------------------------------------------

PracticeLibrary::PracticeLibrary (PracticeContext context)
    : ctx (std::move (context)),
      filterSeg (std::make_unique<Seg> (true)),
      list (std::make_unique<SongList>()),
      body (std::make_unique<BodyHost>()),
      modeSeg (std::make_unique<Seg>()),
      speedSeg (std::make_unique<Seg>()),
      songMap (std::make_unique<SongMap>())
{
    prefs = practice::loadPrefs (ctx.settings);
    for (auto& card : diffCards)
        card = std::make_unique<DiffCard>();

    // ---- lista ----
    searchBox.setTextToShowWhenEmpty (L"Buscar", theme::dim);
    searchBox.setFont (theme::font (13.0f));
    searchBox.setIndents (30, 7);
    searchBox.onTextChange = [this] { rebuildRows(); };
    const auto giveFocusBack = [this]
    {
        // devolve o teclado à casca (Enter/↑/↓ voltam a valer)
        for (auto* c = getParentComponent(); c != nullptr; c = c->getParentComponent())
            if (c->getWantsKeyboardFocus())
            {
                c->grabKeyboardFocus();
                return;
            }
        searchBox.giveAwayKeyboardFocus();
    };
    searchBox.onReturnKey = giveFocusBack;
    searchBox.onEscapeKey = [this, giveFocusBack] { searchBox.clear(); giveFocusBack(); };

    filterSeg->setItems ({ { L"Todas", {} }, { L"Teclado", "piano" }, { L"Pads", "drum" } });
    filterSeg->fontSize = 12.0f;
    filterSeg->onSelect = [this] (int i)
    {
        prefs.filter = i == 1 ? "keys" : i == 2 ? "pads" : "all";
        commitPrefs();
        rebuildRows();
    };
    filterSeg->setSelected (prefs.filter == "keys" ? 1 : prefs.filter == "pads" ? 2 : 0);

    list->onChoose = [this] (int song) { selectSong (ctx.store.songs()[(size_t) song].id); };
    list->paintSong = [this] (juce::Graphics& g, int index, int w, int h, bool selected)
    {
        const auto& song = ctx.store.songs()[(size_t) index];
        const auto tint = practiceui::kindColour (song.kind);
        const auto row = juce::Rectangle<float> (0.0f, 1.0f, (float) w, (float) h - 2.0f);
        if (selected)
        {
            g.setColour (tint.withAlpha (0.12f));
            g.fillRoundedRectangle (row, 8.0f);
            g.setColour (tint.withAlpha (0.45f));
            g.drawRoundedRectangle (row.reduced (0.5f), 8.0f, 1.0f);
        }
        const auto tile = juce::Rectangle<float> (8.0f, (float) (h - 36) * 0.5f, 36.0f, 36.0f);
        g.setColour (tint.withAlpha (0.16f));
        g.fillRoundedRectangle (tile, 9.0f);
        icons::draw (g, song.kind == "pads" ? "drum" : song.kind == "midi" ? "file" : "piano", tile.withSizeKeepingCentre (18.0f, 18.0f), tint);

        const float right = (float) w - 10.0f;
        const float textRight = right - 70.0f;
        g.setColour (selected ? theme::text : theme::text.withAlpha (0.92f));
        g.setFont (theme::font (13.5f, theme::Weight::medium));
        g.drawText (song.title, juce::Rectangle<float> (54.0f, 9.0f, textRight - 54.0f, 18.0f), juce::Justification::centredLeft, true);
        g.setColour (theme::muted);
        g.setFont (theme::font (11.5f));
        g.drawText (song.artist, juce::Rectangle<float> (54.0f, 28.0f, textRight - 54.0f, 16.0f), juce::Justification::centredLeft, true);

        drawStars (g, juce::Rectangle<float> (right - 66.0f, 10.0f, 66.0f, 14.0f), starsOf (song), 10.0f);
        drawLevel (g, right - levelWidth() + 5.0f, 40.0f, levelOf (song), tint);
    };

    importButton.getProperties().set ("variant", "ghost");
    importButton.getProperties().set ("icon", "upload");
    importButton.setTooltip (L"Importar arquivos .mid: qualquer música vira fase (a cópia fica nos dados do Backbeat)");
    importButton.onClick = [this] { importFiles(); };
    folderButton.getProperties().set ("variant", "ghost");
    folderButton.getProperties().set ("icon", "folder");
    folderButton.setTooltip (L"Abre a pasta das músicas importadas");
    folderButton.onClick = [this]
    {
        const auto folder = ctx.store.importedFolder();
        folder.createDirectory();
        folder.startAsProcess();
    };

    // ---- detalhe ----
    deleteButton.getProperties().set ("variant", "ghost");
    deleteButton.getProperties().set ("icon", "trash");
    deleteButton.setTooltip (L"Remove a música importada (o arquivo vai para a Lixeira)");
    deleteButton.onClick = [this] { deleteCurrent(); };

    theme::lbl (modeLabel, L"Modo");
    theme::lbl (partLabel, L"Parte");
    theme::lbl (mapLabel, L"Mapa da música");
    startLabel.setFont (theme::font (11.5f));
    startLabel.setColour (juce::Label::textColourId, theme::muted);
    startLabel.setJustificationType (juce::Justification::centredRight);
    styleCaption (bandVolumeLabel, L"Volume");
    styleCaption (kitLabel, L"Kit");
    styleCaption (speedLabel, L"Velocidade");
    styleCaption (loopLabel, L"Repetir trecho");
    bandVolumeValue.setFont (theme::mono (12.0f));
    bandVolumeValue.setColour (juce::Label::textColourId, theme::muted);
    bandVolumeValue.setJustificationType (juce::Justification::centredRight);
    for (auto* l : { &modeLabel, &partLabel, &mapLabel, &startLabel, &bandVolumeValue })
        l->setInterceptsMouseClicks (false, false);

    modeSeg->setItems ({ { L"Teclado", "piano" }, { L"Pads", "drum" } });
    modeSeg->onSelect = [this] (int i) { setMode (i == 1 ? practice::Mode::pads : practice::Mode::keys); };

    partCombo.setTooltip (L"Qual parte da música você toca");
    partCombo.onChange = [this]
    {
        const auto* song = current();
        if (updating || song == nullptr)
            return;
        const auto parts = practice::playableParts (*song, prefs.mode);
        const int i = partCombo.getSelectedId() - 1;
        if (! juce::isPositiveAndBelow (i, (int) parts.size()))
            return;
        prefs.parts[song->id + "|" + practice::modeId (prefs.mode)] = parts[(size_t) i];
        startBar = 0;
        commitPrefs();
        updateDetail();
    };

    for (int i = 0; i < 4; ++i)
        diffCards[i]->onClick = [this, i]
        {
            prefs.diff = diffInfos[i].id;
            commitPrefs();
            updateDetail();
        };

    songMap->onPick = [this] (double fraction) { pickStart (fraction); };

    bandToggle.setTooltip (L"O que você não toca (baixo, bateria, as outras mãos) a banda toca. Começa desligada.");
    bandToggle.onClick = [this] { prefs.bandOn = bandToggle.getToggleState(); commitPrefs(); };
    bandVolumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    bandVolumeSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    bandVolumeSlider.setRange (0.0, 1.0, 0.01);
    bandVolumeSlider.setDoubleClickReturnValue (true, 0.7);
    bandVolumeSlider.setScrollWheelEnabled (false);
    bandVolumeSlider.onValueChange = [this]
    {
        bandVolumeValue.setText (juce::String (juce::roundToInt (bandVolumeSlider.getValue() * 100.0)) + "%", juce::dontSendNotification);
        if (updating)
            return;
        prefs.bandVolume = bandVolumeSlider.getValue();
        if (! bandVolumeSlider.isMouseButtonDown())
            commitPrefs();
    };
    bandVolumeSlider.onDragEnd = [this] { commitPrefs(); };
    for (int i = 0; i < 4; ++i)
        kitCombo.addItem (kitNames[i], i + 1);
    kitCombo.onChange = [this]
    {
        if (updating)
            return;
        prefs.kit = kitIds[juce::jlimit (0, 3, kitCombo.getSelectedId() - 1)];
        commitPrefs();
    };

    speedSeg->setItems ({ { "50%", {} }, { "75%", {} }, { "90%", {} }, { "100%", {} } });
    speedSeg->fontSize = 12.0f;
    speedSeg->onSelect = [this] (int i)
    {
        prefs.speed = speedChoices[juce::jlimit (0, 3, i)];
        commitPrefs();
        updateDetail();
    };
    waitToggle.setTooltip (L"A música para em cada nota até você acertar");
    waitToggle.onClick = [this] { prefs.wait = waitToggle.getToggleState(); commitPrefs(); updateDetail(); };
    loopCombo.addItem (L"Não", 1);
    loopCombo.addItem (L"2 compassos", 2);
    loopCombo.addItem (L"4 compassos", 3);
    loopCombo.addItem (L"8 compassos", 4);
    loopCombo.setTooltip (L"Repete o trecho a partir do compasso escolhido no mapa");
    loopCombo.onChange = [this]
    {
        if (updating)
            return;
        prefs.loopBars = loopChoices[juce::jlimit (0, 3, loopCombo.getSelectedId() - 1)];
        commitPrefs();
        updateDetail();
    };
    failToggle.setTooltip (L"Errar demais esvazia a plateia e acaba a música");
    failToggle.onClick = [this] { prefs.canFail = failToggle.getToggleState(); commitPrefs(); };

    instrCombo.setTooltip (L"Instrumento MIDI em que você toca: o som e a entrada MIDI são dele");
    instrCombo.onChange = [this]
    {
        if (updating)
            return;
        const int i = instrCombo.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (i, instrIds.size()))
        {
            prefs.playerInstrument = instrIds[i];
            commitPrefs();
            refreshInstruments();
        }
    };
    warnLabel.setFont (theme::font (12.0f));
    warnLabel.setColour (juce::Label::textColourId, theme::warn);
    warnLabel.setJustificationType (juce::Justification::centredLeft);
    warnLabel.setMinimumHorizontalScale (1.0f);
    warnLabel.setInterceptsMouseClicks (false, false);
    createInstrButton.getProperties().set ("icon", "plus");
    createInstrButton.onClick = [this] { if (ctx.createInstrument) ctx.createInstrument(); refreshInstruments(); };
    listenButton.getProperties().set ("icon", "headphones");
    listenButton.onClick = [this]
    {
        const auto id = warnInstrId;
        ctx.editor.apply (L"Ouvir", [id] (tl::Project& p)
        {
            auto* i = tl::findInstrument (p, id);
            return i != nullptr && ! i->monitor && (i->monitor = true);
        });
        refreshInstruments();
    };

    calibrateButton.getProperties().set ("icon", "metronome");
    calibrateButton.setTooltip (L"Mede o atraso entre tocar e o jogo ouvir");
    calibrateButton.onClick = [this] { if (onCalibrate) onCalibrate(); };
    rangeButton.getProperties().set ("icon", "piano");
    rangeButton.setTooltip (L"Aperte a tecla mais grave e a mais aguda do seu teclado");
    rangeButton.onClick = [this] { if (onRangeWizard) onRangeWizard(); };
    playButton.getProperties().set ("variant", "primary");
    playButton.getProperties().set ("icon", "play");
    playButton.onClick = [this] { play(); };

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &importButton, &folderButton, &deleteButton, &partCombo, &kitCombo, &loopCombo, &instrCombo, &bandToggle,
             &waitToggle, &failToggle, &bandVolumeSlider, &createInstrButton, &listenButton, &calibrateButton,
             &rangeButton, &playButton, modeSeg.get(), speedSeg.get(), filterSeg.get(), list.get(), songMap.get(),
             diffCards[0].get(), diffCards[1].get(), diffCards[2].get(), diffCards[3].get(), &viewport })
        styleControl (*c);
    searchBox.setWantsKeyboardFocus (true);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &modeLabel, modeSeg.get(), &partLabel, &partCombo, diffCards[0].get(), diffCards[1].get(), diffCards[2].get(),
             diffCards[3].get(), &mapLabel, &startLabel, songMap.get(), &instrCombo, &bandToggle, &bandVolumeLabel, &bandVolumeSlider, &bandVolumeValue, &kitLabel, &kitCombo,
             &speedLabel, speedSeg.get(), &waitToggle, &loopLabel, &loopCombo, &failToggle })
        body->addAndMakeVisible (*c);
    body->paintFn = [this] (juce::Graphics& g) { paintBody (g); };
    viewport.setViewedComponent (body.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &searchBox, filterSeg.get(), list.get(), &importButton, &folderButton, &deleteButton, &viewport,
             &calibrateButton, &rangeButton, &playButton, &warnLabel, &createInstrButton, &listenButton })
        addAndMakeVisible (*c);

    setWantsKeyboardFocus (false);

    // música inicial: a salva, senão a primeira
    const auto& songs = ctx.store.songs();
    if (ctx.store.find (prefs.songId) == nullptr && ! songs.empty())
        prefs.songId = songs.front().id;
    if (const auto* s = current())
        prefs.mode = modeFor (*s);
    rebuildRows();
    refreshInstruments();
    updateDetail();
}

PracticeLibrary::~PracticeLibrary()
{
    stopTimer();
}

// ---------------------------------------------------------------------------
// Dados
// ---------------------------------------------------------------------------

const practice::Song* PracticeLibrary::current() const
{
    return ctx.store.find (prefs.songId);
}

std::vector<PracticeLibrary::InstItem> PracticeLibrary::midiInstruments() const
{
    std::vector<InstItem> items;
    const auto& instruments = ctx.editor.project().instruments;
    for (int i = 0; i < juce::jmin ((int) instruments.size(), tl::maxInstruments); ++i)
    {
        const auto& inst = instruments[(size_t) i];
        if (inst.input.kind == tl::InputKind::midi)
            items.push_back ({ inst.id, inst.name, inst.plugin.path, i, inst.monitor });
    }
    return items;
}

bool PracticeLibrary::supports (const practice::Song& s, practice::Mode m) const
{
    return ! practice::playableParts (s, m).empty();
}

practice::Mode PracticeLibrary::modeFor (const practice::Song& s) const
{
    if (supports (s, prefs.mode))
        return prefs.mode;
    return supports (s, practice::Mode::keys) ? practice::Mode::keys : practice::Mode::pads;
}

int PracticeLibrary::partFor (const practice::Song& s, practice::Mode m) const
{
    const auto parts = practice::playableParts (s, m);
    const auto it = prefs.parts.find (s.id + "|" + practice::modeId (m));
    if (it != prefs.parts.end() && std::find (parts.begin(), parts.end(), it->second) != parts.end())
        return it->second;
    return practice::defaultPart (s, m);
}

std::shared_ptr<const practice::Chart> PracticeLibrary::chartFor (const practice::Song& s, practice::Mode m,
                                                                  practice::Difficulty d, int part)
{
    const auto key = s.id + "|" + practice::modeId (m) + "|" + practice::difficultyId (d) + "|" + juce::String (part)
                   + "|" + juce::String (prefs.range.first) + "-" + juce::String (prefs.range.second);
    auto it = charts.find (key);
    if (it == charts.end())
    {
        if (charts.size() > 96)
            charts.clear();
        it = charts.emplace (key, std::make_shared<const practice::Chart> (practice::buildChart (s, m, d, part, prefs.range))).first;
    }
    return it->second;
}

int PracticeLibrary::levelOf (const practice::Song& s)
{
    auto it = levels.find (s.id);
    if (it == levels.end())
        it = levels.emplace (s.id, practice::songLevel (s)).first;
    return it->second;
}

int PracticeLibrary::starsOf (const practice::Song& s)
{
    const auto m = modeFor (s);
    return ctx.store.bestStars (s, m, partFor (s, m));
}

bool PracticeLibrary::canPlay() const
{
    const auto* song = current();
    return song != nullptr && hasInstruments && partFor (*song, modeFor (*song)) >= 0;
}

void PracticeLibrary::commitPrefs()
{
    practice::savePrefs (ctx.settings, prefs);
    ctx.settings.save();
}

// ---------------------------------------------------------------------------
// Ações
// ---------------------------------------------------------------------------

void PracticeLibrary::rebuildRows()
{
    const auto query = searchBox.getText().trim().toLowerCase();
    std::vector<SongList::Row> rows;
    const auto& songs = ctx.store.songs();
    static const std::pair<const char*, const wchar_t*> groups[] { { "keys", L"Teclado" }, { "pads", L"Pads" }, { "midi", L"Importadas" } };
    for (const auto& [kind, name] : groups)
    {
        std::vector<SongList::Row> group;
        for (int i = 0; i < (int) songs.size(); ++i)
        {
            const auto& s = songs[(size_t) i];
            if (s.kind != kind)
                continue;
            if (prefs.filter == "keys" && ! supports (s, practice::Mode::keys))
                continue;
            if (prefs.filter == "pads" && ! supports (s, practice::Mode::pads))
                continue;
            if (query.isNotEmpty() && ! (s.title + " " + s.artist).toLowerCase().contains (query))
                continue;
            group.push_back ({ {}, i });
        }
        if (group.empty())
            continue;
        rows.push_back ({ name, -1 });
        rows.insert (rows.end(), group.begin(), group.end());
    }
    list->setRows (std::move (rows));
    for (int i = 0; i < (int) songs.size(); ++i)
        if (songs[(size_t) i].id == prefs.songId)
            list->setSelectedSong (i);
    repaint();
}

void PracticeLibrary::selectSong (const juce::String& id)
{
    const auto* s = ctx.store.find (id);
    if (s == nullptr)
        return;
    prefs.songId = id;
    prefs.mode = modeFor (*s);
    startBar = 0;
    commitPrefs();
    const auto& songs = ctx.store.songs();
    for (int i = 0; i < (int) songs.size(); ++i)
        if (songs[(size_t) i].id == id)
            list->setSelectedSong (i);
    updateDetail();
}

void PracticeLibrary::stepSong (int delta)
{
    std::vector<int> visible;
    for (const auto& r : list->getRows())
        if (r.song >= 0)
            visible.push_back (r.song);
    if (visible.empty())
        return;
    const auto& songs = ctx.store.songs();
    int at = -1;
    for (int i = 0; i < (int) visible.size(); ++i)
        if (songs[(size_t) visible[(size_t) i]].id == prefs.songId)
            at = i;
    at = juce::jlimit (0, (int) visible.size() - 1, at + delta);
    selectSong (songs[(size_t) visible[(size_t) at]].id);
}

void PracticeLibrary::setMode (practice::Mode m)
{
    const auto* s = current();
    if (s == nullptr || ! supports (*s, m))
        return;
    prefs.mode = m;
    startBar = 0;
    commitPrefs();
    updateDetail();
}

void PracticeLibrary::pickStart (double fraction)
{
    const auto* s = current();
    if (s == nullptr)
        return;
    const auto mode = modeFor (*s);
    const auto chart = chartFor (*s, mode, prefs.diff, partFor (*s, mode));
    if (fraction <= 0.0 || chart->lengthSec <= 0.0)
        startBar = 0;
    else
    {
        const practice::TempoMap tempo (s->tempo);
        startBar = juce::jmax (0, (int) std::floor (tempo.toBeats (fraction * chart->lengthSec) / juce::jmax (1, s->meter)));
    }
    updateDetail();
}

void PracticeLibrary::play()
{
    const auto* s = current();
    if (s == nullptr)
        return;
    if (! hasInstruments)
    {
        ctx.setStatus (L"Crie um instrumento MIDI na tela Instrumentos: é nele que você toca.", true);
        return;
    }
    const auto mode = modeFor (*s);
    const int part = partFor (*s, mode);
    if (part < 0)
    {
        ctx.setStatus (L"Essa música não tem parte para esse modo.", true);
        return;
    }
    const auto chart = chartFor (*s, mode, prefs.diff, part);
    if (chart->notes.empty())
    {
        ctx.setStatus (L"Essa parte não tem notas nesse modo.", true);
        return;
    }
    PracticeLaunch launch;
    launch.song = *s;
    launch.mode = mode;
    launch.diff = prefs.diff;
    launch.part = part;
    launch.playerInstrumentId = prefs.playerInstrument;
    launch.range = prefs.range;
    launch.speed = prefs.speed;
    launch.wait = prefs.wait;
    launch.canFail = prefs.canFail;
    launch.loopBars = prefs.loopBars;
    launch.startBar = startBar;
    launch.bandOn = prefs.bandOn;
    launch.bandGain = (float) prefs.bandVolume;
    launch.kit = prefs.kit;
    if (onPlay)
        onPlay (launch);
}

void PracticeLibrary::importFiles()
{
    if (ctx.preview)
        return;
    chooser = std::make_shared<juce::FileChooser> (L"Importar MIDI", juce::File(), "*.mid;*.midi");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto files = fc.getResults();
                              if (files.isEmpty())
                                  return;
                              juce::String lastId, lastError;
                              int imported = 0;
                              for (const auto& f : files)
                              {
                                  juce::String error;
                                  if (const auto id = ctx.store.importMidi (f, error))
                                  {
                                      lastId = *id;
                                      ++imported;
                                  }
                                  else
                                      lastError = f.getFileName() + ": " + error;
                              }
                              rebuildRows();
                              if (lastId.isNotEmpty())
                              {
                                  selectSong (lastId);
                                  const auto* s = ctx.store.find (lastId);
                                  ctx.setStatus (imported == 1 && s != nullptr ? juce::String (L"“") + s->title + L"” importada."
                                                                               : juce::String (imported) + L" músicas importadas.",
                                                 false);
                              }
                              if (lastError.isNotEmpty())
                                  ctx.setStatus (L"Não foi possível importar " + lastError, true);
                          });
}

void PracticeLibrary::deleteCurrent()
{
    const auto* s = current();
    if (s == nullptr || s->builtin)
        return;
    const auto title = s->title;
    juce::String error;
    if (! ctx.store.deleteImported (s->id, error))
    {
        ctx.setStatus (L"Não foi possível apagar: " + error, true);
        return;
    }
    const auto& songs = ctx.store.songs();
    rebuildRows();
    if (! songs.empty())
        selectSong (songs.front().id);
    ctx.setStatus (L"“" + title + L"” foi para a Lixeira.", false);
}

// ---------------------------------------------------------------------------
// Atualização da interface
// ---------------------------------------------------------------------------

void PracticeLibrary::reloadPrefs()
{
    prefs = practice::loadPrefs (ctx.settings);
    if (ctx.store.find (prefs.songId) == nullptr && ! ctx.store.songs().empty())
        prefs.songId = ctx.store.songs().front().id;
    if (const auto* s = current())
        prefs.mode = modeFor (*s);
    charts.clear();   // a extensão do teclado pode ter mudado
    filterSeg->setSelected (prefs.filter == "keys" ? 1 : prefs.filter == "pads" ? 2 : 0);
    rebuildRows();
    refreshInstruments();
    updateDetail();
}

void PracticeLibrary::updateDetail()
{
    const auto* song = current();
    const juce::ScopedValueSetter<bool> guard (updating, true);

    if (song == nullptr)
    {
        playButton.setEnabled (false);
        deleteButton.setVisible (false);
        repaint();
        return;
    }

    const auto mode = modeFor (*song);
    prefs.mode = mode;
    const int part = partFor (*song, mode);
    const auto tint = practiceui::kindColour (song->kind);

    modeSeg->setSelected (mode == practice::Mode::pads ? 1 : 0);
    modeSeg->setItemEnabled (0, supports (*song, practice::Mode::keys));
    modeSeg->setItemEnabled (1, supports (*song, practice::Mode::pads));

    const auto parts = practice::playableParts (*song, mode);
    partCombo.clear (juce::dontSendNotification);
    int selectedPart = 0;
    for (int i = 0; i < (int) parts.size(); ++i)
    {
        const auto& p = song->parts[(size_t) parts[(size_t) i]];
        partCombo.addItem (p.name + juce::String (L" · ") + juce::String ((int) p.notes.size()), i + 1);
        if (parts[(size_t) i] == part)
            selectedPart = i;
    }
    partCombo.setSelectedId (selectedPart + 1, juce::dontSendNotification);
    const bool showPart = parts.size() >= 2;
    partLabel.setVisible (showPart);
    partCombo.setVisible (showPart);

    for (int i = 0; i < 4; ++i)
    {
        const auto& info = diffInfos[i];
        const auto chart = chartFor (*song, mode, info.id, part);
        const auto* rec = ctx.store.record (practice::recordKey (*song, mode, info.id, part));
        DiffCard::Data d;
        d.name = info.name;
        d.desc = mode == practice::Mode::pads ? info.padsDesc : info.keysDesc;
        d.notes = juce::String ((int) chart->notes.size()) + " notas";
        d.best = rec != nullptr ? fmtNum (rec->score) : juce::String (L"—");
        d.stars = rec != nullptr ? rec->stars : 0;
        d.fc = rec != nullptr && rec->fullCombo;
        d.selected = info.id == prefs.diff;
        d.tint = tint;
        diffCards[i]->set (std::move (d));
        diffCards[i]->setTooltip (info.tip);
    }

    const auto chart = chartFor (*song, mode, prefs.diff, part);
    double startFraction = 0.0;
    if (startBar > 0 && chart->lengthSec > 0.0)
        startFraction = juce::jlimit (0.0, 1.0, practice::TempoMap (song->tempo).toSeconds ((double) startBar * song->meter) / chart->lengthSec);
    songMap->set (chart, tint, startFraction);
    startLabel.setText (startBar > 0 ? L"Começa no compasso " + juce::String (startBar + 1) + L" · duplo clique volta ao início"
                                     : juce::String (L"Clique para começar de um compasso"),
                        juce::dontSendNotification);

    bandToggle.setToggleState (prefs.bandOn, juce::dontSendNotification);
    bandVolumeSlider.setValue (prefs.bandVolume, juce::dontSendNotification);
    bandVolumeValue.setText (juce::String (juce::roundToInt (prefs.bandVolume * 100.0)) + "%", juce::dontSendNotification);
    int kit = 0;
    for (int i = 0; i < 4; ++i)
        if (prefs.kit == kitIds[i])
            kit = i;
    kitCombo.setSelectedId (kit + 1, juce::dontSendNotification);
    int speed = 3;
    for (int i = 0; i < 4; ++i)
        if (std::abs (prefs.speed - speedChoices[i]) < 0.001)
            speed = i;
    speedSeg->setSelected (speed);
    waitToggle.setToggleState (prefs.wait, juce::dontSendNotification);
    int loop = 0;
    for (int i = 0; i < 4; ++i)
        if (prefs.loopBars == loopChoices[i])
            loop = i;
    loopCombo.setSelectedId (loop + 1, juce::dontSendNotification);
    failToggle.setToggleState (prefs.canFail, juce::dontSendNotification);

    PracticeLaunch probe;
    probe.speed = prefs.speed;
    probe.wait = prefs.wait;
    probe.loopBars = prefs.loopBars;
    probe.startBar = startBar;
    practiceNote = probe.isPractice() ? juce::String (L"treino ligado: não vale recorde") : juce::String();

    deleteButton.setVisible (! song->builtin);
    updatePlayState();

    updateBodySize();
    list->repaint();
    repaint();
}

void PracticeLibrary::updatePlayState()
{
    const bool ok = canPlay();
    playButton.setEnabled (ok);
    juce::String tip = "Enter";
    if (! ok)
        tip = ! hasInstruments ? juce::String (L"Jogar está desligado: não há instrumento MIDI. Use \"Criar instrumento\".")
                          : juce::String (L"Jogar está desligado: essa música não tem parte para esse modo.");
    playButton.setTooltip (tip);
}

void PracticeLibrary::refreshInstruments()
{
    const auto items = midiInstruments();
    hasInstruments = ! items.empty();

    // Escolha antiga por faixa (versões anteriores): vira o instrumento da faixa, uma vez.
    if (prefs.legacyPlayerTrack.isNotEmpty() && ! ctx.editor.project().tracks.empty())
    {
        if (const auto* t = tl::findTrack (ctx.editor.project(), prefs.legacyPlayerTrack); t != nullptr && prefs.playerInstrument.isEmpty())
            prefs.playerInstrument = t->instrumentId;
        prefs.legacyPlayerTrack = {};
        commitPrefs();
    }

    const InstItem* chosen = nullptr;
    if (const auto id = practice::resolvePlayerInstrument (ctx.editor.project(), prefs.playerInstrument); id.isNotEmpty())
        for (const auto& t : items)
            if (t.id == id)
                chosen = &t;
    if (chosen != nullptr && chosen->id != prefs.playerInstrument)
    {
        prefs.playerInstrument = chosen->id;
        commitPrefs();
    }

    const juce::ScopedValueSetter<bool> guard (updating, true);
    juce::String signature;
    for (const auto& t : items)
        signature << t.id << '|' << t.name << ';';
    if (signature != instrSignature)
    {
        instrSignature = signature;
        instrCombo.clear (juce::dontSendNotification);
        instrIds.clear();
        for (const auto& t : items)
        {
            instrIds.add (t.id);
            instrCombo.addItem (t.name, instrIds.size());
        }
    }
    instrCombo.setSelectedId (chosen != nullptr ? instrIds.indexOf (chosen->id) + 1 : 0, juce::dontSendNotification);

    juce::String text;
    const bool wasCreate = showCreate, wasListen = showListen;
    showCreate = showListen = false;
    warnInstrId = {};
    if (! hasInstruments)
    {
        text = L"Nenhum instrumento MIDI no projeto. Você toca num instrumento: crie um para jogar.";
        showCreate = true;
    }
    else if (chosen->path.isEmpty())
        text = L"O instrumento não tem plugin: escolha um na tela Instrumentos (Ctrl+2) para o jogo captar as notas.";
    else if (! ctx.preview && ! ctx.rack.isLoaded (chosen->id))
        text = L"O plugin do instrumento ainda não carregou.";
    else if (const auto hint = practice::playerHearHint (ctx.editor.project(), chosen->id); hint.isNotEmpty())
    {
        text = hint;   // dica gentil: o jogo roda do mesmo jeito
        showListen = true;
        warnInstrId = chosen->id;
    }

    const bool changed = text != warnLabel.getText() || wasCreate != showCreate || wasListen != showListen
                         || instrCombo.isVisible() != hasInstruments;
    warnLabel.setText (text, juce::dontSendNotification);
    warnLabel.setVisible (text.isNotEmpty());
    instrCombo.setVisible (hasInstruments);
    createInstrButton.setVisible (showCreate);
    listenButton.setVisible (showListen);
    updatePlayState();
    if (changed)
    {
        resized();   // o aviso mora no rodapé e muda a altura dele
        repaint();
    }
}

void PracticeLibrary::refresh()
{
    refreshInstruments();
    list->repaint();   // estrelas mudam ao voltar de uma partida
}

void PracticeLibrary::timerCallback()
{
    refreshInstruments();
}

void PracticeLibrary::visibilityChanged()
{
    if (isVisible())
    {
        reloadPrefs();
        startTimerHz (4);
        if (! loadErrorsShown && ctx.store.loadErrors().size() > 0)
        {
            loadErrorsShown = true;
            ctx.setStatus (L"Músicas que não abriram: " + ctx.store.loadErrors().joinIntoString ("; "), true);
        }
    }
    else
        stopTimer();
}

bool PracticeLibrary::handleKeyPressed (const juce::KeyPress& key)
{
    if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;
    const auto mods = key.getModifiers();
    if (mods.isCommandDown() || mods.isAltDown() || mods.isShiftDown())
        return false;
    if (key == juce::KeyPress::upKey)
    {
        stepSong (-1);
        return true;
    }
    if (key == juce::KeyPress::downKey)
    {
        stepSong (1);
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        play();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Layout e pintura
// ---------------------------------------------------------------------------

void PracticeLibrary::resized()
{
    auto area = getLocalBounds();
    const int listW = juce::jlimit (300, 360, area.getWidth() * 3 / 10);
    listPanel = area.removeFromLeft (listW);
    area.removeFromLeft (16);
    detailPanel = area;

    // lista
    {
        auto p = listPanel.reduced (panelPad, 0);
        importButton.setBounds (p.getRight() - 78, listPanel.getY() + 6, 78, 28);
        auto tools = p.withTop (listPanel.getY() + 48);
        searchBox.setBounds (tools.removeFromTop (32));
        tools.removeFromTop (8);
        filterSeg->setBounds (tools.removeFromTop (32));
        tools.removeFromTop (8);
        auto foot = tools.removeFromBottom (46);
        list->setBounds (tools.withTrimmedBottom (4).expanded (panelPad - 6, 0));
        folderButton.setBounds (foot.removeFromLeft (110).withSizeKeepingCentre (110, 28));
        countArea = foot;
    }

    // detalhe
    {
        auto dp = detailPanel;
        headerArea = dp.removeFromTop (headerHeight);
        const bool warn = warnLabel.isVisible();
        footerArea = dp.removeFromBottom (warn ? footerHeight + warnRowHeight : footerHeight);
        viewport.setBounds (dp.reduced (1, 0));
        deleteButton.setBounds (headerArea.getRight() - panelPad - 92, headerArea.getY() + 16, 92, 30);

        auto buttons = footerArea.reduced (panelPad, 0).withTrimmedTop (1);
        if (warn)
        {
            auto row = buttons.removeFromTop (warnRowHeight).withTrimmedTop (8);
            const int bw = showCreate ? 210 : 130;
            auto& fix = showCreate ? createInstrButton : listenButton;
            fix.setBounds (row.removeFromRight (bw).withSizeKeepingCentre (bw, 30));
            row.removeFromRight (10);
            warnLabel.setBounds (row);
        }
        playButton.setBounds (buttons.removeFromRight (104).withSizeKeepingCentre (104, 36));
        buttons.removeFromRight (8);
        rangeButton.setBounds (buttons.removeFromRight (176).withSizeKeepingCentre (176, 36));
        buttons.removeFromRight (8);
        calibrateButton.setBounds (buttons.removeFromRight (104).withSizeKeepingCentre (104, 36));
        hintArea = buttons.withTrimmedRight (8);
    }
    updateBodySize();
}

void PracticeLibrary::updateBodySize()
{
    const int w = juce::jmax (200, viewport.getWidth() - viewport.getScrollBarThickness());
    const int h = layoutBody (w);
    body->setSize (w, h);
    body->repaint();
}

int PracticeLibrary::layoutBody (int width)
{
    boxes.clear();
    const int x0 = 16, w = width - 2 * x0;
    int y = 16;

    // modo e parte
    modeLabel.setBounds (x0, y, 44, rowH);
    modeSeg->setBounds (x0 + 48, y, modeSeg->preferredWidth(), rowH);
    partCombo.setBounds (x0 + w - 230, y, 230, rowH);
    partLabel.setBounds (x0 + w - 230 - 52, y, 48, rowH);
    y += rowH + 14;

    // dificuldades
    const int cardW = (w - 3 * 10) / 4;
    for (int i = 0; i < 4; ++i)
        diffCards[i]->setBounds (x0 + i * (cardW + 10), y, cardW, 100);
    y += 100 + 16;

    // mapa
    mapLabel.setBounds (x0, y, 160, 18);
    startLabel.setBounds (x0 + w - 380, y, 380, 18);
    y += 22;
    songMap->setBounds (x0, y, w, 56);
    y += 56 + 16;

    // duas colunas de caixas
    const int colW = (w - 12) / 2;
    const int innerW = colW - 2 * boxPad;
    int yl = y, yr = y;

    {   // Instrumento do jogador
        const int bx = x0;
        int by = yl + boxPad + 24;
        if (hasInstruments)
        {
            instrCombo.setBounds (bx + boxPad, by, innerW, rowH);
            by += rowH + 8;
        }
        if (! hasInstruments)
            by += 28;   // texto "Nenhum instrumento..." desenhado no paintBody
        const int h = by - yl + boxPad - 8;
        boxes.push_back ({ { bx, yl, colW, h }, L"Instrumento do jogador" });
        yl += h + 12;
    }
    {   // Banda
        const int bx = x0;
        int by = yl + boxPad + 24;
        bandToggle.setBounds (bx + boxPad, by, innerW, 26);
        by += 26 + 10;
        bandVolumeLabel.setBounds (bx + boxPad, by, 52, rowH);
        bandVolumeValue.setBounds (bx + colW - boxPad - 44, by, 44, rowH);
        bandVolumeSlider.setBounds (bx + boxPad + 52, by, innerW - 52 - 48, rowH);
        by += rowH + 8;
        kitLabel.setBounds (bx + boxPad, by, 52, rowH);
        kitCombo.setBounds (bx + boxPad + 52, by, juce::jmin (innerW - 52, 170), rowH);
        by += rowH;
        const int h = by - yl + boxPad;
        boxes.push_back ({ { bx, yl, colW, h }, L"Banda" });
        yl += h + 12;
    }
    {   // Treino
        const int bx = x0 + colW + 12;
        int by = yr + boxPad + 24;
        const int speedLabelW = juce::roundToInt (textWidth (L"Velocidade", 12.5f)) + 10;
        speedLabel.setBounds (bx + boxPad, by, speedLabelW, rowH);
        speedSeg->setBounds (bx + boxPad + speedLabelW, by, juce::jmin (speedSeg->preferredWidth(), innerW - speedLabelW), rowH);
        by += rowH + 8;
        waitToggle.setBounds (bx + boxPad, by, innerW, 26);
        by += 26 + 10;
        const int loopLabelW = juce::roundToInt (textWidth (L"Repetir trecho", 12.5f)) + 10;
        loopLabel.setBounds (bx + boxPad, by, loopLabelW, rowH);
        loopCombo.setBounds (bx + boxPad + loopLabelW, by, juce::jmin (innerW - loopLabelW, 150), rowH);
        by += rowH;
        const int h = by - yr + boxPad;
        boxes.push_back ({ { bx, yr, colW, h }, L"Treino" });
        practiceNoteArea = { bx + boxPad + 70, yr + boxPad, innerW - 70, 18 };
        yr += h + 12;
    }
    {   // Partida
        const int bx = x0 + colW + 12;
        const int by = yr + boxPad + 24;
        failToggle.setBounds (bx + boxPad, by, innerW, 26);
        const int h = 24 + 26 + 2 * boxPad;
        boxes.push_back ({ { bx, yr, colW, h }, L"Partida" });
        yr += h + 12;
    }

    return juce::jmax (yl, yr) + 8;
}

void PracticeLibrary::paintBody (juce::Graphics& g)
{
    for (const auto& b : boxes)
    {
        const auto r = b.r.toFloat();
        g.setColour (theme::panel2);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (theme::border);
        g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
        g.setColour (theme::muted);
        g.setFont (theme::font (11.0f, theme::Weight::semibold).withExtraKerningFactor (0.06f));
        g.drawText (theme::upper (b.title), b.r.getX() + boxPad, b.r.getY() + boxPad, b.r.getWidth() - 2 * boxPad, 16, juce::Justification::centredLeft);
        if (b.title == "Treino" && practiceNote.isNotEmpty())
        {
            g.setColour (theme::dim);
            g.setFont (theme::font (11.0f));
            g.drawText (L"(" + practiceNote + L")", practiceNoteArea, juce::Justification::centredLeft, true);
        }
        if (b.title == "Instrumento do jogador" && ! hasInstruments)
        {
            g.setColour (theme::muted);
            g.setFont (theme::font (12.5f));
            g.drawText (L"Nenhum instrumento MIDI no projeto.", b.r.getX() + boxPad, b.r.getY() + boxPad + 24, b.r.getWidth() - 2 * boxPad, 20,
                        juce::Justification::centredLeft, true);
        }
    }
}

void PracticeLibrary::paintDetailHeader (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto* song = current();
    if (song == nullptr)
    {
        g.setColour (theme::muted);
        g.setFont (theme::font (14.0f));
        g.drawText (L"Nenhuma música na biblioteca.", area, juce::Justification::centred);
        return;
    }
    const auto tint = practiceui::kindColour (song->kind);
    const auto cover = juce::Rectangle<float> ((float) area.getX() + 16.0f, (float) area.getY() + 16.0f, 72.0f, 72.0f);
    g.setColour (tint.withAlpha (0.16f));
    g.fillRoundedRectangle (cover, 14.0f);
    icons::draw (g, song->kind == "pads" ? "drum" : song->kind == "midi" ? "file" : "piano",
                 cover.withSizeKeepingCentre (34.0f, 34.0f), tint);

    const int tx = area.getX() + 104;
    const int tw = area.getWidth() - 104 - 16 - (song->builtin ? 0 : 100);
    g.setColour (theme::text);
    g.setFont (theme::font (20.0f, theme::Weight::semibold).withExtraKerningFactor (-0.01f));
    g.drawText (song->title, tx, area.getY() + 14, tw, 26, juce::Justification::centredLeft, true);
    g.setColour (theme::muted);
    g.setFont (theme::font (13.0f));
    g.drawText (song->artist, tx, area.getY() + 40, tw, 18, juce::Justification::centredLeft, true);

    // chips: andamento, compasso, duração, notas, nível
    const auto mode = modeFor (*song);
    const auto chart = chartFor (*song, mode, prefs.diff, partFor (*song, mode));
    int lo = 1000, hi = 0;
    for (const auto& t : song->tempo)
    {
        lo = juce::jmin (lo, juce::roundToInt (t.bpm));
        hi = juce::jmax (hi, juce::roundToInt (t.bpm));
    }
    if (hi == 0)
        lo = hi = 120;
    float x = (float) tx;
    const float y = (float) area.getY() + 64.0f;
    x += drawChip (g, x, y, "metronome", (lo == hi ? juce::String (lo) : juce::String (lo) + juce::String (L"–") + juce::String (hi)) + " bpm") + 6.0f;
    x += drawChip (g, x, y, "music", juce::String (song->meter) + "/4") + 6.0f;
    x += drawChip (g, x, y, nullptr, fmtTime (chart->lengthSec)) + 6.0f;
    x += drawChip (g, x, y, "target", juce::String ((int) chart->notes.size()) + " notas") + 6.0f;
    const float levelChip = 10.0f + textWidth (L"Nível", 11.5f) + 8.0f + levelWidth() + 10.0f;
    g.setColour (theme::panel2);
    g.fillRoundedRectangle (x, y, levelChip, 24.0f, 12.0f);
    g.setColour (theme::border);
    g.drawRoundedRectangle (juce::Rectangle<float> (x, y, levelChip, 24.0f).reduced (0.5f), 12.0f, 1.0f);
    g.setColour (theme::text);
    g.setFont (theme::font (11.5f));
    g.drawText (L"Nível", juce::Rectangle<float> (x + 10.0f, y, 60.0f, 24.0f), juce::Justification::centredLeft, false);
    drawLevel (g, x + 10.0f + textWidth (L"Nível", 11.5f) + 8.0f, y + 18.0f, levelOf (*song), tint);
}

void PracticeLibrary::paintOverChildren (juce::Graphics& g)
{
    icons::draw (g, "search", { (float) searchBox.getX() + 10.0f, (float) searchBox.getY() + 9.0f, 14.0f, 14.0f }, theme::dim);
}

void PracticeLibrary::paint (juce::Graphics& g)
{
    // lista
    theme::drawPanel (g, listPanel.toFloat());
    icons::draw (g, "music", { (float) listPanel.getX() + panelPad, (float) listPanel.getY() + 12.0f, 16.0f, 16.0f }, theme::muted);
    g.setColour (theme::text);
    g.setFont (theme::font (14.0f, theme::Weight::semibold).withExtraKerningFactor (-0.01f));
    g.drawText (L"Músicas", listPanel.getX() + panelPad + 24, listPanel.getY() + 11, 120, 18, juce::Justification::centredLeft);
    g.setColour (theme::border);
    g.fillRect ((float) listPanel.getX() + 1.0f, (float) listPanel.getY() + 40.0f, (float) listPanel.getWidth() - 2.0f, 1.0f);

    int count = 0;
    for (const auto& r : list->getRows())
        if (r.song >= 0)
            ++count;
    g.setColour (theme::muted);
    g.setFont (theme::font (12.0f));
    g.drawText (juce::String (count) + (count == 1 ? L" música" : L" músicas"), countArea, juce::Justification::centredRight);
    if (count == 0)
    {
        g.setColour (theme::dim);
        g.setFont (theme::font (13.0f));
        g.drawText (L"Nada por aqui.", list->getBounds().withHeight (60), juce::Justification::centred);
    }

    // detalhe
    theme::drawPanel (g, detailPanel.toFloat());
    paintDetailHeader (g, headerArea);
    g.setColour (theme::border);
    g.fillRect ((float) detailPanel.getX() + 1.0f, (float) headerArea.getBottom(), (float) detailPanel.getWidth() - 2.0f, 1.0f);
    g.fillRect ((float) detailPanel.getX() + 1.0f, (float) footerArea.getY(), (float) detailPanel.getWidth() - 2.0f, 1.0f);

    // dica do rodapé
    if (current() != nullptr)
    {
        juce::String hint;
        if (prefs.mode == practice::Mode::keys)
            hint = L"Teclado: " + noteName (prefs.range.first) + L"–" + noteName (prefs.range.second) + L" ("
                 + juce::String (prefs.range.second - prefs.range.first + 1) + L" teclas). A música é encaixada nele.";
        else
            hint = L"Pads no canal " + juce::String (prefs.padChannel) + (prefs.keysAsPads ? L". As teclas brancas também tocam os pads." : L".");
        g.setColour (theme::muted);
        g.setFont (theme::font (12.0f));
        g.drawFittedText (hint, hintArea.withTrimmedLeft (4), juce::Justification::centredLeft, 2, 0.95f);
    }
}

} // namespace bb
