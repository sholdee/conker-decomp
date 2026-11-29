// The model review sheet's page and CSV (scripts/model-sheet.ts). The page is one self-contained HTML file: inline
// CSS and JS, the renders and texture thumbnails as relative files next to it, so it works offline from the output
// directory. It keeps the reviewer's proposed names in the browser (localStorage) and downloads them as a CSV.

import { prettyEnum } from '../../src/core/banks.ts';
import type { ModelFacts, Usage } from './facts.ts';
import { hex2, modelName, usageScore } from './facts.ts';

export interface SheetShot {
  key: string;
  label: string;
  /** Image path relative to the page (absent with --no-shots). */
  file?: string;
  /** The Explorer hash that shows this render: #/a/<asset>?cam=... */
  hash: string;
  /** The render shows only the background (scripts/model-sheet/blank.ts). */
  empty?: boolean;
}

export interface SheetMeta {
  version: string;
  date: string;
  usage: Usage;
  total: number;
  /** Notes per id ("0x1B": "..."), from --notes. */
  notes?: Record<string, string>;
}

const esc = (s: unknown) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]!);
const levelText = (n: string) => prettyEnum(n.replace(/^LEVEL_+/, 'LEVEL_'));
const nm = (id: number) => modelName(id);

/** The strongest similarity, in words: "shares 18 of 20 textures with MODEL_TEDIZ (which has 22)". */
export function shareText(f: ModelFacts, i = 0): string {
  const s = f.shares[i];
  if (!s) return '';
  return `shares ${s.shared} of ${f.textures.length} textures with ${s.name} (which has ${s.otherTextures})`;
}

const plural = (n: number, w: string) => `${n} ${w}${n === 1 ? '' : 's'}`;
/** "11 cutscene tracks in 6 cutscenes" */
export const tracksText = (tracks: number, cutscenes: number, what = 'cutscene') => `${plural(tracks, `${what} track`)} in ${plural(cutscenes, what)}`;

/** A one-line factual summary built from the facts (no names). */
export function summaryLine(f: ModelFacts): string {
  const parts: string[] = [];
  parts.push(f.triangles ? `${f.triangles} triangles, ${f.bones} bone${f.bones === 1 ? '' : 's'}` : 'no drawn triangles');
  if (f.eyeSlots || f.swapSlots) parts.push([f.eyeSlots && 'eye slots', f.swapSlots && 'swap slots'].filter(Boolean).join(' and '));
  const sp = f.spawns.reduce((s, x) => s + x.count, 0);
  for (const b of f.base) parts.push(`base record (unique_id ${b.uniqueIds.join(', ')}) in ${b.levels.length} level${b.levels.length === 1 ? '' : 's'}`);
  if (sp) parts.push(`${sp} level spawn record${sp === 1 ? '' : 's'} in ${f.spawns.length} level${f.spawns.length === 1 ? '' : 's'}`);
  const ct = f.cutscenes.reduce((s, x) => s + x.tracks.length, 0);
  if (ct) parts.push(tracksText(ct, f.cutscenes.length));
  const gt = f.generic.reduce((s, x) => s + x.tracks.length, 0);
  if (gt) parts.push(`${tracksText(gt, f.generic.length, 'generic cutscene')} (host level dependent, not counted)`);
  if (f.cRefs.length) parts.push(`${f.cRefs.length} C line${f.cRefs.length === 1 ? '' : 's'}`);
  if (f.shares[0]) parts.push(shareText(f));
  if (f.sameSkeleton.length) parts.push(`same skeleton as ${f.sameSkeleton.map(nm).join(', ')}`);
  return parts.join('; ');
}

