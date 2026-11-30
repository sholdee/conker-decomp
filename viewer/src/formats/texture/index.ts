// Texture formats: the texture pool (tex/N), the particle sprite frames of bank 00 and the HUD image-panel
// texture id list of bank 1D. Readings come from the texture-info index (texinfo.ts).

import type { Asset, Decoded, ExportFile } from '../../core/asset.ts';
import { isFill, u16, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { encodePng } from '../../core/png.ts';
import { blockLoad, decodeColourI4, decodeTexture, pickReading, type Image } from './decode.ts';
import { describeInfo, EVIDENCE_LABELS, loadVerdict, textureIndex, type Candidate, type ParticleTexInfo, type TexInfo } from './texinfo.ts';

export interface TextureValue {
  index: number;
  size: number;
  info: TexInfo;
  /** Human-readable form of info. */
  summary: string;
  guess: boolean;
  /** Fitting uses of the deciding evidence disagree (what they say and how the reading was picked). */
  conflict?: string;
  /** What decided the reading (EVIDENCE_LABELS), when not guessed. */
  decidedBy?: string;
  /**
   * Decided only by weak evidence (a twin, a prototype, the file's structure) and not counted as covered: why
   * (texinfo.ts TexIndexEntry.uncounted).
   */
  uncounted?: string;
  /** Decided only by weak evidence and counted: the proof that the game never draws the texture. */
  unused?: string;
  /** Whether the game loads this texture (the evidence modules' load statuses together), with the proof. */
  load?: { status: string; proof: string };
  /** Proven never drawn and the format not proven: identified dead texture data (counts as identified, not decoded). */
  deadData?: boolean;
  /** The reading covers the first `at` bytes; the game never reads the rest (identified dead data). */
  unreadTail?: { at: number; proof: string };
  /** Bytes of the reading that no use found reads: not counted (TexIndexEntry.unreadRows). */
  unreadRows?: { start: number; end: number; why: string };
  /** For guesses: the readings considered, in the order the index proposed them, and their noise scores. */
  candidates?: { summary: string; why: string; score: number; info: TexInfo }[];
  /** Where the reading comes from (the deciding evidence first). */
  evidence: string[];
  notes: string[];
  frames: Image[];
  mips: Image[];
  palette?: Uint8Array;
  /** Bytes the reading accounts for. */
  used: number;
  /** Bytes the reading reads (texels and palette); the rest of `used` is row padding. */
  read: number;
}

const texId = (a: Asset) => Number(a.id.slice(4));

/**
 * Covered/padding/warnings for a pool file from the bytes its reading read: the gaps (row padding inside the
 * image, bytes after it) count as padding only when they are zero fill.
 */
function accountRead(b: Uint8Array, read: Range[], used: number, warnings: string[]): { covered: Range[]; padding?: Range[] } {
  const padding: Range[] = [];
  let odd = 0;
  let inside = 0;
  let pos = 0;
  for (const r of [...read, { start: b.length, end: b.length }]) {
    if (r.start > pos) {
      if (isFill(b, pos, r.start, 0)) padding.push({ start: pos, end: r.start });
      else {
        odd += r.start - pos;
        if (pos < used) inside += Math.min(used, r.start) - pos;
      }
    }
    pos = Math.max(pos, r.end);
  }
  if (inside) warnings.push(`${inside} bytes of row padding or unsampled texels are not zero fill; left uncovered`);
  if (odd - inside) warnings.push(`${odd - inside} bytes after the image are not explained by the reading`);
  return { covered: read, padding: padding.length ? padding : undefined };
}

/** The ranges with the bytes of `cut` taken out. */
function cutRange(rs: Range[], cut: Range): Range[] {
  const out: Range[] = [];
  for (const r of rs) {
    if (r.end <= cut.start || r.start >= cut.end) out.push(r);
    else {
      if (r.start < cut.start) out.push({ start: r.start, end: cut.start });
      if (r.end > cut.end) out.push({ start: cut.end, end: r.end });
    }
  }
  return out;
}

/** Covered/padding/warnings for a file of `size` bytes whose reading uses the first `used`. */
function account(b: Uint8Array, used: number, warnings: string[]): { covered: Range[]; padding?: Range[] } {
  const covered = [{ start: 0, end: Math.min(used, b.length) }];
  if (used >= b.length) return { covered };
  if (isFill(b, used, b.length, 0)) return { covered, padding: [{ start: used, end: b.length }] };
  warnings.push(`${b.length - used} bytes after the image are not explained by the reading`);
  return { covered };
}

function decodePool(bytes: Uint8Array, asset: Asset, ex: Explorer): Decoded<TextureValue> {
  const idx = textureIndex(ex);
  const id = texId(asset);
  const e = idx.entries.get(id);
  if (!e) throw new Error(`texture ${id} is not in the texture index`);
  let info = e.info;
  let candidates: TextureValue['candidates'];
  const warnings = [...idx.issues];
  if (e.guess && e.candidates?.length) {
    // No use of the texture fits its size: score the plausible readings on the pixels.
    const r = pickReading<Candidate>(bytes, e.candidates);
    info = r.pick.info;
    candidates = e.candidates.map((c, i) => ({ summary: describeInfo(c.info), why: c.why, score: r.scores[i], info: c.info }));
    warnings.push(`format guessed: ${describeInfo(info)} (${r.pick.why}; least noisy of ${e.candidates.length} readings that fit the size)`);
    warnings.push('a guessed reading is shown but its bytes are not counted as covered');
  }
  if (e.conflict) warnings.push(e.conflict);
  if (e.uncounted) warnings.push(e.uncounted);
  const d = decodeTexture(bytes, info, true);
  for (const n of e.notes) if (!e.guess) warnings.push(n);
  // A guess, or a reading that only weak evidence decides without the proofs it needs, is shown, not counted.
  // A reading with an unread tail (TexIndexEntry.unreadTail): the reading accounts for the bytes before it, and the
  // tail is identified dead data (no load of the game reads it).
  const tail = !e.guess && !e.uncounted ? e.unreadTail : undefined;
  const acc0 = e.guess || e.uncounted ? { covered: [] } : accountRead(tail ? bytes.subarray(0, tail.at) : bytes, d.read!, d.used, warnings);
  // Rows of the reading that no use found reads (TexIndexEntry.unreadRows) count neither as covered nor as padding.
  const unread = !e.guess && !e.uncounted ? e.unreadRows : undefined;
  const acc = unread ? { covered: cutRange(acc0.covered, unread), padding: acc0.padding && cutRange(acc0.padding, unread) } : acc0;
  const verdict = e.load?.length ? loadVerdict(e.load) : undefined;
  // The owner's decision (2026-11-29): a texture the game provably never draws, whose format no evidence fixes, is
  // identified dead texture data. Its bytes count as identified, never as decoded; the reading above stays a guess.
  const deadData = (e.guess || !!e.uncounted) && !!verdict?.notDrawn;
  if (deadData) warnings.push(`identified dead texture data: the game never draws it (${verdict!.proof ?? verdict!.why}); its format is not proven`);
  const evidence = e.evidence
    .filter((x) => x.fits)
    .map((x) => `${x.kind}: ${describeInfo(x.info)}${x.uses > 1 ? ` (${x.uses} uses)` : ''} - ${x.src}`)
    .concat(e.evidence.filter((x) => !x.fits).map((x) => `${x.kind} (does not fit): ${describeInfo(x.info)} - ${x.src}`))
    .slice(0, 16);
  const links: Decoded['links'] = [];
  for (const x of e.evidence) {
    const m = /^(t\/[0-9/]+) (@|segment)/.exec(x.src);
    if (m && ex.asset(m[1]) && !links.some((l) => l.id === m[1]))
      links.push({ id: m[1], rel: m[2] === '@' ? 'drawn by this display list' : 'bound to a segment of this model' });
  }
  return {
    value: {
      index: id,
      size: bytes.length,
      info,
      summary: describeInfo(info),
      guess: e.guess,
      conflict: e.conflict,
      decidedBy: e.decidedBy ? EVIDENCE_LABELS[e.decidedBy] : undefined,
      uncounted: e.uncounted,
      unused: e.unused,
      load: verdict?.status ? { status: verdict.status, proof: verdict.proof ?? verdict.why } : undefined,
      candidates,
      evidence,
      notes: e.notes,
      frames: d.frames,
      mips: d.mips,
      palette: d.palette,
      used: d.used,
      read: d.read!.reduce((n, r) => n + r.end - r.start, 0),
      deadData,
      unreadTail: tail,
      unreadRows: unread,
    },
    ...acc,
    dead: deadData ? [{ start: 0, end: bytes.length }] : tail ? [{ start: tail.at, end: bytes.length }] : undefined,
    warnings: warnings.length ? warnings : undefined,
    links: links.slice(0, 40),
  };
}

/** PNG files for a decoded texture: frames, mip levels, and the palette as a strip for CI formats. */
export function texturePngs(base: string, frames: Image[], mips: Image[], palette?: Uint8Array): ExportFile[] {
  const out: ExportFile[] = [];
  frames.forEach((f, i) =>
    out.push({ name: frames.length > 1 ? `${base}_f${i}.png` : `${base}.png`, mime: 'image/png', data: encodePng(f.rgba, f.w, f.h) }),
  );
  mips.forEach((m, i) => out.push({ name: `${base}_mip${i + 1}.png`, mime: 'image/png', data: encodePng(m.rgba, m.w, m.h) }));
  if (palette) out.push({ name: `${base}_palette.png`, mime: 'image/png', data: encodePng(palette, palette.length / 4, 1) });
  return out;
}

export const texture: FormatModule<TextureValue> = {
  id: 'texture',
  label: 'Texture',
  category: 'textures',
  match: (a) => a.id.startsWith('tex/'),
  decode: decodePool,
  exporters: [
    {
      id: 'png',
      label: 'PNG',
      run: (v, a) => texturePngs(`tex_${String(texId(a)).padStart(4, '0')}`, v.frames, v.mips, v.palette),
    },
  ],
};

// ---- bank 00: particle sprite frames --------------------------------------------------------------

export interface ParticleValue {
  id: number;
  info: ParticleTexInfo;
  w: number;
  h: number;
  frames: Image[];
  /** Whole frames stored after the frameCount that gParticleTexInfos gives (ECTS 17, 18): never drawn. */
  extraFrames?: Image[];
  /** False when no level's particle slot list names this file, so the game never loads it. */
  inUse: boolean;
  summary: string;
}

/**
 * The bank 00 ids that some level's particle slot list (bank 0C [level][10]) names.
 * src: game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_initParticleSlots (rom_loadPathInto of 15
 * ParticleResource into gParticleSlotResources) and sprite_loadParticleTextures: rom_findPath(&size, 2, 0, id) with
 * id = gParticleSlotResources[i].id is the only read of bank 00 in the game (docs/formats/textures.md, "Particle
 * sprites").
 */
function particleIdsInUse(ex: Explorer): Set<number> {
  return ex.memo('particle:idsInUse', () => {
    const ids = new Set<number>();
    for (const a of ex.assets.values()) {
      if (a.bank !== 0x0c || a.path?.length !== 3 || a.path[2] !== 10) continue;
      const b = ex.unpacked(a);
      // rom_loadPathInto(gParticleSlotResources, 0x3C, ...): at most 15 records are read.
      for (let o = 0; o + 4 <= Math.min(b.length, 0x3c); o += 4) if (u16(b, o) !== 0xff) ids.add(u16(b, o));
    }
    return ids;
  });
}

/**
 * src: game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_loadParticleTextures and
 * game/Sprite/LevelSprites/levelsprites.c:sprite_drawBillboard. File `id` of bank 00 holds frameCount frames
 * of gParticleTexInfos[id].frameSize bytes. A frame is an RGBA16 w x h image followed by an I4 w x h image
 * (alpha), loaded together by gDPLoadTextureBlock as RGBA16 rows of w texels, (h*5+3)/4 rows; the height
 * is the tile extent ((frameSize / w) << 6) / 5, i.e. h = frameSize * 2 / (5 * w).
 */
function decodeParticle(bytes: Uint8Array, asset: Asset, ex: Explorer): Decoded<ParticleValue> {
  const id = asset.path![1];
  const idx = textureIndex(ex);
  const p = idx.particles?.[id];
  if (!p) throw new Error('gParticleTexInfos not found in this version');
  const w = p.width;
  const h = Math.floor((p.frameSize * 2) / (5 * w));
  const frames: Image[] = [];
  for (let f = 0; f < p.frameCount; f++) {
    const tmem = blockLoad(bytes, f * p.frameSize, p.frameSize, w * 2);
    // sprite_drawBillboard maps t = 0 to the quad's base (v[0] at y, the top vertices at y + 2 * height):
    // row 0 is the bottom of the sprite. Flip so the image stands upright.
    frames.push(flipRows(decodeColourI4(tmem, 0, w, h)));
  }
  const warnings: string[] = [];
  const used = p.frameCount * p.frameSize;
  const inUse = particleIdsInUse(ex).has(id);
  // Whole frames past frameCount (ECTS 17 and 18): decoded for the view. They are padding (proven unused) only when no level's
  // slot list names the file: then sprite_loadParticleTextures never loads it. A loaded file could show them, because
  // sprite_scatterParticles87 / 8 / 33 replace the slot's frame count (levelspritesetup.c), so a used file with
  // extra frames stays uncovered with a warning.
  const extraFrames: Image[] = [];
  for (let f = p.frameCount; (f + 1) * p.frameSize <= bytes.length && bytes.length % p.frameSize === 0; f++) {
    extraFrames.push(flipRows(decodeColourI4(blockLoad(bytes, f * p.frameSize, p.frameSize, w * 2), 0, w, h)));
  }
  let deadFrames: Range[] | undefined;
  if (extraFrames.length && !inUse) {
    deadFrames = [{ start: used, end: used + extraFrames.length * p.frameSize }];
  } else if (extraFrames.length) {
    warnings.push(
      `${extraFrames.length} more whole frame(s) after the ${p.frameCount} that gParticleTexInfos gives, in a file that a level uses (left uncovered)`,
    );
  }
  // A few entries are stored without rzip (US: 40-45) although sprite_freeTypeTextures always inflates the file.
  if (!asset.compressed) warnings.push('stored uncompressed; the game passes every particle file to boot_decompress');
  if (bytes.length < used) warnings.push(`file is ${bytes.length} bytes, gParticleTexInfos says ${used}`);
  if (w * h * 2 + (w * h) / 2 !== p.frameSize) warnings.push(`frame size ${p.frameSize} is not 2.5 bytes per texel of ${w}x${h}`);
  const acc = extraFrames.length ? { covered: [{ start: 0, end: used }], ...(deadFrames ? { padding: deadFrames } : {}) } : account(bytes, used, warnings);
  return {
    value: { id, info: p, w, h, frames, ...(extraFrames.length ? { extraFrames } : {}), inUse, summary: `RGBA16+I4 ${w}x${h} x${p.frameCount} frames` },
    ...acc,
    warnings: warnings.length ? warnings : undefined,
  };
}

function flipRows(img: Image): Image {
  const out = new Uint8Array(img.rgba.length);
  const row = img.w * 4;
  for (let y = 0; y < img.h; y++) out.set(img.rgba.subarray(y * row, (y + 1) * row), (img.h - 1 - y) * row);
  return { ...img, rgba: out };
}

export const particleTexture: FormatModule<ParticleValue> = {
  id: 'particle-texture',
  label: 'Particle sprite texture',
  category: 'textures',
  match: (a) => a.bank === 0x00 && a.path?.length === 2,
  describe: (a) => ({ label: `Particle sprite ${a.path![1]}` }),
  decode: decodeParticle,
  exporters: [{ id: 'png', label: 'PNG frames', run: (v, a) => texturePngs(`particle_${String(a.path![1]).padStart(2, '0')}`, v.frames, []) }],
};

// ---- bank 1D: HUD image panel texture ids ---------------------------------------------------------

export interface HudImageIdsValue {
  ids: number[];
}

/**
 * src: game/Hud/HudOverlay/hudoverlay.c:hud_drawImagePanel - rom_loadPathTo(&table, 1, 0x1D) loads a u16
 * array; image `index` is texture table[index] (index < size / 2), drawn through gHudImagePanelSprite
 * (RGBA16 64x22 HudSprite).
 */
function decodeHudIds(bytes: Uint8Array, _a: Asset, ex: Explorer): Decoded<HudImageIdsValue> {
  const n = bytes.length >> 1;
  const ids: number[] = [];
  for (let i = 0; i < n; i++) ids.push(u16(bytes, i * 2));
  const warnings: string[] = [];
  // 0 leaves gHudImagePanelSprite.texId NULL: no image is drawn for that index.
  const missing = ids.filter((i) => i !== 0 && !ex.asset(`tex/${i}`));
  if (missing.length) warnings.push(`ids with no texture: ${missing.slice(0, 10).join(', ')}`);
  const covered = [{ start: 0, end: n * 2 }];
  let padding: Range[] | undefined;
  if (bytes.length & 1) {
    if (bytes[bytes.length - 1] === 0) padding = [{ start: n * 2, end: bytes.length }];
    else warnings.push('odd trailing byte');
  }
  return {
    value: { ids },
    covered,
    padding,
    warnings: warnings.length ? warnings : undefined,
    links: [...new Set(ids)].filter((i) => i !== 0 && ex.asset(`tex/${i}`)).map((i) => ({ id: `tex/${i}`, rel: 'panel image' })),
  };
}

export const hudImageIds: FormatModule<HudImageIdsValue> = {
  id: 'hud-image-ids',
  label: 'HUD image panel texture ids',
  match: (a) => a.bank === 0x1d && a.path?.length === 1,
  describe: () => ({ label: 'HUD image panel texture ids' }),
  decode: decodeHudIds,
  exporters: [
    {
      id: 'json',
      label: 'JSON',
      run: (v) => [{ name: 'hud_image_panel_ids.json', mime: 'application/json', data: JSON.stringify(v.ids, null, 1) + '\n' }],
    },
  ],
};

export const TEXTURE_FORMATS: FormatModule<any>[] = [texture, particleTexture, hudImageIds];
