#pragma once

namespace bb::builtin
{

// "Caminho" das faixas de instrumento que usam os instrumentos embutidos (no lugar do .vst3).
constexpr const char* sons = "builtin:sons";         // Sons Backbeat
constexpr const char* bateria = "builtin:bateria";   // Bateria Backbeat

// Efeitos embutidos (instruments/BuiltinEffects).
constexpr const char* eq = "builtin:eq";
constexpr const char* compressor = "builtin:compressor";
constexpr const char* reverb = "builtin:reverb";
constexpr const char* delay = "builtin:delay";
constexpr const char* afinador = "builtin:afinador";
constexpr const char* effects[] = { eq, compressor, reverb, delay, afinador };   // ordem do menu

} // namespace bb::builtin
