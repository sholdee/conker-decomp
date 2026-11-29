// Dev-panel links into the decomp source on GitHub, pinned to the commit the viewer was built from.

declare const __COMMIT__: string;
export const REPO = 'https://github.com/sholdee/conker-decomp';
export const COMMIT: string = typeof __COMMIT__ === 'string' ? __COMMIT__ : 'master';

/** 'src/game/x.c:func' -> { url, file, func } (paths are relative to conker/). */
export function srcLink(ref: string): { url: string; file: string; func?: string } {
  const [file, func] = ref.split(':');
  return { url: `${REPO}/blob/${COMMIT}/conker/${file}`, file, func };
}
