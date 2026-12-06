#include "ui/PracticeStage.h"

#include "practice/PracticePlay.h"
#include "ui/PlayModel.h"
#include "ui/PracticeWidgets.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace bb
{

using practice::Grade;

namespace
{
constexpr int hudHeight = 70;
const juce::Colour gold { 0xffffd166 };
const juce::Colour hitGreen { 0xff9be15d };
const juce::Colour red { 0xffff5d6c };

double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }

bool isBlack (int n) { return practice::isBlackKey (n); }

juce::Colour pcColour (int n)
{
    const int pc = ((n % 12) + 12) % 12;
    return juce::Colour::fromHSL ((float) std::fmod (pc * 30 + 90, 360) / 360.0f, 0.85f, 0.62f, 1.0f);
}

int gradeIndex (Grade g) { return g == Grade::perfect ? 0 : g == Grade::great ? 1 : 2; }

const wchar_t* difficultyName (practice::Difficulty d)
{
    switch (d)
    {
        case practice::Difficulty::easy:   return L"Fácil";
        case practice::Difficulty::medium: return L"Médio";
        case practice::Difficulty::hard:   return L"Difícil";
        case practice::Difficulty::expert: return L"Mestre";
    }
    return L"";
}

void fillGlow (juce::Graphics& g, juce::Rectangle<float> r, float radius, juce::Colour c, float spread)
{
    for (int i = 3; i >= 1; --i)
    {
        g.setColour (c.withAlpha (0.07f * (float) (4 - i)));
        g.fillRoundedRectangle (r.expanded (spread * (float) i / 3.0f), radius + spread * (float) i / 3.0f);
    }
}
}

// ---------------------------------------------------------------------------
// Pausa
// ---------------------------------------------------------------------------

class PracticeGameStage::PauseOverlay final : public juce::Component
{
public:
    PauseOverlay()
    {
        resumeButton.getProperties().set ("variant", "primary");
        resumeButton.getProperties().set ("icon", "play");
        restartButton.getProperties().set ("icon", "repeat");
        quitButton.getProperties().set ("variant", "ghost");
        quitButton.getProperties().set ("icon", "chevron-left");
        for (auto* b : { &resumeButton, &restartButton, &quitButton })
        {
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (*b);
        }
    }

    void setWarning (const juce::String& w) { warning = w; resized(); repaint(); }

    juce::TextButton resumeButton { "Continuar" }, restartButton { L"Recomeçar" }, quitButton { L"Sair da música" };

    juce::Rectangle<int> card() const
    {
        const int h = 52 + 3 * 42 + 16 + (warning.isNotEmpty() ? 58 : 0);
        return getLocalBounds().withSizeKeepingCentre (juce::jmin (360, getWidth() - 32), h);
    }

    void resized() override
    {
        auto c = card().reduced (16, 0);
        c.removeFromTop (52 + (warning.isNotEmpty() ? 58 : 0));
        for (auto* b : { &resumeButton, &restartButton, &quitButton })
        {
            b->setBounds (c.removeFromTop (34));
            c.removeFromTop (8);
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.5f));
        const auto c = card();
        theme::drawPanel (g, c.toFloat());
        icons::draw (g, "pause", { (float) c.getX() + 14.0f, (float) c.getY() + 15.0f, 16.0f, 16.0f }, theme::text);
        g.setColour (theme::text);
        g.setFont (theme::font (14.0f, theme::Weight::semibold));
        g.drawText ("Pausado", c.getX() + 38, c.getY() + 12, 200, 22, juce::Justification::centredLeft);
        g.setColour (theme::border);
        g.fillRect (c.getX() + 1, c.getY() + 44, c.getWidth() - 2, 1);
        if (warning.isNotEmpty())
        {
            g.setColour (theme::warn);
            g.setFont (theme::font (12.5f));
            g.drawFittedText (warning, c.getX() + 16, c.getY() + 52, c.getWidth() - 32, 50, juce::Justification::centredLeft, 3);
        }
    }

private:
    juce::String warning;
};

// ---------------------------------------------------------------------------
// Ciclo de vida
// ---------------------------------------------------------------------------

PracticeGameStage::PracticeGameStage (const PracticeContext& context, const PracticeLaunch& l, std::function<void()> backFn, Demo d)
    : ctx (context), launch (l), back (std::move (backFn)), demo (d), prefs (practice::loadPrefs (ctx.settings)),
      chart (practice::buildChart (l.song, l.mode, l.diff, l.part, l.range)), tempo (l.song.tempo),
      pauseOverlay (std::make_unique<PauseOverlay>())
{
    setWantsKeyboardFocus (false);
    for (int lane : practice::padLanesFor (launch.diff))
        if (lane != 0)
            padCols.push_back (lane);

    const int meter = juce::jmax (1, launch.song.meter);
    fromSec = tempo.toSeconds ((double) launch.startBar * meter);
    loopEndSec = launch.loopBars > 0 ? tempo.toSeconds ((double) (launch.startBar + launch.loopBars) * meter) : 0.0;
    if (loopEndSec > 0)
        loopEndSec = juce::jmin (loopEndSec, chart.lengthSec);
    // antecedência do Rubato (section): a 1a nota cai a tempo e a contagem é o último compasso
    beatSec = 60.0 / tempo.bpmAt ((double) launch.startBar * meter);
    leadSec = juce::jmax (prefs.approach * launch.speed + 0.25, meter * beatSec + 0.15);

    juce::String sub = juce::String (launch.mode == practice::Mode::pads ? "Pads" : "Teclado") + L" · " + difficultyName (launch.diff);
    if (launch.isPractice())
    {
        sub << L" · treino";
        if (launch.speed < 1.0)
            sub << " " << juce::roundToInt (launch.speed * 100) << "%";
        if (launch.wait)
            sub << L" · esperando";
    }
    subtitle = sub;

    pauseButton.getProperties().set ("variant", "ghost");
    pauseButton.getProperties().set ("icon", "pause");
    pauseButton.setTooltip ("Pausar (Esc)");
    pauseButton.setWantsKeyboardFocus (false);
    pauseButton.onClick = [this] { pauseGame(); };
    addAndMakeVisible (pauseButton);

    pauseOverlay->resumeButton.onClick = [this] { resumeGame(); };
    pauseOverlay->restartButton.onClick = [this] { startPlay(); };
    pauseOverlay->quitButton.onClick = [this] { quit(); };
    addChildComponent (*pauseOverlay);

    result.onAgain = [this] { startPlay(); };
    result.onLibrary = [this] { quit(); };
    addChildComponent (result);

    const bool live = ! ctx.preview && demo.atSec < 0 && ! demo.result;
    if (live)
    {
        auto& pe = ctx.engine.getPractice();
        auto band = practice::bandFor (launch.song, chart);
        pe.load (std::make_shared<const std::vector<BandEvent>> (std::move (band.events)), std::move (band.presets),
                 std::move (band.drums), launch.kit);
        engineOwned = true;
    }

    startPlay();
    if (! live)
        simulateDemo();
    lastFrameMs = nowMs();
    startTimerHz (60);
}

