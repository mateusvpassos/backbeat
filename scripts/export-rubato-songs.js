// Exporta as músicas embutidas do Rubato para assets/songs/<id>.json + index.json.
// Uso (uma vez): node scripts/export-rubato-songs.js [pasta-do-rubato]
const fs = require('fs');
const path = require('path');

const rubato = path.resolve(process.argv[2] || path.join(__dirname, '..', '..', 'rubato'));
const { SONGS } = require(path.join(rubato, 'renderer', 'songs.js'));
const out = path.join(__dirname, '..', 'assets', 'songs');
fs.mkdirSync(out, { recursive: true });

const index = [];
for (const s of SONGS) {
  const song = {
    id: s.id, title: s.title, artist: s.artist, kind: s.kind, meter: s.meter,
    tempo: s.tempo.map(t => ({ b: t.b, bpm: t.bpm })),
    parts: s.parts.map(p => ({
      name: p.name, preset: p.preset || '', drums: !!p.drums, auto: !!p.auto,
      notes: p.notes.map(x => [x.b, x.d, x.n, x.v]) // [início em tempos, duração em tempos, nota MIDI, força]
    })),
    player: s.player ?? 0, lengthBeats: s.lengthBeats
  };
  fs.writeFileSync(path.join(out, s.id + '.json'), JSON.stringify(song) + '\n');
  index.push({ id: s.id, title: s.title, artist: s.artist, kind: s.kind, file: s.id + '.json' });
}
fs.writeFileSync(path.join(out, 'index.json'), JSON.stringify(index, null, 1) + '\n');
console.log(`ok — ${SONGS.length} músicas em ${out}`);
