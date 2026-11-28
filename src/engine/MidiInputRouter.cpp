#include "engine/MidiInputRouter.h"

#include "engine/AudioEngine.h"

namespace bb
{

MidiInputRouter::MidiInputRouter (AudioEngine& e) : engine (e)
{
    for (int k = 0; k < maxMidiInputs; ++k)
        ports[(size_t) k] = std::make_unique<Port> (*this, k + 1);
}

MidiInputRouter::~MidiInputRouter()
{
    closeAll();
}

juce::Array<juce::MidiDeviceInfo> MidiInputRouter::availableDevices()
{
    return juce::MidiInput::getAvailableDevices();
}

void MidiInputRouter::setWanted (const juce::StringArray& identifiers, bool retryFailed)
{
    const auto next = assignMidiSlots (slots, identifiers);
    if (next == slots && ! retryFailed)
        return;   // nada mudou: não reabre dispositivo que falhou a cada edição do projeto

    if (retryFailed)
    {
        // Desconectado com a porta aberta: o MidiInput continua "aberto" mas mudo. Fecha para reabrir quando voltar.
        const auto devices = availableDevices();
        for (auto& port : ports)
        {
            if (! port->isOpen())
                continue;
            bool present = false;
            for (const auto& d : devices)
                present = present || d.identifier == port->identifier;
            if (! present)
                port->close();
        }
    }

    for (size_t k = 0; k < next.size(); ++k)
    {
        auto& port = *ports[k];
        if (next[k] != slots[k])
            port.close();   // mudou de dono (ou liberou): para antes de reabrir
        slots[k] = next[k];
        if (slots[k].isNotEmpty() && ! port.isOpen())
            port.open (slots[k]);   // se falhar (outro programa usando) tenta de novo na próxima chamada
    }
}

int MidiInputRouter::indexFor (const juce::String& identifier) const
{
    if (identifier == "pc")
        return 0;
    if (identifier.isEmpty())
        return -1;
    for (size_t k = 0; k < ports.size(); ++k)
        if (ports[k]->isOpen() && slots[k] == identifier)
            return (int) k + 1;
    return -1;
}

void MidiInputRouter::closeAll()
{
    for (size_t k = 0; k < ports.size(); ++k)
    {
        ports[k]->close();
        slots[k] = {};
    }
}

bool MidiInputRouter::Port::open (const juce::String& id)
{
    close();
    input = juce::MidiInput::openDevice (id, this);
    if (input == nullptr)
        return false;

    identifier = id;
    input->start();
    return true;
}

void MidiInputRouter::Port::close()
{
    if (input != nullptr)
    {
        input->stop();
        input.reset();
    }
    identifier = {};
}

void MidiInputRouter::Port::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    router.handle (index, m);
}

void MidiInputRouter::handle (int device, const juce::MidiMessage& m)
{
    const auto size = m.getRawDataSize();
    const auto* raw = m.getRawData();

    // Só mensagens de canal (nota, CC, aftertouch, etc.). Ignora SysEx, clock, active sensing.
    if (size < 1 || size > 3 || raw[0] < 0x80 || raw[0] >= 0xF0)
        return;

    MidiEvent e;
    e.size = (std::uint8_t) size;
    for (int i = 0; i < size; ++i)
        e.data[i] = raw[i];

    // O timestamp do MidiInput no Windows já vem na base de getMillisecondCounterHiRes()/1000;
    // se vier zerado, usa o horário atual.
    e.timeSec = m.getTimeStamp() > 0.0 ? m.getTimeStamp() : juce::Time::getMillisecondCounterHiRes() * 0.001;

    // O motor aplica o mapeamento de cada faixa que escuta este dispositivo: vai cru, marcado.
    e.device = (std::uint8_t) device;

    // Monitor recebe a mensagem crua (para aprender a nota do pad) e o resultado do mapeamento exibido
    // (o perfil que a página Bateria edita; só para mostrar).
    MidiEvent out = e;
    const bool keep = mapping.load().apply (out);

    const juce::SpinLock::ScopedLockType lock (producerLock);   // as filas têm um produtor só
    engine.pushMidi (e);
    e.mapped = keep ? (std::int16_t) (size >= 3 ? ((raw[0] & 0xF0) == 0xB0 ? out.data[2] : out.data[1]) : 0)
                    : (std::int16_t) -1;
    monitorQueue.push (e); // se a UI estiver atrasada e a fila encher, só perde a exibição
}

} // namespace bb