PracticeGameStage::~PracticeGameStage()
{
    stopTimer();
    releaseEngine();
}

// Solta as teclas do PC e devolve o motor parado (antes de voltar à biblioteca: a etapa só é destruída depois).
void PracticeGameStage::releaseEngine()
{
    for (const auto& [code, note] : pcKeys)
        if (note >= 0)
            sendPcNote (note, 0, false);
    pcKeys.clear();
    if (engineOwned)
    {
        auto& pe = ctx.engine.getPractice();
        pe.stop();
        pe.setHoldAt (-1);
        pe.setLoop (0, 0);
        pe.setBandOn (false);
        pe.setPlayerChannel (-1);
        pe.load ({}, {}, {}, {});   // solta os instrumentos da banda
        engineOwned = false;
    }
}

void PracticeGameStage::startPlay()
{
    practice::GameOptions o;
    o.diff = launch.diff;
    o.speed = launch.speed;
    o.wait = launch.wait;
    o.canFail = launch.canFail;
    o.practice = launch.isPractice();
    o.fromSec = fromSec;
    o.toSec = loopEndSec;
    game = std::make_unique<practice::Game> (chart, o, &tempo);

    sparks.clear();
    pops.clear();
    flash.clear();
    down.clear();
    warning = {};
    result.setVisible (false);
    pauseOverlay->setVisible (false);
    songNow = lastPos = fromSec - leadSec;
    phase = Phase::playing;

    if (engineOwned)
    {
        if (ctx.stopTransports)
            ctx.stopTransports();   // o jogo manda no áudio: timeline e looper param
        auto& pe = ctx.engine.getPractice();
        pe.setPlayerChannel (playerChannel());
        pe.setBandGain (launch.bandGain);
        pe.setBandOn (launch.bandOn);
        pe.setLoop (fromSec, loopEndSec);
        pe.setHoldAt (-1);
        pe.start (fromSec, leadSec, launch.speed, juce::jmax (1, launch.song.meter), beatSec);
        if (const auto problem = trackProblem(); problem.isNotEmpty())
            pauseGame (problem);
    }
    repaint();
}

// Simulação para o --shot: acerta quase tudo (com erros pequenos de tempo), perde algumas e congela.
void PracticeGameStage::simulateDemo()
{
    const double until = demo.result ? chart.lengthSec + 1.0 : demo.atSec;
    int k = 0;
    for (size_t i = 0; i < chart.notes.size(); ++i)
    {
        const auto& n = chart.notes[i];
        if (n.t >= until - 0.15)
            break;
        if (game->noteState ((int) i) != practice::Game::NoteState::pending)
            continue;
        ++k;
        if (k % 11 == 7)
            continue;   // perdida
        const double err = ((k * 37) % 9 - 4) * 0.012;
        game->advance (n.t + err);
        game->press (n.lane, 100, n.t + err);
        if (! n.hold)
            game->release (n.lane, n.t + err + 0.05);
    }
    game->advance (until);
    songNow = lastPos = until;
    if (demo.result)
    {
        finish();
        return;
    }
    demoFxPending = true;   // faíscas e textos de exemplo: depois do layout (resized)
}

void PracticeGameStage::seedDemoFx()
{
    // a nota acertada mais recente ganha faíscas, o texto de julgamento e a tecla/pad aceso
    for (int i = (int) chart.notes.size() - 1; i >= 0; --i)
    {
        const auto& n = chart.notes[(size_t) i];
        if (n.t > songNow || game->noteState (i) != practice::Game::NoteState::hit)
            continue;
        spark (n.lane, noteColour (n), 16);
        flash[n.lane] = { nowMs(), noteColour (n), false };
        down[n.lane] = nowMs();
        pop (practiceui::judgeName (0), n.lane, practiceui::judgeColour (0), false);
        break;
    }
    updateFx (0.08f);
}

void PracticeGameStage::pauseGame (const juce::String& why)
{
    if (phase == Phase::result || demo.atSec >= 0)
        return;
    if (phase == Phase::playing && engineOwned)
        ctx.engine.getPractice().pause();   // na contagem 3-2-1 o motor já está pausado
    phase = Phase::paused;
    warning = why;
    pauseOverlay->setWarning (why);
    pauseOverlay->setVisible (true);
    down.clear();
    repaint();
}

void PracticeGameStage::resumeGame()
{
    if (phase != Phase::paused)
        return;
    if (const auto problem = engineOwned ? trackProblem() : juce::String(); problem.isNotEmpty())
    {
        warning = problem;
        pauseOverlay->setWarning (problem);
        return;
    }
    pauseOverlay->setVisible (false);
    warning = {};
    phase = Phase::countdown;
    countdownStart = nowMs();
    repaint();
}

void PracticeGameStage::finish()
{
    if (engineOwned)
    {
        auto& pe = ctx.engine.getPractice();
        pe.stop();
        pe.setHoldAt (-1);
    }
    PracticeResult::Info info;
    info.summary = game->summary();
    info.songLine = launch.song.title + L" · " + (launch.mode == practice::Mode::pads ? "Pads" : "Teclado") + L" · "
                  + difficultyName (launch.diff);
    if (! ctx.preview)
    {
        const auto outcome = ctx.store.submit (practice::recordKey (launch.song, launch.mode, launch.diff, launch.part), info.summary);
        info.newRecord = outcome.newRecord;
        if (outcome.saveFailed)
            ctx.setStatus (L"Não foi possível salvar o recorde no disco.", true);
    }
    else
    {
        info.newRecord = ! info.summary.failed && ! info.summary.practice;   // demo: mostra o selo
    }
    phase = Phase::result;
    pauseOverlay->setVisible (false);
    result.show (std::move (info));
    result.setVisible (true);
    result.toFront (false);
    repaint();
}

void PracticeGameStage::quit()
{
    stopTimer();
    releaseEngine();
    if (back)
        back();
}

// ---------------------------------------------------------------------------
// Faixa do jogador e julgamento
// ---------------------------------------------------------------------------

