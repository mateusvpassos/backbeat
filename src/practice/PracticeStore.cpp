#include "practice/PracticeStore.h"

#include <algorithm>
#include <cmath>

namespace bb::practice
{

namespace
{
const char* const section = "pratica";

int settingInt (const Settings& s, const char* key, int fallback)
{
    const auto v = s.get (section, key);
    return v.isVoid() ? fallback : (int) v;
}

double settingDouble (const Settings& s, const char* key, double fallback)
{
    const auto v = s.get (section, key);
    return v.isVoid() ? fallback : (double) v;
}

bool settingBool (const Settings& s, const char* key, bool fallback)
{
    const auto v = s.get (section, key);
    return v.isVoid() ? fallback : (bool) v;
}

juce::String settingString (const Settings& s, const char* key, const juce::String& fallback)
{
    const auto v = s.get (section, key);
    return v.isVoid() ? fallback : v.toString();
}
} // namespace

juce::String modeId (Mode m) { return m == Mode::pads ? "pads" : "keys"; }
Mode modeFromId (const juce::String& id) { return id == "pads" ? Mode::pads : Mode::keys; }

juce::String difficultyId (Difficulty d)
{
    switch (d)
    {
        case Difficulty::easy:   return "easy";
        case Difficulty::medium: return "medium";
        case Difficulty::hard:   return "hard";
        case Difficulty::expert: return "expert";
    }
    return "easy";
}

Difficulty difficultyFromId (const juce::String& id)
{
    for (auto d : { Difficulty::medium, Difficulty::hard, Difficulty::expert })
        if (difficultyId (d) == id)
            return d;
    return Difficulty::easy;
}

juce::String recordKey (const Song& s, Mode m, Difficulty d, int part)
{
    return s.id + (s.kind == "midi" ? "#" + juce::String (part) : juce::String()) + "|" + modeId (m) + "|" + difficultyId (d);
}

// ---------------------------------------------------------------------------
// Ajustes
// ---------------------------------------------------------------------------

Prefs loadPrefs (const Settings& s)
{
    Prefs p;
    p.range = { juce::jlimit (0, 126, settingInt (s, "extensaoBaixa", p.range.first)),
                juce::jlimit (1, 127, settingInt (s, "extensaoAlta", p.range.second)) };
    if (p.range.second <= p.range.first)
        p.range = Prefs().range;
    p.offsetMs = juce::jlimit (-150, 250, settingInt (s, "ajusteMs", p.offsetMs));
    p.approach = juce::jlimit (1.0, 4.0, settingDouble (s, "queda", p.approach));
    p.padChannel = juce::jlimit (1, 16, settingInt (s, "canalPads", p.padChannel));
    p.keysAsPads = settingBool (s, "teclasComoPads", p.keysAsPads);
    p.bandOn = settingBool (s, "bandaLigada", p.bandOn);
    p.bandVolume = juce::jlimit (0.0, 1.0, settingDouble (s, "bandaVolume", p.bandVolume));
    p.kit = settingString (s, "kit", p.kit);
    p.filter = settingString (s, "filtro", p.filter);
    p.songId = settingString (s, "musica", p.songId);
    p.mode = modeFromId (settingString (s, "modo", modeId (p.mode)));
    p.diff = difficultyFromId (settingString (s, "dificuldade", difficultyId (p.diff)));
    const double speed = settingDouble (s, "velocidade", p.speed);
    p.speed = 1.0;
    for (double allowed : { 0.5, 0.75, 0.9 })
        if (std::abs (speed - allowed) < 0.001)
            p.speed = allowed;
    p.wait = settingBool (s, "esperar", p.wait);
    p.canFail = settingBool (s, "podeFalhar", p.canFail);
    const int bars = settingInt (s, "repetir", p.loopBars);
    p.loopBars = (bars == 2 || bars == 4 || bars == 8) ? bars : 0;
    p.playerInstrument = settingString (s, "instrumento", p.playerInstrument);
    p.legacyPlayerTrack = settingString (s, "faixa", p.legacyPlayerTrack);
    const auto partsVar = s.get (section, "partes");
    if (auto* o = partsVar.getDynamicObject())
        for (const auto& prop : o->getProperties())
            p.parts[prop.name.toString()] = (int) prop.value;
    return p;
}

void savePrefs (Settings& s, const Prefs& p)
{
    s.set (section, "extensaoBaixa", p.range.first);
    s.set (section, "extensaoAlta", p.range.second);
    s.set (section, "ajusteMs", p.offsetMs);
    s.set (section, "queda", p.approach);
    s.set (section, "canalPads", p.padChannel);
    s.set (section, "teclasComoPads", p.keysAsPads);
    s.set (section, "bandaLigada", p.bandOn);
    s.set (section, "bandaVolume", p.bandVolume);
    s.set (section, "kit", p.kit);
    s.set (section, "filtro", p.filter);
    s.set (section, "musica", p.songId);
    s.set (section, "modo", modeId (p.mode));
    s.set (section, "dificuldade", difficultyId (p.diff));
    s.set (section, "velocidade", p.speed);
    s.set (section, "esperar", p.wait);
    s.set (section, "podeFalhar", p.canFail);
    s.set (section, "repetir", p.loopBars);
    s.set (section, "instrumento", p.playerInstrument);
    s.set (section, "faixa", juce::String());   // chave antiga (id de faixa), já migrada
    auto* parts = new juce::DynamicObject();
    for (const auto& [key, value] : p.parts)
        parts->setProperty (key, value);
    s.set (section, "partes", juce::var (parts));
}

// ---------------------------------------------------------------------------
// Biblioteca
// ---------------------------------------------------------------------------

PracticeStore::PracticeStore (juce::File dataDirectory, juce::File builtinSongsDirectory)
    : moveToTrash ([] (const juce::File& f) { return f.moveToTrash(); }),
      dataDir (std::move (dataDirectory)), builtinDir (std::move (builtinSongsDirectory))
{
    reload();
}

juce::File PracticeStore::defaultBuiltinDirectory()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("songs");
}

