#include "practice/Judge.h"

namespace bb::practice
{

namespace
{
constexpr double judgeMs[3] = { 40, 80, 130 };
constexpr int judgePts[3] = { 100, 70, 40 };
constexpr double starAt[5] = { 0.40, 0.55, 0.70, 0.85, 0.95 };
constexpr double rubatoBeats = 16;
constexpr double eps = 1e-6;

Grade gradeOf (int i) { return i == 0 ? Grade::perfect : i == 1 ? Grade::great : Grade::good; }
}

int starsFor (double accuracy, bool failed)
{
    if (failed)
        return 0;
    int n = 0;
    for (double s : starAt)
        if (accuracy >= s - 1e-9)
            ++n;
    return n;
}

Game::Game (const Chart& c, const GameOptions& o, const TempoMap* tempo)
    : chart (c), opt (o), tempoMap (tempo != nullptr ? *tempo : TempoMap ({})), state (c.notes.size(), State::pending)
{
    if (opt.speed <= 0)
        opt.speed = 1;
    for (size_t i = 0; i < chart.notes.size(); ++i)
        byLane[chart.notes[i].lane].push_back ((int) i);
    resetSection();
}

// Notas do trecho voltam a pendentes; as de fora não contam (Rubato: estado 3 antes do início, ignoradas depois
// do fim do laço).
void Game::resetSection()
{
    phraseLeft.clear();
    phraseFail.clear();
    held.clear();
    missIdx = 0;
    sectionTotal = 0;
    haveLastT = false;
    for (size_t i = 0; i < chart.notes.size(); ++i)
    {
        const double t = chart.notes[i].t;
        const bool inside = t >= opt.fromSec - eps && (opt.toSec <= 0 || t < opt.toSec);
        state[i] = inside ? State::pending : State::outside;
        if (inside)
        {
            ++phraseLeft[chart.notes[i].phrase];
            ++sectionTotal;
        }
    }
}

void Game::restartSection()
{
    if (! finished())
        resetSection();
}

Game::NoteState Game::noteState (int idx) const
{
    if (idx < 0 || idx >= (int) state.size())
        return NoteState::outside;
    switch (state[(size_t) idx])
    {
        case State::pending: return NoteState::pending;
        case State::hit:     return NoteState::hit;
        case State::missed:  return NoteState::missed;
        case State::outside: break;
    }
    return NoteState::outside;
}

bool Game::isHeld (int idx) const
{
    for (const auto& [lane, h] : held)
        if (h.note == idx)
            return true;
    return false;
}

int Game::pendingCount() const
{
    return (int) std::count (state.begin(), state.end(), State::pending);
}

double Game::endSec() const
{
    return opt.toSec > 0 ? std::min (chart.lengthSec, opt.toSec + 1.0) : chart.lengthSec;
}

double Game::windowMs (int grade) const { return judgeMs[grade] * (active ? 1.4 : 1.0); }

int Game::multiplier() const { return std::min (4, 1 + comboCount / 10) * (active ? 2 : 1); }

int Game::firstPending() const
{
    for (size_t i = (size_t) missIdx; i < state.size(); ++i)
        if (state[i] == State::pending)
            return (int) i;
    return -1;
}

double Game::waitPoint() const
{
    if (! opt.wait)
        return -1;
    const int i = firstPending();
    return i < 0 ? -1 : chart.notes[(size_t) i].t;
}

bool Game::waiting (double songSec) const
{
    const double w = waitPoint();
    return w >= 0 && w <= songSec + eps;
}

std::optional<HitResult> Game::press (int lane, int velocity, double songSec)
{
    if (finished())
        return std::nullopt;

    const auto it = byLane.find (lane);
    const double win = windowMs (2) / 1000.0 * opt.speed;
    int best = -1;
    double bd = 1e300;
    if (it != byLane.end())
        for (int idx : it->second)
        {
            const auto& x = chart.notes[(size_t) idx];
            if (x.t > songSec + win)
                break;
            if (state[(size_t) idx] != State::pending)
                continue;
            const double d = std::abs (x.t - songSec);
            if (d < bd)
            {
                bd = d;
                best = idx;
            }
        }

    if (opt.wait && waiting (songSec))
    {
        // qualquer nota do acorde que está esperando vale, em qualquer ordem
        const double wp = waitPoint();
        int chosen = -1;
        if (it != byLane.end())
            for (int idx : it->second)
                if (state[(size_t) idx] == State::pending && std::abs (chart.notes[(size_t) idx].t - wp) < 0.002)
                {
                    chosen = idx;
                    break;
                }
        if (chosen < 0 && bd <= win)
            chosen = best;
        if (chosen < 0)
        {
            registerWrong();
            return HitResult { Grade::wrong, -1, 0, 0 };
        }
        return registerHit (chosen, Grade::perfect, 0);
    }

    if (best < 0 || bd > win)
    {
        registerWrong();
        return HitResult { Grade::wrong, -1, 0, 0 };
    }

    const double err = (songSec - chart.notes[(size_t) best].t) / opt.speed * 1000.0;
    int g = 2;
    for (int i = 0; i < 3; ++i)
        if (std::abs (err) <= windowMs (i))
        {
            g = i;
            break;
        }
    if (chart.notes[(size_t) best].accent && velocity < 90)
        g = 2;   // acentuada sem força: Bom
    return registerHit (best, gradeOf (g), err);
}

HitResult Game::registerHit (int idx, Grade g, double errMs)
{
    state[(size_t) idx] = State::hit;
    const int gi = g == Grade::perfect ? 0 : g == Grade::great ? 1 : 2;
    (gi == 0 ? nPerfect : gi == 1 ? nGreat : nGood)++;
    ++comboCount;
    bestCombo = std::max (bestCombo, comboCount);
    const int pts = judgePts[gi] * multiplier();
    scoreValue += pts;
    errors.push_back (errMs);
    energyValue = std::min (1.0, energyValue + (gi == 0 ? 0.03 : 0.02));
    const auto& x = chart.notes[(size_t) idx];
    if (x.hold)
        held[x.lane] = { idx, x.t, g };
    judged (idx);
    return { g, idx, errMs, pts };
}

void Game::registerMiss (int idx)
{
    state[(size_t) idx] = State::missed;
    ++nMiss;
    comboCount = 0;
    phraseFail.insert (chart.notes[(size_t) idx].phrase);
    energyValue -= 0.07;
    judged (idx);
    checkFail();
}

void Game::registerWrong()
{
    ++nWrong;
    if (opt.wait)
        return;
    if (opt.diff == Difficulty::hard || opt.diff == Difficulty::expert)
    {
        comboCount = 0;
        energyValue -= 0.03;
        checkFail();
    }
}

void Game::checkFail()
{
    if (opt.canFail && ! opt.practice && energyValue <= 0)
        didFail = true;
}

void Game::judged (int idx)
{
    const auto& x = chart.notes[(size_t) idx];
    int& left = phraseLeft[x.phrase];
    --left;
    if (left == 0 && x.gold && phraseFail.count (x.phrase) == 0 && ! opt.practice)
        meter = std::min (1.0, meter + 0.25);
}

void Game::release (int lane, double)
{
    held.erase (lane);
}

double Game::bpmAtSec (double sec) const
{
    return tempoMap.bpmAt (tempoMap.toBeats (sec));
}

// queda do medidor entre dois instantes: cheio dura 16 tempos
double Game::drain (double from, double to) const
{
    return std::max (0.0, to - from) * bpmAtSec (to) / 60.0 / rubatoBeats;
}

std::vector<HitResult> Game::advance (double songSec)
{
    std::vector<HitResult> out;
    if (finished())
        return out;

    if (! opt.wait)
    {
        const double win = windowMs (2) / 1000.0 * opt.speed;
        while (missIdx < (int) state.size() && chart.notes[(size_t) missIdx].t < songSec - win)
        {
            const int i = missIdx++;
            if (state[(size_t) i] == State::pending)
            {
                registerMiss (i);
                out.push_back ({ Grade::miss, i, 0, 0 });
                if (didFail)
                    return out;
            }
        }
    }

    for (auto it = held.begin(); it != held.end();)
    {
        auto& h = it->second;
        const auto& n = chart.notes[(size_t) h.note];
        const double end = std::min (songSec, n.t + n.d);
        if (end > h.last)
        {
            const double pts = (end - h.last) / opt.speed * 60.0 * multiplier();
            scoreValue += pts;
            h.last = end;
            out.push_back ({ h.grade, h.note, 0, (int) std::lround (pts), true });
        }
        it = songSec >= n.t + n.d ? held.erase (it) : std::next (it);
    }

    if (haveLastT && active)
    {
        meter -= drain (lastT, songSec);
        if (meter <= 0)
        {
            meter = 0;
            active = false;
        }
    }
    lastT = songSec;
    haveLastT = true;

    if (songSec >= endSec())
        didEnd = true;
    return out;
}

bool Game::activateRubato (double songSec)
{
    if (finished() || active || meter < 0.5 || opt.practice)
        return false;
    active = true;
    lastT = songSec;
    haveLastT = true;
    return true;
}

bool Game::rubatoActive (double songSec) const
{
    if (! active)
        return false;
    return ! haveLastT || meter - drain (lastT, songSec) > 0;
}

Game::Summary Game::summary() const
{
    Summary s;
    s.score = score();
    s.perfect = nPerfect;
    s.great = nGreat;
    s.good = nGood;
    s.miss = nMiss;
    s.wrong = nWrong;
    s.total = sectionTotal;
    s.maxCombo = bestCombo;
    s.failed = didFail;
    s.practice = opt.practice;
    const double pts = nPerfect * 100.0 + nGreat * 70.0 + nGood * 40.0;
    s.accuracy = pts / (std::max (1, s.total) * 100.0);
    s.stars = starsFor (s.accuracy, didFail);
    s.fullCombo = ! didFail && nMiss == 0 && nPerfect + nGreat + nGood == std::max (1, s.total);   // vazia: não
    s.errorsMs = errors;
    double sum = 0;
    for (double e : errors)
        sum += e;
    s.meanErrorMs = errors.empty() ? 0 : sum / (double) errors.size();
    return s;
}

} // namespace bb::practice
