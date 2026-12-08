#include "looper/LooperSession.h"

#include "engine/AudioEngine.h"
#include "timeline/ProjectEditor.h"

#include <algorithm>
#include <cmath>

namespace bb::looper
{

LooperSession::LooperSession (AudioEngine& e, tl::ProjectEditor& ed)
    : engine (e), looperEngine (e.getLooper()), editor (ed)
{
}

LooperSession::~LooperSession()
{
    stopRecording();
    looperEngine.beginUpdate();
    for (int i = 0; i < maxLoops; ++i)
        looperEngine.publish (i, nullptr, 0);
    looperEngine.endUpdate();
}

// ---------------------------------------------------------------------------
// Projeto e faixas
// ---------------------------------------------------------------------------

double LooperSession::sampleRate() const
{
    const double sr = engine.getSampleRate();
    return sr > 0.0 ? sr : (double) editor.project().sampleRate;
}

double LooperSession::bpm() const       { return editor.project().bpm; }
int LooperSession::beatsPerBar() const  { return juce::jmax (1, editor.project().beatsPerBar); }

Pos LooperSession::barLength() const
{
    return juce::jmax<Pos> (1, std::llround (60.0 / juce::jmax (1.0, bpm()) * beatsPerBar() * sampleRate()));
}

int LooperSession::sourceSlot (const juce::String& instrumentId) const
{
    // O loop grava o canal do instrumento de origem (índice dele em Project::instruments).
    if (instrumentId.isEmpty())
        return -1;
    const auto& instruments = editor.project().instruments;
    for (int i = 0; i < (int) instruments.size() && i < tl::maxInstruments; ++i)
        if (instruments[(size_t) i].id == instrumentId)
            return instruments[(size_t) i].input.kind != tl::InputKind::none ? i : -1;
    return -1;
}

int LooperSession::sourceSkip (int channel) const
{
    // O mesmo descarte da gravação de uma faixa nesse canal de instrumento, como se só ela gravasse.
    bool recorded[tl::maxInstruments] {};
    int latency[tl::maxInstruments] {};
    tl::SourceKind kinds[tl::maxInstruments] {};
    const auto& instruments = editor.project().instruments;
    for (int i = 0; i < (int) instruments.size() && i < tl::maxInstruments; ++i)
        kinds[i] = tl::sourceOf (instruments[(size_t) i].input).kind;
    recorded[channel] = true;
    latency[channel] = engine.getInstrumentLatency (channel);
    return recordSkipFor (recorded, latency, inputCompensation, kinds, channel);
}

void LooperSession::setRecordSource (int channel)
{
    const int skip = channel >= 0 ? sourceSkip (channel) : 0;
    if (channel == recordSlot && skip == recordSkip)
        return;
    recordSlot = channel;
    recordSkip = skip;
    looperEngine.setRecordSource (channel, skip);
}

void LooperSession::reportWriteFailures()
{
    for (const auto& f : writer.takeFailures())
        if (onError)
            onError (juce::String (L"Não foi possível gravar a camada do looper ") + f.getFullPathName());
}

void LooperSession::load (const juce::File& audioDir)
{
    stopAll();
    trimming = false;
    trims.clear();
    lastOpTrim = false;
    lastLoop = -1;
    audioFolder = audioDir;

    const auto& m = editor.project().looper;
    syncOn = m.sync;
    barsCount = juce::jlimit (0, 32, m.bars);
    masterGainValue = juce::jlimit (0.0f, LooperEngine::maxMasterGain, m.gain);
    master = juce::jmax<Pos> (0, m.masterLength);

    loopList.clear();
    bool anyLayers = false;
    juce::StringArray unreadable, rateMismatch;
    for (const auto& d : m.loops)
    {
        if ((int) loopList.size() >= maxLoops)
            break;
        Loop l;
        l.id = d.id;
        l.name = d.name;
        l.source = d.sourceInstrumentId;
        if (l.source.isEmpty() && d.legacySourceTrackId.isNotEmpty())   // projeto antigo: o instrumento da faixa de origem
            if (const auto* t = tl::findTrack (editor.project(), d.legacySourceTrackId))
                l.source = t->instrumentId;
        l.colour = d.colour;
        l.mult = d.mult;
        l.gain = juce::jlimit (0.0f, LooperEngine::maxLoopGain, d.gain);
        l.muted = d.muted;
        for (const auto& f : d.layers)
        {
            l.nextLayer = juce::jmax (l.nextLayer, layerNumber (f, l.id) + 1);
            Buffer b;
            double rate = 0.0;
            if (master > 0 && audioDir != juce::File() && readLayerWav (audioDir.getChildFile (f), b, &rate))
            {
                l.layers.push_back ({ std::make_shared<const Buffer> (std::move (b)), f });
                if (std::abs (rate - sampleRate()) > 0.5)
                    rateMismatch.add (f + " (" + juce::String (rate, 0) + " Hz)");
            }
            else
            {
                // Mantém a camada (sem áudio): continua listada, salva e protegida contra a limpeza de órfãos.
                l.layers.push_back ({ nullptr, f });
                unreadable.add (f);
            }
        }
        l.state = l.layers.empty() ? LoopState::empty : LoopState::playing;
        anyLayers = anyLayers || ! l.layers.empty();
        loopList.push_back (std::move (l));
    }
    if (! anyLayers)
        master = 0;

    looperEngine.setMasterLength (master);
    looperEngine.setMasterGain (masterGainValue);
    looperEngine.beginUpdate();
    for (int i = 0; i < (int) loopList.size(); ++i)
        remix (i);
    publishAll();
    looperEngine.endUpdate();
    changed();

    if (onError)
    {
        if (! unreadable.isEmpty())
            onError (juce::String (L"Não foi possível ler camadas do looper (mantidas no projeto): ") + unreadable.joinIntoString (", "));
        if (! rateMismatch.isEmpty())
            onError (juce::String (L"Camadas do looper gravadas em outra taxa de amostragem (tocam em outro tom): ")
                     + rateMismatch.joinIntoString (", "));
    }
}

void LooperSession::store (const juce::File& audioDir)
{
    audioFolder = audioDir;
    LooperProject p;
    p.masterLength = master;
    p.sync = syncOn;
    p.bars = barsCount;
    p.gain = masterGainValue;
    for (const auto& l : loopList)
    {
        LoopData d;
        d.id = l.id;
        d.name = l.name;
        d.colour = l.colour;
        d.sourceInstrumentId = l.source;
        d.mult = l.mult;
        d.gain = l.gain;
        d.muted = l.muted;
        for (const auto& layer : l.layers)
        {
            d.layers.push_back (layer.file);
            if (layer.audio == nullptr)
                continue;   // não pôde ser lida ao abrir: o arquivo no disco fica como está
            // Apagado num salvamento enquanto estava no refazer/aparar, ou gravado sem projeto aberto.
            const auto f = audioDir.getChildFile (layer.file);
            if (audioDir != juce::File() && ! f.existsAsFile() && ! writer.isPending (f))
                writer.write (f, layer.audio, sampleRate());
        }
        p.loops.push_back (std::move (d));
    }
    reportWriteFailures();
    editor.setLooper (std::move (p));
}

// ---------------------------------------------------------------------------
// Loops
// ---------------------------------------------------------------------------

int LooperSession::addLoop()
{
    if ((int) loopList.size() >= maxLoops)
        return -1;
    Loop l;
    l.id = tl::newId();
    for (int n = 1;; ++n)   // primeiro "Loop N" livre
    {
        l.name = "Loop " + juce::String (n);
        if (std::none_of (loopList.begin(), loopList.end(), [&l] (const Loop& o) { return o.name == l.name; }))
            break;
    }
    l.colour = loopColour ((int) loopList.size());
    loopList.push_back (std::move (l));
    const int i = (int) loopList.size() - 1;
    looperEngine.setLoopGain (i, loopList.back().gain);
    looperEngine.setLoopMute (i, false);
    changed();
    return i;
}

void LooperSession::clearLoop (int i)
{
    if (! juce::isPositiveAndBelow (i, numLoops()))
        return;
    if (takeLoop == i)
        cancelTake();
    trimming = false;
    auto& l = loopList[(size_t) i];
    l.layers.clear();
    l.redo.clear();
    l.state = LoopState::empty;
    remix (i);
    layerOpDone();
    lastLoop = i;
    checkEmpty();
    changed();
}

void LooperSession::removeLoop (int i)
{
    if (! juce::isPositiveAndBelow (i, numLoops()))
        return;
    clearLoop (i);
    loopList.erase (loopList.begin() + i);
    if (takeLoop > i)
        --takeLoop;
    lastLoop = lastLoop == i ? -1 : (lastLoop > i ? lastLoop - 1 : lastLoop);
    publishAll();
    changed();
}

void LooperSession::clearAll()
{
    cancelTake();
    trimming = false;
    for (int i = 0; i < numLoops(); ++i)
    {
        auto& l = loopList[(size_t) i];
        l.layers.clear();
        l.redo.clear();
        l.state = LoopState::empty;
        l.mix = nullptr;
    }
    publishAll();
    layerOpDone();
    checkEmpty();
    changed();
}

void LooperSession::setSource (int i, const juce::String& instrumentId)
{
    if (! juce::isPositiveAndBelow (i, numLoops()) || takeLoop == i)
        return;
    loopList[(size_t) i].source = instrumentId;
    lastLoop = i;
    changed();
}

void LooperSession::setMult (int i, int m)
{
    if (! juce::isPositiveAndBelow (i, numLoops()) || (m != 1 && m != 2 && m != 4 && m != 8))
        return;
    auto& l = loopList[(size_t) i];
    if (! l.layers.empty() || l.state != LoopState::empty || master <= 0)
        return;
    l.mult = m;
    lastLoop = i;
    changed();
}

void LooperSession::setGain (int i, float g)
{
    if (! juce::isPositiveAndBelow (i, numLoops()))
        return;
    loopList[(size_t) i].gain = juce::jlimit (0.0f, LooperEngine::maxLoopGain, g);
    looperEngine.setLoopGain (i, loopList[(size_t) i].gain);
    lastLoop = i;
    changed();
}

void LooperSession::setMute (int i, bool on)
{
    if (! juce::isPositiveAndBelow (i, numLoops()))
        return;
    loopList[(size_t) i].muted = on;
    looperEngine.setLoopMute (i, on);
    lastLoop = i;
    changed();
}

void LooperSession::rename (int i, const juce::String& name)
{
    const auto n = name.trim();
    if (! juce::isPositiveAndBelow (i, numLoops()) || n.isEmpty())
        return;
    loopList[(size_t) i].name = n;
    changed();
}

void LooperSession::setMasterGain (float g)
{
    masterGainValue = juce::jlimit (0.0f, LooperEngine::maxMasterGain, g);
    looperEngine.setMasterGain (masterGainValue);
    changed();
}

void LooperSession::setSync (bool on)    { syncOn = on; changed(); }
void LooperSession::setBars (int n)      { barsCount = juce::jlimit (0, 32, n); changed(); }

void LooperSession::setWaitForSound (bool on, float db)
{
    waitOn = on;
    thresholdDb = juce::jlimit (-60.0f, -12.0f, db);
    changed();
}

// ---------------------------------------------------------------------------
// Gravar / tocar
// ---------------------------------------------------------------------------

void LooperSession::press (int i)
{
    if (! juce::isPositiveAndBelow (i, numLoops()))
        return;
    if (takeLoop >= 0 && takeLoop != i)
        return;   // um loop grava por vez
    lastLoop = i;
    trimming = false;
    auto& l = loopList[(size_t) i];

    switch (l.state)
    {
        case LoopState::armed:
            cancelTake();
            break;
        case LoopState::recording:
            if (take.kind == TakeKind::first)
                closeFirst();   // os outros fecham sozinhos depois de uma volta
            break;
        case LoopState::overdub:
            if (take.end < 0)
            {
                const Pos end = looperEngine.clock();
                if (end <= take.start)
                    cancelTake();
                else
                    take.end = end;
            }
            break;
        case LoopState::playing:
            if (master > 0)   // sem mestre só há camadas ilegíveis guardadas
                startOverdub (i);
            break;
        case LoopState::empty:
            if (master > 0)
                startCycle (i);
            else
                startFirst (i);
            break;
    }
    changed();
}

void LooperSession::beginTake (int i, TakeKind kind, int slot)
{
    Buffer scratch;
    LooperEngine::Chunk info;
    while (looperEngine.popRecorded (scratch, info)) {}   // restos de antes
    take = Take {};
    take.kind = kind;
    takeLoop = i;
    setRecordSource (slot);
    looperEngine.setRecording (true);
}

void LooperSession::startFirst (int i)
{
    const int slot = sourceSlot (loopList[(size_t) i].source);
    if (slot < 0)
        return;
    auto& l = loopList[(size_t) i];
    l.mult = 1;
    beginTake (i, TakeKind::first, slot);

    if (waitOn)
    {
        // O relógio anda desde já; o loop começa (âncora) 30 ms antes do primeiro pico acima do limiar.
        take.waiting = true;
        take.start = looperEngine.clock();
        l.state = LoopState::armed;
        looperEngine.requestPlay();
        running = true;
        return;
    }

    // Contagem: o relógio começa um compasso antes da âncora; o metrônomo clica nesse compasso.
    const Pos a = looperEngine.anchor();
    Pos start = a;
    if (countIn)
    {
        start = a + barLength();
        looperEngine.shiftAnchor (start - a);
        looperEngine.setCountInEnd (start);
        take.countingIn = true;
        l.state = LoopState::armed;
    }
    else
    {
        l.state = LoopState::recording;
    }
    take.start = start;
    looperEngine.requestPlay (a);
    running = true;
    if (barsCount > 0)
        take.end = start + closeFirstLength (barsCount * barLength(), syncOn, bpm(), beatsPerBar(), sampleRate());
}

void LooperSession::startCycle (int i)
{
    const int slot = sourceSlot (loopList[(size_t) i].source);
    if (slot < 0)
        return;
    beginTake (i, TakeKind::cycle, slot);
    Pos start;
    if (! running)
    {
        startPlaying();
        start = looperEngine.anchor();
    }
    else
    {
        // Margem de um bloco: o bloco em andamento pode já ter passado do ponto lido.
        start = nextBoundary (looperEngine.clock() + engine.getBlockSize(), looperEngine.anchor(), master);
    }
    take.start = start;
    take.end = start + loopLength (loopList[(size_t) i]);
    loopList[(size_t) i].state = LoopState::armed;
}

void LooperSession::startOverdub (int i)
{
    const int slot = sourceSlot (loopList[(size_t) i].source);
    if (slot < 0)
        return;
    beginTake (i, TakeKind::overdub, slot);
    Pos start;
    if (! running)
    {
        startPlaying();   // gravar num loop que toca com o looper parado começa a tocar (fase 0)
        start = looperEngine.anchor();
    }
    else
    {
        start = looperEngine.clock();
    }
    take.start = start;
    loopList[(size_t) i].state = LoopState::overdub;
}

void LooperSession::closeFirst()
{
    if (master > 0 || take.waiting || take.countingIn)
        return;   // já fechado (esperando o fim chegar da fila)
    const Pos recorded = juce::jmax<Pos> (1, looperEngine.clock() - take.start);
    const Pos len = closeFirstLength (recorded, syncOn, bpm(), beatsPerBar(), sampleRate());
    take.end = take.start + len;
    master = len;
    looperEngine.setMasterLength (len);
}

void LooperSession::stopRecording()
{
    looperEngine.setRecording (false);
    setRecordSource (-1);
    looperEngine.setCountInEnd (-1);
}

void LooperSession::cancelTake()
{
    if (takeLoop < 0)
        return;
    auto& l = loopList[(size_t) takeLoop];
    l.state = l.layers.empty() ? LoopState::empty : LoopState::playing;
    stopRecording();
    takeLoop = -1;
    take = Take {};
    checkEmpty();
}

void LooperSession::startPlaying()
{
    looperEngine.requestPlay (looperEngine.anchor());
    running = true;
}

void LooperSession::stopAll()
{
    cancelTake();   // primeiro loop gravando, overdub em andamento e armados são descartados
    if (running)
    {
        looperEngine.requestStop();
        running = false;
    }
}

void LooperSession::togglePlay()
{
    if (running)
        stopAll();
    else if (master > 0)
        startPlaying();
    changed();
}

void LooperSession::checkEmpty()
{
    if (takeLoop >= 0)
        return;
    for (const auto& l : loopList)
        if (! l.layers.empty())
            return;
    master = 0;
    looperEngine.setMasterLength (0);
    trimming = false;
    trims.clear();
    lastOpTrim = false;
    if (running)
    {
        looperEngine.requestStop();
        running = false;
    }
}

// ---------------------------------------------------------------------------
// Fila de gravação
// ---------------------------------------------------------------------------

bool LooperSession::refreshRecordSource()
{
    if (takeLoop < 0)
        return false;
    const int slot = sourceSlot (loopList[(size_t) takeLoop].source);
    if (slot < 0)
    {
        cancelTake();   // instrumento de origem apagado (ou sem entrada)
        return true;
    }
    setRecordSource (slot);   // o instrumento pode ter mudado de lugar ou de latência
    return false;
}

void LooperSession::poll()
{
    reportWriteFailures();
    bool dirty = refreshRecordSource();

    LooperEngine::Chunk info;
    while (looperEngine.popRecorded (chunk, info))
        if (takeLoop >= 0 && info.numSamples > 0)
        {
            const bool wasWaiting = take.waiting;
            feed (chunk, info.clock);
            dirty = dirty || wasWaiting != take.waiting;
        }

    if (takeLoop >= 0)
    {
        auto& l = loopList[(size_t) takeLoop];
        const Pos clk = looperEngine.clock();
        if (take.countingIn && clk >= take.start)
        {
            take.countingIn = false;
            looperEngine.setCountInEnd (-1);
            l.state = LoopState::recording;
            dirty = true;
        }
        if (take.kind == TakeKind::cycle && l.state == LoopState::armed && clk >= take.start)
        {
            l.state = LoopState::recording;
            dirty = true;
        }
        if (take.kind == TakeKind::overdub && take.end < 0)
        {
            const Pos cap = take.start + maxOverdubPasses * loopLength (l);   // não deixa o take crescer sem fim
            if (clk >= cap)
            {
                take.end = cap;
                dirty = true;
            }
        }
        if (take.end >= 0 && ! take.waiting)
        {
            const Pos len = take.end - take.start;
            // Pedaços do fim perdidos (fila cheia, dispositivo reiniciado): passada a margem, completa com silêncio.
            const Pos margin = 4 * (Pos) juce::jmax (engine.getBlockSize(), 256);
            if (take.received < len && clk - recordSkip >= take.end + margin)
            {
                for (auto& d : take.data)
                    d.resize ((size_t) len, 0.0f);
                take.received = len;
            }
            if (take.received >= len)
            {
                finishTake();
                dirty = true;
            }
        }
    }

    if (dirty)
        changed();
}

void LooperSession::feed (const Buffer& buf, Pos clock)
{
    if (! take.waiting)
    {
        append (buf, clock);
        return;
    }

    // Esperando som: guarda o último meio segundo e procura o primeiro pico acima do limiar.
    take.recent.push_back ({ clock, buf });
    const Pos keep = std::llround (0.5 * sampleRate());
    Pos total = 0;
    for (const auto& c : take.recent)
        total += c.audio.getNumSamples();
    while (take.recent.size() > 1 && total - take.recent.front().audio.getNumSamples() >= keep)
    {
        total -= take.recent.front().audio.getNumSamples();
        take.recent.erase (take.recent.begin());
    }

    const float* ch[2] = { buf.getReadPointer (0), buf.getReadPointer (juce::jmin (1, buf.getNumChannels() - 1)) };
    const int idx = firstAbove (ch, 2, buf.getNumSamples(), dbToLinear (thresholdDb));
    if (idx < 0)
        return;

    const Pos peak = clock + idx;
    const Pos start = juce::jmax (peak - std::llround (prerollSeconds * sampleRate()), take.recent.front().clock);
    take.waiting = false;
    take.start = start;
    looperEngine.shiftAnchor (start - looperEngine.anchor());   // nada toca ainda: o loop começa aqui
    loopList[(size_t) takeLoop].state = LoopState::recording;
    if (barsCount > 0)
        take.end = start + closeFirstLength (barsCount * barLength(), syncOn, bpm(), beatsPerBar(), sampleRate());
    auto recent = std::move (take.recent);
    take.recent.clear();
    for (const auto& c : recent)
        append (c.audio, c.clock);
}

void LooperSession::append (const Buffer& buf, Pos clock)
{
    const int n = buf.getNumSamples();
    Pos i0 = juce::jmax<Pos> (0, take.start - clock);
    Pos i1 = n;
    if (take.end >= 0)
        i1 = juce::jmin<Pos> (i1, take.end - clock);
    Pos at = clock + i0 - take.start;
    if (at < take.received)
    {
        i0 += take.received - at;   // repetido (o relógio voltou): ignora
        at = take.received;
    }
    if (i1 <= i0)
        return;

    const auto count = (size_t) (i1 - i0);
    for (int c = 0; c < 2; ++c)
    {
        auto& d = take.data[c];
        d.resize ((size_t) at + count, 0.0f);   // buraco (bloco perdido) fica em silêncio
        const float* src = buf.getReadPointer (juce::jmin (c, buf.getNumChannels() - 1));
        std::copy (src + i0, src + i1, d.begin() + (std::ptrdiff_t) at);
    }
    take.received = at + (Pos) count;
}

void LooperSession::finishTake()
{
    const int i = takeLoop;
    const auto kind = take.kind;
    const Pos takeLen = take.end - take.start;
    if (kind == TakeKind::first)
    {
        master = takeLen;
        looperEngine.setMasterLength (master);
    }

    Buffer recorded (2, (int) takeLen);
    for (int c = 0; c < 2; ++c)
        std::copy (take.data[c].begin(), take.data[c].begin() + (std::ptrdiff_t) takeLen, recorded.getWritePointer (c));

    auto& l = loopList[(size_t) i];
    const Pos len = loopLength (l);
    auto layer = std::make_shared<Buffer> (2, (int) len);
    layer->clear();
    wrapLayer (*layer, recorded, phase (take.start, looperEngine.anchor(), len), kind == TakeKind::overdub);

    stopRecording();
    takeLoop = -1;
    take = Take {};
    l.state = LoopState::playing;
    addLayer (i, std::move (layer));
}

// ---------------------------------------------------------------------------
// Camadas
// ---------------------------------------------------------------------------

void LooperSession::writeLayer (const Layer& layer)
{
    if (audioFolder != juce::File())
        writer.write (audioFolder.getChildFile (layer.file), layer.audio, sampleRate());
}

void LooperSession::addLayer (int i, std::shared_ptr<Buffer> audio)
{
    auto& l = loopList[(size_t) i];
    Layer layer;
    layer.audio = std::move (audio);
    do
        layer.file = layerFileName (l.id, l.nextLayer++);
    while (audioFolder != juce::File() && audioFolder.getChildFile (layer.file).exists());
    writeLayer (layer);
    l.layers.push_back (std::move (layer));
    l.redo.clear();
    remix (i);
    layerOpDone();
    lastLoop = i;
}

void LooperSession::remix (int i)
{
    auto& l = loopList[(size_t) i];
    std::vector<const Buffer*> layers;
    for (const auto& layer : l.layers)
        if (layer.audio != nullptr)
            layers.push_back (layer.audio.get());
    if (layers.empty() || master <= 0)
    {
        l.mix = nullptr;
        looperEngine.publish (i, nullptr, 0);
        return;
    }
    const Pos len = loopLength (l);
    auto mix = std::make_shared<Buffer> (2, (int) len);
    looper::remix (*mix, layers);
    l.mix = mix;
    looperEngine.publish (i, l.mix, len);
}

void LooperSession::publishAll()
{
    looperEngine.beginUpdate();
    for (int i = 0; i < maxLoops; ++i)
    {
        if (i < numLoops())
        {
            const auto& l = loopList[(size_t) i];
            looperEngine.publish (i, l.mix, l.mix != nullptr ? loopLength (l) : 0);
            looperEngine.setLoopGain (i, l.gain);
            looperEngine.setLoopMute (i, l.muted);
        }
        else
        {
            looperEngine.publish (i, nullptr, 0);
        }
    }
    looperEngine.endUpdate();
}

void LooperSession::layerOpDone()
{
    lastOpTrim = false;
    trims.clear();   // o aparar só se desfaz logo depois dele
}

bool LooperSession::undo()
{
    if (lastOpTrim && ! trims.empty())
        return undoTrim();
    if (! juce::isPositiveAndBelow (lastLoop, numLoops()) || takeLoop == lastLoop)
        return false;
    auto& l = loopList[(size_t) lastLoop];
    if (l.layers.empty())
        return false;
    l.redo.push_back (std::move (l.layers.back()));
    l.layers.pop_back();
    if (l.layers.empty())
        l.state = LoopState::empty;
    remix (lastLoop);
    layerOpDone();
    checkEmpty();
    changed();
    return true;
}

bool LooperSession::redo()
{
    if (master <= 0 || ! juce::isPositiveAndBelow (lastLoop, numLoops()) || takeLoop == lastLoop)
        return false;
    auto& l = loopList[(size_t) lastLoop];
    if (l.redo.empty())
        return false;
    l.layers.push_back (std::move (l.redo.back()));
    l.redo.pop_back();
    l.state = LoopState::playing;
    remix (lastLoop);
    lastOpTrim = false;
    trims.clear();
    changed();
    return true;
}

// ---------------------------------------------------------------------------
// Aparar
// ---------------------------------------------------------------------------

bool LooperSession::beginTrim()
{
    if (master <= 0 || takeLoop >= 0)
        return false;
    bool any = false;
    for (const auto& l : loopList)
    {
        if (! l.layers.empty() && l.mult != 1)
            return false;
        any = any || ! l.layers.empty();
    }
    if (! any)
        return false;
    trimming = true;
    trimFrom = 0;
    trimLen = master;
    changed();
    return true;
}

void LooperSession::setTrim (Pos start, Pos length)
{
    if (! trimming)
        return;
    trimFrom = start;
    trimLen = juce::jlimit<Pos> (1, master, length);
    changed();
}

Pos LooperSession::trimLength() const
{
    return juce::jmin (master, snapTrimLength (trimLen, syncOn, bpm(), sampleRate()));
}

void LooperSession::cancelTrim()
{
    if (! trimming)
        return;
    trimming = false;
    changed();
}

bool LooperSession::applyTrim()
{
    if (! trimming)
        return false;
    trimming = false;
    const Pos from = phase (trimFrom, 0, master);
    const Pos n = trimLength();
    if (takeLoop >= 0 || (from == 0 && n == master))
    {
        changed();
        return false;
    }

    TrimStep step;
    step.master = master;
    step.shift = from;
    master = n;
    looperEngine.beginUpdate();
    for (int i = 0; i < numLoops(); ++i)
    {
        auto& l = loopList[(size_t) i];
        if (l.layers.empty())
            continue;
        step.layers.emplace_back (l.id, l.layers);
        for (auto& layer : l.layers)
        {
            if (layer.audio == nullptr)
                continue;   // camada ilegível: fica como está
            layer.audio = std::make_shared<const Buffer> (rotateCrop (*layer.audio, from, n));
            do
                layer.file = layerFileName (l.id, l.nextLayer++);
            while (audioFolder != juce::File() && audioFolder.getChildFile (layer.file).exists());
            writeLayer (layer);
        }
        l.redo.clear();
        remix (i);
    }
    looperEngine.shiftAnchor (from);   // o novo começo é o ponto escolhido: segue tocando sem pular
    looperEngine.setMasterLength (master);
    looperEngine.endUpdate();

    trims.push_back (std::move (step));
    lastOpTrim = true;
    changed();
    return true;
}

bool LooperSession::undoTrim()
{
    auto step = std::move (trims.back());
    trims.pop_back();
    master = step.master;
    looperEngine.beginUpdate();
    for (auto& [id, layers] : step.layers)
        for (int i = 0; i < numLoops(); ++i)
            if (loopList[(size_t) i].id == id && ! loopList[(size_t) i].layers.empty())
            {
                loopList[(size_t) i].layers = std::move (layers);
                loopList[(size_t) i].redo.clear();
            }
    for (int i = 0; i < numLoops(); ++i)
        remix (i);
    looperEngine.shiftAnchor (-step.shift);
    looperEngine.setMasterLength (master);
    looperEngine.endUpdate();
    lastOpTrim = ! trims.empty();
    changed();
    return true;
}

// ---------------------------------------------------------------------------
// Leitura
// ---------------------------------------------------------------------------

std::vector<LoopInfo> LooperSession::loops() const
{
    std::vector<LoopInfo> out;
    for (int i = 0; i < numLoops(); ++i)
    {
        const auto& l = loopList[(size_t) i];
        LoopInfo info;
        info.id = l.id;
        info.name = l.name;
        info.colour = juce::Colour (l.colour);
        info.sourceInstrumentId = l.source;
        info.mult = l.mult;
        info.gain = l.gain;
        info.muted = l.muted;
        info.layers = (int) l.layers.size();
        info.state = l.state;
        if (takeLoop == i)
        {
            info.waitingForSound = take.waiting;
            info.recordStart = take.start;
        }
        out.push_back (info);
    }
    return out;
}

juce::AudioBuffer<float> LooperSession::mixOf (int i) const
{
    if (! juce::isPositiveAndBelow (i, numLoops()) || loopList[(size_t) i].mix == nullptr)
        return {};
    return *loopList[(size_t) i].mix;
}

int LooperSession::sendToTimeline (const std::vector<int>& loops, std::int64_t cursor, int repeats, juce::String& error)
{
    error.clear();
    std::vector<int> todo = loops;
    if (todo.empty())
        for (int i = 0; i < numLoops(); ++i)
            todo.push_back (i);

    std::vector<int> valid;
    for (const int i : todo)
        if (juce::isPositiveAndBelow (i, numLoops()) && loopList[(size_t) i].mix != nullptr
            && loopList[(size_t) i].mix->getNumSamples() > 0 && std::find (valid.begin(), valid.end(), i) == valid.end())
            valid.push_back (i);
    if (valid.empty())
        return 0;

    if (audioFolder == juce::File())
    {
        error = L"Abra um projeto para mandar loops para a timeline.";
        return 0;
    }
    if ((int) editor.project().tracks.size() + (int) valid.size() > tl::maxTracks)
    {
        error = L"A timeline não tem lugar para mais faixas (limite de " + juce::String (tl::maxTracks) + L").";
        return 0;
    }

    struct Item { juce::String name, file; std::int64_t length; };
    std::vector<Item> items;
    for (const int i : valid)
    {
        const auto& l = loopList[(size_t) i];
        int n = 1;
        juce::String rel;
        do rel = "looper/" + l.id + "-mix-" + juce::String (n++) + ".wav";
        while (audioFolder.getChildFile (rel).exists());
        if (! writeLayerWav (audioFolder.getChildFile (rel), *l.mix, sampleRate()))
        {
            for (const auto& done : items)
                audioFolder.getChildFile (done.file).deleteFile();   // nada fica órfão se uma gravação falha no meio
            error = L"Não foi possível gravar " + rel + L".";
            return 0;
        }
        items.push_back ({ l.name, rel, (std::int64_t) l.mix->getNumSamples() });
    }

    const int reps = juce::jmax (1, repeats);
    int created = 0;
    editor.apply (L"Loop para a timeline", [&] (tl::Project& p)
    {
        for (const auto& it : items)
        {
            const auto trackId = tl::addTrack (p, juce::String(), it.name);
            if (trackId.isEmpty())
                break;
            ++created;
            for (int r = 0; r < reps; ++r)
            {
                tl::Clip c;
                c.id = tl::newId();
                c.file = it.file;
                c.start = cursor + (std::int64_t) r * it.length;
                c.length = it.length;
                c.fileLength = it.length;
                tl::placeClip (p, trackId, c);
            }
        }
        return created > 0;
    });
    return created;
}

} // namespace bb::looper