void PracticeStore::reload()
{
    songList.clear();
    errors.clear();
    records.clear();

    // embutidas: a ordem do index.json (sem ele, os .json da pasta por nome)
    juce::Array<juce::File> files;
    const auto index = juce::JSON::parse (builtinDir.getChildFile ("index.json"));
    if (const auto* list = index.getArray())
    {
        for (const auto& entry : *list)
            if (const auto name = entry["file"].toString(); name.isNotEmpty())
                files.add (builtinDir.getChildFile (name));
    }
    else
    {
        files = builtinDir.findChildFiles (juce::File::findFiles, false, "*.json");
        files.removeIf ([] (const juce::File& f) { return f.getFileName().equalsIgnoreCase ("index.json"); });
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName() < b.getFileName(); });
    }
    for (const auto& f : files)
    {
        auto song = songFromJson (juce::JSON::parse (f));
        if (song.has_value())
            songList.push_back (std::move (*song));
        else
            errors.add (f.getFileName() + L": música inválida");
    }

    // importadas: por nome do arquivo
    auto midis = importedFolder().findChildFiles (juce::File::findFiles, false, "*.mid;*.midi");
    std::sort (midis.begin(), midis.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });
    for (const auto& f : midis)
    {
        juce::String error;
        auto song = songFromMidi (f, error);
        if (song.has_value())
            songList.push_back (std::move (*song));
        else
            errors.add (f.getFileName() + ": " + error);
    }

    // recordes
    const auto recordsVar = juce::JSON::parse (recordsFile());
    if (auto* o = recordsVar.getDynamicObject())
        for (const auto& prop : o->getProperties())
        {
            Record r;
            r.score = (int) prop.value["score"];
            r.stars = (int) prop.value["stars"];
            r.combo = (int) prop.value["combo"];
            r.accuracy = (double) prop.value["acc"];
            r.fullCombo = (bool) prop.value["fc"];
            r.date = prop.value["date"].toString();
            records[prop.name.toString()] = r;
        }
}

const Song* PracticeStore::find (const juce::String& id) const
{
    for (const auto& s : songList)
        if (s.id == id)
            return &s;
    return nullptr;
}