int PracticeGameStage::playerSlot() const
{
    const auto& tracks = ctx.editor.project().tracks;
    for (int i = 0; i < juce::jmin ((int) tracks.size(), tl::maxTracks); ++i)
        if (tracks[(size_t) i].id == launch.playerTrackId)
            return i;
    return -1;
}

int PracticeGameStage::playerChannel() const
{
    return tl::trackInstrumentIndex (ctx.editor.project(), playerSlot());
}

juce::String PracticeGameStage::trackProblem() const
{
    if (! ctx.engine.isDeviceRunning())
        return L"Nenhum dispositivo de áudio está ligado: escolha um nas configurações para o jogo andar.";
    const int slot = playerSlot();
    if (slot < 0)
        return L"A faixa do jogador foi apagada. Volte à biblioteca e escolha outra.";
    const auto& project = ctx.editor.project();
    const auto& t = project.tracks[(size_t) slot];
    if (tl::trackSource (project, t).kind != tl::SourceKind::instrument)
        return L"A faixa do jogador não é mais de instrumento.";
    if (! tl::trackMonitor (project, t) && ! t.armed)
        return L"\"Ouvir\" da faixa do jogador está desligado: ligue para o jogo captar as notas.";
    if (tl::trackPluginPath (project, t).isEmpty())
        return L"A faixa do jogador está sem instrumento: escolha um para o jogo captar as notas.";
    if (! ctx.rack.isLoaded (playerChannel()))
        return L"O instrumento da faixa do jogador não está carregado.";
    return {};
}

// O jogador ouve a banda com a latência de saída e ainda tem o ajuste da calibração: os dois em ms reais, que
// o relógio da música anda × velocidade.
double PracticeGameStage::drawTime() const
{
    // esperando a nota o relógio parou nela e o julgamento usa o tempo como chegou: sem compensação
    const bool holding = launch.wait && game != nullptr && game->waitPoint() >= 0 && songNow >= game->waitPoint() - 1e-6;
    return holding ? songNow : songNow - compensationSec();
}

double PracticeGameStage::compensationSec() const
{
    const double out = ctx.outputLatencySec ? ctx.outputLatencySec() : 0.0;
    return (out + prefs.offsetMs / 1000.0) * launch.speed;
}

void PracticeGameStage::playerNote (int note, int velocity, bool on, int channel, double sec)
{
    const int lane = practice::playerLane (launch.mode, note, channel, prefs.padChannel, launch.range.first, prefs.keysAsPads);
    if (lane < 0 || game == nullptr)
        return;
    double t = sec - compensationSec();
    if (! on)
    {
        down.erase (lane);
        game->release (lane, t);
        return;
    }
    down[lane] = nowMs();
    // esperando a nota: o relógio parou nela, a nota vale do jeito que chegou
    if (launch.wait)
        if (const double wp = game->waitPoint(); wp >= 0 && sec >= wp - 1e-6)
            t = sec;
    const double meterBefore = game->rubatoMeter();
    if (const auto r = game->press (lane, velocity, t))
    {
        if (r->grade == Grade::wrong)
        {
            flash[lane] = { nowMs(), red, true };
        }
        else
        {
            showHit (*r, velocity);
            if (game->rubatoMeter() > meterBefore + 1e-9)
                pop (L"Frase Rubato!", -1, gold, true);
        }
    }
}

void PracticeGameStage::showHit (const practice::HitResult& r, int velocity)
{
    const auto& n = chart.notes[(size_t) r.noteIndex];
    const auto c = noteColour (n);
    const bool soft = n.accent && velocity < 90 && r.grade == Grade::good && ! launch.wait;
    spark (n.lane, c, r.grade == Grade::perfect ? 16 : 9);
    flash[n.lane] = { nowMs(), c, false };
    pop (launch.wait ? juce::String (L"✓") : soft ? juce::String (L"Mais forte!") : juce::String (practiceui::judgeName (gradeIndex (r.grade))),
         n.lane, soft ? theme::warn : practiceui::judgeColour (gradeIndex (r.grade)), false);
    if (game->combo() > 0 && game->combo() % 50 == 0)
        pop (juce::String (game->combo()) + " seguidas!", -1, juce::Colours::white, true);
}

void PracticeGameStage::showMisses (const std::vector<practice::HitResult>& results, int comboBefore)
{
    for (const auto& r : results)
    {
        if (r.hold)
        {
            if (juce::Random::getSystemRandom().nextFloat() < 0.25f)
            {
                const auto& n = chart.notes[(size_t) r.noteIndex];
                spark (n.lane, noteColour (n), 1);
            }
            continue;
        }
        if (r.grade != Grade::miss)
            continue;
        if (comboBefore >= 10)
            pop ("Combo perdido", -1, red, true);
        comboBefore = 0;
        pop ("Errou", chart.notes[(size_t) r.noteIndex].lane, red, false);
    }
}

void PracticeGameStage::activateRubato()
{
    if (phase == Phase::playing && game != nullptr && game->activateRubato (songNow))
        pop ("Rubato!", -1, gold, true);
}

// ---------------------------------------------------------------------------
// Relógio (60 fps)
// ---------------------------------------------------------------------------

void PracticeGameStage::timerCallback()
{
    const double now = nowMs();
    const float dt = (float) juce::jmin (0.05, (now - lastFrameMs) / 1000.0);
    lastFrameMs = now;

    if (demo.atSec >= 0)
        return;   // congelado para o print

    handleKeyStateChanged();   // tecla solta com a janela sem foco não chega por keyStateChanged

    if (engineOwned && phase != Phase::result)
    {
        auto& pe = ctx.engine.getPractice();
        if (phase == Phase::playing || phase == Phase::countdown)
        {
            pe.setPlayerChannel (playerChannel());
            if (! isShowing() || ! juce::Process::isForegroundProcess())
                pauseGame();
            else if (const auto problem = trackProblem(); problem.isNotEmpty())
                pauseGame (problem);
        }

        PracticeEngine::PlayerNote n;
        while (pe.popPlayerNote (n))
            if (phase == Phase::playing)
                playerNote (n.note, n.velocity, n.on, n.channel, n.sec);

        if (phase == Phase::playing)
        {
            const double pos = pe.songPosition();
            if (loopEndSec > 0 && pos < lastPos - 0.25)
            {
                // fecha o trecho que acabou (as notas perdidas no fim contam) antes de recomeçar
                const int before = game->combo();
                showMisses (game->advance (juce::jmin (loopEndSec + 0.5, game->endSec() - 1e-3)), before);
                game->restartSection();   // o motor voltou ao começo do trecho
            }
            lastPos = songNow = pos;
            const int comboBefore = game->combo();
            showMisses (game->advance (pos - compensationSec()), comboBefore);
            if (launch.wait)
                pe.setHoldAt (game->waitPoint());
            if (game->finished())
                finish();
        }
        else if (phase == Phase::countdown && now - countdownStart >= 3 * 420.0)
        {
            phase = Phase::playing;
            if (ctx.stopTransports)
                ctx.stopTransports();
            pe.resume();
        }
    }
    else if (phase == Phase::countdown && now - countdownStart >= 3 * 420.0)
    {
        phase = Phase::playing;
    }

    updateFx (dt);
    repaint (hudArea.getUnion (gameArea));
}