const CSS = `
:root{--bg:#f6f5f2;--card:#fff;--fg:#1d1c1a;--muted:#6b675f;--line:#dedad2;--accent:#2f5fb3;--chip:#efece6;--warn:#9a5b00}
@media (prefers-color-scheme:dark){:root:not([data-theme=light]){--bg:#141311;--card:#1d1c1a;--fg:#ecebe7;--muted:#a19d94;--line:#34322e;--accent:#8fb0ec;--chip:#2a2825;--warn:#e0a54a}}
:root[data-theme=dark]{--bg:#141311;--card:#1d1c1a;--fg:#ecebe7;--muted:#a19d94;--line:#34322e;--accent:#8fb0ec;--chip:#2a2825;--warn:#e0a54a}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:14px/1.45 system-ui,sans-serif}
header.top{position:sticky;top:0;z-index:2;background:var(--bg);border-bottom:1px solid var(--line);padding:10px 16px;display:flex;flex-wrap:wrap;gap:8px 16px;align-items:center}
header.top h1{font-size:16px;margin:0}header.top .fine{color:var(--muted);font-size:12px}
input,button{font:inherit;color:inherit}input[type=text]{background:var(--card);border:1px solid var(--line);border-radius:6px;padding:4px 8px}
button{background:var(--chip);border:1px solid var(--line);border-radius:6px;padding:4px 10px;cursor:pointer}
main{padding:16px;min-width:0;max-width:1500px;margin:0 auto}
.intro{color:var(--muted);max-width:900px}
section.m{background:var(--card);border:1px solid var(--line);border-radius:10px;margin:0 0 18px;padding:14px 16px;min-width:0;overflow-wrap:anywhere}.cols>div{min-width:0}
section.m h2{font-size:17px;margin:0;display:flex;flex-wrap:wrap;gap:6px 12px;align-items:baseline}
.badge{font-size:12px;background:var(--chip);border-radius:99px;padding:1px 8px;color:var(--muted);font-weight:400}
.sum{margin:4px 0 10px;color:var(--muted)}.note{margin:4px 0 10px;border-left:3px solid var(--accent);padding-left:8px}
.shots{display:flex;gap:8px;overflow-x:auto;padding-bottom:4px}
.shots figure{margin:0;flex:0 0 auto;width:260px}.shots img{width:260px;height:auto;border:1px solid var(--line);border-radius:6px;display:block;background:var(--bg)}
.shots figcaption{font-size:12px;color:var(--muted)}.shots figcaption a{color:var(--accent)}
.cols{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(320px,100%),1fr));gap:4px 24px;margin-top:10px}
dl{display:grid;grid-template-columns:minmax(0,max-content) minmax(0,1fr);gap:2px 12px;margin:0}dt{color:var(--muted)}dd{margin:0;min-width:0;overflow-wrap:anywhere}
h3{font-size:13px;margin:10px 0 4px;color:var(--muted);text-transform:uppercase;letter-spacing:.04em}
ul{margin:0;padding-left:18px}code{font:12px ui-monospace,monospace;overflow-wrap:anywhere}
.tex{display:flex;flex-wrap:wrap;gap:6px}.tex figure{margin:0;text-align:center;font-size:11px;color:var(--muted)}
.tex img{width:40px;height:40px;object-fit:contain;image-rendering:pixelated;border:1px solid var(--line);border-radius:4px;background:repeating-conic-gradient(#ccc 0 25%,#fff 0 50%) 0 0/10px 10px}
.tex figure.shared img{outline:2px solid var(--accent)}
label.name{display:flex;gap:6px;align-items:center;font-size:13px;font-weight:400}label.name input{width:320px;max-width:60vw;font:12px ui-monospace,monospace}
details summary{cursor:pointer;color:var(--muted)}.warn{color:var(--warn)}
a{color:var(--accent)}.hidden{display:none}
@media (max-width:600px){.shots figure,.shots img{width:200px}label.name input{width:100%}}
`;

const JS = `
const KEY='model-sheet-names';
const load=()=>{try{return JSON.parse(localStorage.getItem(KEY)||'{}')}catch{return {}}};
const save=(o)=>{try{localStorage.setItem(KEY,JSON.stringify(o))}catch{}};
const names=load();
for(const i of document.querySelectorAll('input[data-id]')){i.value=names[i.dataset.id]||'';i.addEventListener('input',()=>{names[i.dataset.id]=i.value.trim();save(names)})}
const baseIn=document.getElementById('base');
const setBase=()=>{const b=baseIn.value.replace(/#.*$/,'');for(const a of document.querySelectorAll('a[data-hash]'))a.href=b+a.dataset.hash;try{localStorage.setItem('model-sheet-base',baseIn.value)}catch{}};
try{const b=localStorage.getItem('model-sheet-base');if(b)baseIn.value=b}catch{}
baseIn.addEventListener('change',setBase);setBase();
document.getElementById('q').addEventListener('input',(e)=>{const q=e.target.value.toLowerCase();for(const s of document.querySelectorAll('section.m'))s.classList.toggle('hidden',!!q&&!s.textContent.toLowerCase().includes(q))});
document.getElementById('dl').addEventListener('click',()=>{
  const rows=JSON.parse(document.getElementById('csv').textContent);const head=rows[0];const col=head.indexOf('proposed_name');
  const q=(v)=>/[",\\n]/.test(v)?'"'+String(v).replace(/"/g,'""')+'"':String(v);
  const text=rows.map((r,i)=>{if(i){r=r.slice();r[col]=names[r[head.indexOf('id_hex')]]||''}return r.map(q).join(',')}).join('\\n')+'\\n';
  const a=document.createElement('a');a.href=URL.createObjectURL(new Blob([text],{type:'text/csv'}));a.download='model-sheet-names.csv';a.click();
});
`;

