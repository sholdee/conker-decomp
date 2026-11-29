// TEMPORARY stand-in for the game-text decoder (the fonts + text worker owns the real one; the merge
// replaces `decodeSeqText` with it). It knows only what the cutscene code itself needs:
//  - a leading 0xBE / 0xBF picks the text box style (src: src/game/Cutscene/SeqEvents/seqevents.c:
//    cutscene_handleEvent1 sets config.flags 0x8013 / 0x8019 and skips the byte),
//  - 0xBD splits pages (src: src/game/Text/TextBoxCreate/textboxcreate.c, TEXT_PAGE_BREAK in
//    src/game/Text/ContextText/contexttext.c),
//  - 0xA1-0xA7 are colour / flash / wave codes and 0xA8 and up draw icons
//    (src: src/game/Text/FontDraw/fontdraw.c:text_drawString).
// Everything else 0x20-0x7E is shown as ASCII, 0x0A as a line break. The output is game text: it
// exists only at run time and must never be written into the repository.

export interface DecodedText {
  /** 'BE' / 'BF' when the text starts with that style byte. */
  style?: 'BE' | 'BF';
  pages: string[];
}

export interface TextDecoder {
  decode(bytes: number[]): DecodedText;
}

/** TEMPORARY: replaced by the text worker's decoder at merge time. */
export const decodeSeqText: TextDecoder['decode'] = (bytes) => {
  let i = 0;
  let style: DecodedText['style'];
  if (bytes[0] === 0xbe || bytes[0] === 0xbf) {
    style = bytes[0] === 0xbe ? 'BE' : 'BF';
    i = 1;
  }
  const pages: string[] = [];
  let cur = '';
  for (; i < bytes.length; i++) {
    const c = bytes[i];
    if (c === 0xbd) {
      pages.push(cur);
      cur = '';
    } else if (c === 0x0a) cur += '\n';
    else if (c >= 0x20 && c < 0x7f) cur += String.fromCharCode(c);
    else if (c >= 0xa1 && c <= 0xa7) continue;
    else if (c >= 0xa8) cur += `[icon ${c.toString(16).toUpperCase()}]`;
    else cur += `{${c.toString(16).toUpperCase().padStart(2, '0')}}`;
  }
  pages.push(cur);
  return { style, pages };
};