// ---------------------------------------------------------------------------
// Teclado do PC e controladores
// ---------------------------------------------------------------------------

void PracticeGameStage::sendPcNote (int note, int velocity, bool on)
{
    if (ctx.preview)
        return;
    // Pads: as notas do PC são as GM das pistas, no canal dos pads (como um kit de verdade)
    const int channel = launch.mode == practice::Mode::pads ? juce::jlimit (1, 16, prefs.padChannel) : 1;
    if (const int c = playerChannel(); c >= 0)
        ctx.engine.pushTargetedMessage (c, (on ? 0x90 : 0x80) | (channel - 1), note, on ? juce::jlimit (1, 127, velocity) : 0);
}

bool PracticeGameStage::handleKeyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (phase == Phase::result)
            quit();
        else if (phase == Phase::paused)
            resumeGame();
        else if (phase == Phase::playing)
            pauseGame();
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        if (phase == Phase::result)
            startPlay();
        else if (phase == Phase::paused)
            resumeGame();
        return true;
    }
    if (key == juce::KeyPress::spaceKey)
    {
        activateRubato();
        return true;
    }

    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (mods.isCtrlDown() || mods.isAltDown() || mods.isCommandDown())
        return phase != Phase::result;   // atalhos globais (Ctrl+1..5, transporte) não agem no meio da partida
    if ((code & 0x10000) != 0)
        return phase != Phase::result;   // F1-F12/setas: comandos do perfil não agem no meio da partida
    if (pcKeys.count (code) != 0)
        return true;   // repetição automática

    const auto c = key.getTextCharacter();
    if (c == 'z' || c == 'Z' || c == 'x' || c == 'X')
    {
        pcOctave = juce::jlimit (-3, 3, pcOctave + (c == 'x' || c == 'X' ? 1 : -1));
        ctx.setStatus (L"Oitava do PC: " + juce::String (pcOctave > 0 ? "+" : "") + juce::String (pcOctave), false);
        return true;
    }
    const bool pads = launch.mode == practice::Mode::pads;
    if (c >= '1' && c <= '8')
    {
        const int note = pads ? practice::padLaneNotes[(size_t) (c - '1')] : -1;
        pcKeys[code] = note;
        if (note >= 0)
            sendPcNote (note, 112, true);
        return true;
    }
    if (const int semitone = play::pcKeyToSemitone (c); semitone >= 0)
    {
        int note = -1;
        if (! pads)
        {
            note = juce::jlimit (0, 127, practice::pcKeysBase (chart.lowNote, pcOctave) + semitone);
        }
        else if (prefs.keysAsPads)
        {
            const int lane = practice::keyToPadLane (practice::pcKeysBase (launch.range.first, pcOctave) + semitone, launch.range.first);
            note = lane >= 0 ? practice::padLaneNotes[(size_t) lane] : -1;
        }
        pcKeys[code] = note;
        if (note >= 0)
            sendPcNote (note, pads ? 112 : 100, true);
        return true;
    }
    return phase != Phase::result;   // nada cai nos comandos do perfil no meio da partida
}

void PracticeGameStage::handleKeyStateChanged()
{
    for (auto it = pcKeys.begin(); it != pcKeys.end();)
    {
        if (! juce::KeyPress::isKeyCurrentlyDown (it->first))
        {
            if (it->second >= 0)
                sendPcNote (it->second, 0, false);
            it = pcKeys.erase (it);
        }
        else
        {
            ++it;
        }
    }
}

void PracticeGameStage::handleController (int device, int cc, int value)
{
    const int slot = playerSlot();
    if (slot < 0 || ! ctx.midiDeviceOf || ctx.midiDeviceOf (ctx.editor.project().tracks[(size_t) slot]) != device)
        return;
    if ((cc == 64 && value >= 64) || (cc == 1 && value > 100))   // pedal de sustain ou mod wheel
        activateRubato();
}

// ---------------------------------------------------------------------------
// Efeitos
// ---------------------------------------------------------------------------

juce::Colour PracticeGameStage::noteColour (const practice::ChartNote& n) const
{
    if (n.gold)
        return gold;
    return launch.mode == practice::Mode::pads ? practiceui::laneColour (n.lane) : pcColour (n.n);
}

juce::Point<float> PracticeGameStage::laneCentre (int lane) const
{
    const auto a = gameArea.toFloat();
    const float W = a.getWidth(), H = a.getHeight();
    if (launch.mode == practice::Mode::pads)
    {
        const float hitY = H - 118.0f;
        const float bottomW = juce::jmin (W - 80.0f, (float) padCols.size() * 128.0f);
        const auto it = std::find (padCols.begin(), padCols.end(), lane);
        if (lane == 0 || it == padCols.end())
            return { a.getX() + W / 2, a.getY() + hitY };
        const int i = (int) (it - padCols.begin());
        const float u = -1.0f + ((float) i + 0.5f) * 2.0f / (float) padCols.size();
        return { a.getX() + W / 2 + u * bottomW / 2, a.getY() + hitY };
    }
    int whites = 0, wi = -1;
    for (int n = chart.lowNote; n <= chart.highNote; ++n)
        if (! isBlack (n))
        {
            if (n == (isBlack (lane) ? lane - 1 : lane))
                wi = whites;
            ++whites;
        }
    const float pad = 18.0f, kw = (W - pad * 2) / (float) juce::jmax (1, whites), bw = kw * 0.62f;
    const float kbH = juce::jlimit (86.0f, 150.0f, H * 0.18f), hitY = H - kbH - 6.0f;
    const float x = isBlack (lane) ? pad + (float) (wi + 1) * kw : pad + ((float) wi + 0.5f) * kw;
    juce::ignoreUnused (bw);
    return { a.getX() + x, a.getY() + hitY };
}