export function csvRows(order: ModelFacts[], cluster: Map<number, number>, shots: Map<number, SheetShot[]>, notes?: Record<string, string>): string[][] {
  const views = ['front', 'side', 'back', 'top', 'head'];
  const head = [
    'order', 'cluster', 'id', 'id_hex', 'proposed_name', 'triangles', 'vertices', 'bones', 'textures', 'eye_slots', 'swap_slots',
    'anim_table', 'anim_entries', 'clips', 'base_records', 'base_levels', 'spawn_records', 'spawn_levels', 'cutscene_tracks', 'cutscenes',
    'generic_tracks_uncertain', 'c_lines', 'most_shared',
    'same_skeleton', 'empty_renders', 'note', ...views.map((v) => `link_${v}`),
  ];
  const rows = order.map((f, i) => {
    const s = shots.get(f.id) ?? [];
    return [
      String(i + 1), String(cluster.get(f.id) ?? ''), String(f.id), hex2(f.id), '', String(f.triangles), String(f.vertices), String(f.bones),
      String(f.textures.length), f.eyeSlots ? '1' : '0', f.swapSlots ? '1' : '0', f.anim.table ?? '', String(f.anim.entries ?? ''),
      String(f.anim.clips), f.base.map((b) => `${b.table}:${b.uniqueIds.join('+')}`).join(' '), String(f.base.reduce((n, b) => n + b.levels.length, 0)),
      String(f.spawns.reduce((n, x) => n + x.count, 0)), f.spawns.map((x) => `${x.level_name}:${x.count}`).join(' '),
      String(f.cutscenes.reduce((n, x) => n + x.tracks.length, 0)), String(f.cutscenes.length), String(f.generic.reduce((n, x) => n + x.tracks.length, 0)), String(f.cRefs.length), shareText(f), f.sameSkeleton.map(nm).join(' '),
      s.filter((x) => x.empty).map((x) => x.key).join(' '), notes?.[hex2(f.id)] ?? '', ...views.map((v) => s.find((x) => x.key === v)?.hash ?? ''),
    ];
  });
  return [head, ...rows];
}

