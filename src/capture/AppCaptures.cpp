#include "capture/AppCaptures.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <iterator>

#pragma comment (lib, "user32.lib")

namespace bb
{

// ---------------------------------------------------------------------------
// Programas abertos
// ---------------------------------------------------------------------------

namespace
{
    BOOL CALLBACK collectWindowExe (HWND hwnd, LPARAM param)
    {
        auto& exes = *reinterpret_cast<juce::StringArray*> (param);
        if (! IsWindowVisible (hwnd) || GetWindow (hwnd, GW_OWNER) != nullptr || GetWindowTextLengthW (hwnd) == 0
            || (GetWindowLongW (hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0)
            return TRUE;

        DWORD pid = 0;
        GetWindowThreadProcessId (hwnd, &pid);
        if (pid == 0 || pid == GetCurrentProcessId())
            return TRUE;

        if (HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
        {
            wchar_t path[MAX_PATH * 2] {};
            DWORD size = (DWORD) std::size (path);
            if (QueryFullProcessImageNameW (h, 0, path, &size))
                exes.addIfNotAlreadyThere (juce::File (juce::String (path)).getFileName().toLowerCase());
            CloseHandle (h);
        }
        return TRUE;
    }
}

juce::StringArray listRunningApps()
{
    juce::StringArray exes;
    EnumWindows (collectWindowExe, reinterpret_cast<LPARAM> (&exes));
    exes.sortNatural();
    return exes;
}

// ---------------------------------------------------------------------------
// Capturas
// ---------------------------------------------------------------------------

AppCaptures::AppCaptures (AudioEngine& e) : engine (e) {}

AppCaptures::~AppCaptures()
{
    for (int k = 0; k < maxAppSources; ++k)
        stopCapture (k);
}

void AppCaptures::setWanted (const juce::StringArray& exes)
{
    juce::StringArray current;
    for (const auto& s : slots)
        current.add (s.exe);
    const auto next = assignAppSlots (current, exes);

    for (int k = 0; k < maxAppSources; ++k)
    {
        if (next[k] == slots[k].exe)
            continue;   // continua desejado no mesmo slot: a captura segue
        stopCapture (k);
        slots[k].exe = next[k];
        slots[k].status = {};
        slots[k].nextRetryMs = 0.0;
        if (slots[k].exe.isNotEmpty())
            tryStart (k);
    }
}

int AppCaptures::slotFor (const juce::String& exe) const
{
    const auto name = exe.trim().toLowerCase();
    if (name.isEmpty())
        return -1;
    for (int k = 0; k < maxAppSources; ++k)
        if (slots[k].exe == name)
            return k;
    return -1;
}

bool AppCaptures::isCapturing (const juce::String& exe) const
{
    const int k = slotFor (exe);
    return k >= 0 && slots[k].capture != nullptr && slots[k].capture->isRunning();
}

juce::String AppCaptures::statusFor (const juce::String& exe) const
{
    const int k = slotFor (exe);
    if (k < 0)
        return exe.trim().isEmpty() ? juce::String() : juce::String (L"Sem captura (limite de ") + juce::String (maxAppSources) + L" programas)";
    return slots[k].status;
}

void AppCaptures::stopCapture (int k)
{
    auto& s = slots[k];
    if (s.capture == nullptr)
        return;

    engine.setAppStream (k, nullptr); // depois disso a thread de áudio não toca mais no stream
    s.capture.reset();
    juce::Logger::writeToLog ("captura parada: " + s.exe);
}

void AppCaptures::restart()
{
    for (int k = 0; k < maxAppSources; ++k)
    {
        if (slots[k].exe.isEmpty())
            continue;
        stopCapture (k);
        slots[k].nextRetryMs = 0.0;
        tryStart (k);
    }
}

void AppCaptures::tryStart (int k)
{
    auto& s = slots[k];
    stopCapture (k);

    const double sr = engine.getSampleRate();
    if (sr <= 0.0)
    {
        s.status = L"Esperando o dispositivo de áudio";
        s.nextRetryMs = juce::Time::getMillisecondCounterHiRes() + 2000.0;
        return;
    }

    const auto pid = ProcessLoopbackCapture::findMainProcess (s.exe);
    if (pid == 0)
    {
        s.status = s.exe + L" não está aberto (tentando de novo)";
        s.nextRetryMs = juce::Time::getMillisecondCounterHiRes() + 2000.0;
        return;
    }

    auto result = ProcessLoopbackCapture::start (pid, sr);
    if (result.capture == nullptr)
    {
        s.status = L"Não deu para capturar " + s.exe + ": " + result.error;
        s.nextRetryMs = juce::Time::getMillisecondCounterHiRes() + 2000.0;
        juce::Logger::writeToLog ("ERRO captura de " + s.exe + ": " + result.error);
        return;
    }

    s.capture = std::move (result.capture);
    s.captureRate = sr;
    engine.setAppStream (k, &s.capture->getStream());
    s.status = "Capturando " + s.exe + " (PID " + juce::String (pid) + ")";
    juce::Logger::writeToLog ("captura: " + s.exe + " PID " + juce::String (pid) + " a " + juce::String ((int) sr)
                              + " Hz no slot " + juce::String (k));
}

void AppCaptures::poll()
{
    for (int k = 0; k < maxAppSources; ++k)
        if (slots[k].exe.isNotEmpty())
            pollSlot (k);
}

void AppCaptures::pollSlot (int k)
{
    auto& s = slots[k];
    const double now = juce::Time::getMillisecondCounterHiRes();

    if (s.capture != nullptr)
    {
        const bool rateChanged = engine.getSampleRate() > 0.0 && engine.getSampleRate() != s.captureRate;
        const bool dead = ! s.capture->isRunning() || ! ProcessLoopbackCapture::isProcessAlive (s.capture->getProcessId());

        if (rateChanged)
        {
            tryStart (k);
            return;
        }

        if (dead)
        {
            const auto why = s.capture->getFailure();
            stopCapture (k);
            s.status = why.isNotEmpty() ? L"A captura caiu: " + why : s.exe + juce::String (L" foi fechado (esperando reabrir)");
            s.nextRetryMs = now + 2000.0;
            return;
        }

        // Status vivo: tocando ou em silêncio, diferença de relógio e atraso do buffer.
        const auto& rs = engine.getAppResampler (k);
        juce::String text = "Capturando " + s.exe + " (PID " + juce::String (s.capture->getProcessId()) + ")";
        if (s.capture->getSecondsSinceLastSound() > 1.5)
            text << juce::String (L" · sem som agora");
        else if (rs.isRunning())
            text << juce::String (L" · relógio ") << (rs.getRatioPpm() >= 0 ? "+" : "")
                 << juce::String (juce::roundToInt (rs.getRatioPpm())) << L" ppm · buffer "
                 << juce::String (juce::roundToInt (rs.getFillMs())) << " ms";
        if (rs.getUnderruns() > 0)
            text << juce::String (L" · faltas ") << (int) rs.getUnderruns();
        s.status = text;
        return;
    }

    if (now >= s.nextRetryMs)
        tryStart (k);
}

} // namespace bb