void PracticeGameStage::spark (int lane, juce::Colour c, int n)
{
    auto& rnd = juce::Random::getSystemRandom();
    const auto p = laneCentre (lane);
    for (int i = 0; i < n; ++i)
    {
        const float a = -juce::MathConstants<float>::halfPi + (rnd.nextFloat() - 0.5f) * 2.2f;
        const float v = 120.0f + rnd.nextFloat() * 260.0f;
        sparks.push_back ({ p.x, p.y, std::cos (a) * v, std::sin (a) * v, 1.0f, 1.5f + rnd.nextFloat() * 2.5f, c });
    }
}

void PracticeGameStage::pop (const juce::String& text, int lane, juce::Colour c, bool big)
{
    juce::Point<float> p = lane < 0 ? juce::Point<float> ((float) gameArea.getCentreX(), (float) gameArea.getY() + gameArea.getHeight() * 0.3f)
                                    : laneCentre (lane);
    if (! big)
        pops.erase (std::remove_if (pops.begin(), pops.end(), [&] (const Pop& q) { return ! q.big && std::abs (q.x - p.x) <= 30.0f; }), pops.end());
    pops.push_back ({ text, p.x, big ? p.y : p.y - 34.0f, c, big, nowMs() });
}

void PracticeGameStage::updateFx (float dt)
{
    for (auto& s : sparks)
    {
        s.x += s.vx * dt;
        s.y += s.vy * dt;
        s.vy += 520.0f * dt;
        s.life -= dt * 1.8f;
    }
    sparks.erase (std::remove_if (sparks.begin(), sparks.end(), [] (const Spark& s) { return s.life <= 0; }), sparks.end());
    if (demo.atSec < 0)
    {
        const double now = nowMs();
        pops.erase (std::remove_if (pops.begin(), pops.end(), [now] (const Pop& p) { return now - p.t0 >= (p.big ? 1300.0 : 650.0); }), pops.end());
    }
}

// ---------------------------------------------------------------------------
// Desenho
// ---------------------------------------------------------------------------

void PracticeGameStage::resized()
{
    auto r = getLocalBounds();
    hudArea = r.removeFromTop (hudHeight);
    gameArea = r;
    pauseButton.setBounds (hudArea.getX() + 14, hudArea.getCentreY() - 15, 30, 30);
    pauseOverlay->setBounds (getLocalBounds());
    result.setBounds (getLocalBounds());
    if (demoFxPending && ! gameArea.isEmpty())
    {
        demoFxPending = false;
        seedDemoFx();
    }
}

void PracticeGameStage::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
    paintHud (g, hudArea);
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (gameArea);
        if (launch.mode == practice::Mode::pads)
            paintPads (g, gameArea.toFloat());
        else
            paintKeys (g, gameArea.toFloat());
        paintFx (g);
        paintBanner (g);
    }
}

void PracticeGameStage::paintHud (juce::Graphics& g, juce::Rectangle<int> r)
{
    g.setColour (theme::panel);
    g.fillRect (r);
    g.setColour (theme::border);
    g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
    if (game == nullptr)
        return;

    const bool active = game->rubatoActive (songNow);
    const int third = r.getWidth() / 3;

    // esquerda: título e modo
    g.setColour (theme::text);
    g.setFont (theme::font (14.0f, theme::Weight::semibold));
    const int tx = r.getX() + 54;
    g.drawText (launch.song.title, tx, r.getCentreY() - 19, third - 60, 20, juce::Justification::centredLeft, true);
    g.setColour (theme::muted);
    g.setFont (theme::font (12.0f));
    g.drawText (subtitle, tx, r.getCentreY() + 1, third - 60, 18, juce::Justification::centredLeft, true);

    // meio: placar, multiplicador, combo
    g.setColour (theme::text);
    g.setFont (theme::mono (28.0f));
    g.drawText (practiceui::groupDigits (game->score()), r.getCentreX() - 150, r.getY() + 8, 300, 32, juce::Justification::centred);
    {
        const int mult = game->multiplier();
        const juce::String m = juce::String (mult) + L"×";
        juce::Colour fg = theme::muted, bgc = theme::surface;
        if (active)            { fg = gold; bgc = gold.withAlpha (0.2f); }
        else if (mult >= 4)    { fg = theme::accentText; bgc = theme::accentSoft(); }
        else if (mult == 3)    { fg = juce::Colour (0xff22c3e6); bgc = fg.withAlpha (0.15f); }
        else if (mult == 2)    { fg = juce::Colour (0xff5ef0b0); bgc = fg.withAlpha (0.15f); }
        const juce::String combo = game->combo() >= 2 ? juce::String (game->combo()) + " seguidas" : juce::String();
        const float mw = practiceui::textWidth (m, 12.0f, theme::Weight::semibold) + 14.0f;
        const float cw = combo.isEmpty() ? 0.0f : practiceui::textWidth (combo, 12.0f) + 8.0f;
        float x = (float) r.getCentreX() - (mw + cw) / 2.0f;
        const juce::Rectangle<float> pill (x, (float) r.getY() + 44.0f, mw, 18.0f);
        if (active)
            fillGlow (g, pill, 6.0f, gold, 6.0f);
        g.setColour (bgc);
        g.fillRoundedRectangle (pill, 6.0f);
        g.setColour (fg);
        g.setFont (theme::mono (12.0f));
        g.drawText (m, pill, juce::Justification::centred);
        if (combo.isNotEmpty())
        {
            g.setColour (theme::muted);
            g.setFont (theme::font (12.0f));
            g.drawText (combo, (int) (pill.getRight() + 8.0f), (int) pill.getY(), (int) cw, 18, juce::Justification::centredLeft);
        }
    }

    // direita: medidores Rubato e Plateia
    const int meterW = juce::jmin (180, juce::jmax (80, third - 150));
    const int right = r.getRight() - 18;
    auto meterRow = [&] (int y, const juce::String& label, double value, bool isGold, const juce::String& tail, bool kbd)
    {
        const int tailW = 52;
        const int mx = right - tailW - 8 - meterW;
        g.setColour (theme::muted);
        g.setFont (theme::font (10.0f, theme::Weight::semibold).withExtraKerningFactor (0.06f));
        g.drawText (theme::upper (label), mx - 62, y - 6, 54, 12, juce::Justification::centredRight);
        const juce::Rectangle<float> bar ((float) mx, (float) y - 4.0f, (float) meterW, 8.0f);
        g.setColour (theme::field);
        g.fillRoundedRectangle (bar, 4.0f);
        g.setColour (theme::border2);
        g.drawRoundedRectangle (bar.reduced (0.5f), 4.0f, 1.0f);
        const float w = (float) juce::jlimit (0.0, 1.0, value) * bar.getWidth();
        if (w > 0.5f)
        {
            const auto fill = bar.withWidth (w);
            if (isGold)
            {
                if (value >= 0.5 && ! active)
                    fillGlow (g, fill, 4.0f, gold, 4.0f);
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xffffb347), fill.getX(), 0, gold, fill.getRight(), 0, false));
            }
            else if (value < 0.25)
                g.setColour (theme::danger);
            else
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe2ff8a), fill.getX(), 0, juce::Colour (0xff4cc38a), bar.getRight(), 0, false));
            g.fillRoundedRectangle (fill, 4.0f);
        }
        if (isGold)
        {
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            g.fillRect (bar.getCentreX(), bar.getY(), 1.0f, bar.getHeight());
        }
        const juce::Rectangle<float> t ((float) (right - tailW), (float) y - 9.0f, (float) tailW, 18.0f);
        if (kbd)
        {
            const float kw = practiceui::textWidth (tail, 11.0f) + 10.0f;
            const auto k = t.withWidth (kw);
            g.setColour (theme::panel2);
            g.fillRoundedRectangle (k, 4.0f);
            g.setColour (theme::border2);
            g.drawRoundedRectangle (k.reduced (0.5f), 4.0f, 1.0f);
            g.setColour (theme::muted);
            g.setFont (theme::font (11.0f));
            g.drawText (tail, k, juce::Justification::centred);
        }
        else
        {
            g.setColour (theme::muted);
            g.setFont (theme::mono (12.0f));
            g.drawText (tail, t, juce::Justification::centredLeft);
        }
    };
    const int judged = game->total() - game->pendingCount();
    const auto s = game->summary();
    const double acc = (s.perfect * 100.0 + s.great * 70.0 + s.good * 40.0) / (juce::jmax (1, judged) * 100.0);
    meterRow (r.getY() + 22, "Rubato", game->rubatoMeter(), true, L"Espaço", true);
    meterRow (r.getY() + 46, "Plateia", game->energy(), false, judged > 0 ? juce::String (acc * 100.0, 1) + "%" : juce::String (L"—"), false);

    // progresso
    const double end = loopEndSec > 0 ? juce::jmin (chart.lengthSec, loopEndSec) : chart.lengthSec;
    const double p = juce::jlimit (0.0, 1.0, (songNow - fromSec) / juce::jmax (1e-6, end - fromSec));
    g.setGradientFill (juce::ColourGradient (theme::gradTop, (float) r.getX(), 0, theme::gradBottom, (float) r.getRight(), 0, false));
    g.fillRect ((float) r.getX(), (float) r.getBottom() - 2.0f, (float) r.getWidth() * (float) p, 2.0f);
}