std::optional<juce::String> PracticeStore::importMidi (const juce::File& source, juce::String& error)
{
    if (! source.existsAsFile())
    {
        error = L"arquivo não encontrado";
        return std::nullopt;
    }
    if (! songFromMidi (source, error).has_value())   // valida antes de copiar
        return std::nullopt;

    const auto folder = importedFolder();
    if (! folder.createDirectory())
    {
        error = L"não foi possível criar " + folder.getFullPathName();
        return std::nullopt;
    }
    const auto copy = folder.getNonexistentChildFile (source.getFileNameWithoutExtension(), ".mid");
    if (! source.copyFileTo (copy))
    {
        error = L"não foi possível copiar o arquivo";
        return std::nullopt;
    }
    auto song = songFromMidi (copy, error);
    if (! song.has_value())
    {
        copy.deleteFile();
        return std::nullopt;
    }
    const auto id = song->id;
    songList.push_back (std::move (*song));
    return id;
}

bool PracticeStore::deleteImported (const juce::String& id, juce::String& error)
{
    const auto* song = find (id);
    if (song == nullptr || song->builtin || ! id.startsWith ("midi:"))
    {
        error = L"só músicas importadas podem ser apagadas";
        return false;
    }
    const auto file = importedFolder().getChildFile (id.fromFirstOccurrenceOf ("midi:", false, false));
    if (file.existsAsFile() && ! moveToTrash (file))
    {
        error = L"não foi possível mover para a Lixeira";
        return false;
    }
    songList.erase (std::remove_if (songList.begin(), songList.end(), [&id] (const Song& s) { return s.id == id; }), songList.end());

    // os recordes da música apagada vão junto (chave "id#parte|modo|dificuldade")
    const auto prefix = id + "#";
    bool removed = false;
    for (auto it = records.begin(); it != records.end();)
        if (it->first.startsWith (prefix))
        {
            it = records.erase (it);
            removed = true;
        }
        else
            ++it;
    if (removed)
        saveRecords();
    return true;
}

// ---------------------------------------------------------------------------
// Recordes
// ---------------------------------------------------------------------------

const Record* PracticeStore::record (const juce::String& key) const
{
    const auto it = records.find (key);
    return it == records.end() ? nullptr : &it->second;
}

int PracticeStore::bestStars (const Song& s, Mode m, int part) const
{
    int best = 0;
    for (auto d : { Difficulty::easy, Difficulty::medium, Difficulty::hard, Difficulty::expert })
        if (const auto* r = record (recordKey (s, m, d, part)))
            best = std::max (best, r->stars);
    return best;
}

SubmitOutcome PracticeStore::submit (const juce::String& key, const Game::Summary& res)
{
    SubmitOutcome out;
    if (res.practice || res.failed)
        return out;

    auto it = records.find (key);
    if (it == records.end() || res.score > it->second.score)
    {
        const bool had = it != records.end();
        Record r;
        r.score = res.score;
        r.stars = std::max (res.stars, had ? it->second.stars : 0);
        r.accuracy = res.accuracy;
        r.combo = res.maxCombo;
        r.fullCombo = res.fullCombo || (had && it->second.fullCombo);
        r.date = juce::Time::getCurrentTime().toISO8601 (true);
        records[key] = r;
        out.newRecord = had || res.score > 0;
        out.changed = true;
    }
    else if (res.stars > it->second.stars)
    {
        it->second.stars = res.stars;
        out.changed = true;
    }

    if (out.changed)
        out.saveFailed = ! saveRecords();
    return out;
}

bool PracticeStore::saveRecords() const
{
    auto* root = new juce::DynamicObject();
    for (const auto& [key, r] : records)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("score", r.score);
        o->setProperty ("stars", r.stars);
        o->setProperty ("acc", r.accuracy);
        o->setProperty ("combo", r.combo);
        o->setProperty ("fc", r.fullCombo);
        o->setProperty ("date", r.date);
        root->setProperty (key, juce::var (o));
    }
    if (! recordsFile().getParentDirectory().createDirectory())
        return false;
    // replaceWithText escreve num arquivo temporário e troca no fim: não corrompe se o app cair.
    return recordsFile().replaceWithText (juce::JSON::toString (juce::var (root), false), false, false, "\n");
}

} // namespace bb::practice