export function renderCsv(order: ModelFacts[], cluster: Map<number, number>, shots: Map<number, SheetShot[]>, notes?: Record<string, string>): string {
  const q = (v: string) => (/[",\n]/.test(v) ? `"${v.replace(/"/g, '""')}"` : v);
  return csvRows(order, cluster, shots, notes).map((r) => r.map(q).join(',')).join('\n') + '\n';
}

function card(f: ModelFacts, cluster: number | undefined, shots: SheetShot[], note: string | undefined, sharedWithBest: Set<number>): string {
  const id = hex2(f.id);
  const def = f.def;
  const pick = (n: string) => def?.fields.find((x) => x.name === n)?.value;
  const sp = f.spawns.reduce((s, x) => s + x.count, 0);
  const a = f.anim;
  const trackList = (list: ModelFacts['cutscenes']) =>
    list
      .map(
        (x) =>
          `${esc(levelText(x.level_name))} cutscene ${x.cutscene}: track${x.tracks.length === 1 ? '' : 's'} ${x.tracks
            .map((t, i) => `${t}${x.viaBase[i] ? ` (base record ${x.targetIds[i]})` : ''}`)
            .join(', ')} (<a data-hash="#/a/${esc(x.asset)}" href="#/a/${esc(x.asset)}">${esc(x.asset)}</a>)`,
      )
      .join('<br>');
  return `<section class="m" id="m${id}">
<h2><span>${id} <span class="badge">${f.id}</span></span><span class="badge">cluster ${cluster ?? '-'}</span><span class="badge">uses ${usageScore(f)}</span>
<label class="name">proposed name <input type="text" data-id="${id}" placeholder="MODEL_..." aria-label="Proposed name for ${id}"></label></h2>
<p class="sum">${esc(summaryLine(f))}</p>
${note ? `<p class="note">${esc(note)}</p>` : ''}
<div class="shots">${shots
    .map(
      (s) => `<figure>${s.file ? `<a href="${esc(s.file)}"><img loading="lazy" src="${esc(s.file)}" alt="${esc(`${id} ${s.label}`)}"></a>` : ''}
<figcaption>${esc(s.label)}${s.empty ? ' <span class="warn">(empty: one-sided faces culled from this side)</span>' : ''} · <a data-hash="${esc(s.hash)}" href="${esc(s.hash)}">view link</a></figcaption></figure>`,
    )
    .join('')}</div>
<div class="cols">
<div><h3>Model (${esc(f.asset)})</h3><dl>
<dt>Triangles</dt><dd>${f.triangles} drawn${f.shadowTriangles ? `, ${f.shadowTriangles} in shadow lists` : ''}, ${f.parts} part${f.parts === 1 ? '' : 's'}</dd>
<dt>Vertices</dt><dd>${f.vertices}</dd>
<dt>Bones</dt><dd>${f.bones}</dd>
<dt>Textures</dt><dd>${f.textures.length} in the pool (${f.tableTextures} in the texture table)</dd>
<dt>Face slots</dt><dd>${[f.eyeSlots && 'eye textures (segments 6, 7)', f.swapSlots && 'swap textures (segments 10, 11)'].filter(Boolean).join(', ') || 'none'}</dd>
${f.head ? `<dt>Head framing</dt><dd>${esc(f.head.source)}</dd>` : ''}
<dt>Bounds</dt><dd>radius ${f.bounds.radius.toFixed(1)}, centre ${f.bounds.center.map((x) => x.toFixed(1)).join(', ')}</dd>
</dl>
<h3>ModelDef${def ? ` (${esc(def.asset)})` : ''}</h3>${
    def
      ? `<dl>${['bodyRadius', 'bodyHeight', 'headHeight', 'hitRadius', 'hitHeight', 'drawType', 'flags', 'shadowSize', 'subModelCount', 'defaultCullDistance']
          .map((n) => `<dt>${n}</dt><dd>${esc(pick(n))}</dd>`)
          .join('')}<dt>expressions</dt><dd>${def.expressions}</dd></dl>
<details><summary>all ${def.fields.length} fields</summary><dl>${def.fields.map((x) => `<dt>0x${x.offset.toString(16).toUpperCase().padStart(2, '0')} ${esc(x.name)}</dt><dd>${esc(x.value)}</dd>`).join('')}</dl></details>`
      : '<p>none</p>'
  }
<h3>Animation</h3><dl>
<dt>Anim table</dt><dd>${a.table ? `${esc(a.table)}: ${a.entries ?? '?'} entries` : 'none'}${a.leader !== f.id ? ` (shared: group leader ${esc(nm(a.leader))})` : ''}</dd>
<dt>Clips</dt><dd>${a.clipBank ? `${esc(a.clipBank)}: ${a.clips}` : 'none'}${a.base !== f.id ? ` (base type ${esc(nm(a.base))})` : ''}</dd>
${f.sounds ? `<dt>Sound table</dt><dd>${esc(f.sounds.asset)}: ${f.sounds.entries} entries</dd>` : ''}
${f.groups.length ? `<dt>Group rows</dt><dd>${f.groups.map(esc).join('<br>')}</dd>` : ''}
</dl></div>
<div><h3>Similar models</h3>${
    f.shares.length || f.sameSkeleton.length || f.sameTextures.length
      ? `<ul>${f.shares.map((_, i) => `<li>${esc(shareText(f, i))}</li>`).join('')}${f.sameTextures.length ? `<li>the same texture set as ${f.sameTextures.map((x) => esc(nm(x))).join(', ')}</li>` : ''}${
          f.sameSkeleton.length ? `<li>the same skeleton (bone records) as ${f.sameSkeleton.map((x) => esc(nm(x))).join(', ')}</li>` : ''
        }</ul>`
      : '<p>no texture or skeleton in common with another model</p>'
  }
<h3>Textures</h3><div class="tex">${f.textures
    .map((t) => `<figure class="${sharedWithBest.has(t) ? 'shared' : ''}"><img loading="lazy" src="tex/${t}.png" alt="texture ${t}"><figcaption>${t}</figcaption></figure>`)
    .join('')}</div>${f.shares[0] ? `<p class="fine">Outlined: also used by ${esc(f.shares[0].name)}.</p>` : ''}
<h3>Used in</h3><dl>
${f.base.length ? `<dt>Base spawn table</dt><dd>${f.base.map((b) => `${b.table === 'wmp' ? 'the WMP table' : 'the common table'} (unique_id ${b.uniqueIds.join(', ')}): loaded in front of the records of ${b.levels.length} level${b.levels.length === 1 ? '' : 's'}`).join('<br>')}</dd>` : ''}
<dt>Level spawn records</dt><dd>${sp ? f.spawns.map((x) => `${esc(levelText(x.level_name))} (${x.count}${x.uniqueIds.length ? `; ids ${x.uniqueIds.join(', ')}` : ''})`).join('<br>') : 'none'}</dd>
<dt>Cutscene tracks</dt><dd>${f.cutscenes.length ? `${esc(tracksText(f.cutscenes.reduce((n, x) => n + x.tracks.length, 0), f.cutscenes.length))}:<br>${trackList(f.cutscenes)}` : 'none'}</dd>
${f.generic.length ? `<dt class="warn">Uncertain</dt><dd>${esc(tracksText(f.generic.reduce((n, x) => n + x.tracks.length, 0), f.generic.length, 'generic cutscene'))} match a record of LEVEL_GENERIC_CUTSCENES only. These cutscenes play in whatever level is loaded, so the actor depends on the host level (not counted in "uses"):<br>${trackList(f.generic)}</dd>` : ''}
<dt>C lines</dt><dd>${
    f.cRefs.length
      ? `<details><summary>${f.cRefs.length}: ${esc([...new Set(f.cRefs.map((r) => r.func ?? r.file.split('/').pop()))].join(', '))}</summary><ul>${f.cRefs
          .map((r) => `<li><code>${esc(r.file)}:${r.line}</code> ${r.func ? `(${esc(r.func)}, ${r.kind})` : `(${r.kind})`}<br><code>${esc(r.text)}</code></li>`)
          .join('')}</ul></details>`
      : 'none'
  }</dd></dl>
${f.warnings.length ? `<details><summary class="warn">${f.warnings.length} note${f.warnings.length === 1 ? '' : 's'}</summary><ul>${f.warnings.map((w) => `<li>${esc(w)}</li>`).join('')}</ul></details>` : ''}
</div></div></section>`;
}

export function renderHtml(order: ModelFacts[], cluster: Map<number, number>, shots: Map<number, SheetShot[]>, meta: SheetMeta): string {
  const cards = order.map((f) => card(f, cluster.get(f.id), shots.get(f.id) ?? [], meta.notes?.[hex2(f.id)], new Set(f.sharedWithBest)));
  const csv = JSON.stringify(csvRows(order, cluster, shots, meta.notes)).replace(/</g, '\\u003c');
  return `<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Model review sheet</title><style>${CSS}</style></head>
<body><header class="top"><h1>Model review sheet</h1><span class="fine">${esc(meta.version)} · ${order.length} of ${meta.total} unnamed model ids · ${esc(meta.date)}</span>
<input type="text" id="q" placeholder="Filter (id, level, function...)" aria-label="Filter">
<label class="fine">Explorer <input type="text" id="base" value="http://localhost:5173/" aria-label="Explorer base URL"></label>
<button id="dl" type="button">Download CSV with the names</button></header>
<main><p class="intro">Each section is one model id of bank 01 without a name in <code>enum CharacterType</code>. The renders are Conker Explorer's
model view in its default run-time state; each <em>view link</em> opens the same camera in Explorer with your own ROM (<code>cd viewer &amp;&amp; npm run dev</code>).
Order: clusters of models that share at least half of their textures or the same skeleton, the most-used cluster first; inside a cluster, the most-used model first.
"Uses" counts spawn records (a base-table record once for each level that loads the table), cutscene tracks resolved through the spawn ids, and C lines that test the id (directly or through a local that holds the type).
A level's spawn records start with a base table (<code>basespawns.c</code>; the WMP levels take their own); type 0 records there are player slots and are not counted.
Generic cutscenes (LEVEL_GENERIC_CUTSCENES) play inside any level, so their tracks are resolved only through the base table; a match with a record of that level alone is shown as uncertain.
Names you type stay in this browser; the button saves them as a CSV. The facts never come from the game's text. A note under a summary (--notes) was written from the renders by whoever ran the sheet; it is a description, not evidence.
Cutscene tracks: ${meta.usage.unresolvedTracks} type-2 tracks matched no spawn id of their level, and ${meta.usage.playerTracks} name a player slot.
An image marked <em>empty</em> shows only the background: nothing faces the camera from that side (one-sided faces are culled).</p>
${cards.join('\n')}
</main><script type="application/json" id="csv">${csv}</script><script>${JS}</script></body></html>
`;
}