void PracticeGameStage::paintKeys (juce::Graphics& g, juce::Rectangle<float> a)
{
    const float W = a.getWidth(), H = a.getHeight(), X0 = a.getX(), Y0 = a.getY();
    const int lo = chart.lowNote, hi = chart.highNote;
    std::vector<int> whites;
    std::map<int, int> wi;
    for (int n = lo; n <= hi; ++n)
        if (! isBlack (n))
        {
            wi[n] = (int) whites.size();
            whites.push_back (n);
        }
    if (whites.empty())
        return;
    const float pad = 18.0f, kw = (W - pad * 2) / (float) whites.size(), bw = kw * 0.62f;
    auto laneX = [&] (int n) -> std::pair<float, float>
    {
        if (isBlack (n))
        {
            const auto it = wi.find (n - 1);
            const int i = it != wi.end() ? it->second : 0;
            return { X0 + pad + (float) (i + 1) * kw - bw / 2, bw };
        }
        const auto it = wi.find (n);
        return { X0 + pad + (float) (it != wi.end() ? it->second : 0) * kw, kw };
    };
    const float kbH = juce::jlimit (86.0f, 150.0f, H * 0.18f), hitY = Y0 + H - kbH - 6.0f, top = Y0 + 6.0f;
    const double t = drawTime(), vis = prefs.approach * launch.speed;
    auto yOf = [&] (double tt) { return (float) (hitY - (tt - t) / vis * (hitY - top)); };
    const bool active = game->rubatoActive (songNow);
    const double now = nowMs();

    // fundo da pista
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0d0e13), 0, Y0, active ? juce::Colour (0xff2a2411) : juce::Colour (0xff151722), 0, hitY, false));
    g.fillRect (X0 + pad, Y0, W - pad * 2, hitY - Y0);
    for (int n = lo; n <= hi; ++n)
        if (isBlack (n))
        {
            const auto [x, w] = laneX (n);
            g.setColour (juce::Colours::black.withAlpha (0.22f));
            g.fillRect (x, Y0, w, hitY - Y0);
        }
    for (int n : whites)
    {
        g.setColour (juce::Colours::white.withAlpha (n % 12 == 0 ? 0.09f : 0.035f));
        g.fillRect (laneX (n).first, Y0, 1.0f, hitY - Y0);
    }

    // linhas de tempo e compasso
    const int meter = juce::jmax (1, launch.song.meter);
    g.setFont (theme::mono (10.0f));
    for (size_t i = 0; i < chart.beatLines.size(); ++i)
    {
        const double bt = chart.beatLines[i];
        if (bt < t - 0.3 || bt > t + vis)
            continue;
        const bool bar = i % (size_t) meter == 0;
        const float yy = yOf (bt);
        g.setColour (juce::Colours::white.withAlpha (bar ? 0.13f : 0.045f));
        g.fillRect (X0 + pad, yy, W - pad * 2, 1.0f);
        if (bar)
        {
            g.setColour (theme::dim);
            g.drawText (juce::String ((int) (i / (size_t) meter) + 1), (int) (X0 + pad + 4), (int) yy - 16, 40, 12, juce::Justification::centredLeft);
        }
    }

    // notas (atrás do teclado: cortadas no topo dele)
    {
    juce::Graphics::ScopedSaveState noteClip (g);
    g.reduceClipRegion (juce::Rectangle<float> (X0, Y0, W, hitY + 4.0f - Y0).toNearestInt());
    for (size_t i = 0; i < chart.notes.size(); ++i)
    {
        const auto& x = chart.notes[i];
        const double end = x.t + x.d;
        if (end < t - 0.5)
            continue;
        if (x.t > t + vis)
            break;
        const auto st = game->noteState ((int) i);
        if (st == practice::Game::NoteState::outside)
            continue;
        const bool held = game->isHeld ((int) i);
        if (st == practice::Game::NoteState::hit && ! held)
            continue;
        const auto [lx, lw] = laneX (x.lane);
        const float y0 = held ? hitY : yOf (x.t);
        const float y1 = juce::jmin (y0 - 14.0f, yOf (end));
        const auto col = noteColour (x);
        const float alpha = st == practice::Game::NoteState::missed ? 0.25f : 1.0f;
        if (x.hold)
        {
            g.setColour (col.withAlpha (alpha * (held ? 0.95f : 0.55f)));
            g.fillRoundedRectangle (lx + lw * 0.3f, y1, lw * 0.4f, y0 - y1, 4.0f);
        }
        const float head = x.hold ? 16.0f : juce::jmax (14.0f, y0 - y1);
        if (! held)
        {
            const juce::Rectangle<float> r (lx + 2, y0 - head, lw - 4, head);
            if (x.t - t < 0.6 && alpha > 0.5f)
                fillGlow (g, r, 6.0f, col, 8.0f);
            g.setColour (col.withAlpha (alpha));
            g.fillRoundedRectangle (r, juce::jmin (6.0f, r.getWidth() / 2, r.getHeight() / 2));
            g.setColour (juce::Colours::white.withAlpha (0.35f * alpha));
            g.fillRect (lx + 6, y0 - head + 3, juce::jmax (0.0f, lw - 12), 2.0f);
            if (x.accent)
            {
                juce::Path d;
                const float cx = lx + lw / 2, cy = y0 - head / 2;
                d.addQuadrilateral (cx, cy - 5, cx + 5, cy, cx, cy + 5, cx - 5, cy);
                g.setColour (juce::Colours::white.withAlpha (alpha));
                g.fillPath (d);
            }
        }
    }

    }
    // linha de acerto
    const auto line = active ? gold : hitGreen;
    fillGlow (g, { X0 + pad, hitY - 1, W - pad * 2, 2.0f }, 1.0f, line, 7.0f);
    g.setColour (line);
    g.fillRect (X0 + pad, hitY - 1, W - pad * 2, 2.0f);

    // teclado
    const float ky = hitY + 4, kh = Y0 + H - ky - 4;
    std::set<int> next;
    for (size_t i = 0; i < chart.notes.size(); ++i)
    {
        const auto& x = chart.notes[i];
        if (x.t > t + 0.25 * launch.speed)
            break;
        if (x.t >= t - 0.05 && game->noteState ((int) i) == practice::Game::NoteState::pending)
            next.insert (x.lane);
    }
    auto keyFill = [&] (int n, bool white) -> juce::Colour
    {
        const auto f = flash.find (n);
        if (down.count (n) != 0)
            return f != flash.end() && now - f->second.t < 300 ? f->second.c : (white ? juce::Colour (0xffd7f5b7) : juce::Colour (0xff5d7a3c));
        if (next.count (n) != 0)
            return white ? juce::Colour (0xffeef9e2) : juce::Colour (0xff3a4a2a);
        return white ? juce::Colours::white : juce::Colour (0xff1b1d26);
    };
    for (int n : whites)
    {
        const auto [x, w] = laneX (n);
        g.setColour (keyFill (n, true));
        g.fillRoundedRectangle (x + 1, ky, w - 2, kh, juce::jmin (5.0f, (w - 2) / 2));
        if (n % 12 == 0)
        {
            g.setColour (theme::muted);
            g.setFont (theme::font (10.0f, theme::Weight::semibold));
            g.drawText ("C" + juce::String (n / 12 - 1), (int) x, (int) (ky + kh - 20), (int) w, 14, juce::Justification::centred);
        }
    }
    for (int n = lo; n <= hi; ++n)
        if (isBlack (n))
        {
            const auto [x, w] = laneX (n);
            g.setColour (keyFill (n, false));
            g.fillRoundedRectangle (x, ky - 1, w, kh * 0.62f, 4.0f);
        }
    // nota errada: pisca a coluna em vermelho
    for (const auto& [n, f] : flash)
    {
        if (n < lo || n > hi || now - f.t > 220 || ! f.bad)
            continue;
        const auto [x, w] = laneX (n);
        g.setColour (f.c.withAlpha (0.35f * (float) (1.0 - (now - f.t) / 220.0)));
        g.fillRect (x, hitY - 60, w, 60.0f);
    }
}

void PracticeGameStage::paintPads (juce::Graphics& g, juce::Rectangle<float> a)
{
    const float W = a.getWidth(), H = a.getHeight(), X0 = a.getX(), Y0 = a.getY();
    const int nc = juce::jmax (1, (int) padCols.size());
    const float hitY = Y0 + H - 118.0f, topY = Y0 + 30.0f, cx = X0 + W / 2;
    const float bottomW = juce::jmin (W - 80.0f, (float) nc * 128.0f), K = 2.4f, sEnd = 1.0f / (1.0f + K);
    const double t = drawTime(), vis = prefs.approach * launch.speed;
    struct P { float s, y; };
    auto proj = [&] (double z) -> P
    {
        const float s = 1.0f / (1.0f + K * (float) juce::jmax (-0.08, z));
        return { s, topY + (hitY - topY) * (s - sEnd) / (1.0f - sEnd) };
    };
    auto X = [&] (float u, float s) { return cx + u * bottomW / 2 * s; };
    auto colU = [&] (int i) { return -1.0f + ((float) i + 0.5f) * 2.0f / (float) nc; };
    const bool active = game->rubatoActive (songNow);
    const double now = nowMs();

    // pista
    const auto p1 = proj (1.0), p0 = proj (-0.08);
    juce::Path road;
    road.startNewSubPath (X (-1, p1.s), p1.y);
    road.lineTo (X (1, p1.s), p1.y);
    road.lineTo (X (1, p0.s), p0.y);
    road.lineTo (X (-1, p0.s), p0.y);
    road.closeSubPath();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0d0e13), 0, p1.y, active ? juce::Colour (0xff3a3115) : juce::Colour (0xff1b1d29), 0, p0.y, false));
    g.fillPath (road);
    g.setColour (juce::Colours::white.withAlpha (0.08f));
    for (int i = 0; i <= nc; ++i)
    {
        const float u = -1.0f + (float) i * 2.0f / (float) nc;
        g.drawLine (X (u, p1.s), p1.y, X (u, p0.s), p0.y, 1.0f);
    }
    const int meter = juce::jmax (1, launch.song.meter);
    for (size_t i = 0; i < chart.beatLines.size(); ++i)
    {
        const double z = (chart.beatLines[i] - t) / vis;
        if (z < -0.08 || z > 1)
            continue;
        const auto p = proj (z);
        const bool bar = i % (size_t) meter == 0;
        g.setColour (juce::Colours::white.withAlpha (bar ? 0.16f : 0.05f));
        g.fillRect (X (-1, p.s), p.y, bottomW * p.s, bar ? 2.0f : 1.0f);
    }

    // alvos
    {
        const auto kc = practiceui::laneColour (0);
        const auto kf = flash.find (0);
        const bool kd = down.count (0) != 0;
        const juce::Rectangle<float> bar (X (-1, 1), hitY - 3, bottomW, 6.0f);
        if (kd || (kf != flash.end() && now - kf->second.t < 150))
            fillGlow (g, bar, 3.0f, kc, 10.0f);
        g.setColour (kc.withAlpha (kd ? 1.0f : 0.35f));
        g.fillRect (bar);
    }
    const float r0 = juce::jmin (42.0f, bottomW / (float) nc * 0.34f);
    for (int i = 0; i < (int) padCols.size(); ++i)
    {
        const int lane = padCols[(size_t) i];
        const auto lc = practiceui::laneColour (lane);
        const float x = X (colU (i), 1);
        const bool d = down.count (lane) != 0;
        const auto f = flash.find (lane);
        const bool bad = f != flash.end() && f->second.bad && now - f->second.t < 200;
        const juce::Rectangle<float> e (x - r0, hitY - r0 * 0.62f, r0 * 2, r0 * 1.24f);
        g.setColour (d ? lc.withAlpha (0.9f) : juce::Colour (0xff14151c));
        g.fillEllipse (e);
        g.setColour (bad ? (lane == 1 ? juce::Colours::white : red) : lc);
        g.drawEllipse (e, 4.0f);
        g.setColour (theme::muted);
        g.setFont (theme::font (11.0f, theme::Weight::semibold));
        g.drawText (practiceui::laneName (lane), (int) (x - 60), (int) (hitY + r0 + 5), 120, 14, juce::Justification::centred);
        g.setColour (theme::dim);
        g.setFont (theme::mono (10.0f));
        g.drawText (juce::String (lane + 1), (int) (x - 30), (int) (hitY + r0 + 20), 60, 13, juce::Justification::centred);
    }
    g.setColour (practiceui::laneColour (0));
    g.setFont (theme::font (11.0f, theme::Weight::semibold));
    g.drawText (L"Bumbo · 1", (int) (X (-1, 1) - 110), (int) hitY - 7, 100, 14, juce::Justification::centredRight);

    // notas (de trás para frente)
    for (int i = (int) chart.notes.size() - 1; i >= 0; --i)
    {
        const auto& x = chart.notes[(size_t) i];
        const auto st = game->noteState (i);
        if (st == practice::Game::NoteState::hit || st == practice::Game::NoteState::outside)
            continue;
        const double z = (x.t - t) / vis;
        if (z > 1 || z < -0.08)
            continue;
        const auto p = proj (z);
        const auto col = noteColour (x);
        const float alpha = st == practice::Game::NoteState::missed ? 0.25f : (float) juce::jmin (1.0, (1.0 - z) * 4.0);
        if (x.lane == 0)
        {
            g.setColour (col.withAlpha (alpha));
            g.fillRoundedRectangle (X (-1, p.s) + 4 * p.s, p.y - 5 * p.s, bottomW * p.s - 8 * p.s, 10 * p.s, 4 * p.s);
            continue;
        }
        const auto it = std::find (padCols.begin(), padCols.end(), x.lane);
        if (it == padCols.end())
            continue;
        const float gx = X (colU ((int) (it - padCols.begin())), p.s), r = r0 * p.s * 0.9f;
        const juce::Rectangle<float> e (gx - r, p.y - r * 0.62f, r * 2, r * 1.24f);
        if (z < 0.3 && alpha > 0.5f)
        {
            g.setColour (col.withAlpha (0.18f * alpha));
            g.fillEllipse (e.expanded (6.0f));
        }
        g.setColour (col.withAlpha (alpha));
        g.fillEllipse (e);
        g.setColour (juce::Colours::white.withAlpha (0.75f * alpha));
        g.fillEllipse (gx - r * 0.55f, p.y - r * 0.12f - r * 0.2f, r * 1.1f, r * 0.4f);
        if (x.gold)
        {
            g.setColour (juce::Colours::white.withAlpha (alpha));
            g.drawEllipse (e, 2.0f * p.s);
        }
    }
}

void PracticeGameStage::paintFx (juce::Graphics& g)
{
    for (const auto& s : sparks)
    {
        g.setColour (s.c.withAlpha (juce::jlimit (0.0f, 1.0f, s.life)));
        g.fillEllipse (s.x - s.r, s.y - s.r, s.r * 2, s.r * 2);
    }
    const double now = nowMs();
    for (const auto& p : pops)
    {
        const double life = p.big ? 1300.0 : 650.0;
        const float a = demo.atSec >= 0 ? 0.15f : (float) ((now - p.t0) / life);
        if (a >= 1.0f)
            continue;
        g.setColour (p.c.withAlpha (1.0f - a * a));
        g.setFont (theme::font (p.big ? 30.0f : 14.0f, theme::Weight::semibold));
        const float y = p.y - a * (p.big ? 18.0f : 26.0f);
        g.drawText (p.text, juce::Rectangle<float> (p.x - 160.0f, y - (p.big ? 30.0f : 16.0f), 320.0f, p.big ? 36.0f : 20.0f),
                    juce::Justification::centredBottom);
    }
}

void PracticeGameStage::paintBanner (juce::Graphics& g)
{
    const auto a = gameArea.toFloat();
    if (phase == Phase::countdown)
    {
        const int n = 3 - (int) ((nowMs() - countdownStart) / 420.0);
        if (n >= 1)
        {
            g.setColour (theme::text);
            g.setFont (theme::font (46.0f, theme::Weight::semibold));
            g.drawText (juce::String (n), a.withHeight (60.0f).withY (a.getY() + a.getHeight() * 0.4f - 30.0f), juce::Justification::centred);
        }
        return;
    }
    if (phase != Phase::playing || game == nullptr)
        return;
    juce::String text;
    if (launch.wait && game->waitPoint() >= 0 && songNow >= game->waitPoint() - 1e-6)
        text = L"Esperando a nota…";
    else if (songNow < fromSec)
        text = L"Prepare-se…";
    if (text.isEmpty())
        return;
    const float w = practiceui::textWidth (text, 13.0f) + 32.0f;
    const juce::Rectangle<float> r (a.getCentreX() - w / 2, a.getY() + 50.0f, w, 34.0f);
    g.setColour (juce::Colour (0xe614151c));
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (theme::border2);
    g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
    g.setColour (theme::text);
    g.setFont (theme::font (13.0f));
    g.drawText (text, r, juce::Justification::centred);
}

} // namespace bb
