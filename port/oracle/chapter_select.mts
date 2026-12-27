// Read the US chapter menu and materialize normal-boot recipes from measured original observations.
// Run with the same Node version and dependencies as the viewer. All game text comes from the supplied ROM.
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { Explorer } from '../../viewer/src/core/explorer.ts';
import { loadRom } from '../../viewer/src/core/rom.ts';
import { pathId } from '../../viewer/src/core/romtable.ts';
import { taskManifest } from '../../viewer/src/formats/script/manifest.ts';
import { readTaskTable } from '../../viewer/src/formats/script/tasktable.ts';

const sizes = [3, 8, 9, 8, 4, 9, 4, 13, 4];
const firstChapterInput = 1680;

async function inventory(rom: string) {
  const loaded = await loadRom(readFileSync(rom));
  if (loaded.version.id !== 'us') throw new Error('chapter selection requires the US original');
  const explorer = new Explorer(loaded, []);
  const manifest = taskManifest(explorer);
  if (!manifest) throw new Error('missing US task manifest');
  const strings = Buffer.from(explorer.unpacked(pathId([0x1c, 0, 2])))
    .toString('ascii').replace(/\x00+$/, '').split(/\x00+/);
  const entries = [];
  let textIndex = 0;
  for (const [category, size] of sizes.entries()) {
    const table = readTaskTable(explorer.unpacked(pathId([8, 0, category])), category);
    if (table.warnings.length || table.scenes.length !== size) {
      throw new Error(`unexpected scene table for category ${category}`);
    }
    const chapter = strings[textIndex++];
    for (const [row, scene] of table.scenes.entries()) {
      const task = scene.dependencies[0];
      const descriptor = manifest.tasks[task];
      if (!descriptor || scene.slot !== row + 1) throw new Error(`invalid task in category ${category}, row ${row}`);
      entries.push({category, row, chapter, title: strings[textIndex++], task,
        level: descriptor.levelId, spawn: descriptor.spawnPoint});
    }
  }
  if (textIndex !== strings.length) throw new Error('US menu text does not cover the expected entries');
  return entries;
}

function menuInputs(category: number, row: number, selectionDelay = 0) {
  const recipe = JSON.parse(readFileSync(new URL('./routes/us-chapter-select-heist-ending.json', import.meta.url), 'utf8'));
  const holds: string[] = recipe.input.holds.filter((hold: string) => Number(hold.split('-')[0]) < firstChapterInput);
  let frame = firstChapterInput;
  function tap(button: string, spacing: number) {
    holds.push(`${frame}-${frame + 2}:${button}`);
    frame += spacing;
  }
  const toLeft = sizes.length - category;
  const direction = category <= toLeft ? 'RIGHT' : 'LEFT';
  for (let step = 0; step < Math.min(category, toLeft); step++) tap(direction, 36);
  for (let step = 0; step < row; step++) tap('DOWN', 9);
  frame += selectionDelay;
  holds.push(`${frame}-${frame + 2}:A`);
  return {selectCallback: frame, holds, recipe};
}

type Entry = Awaited<ReturnType<typeof inventory>>[number];
type Sample = {logic_frame: number, rendered_callback: number, state: Record<string, number>};
type MeasuredCase = {
  menu: [number, number], destination: [number, number, number],
  status: 'player-action' | 'cutscene' | 'opening-cue' | 'opening-unclassified' | 'needs-action',
  select: [number, number, number], launch: [number, number, number, number, number],
  observations: Sample[], actionPoll?: number,
  neutral?: {sample: Sample, poll: number},
  canonical?: string
};

function probe(entry: Entry) {
  const {selectCallback, holds, recipe} = menuInputs(entry.category, entry.row);
  holds.push(`${selectCallback + 145}-${selectCallback + 161}:UP`);
  const sha256 = createHash('sha256').update(holds.join(','), 'ascii').digest('hex');
  return {
    version: recipe.version, id: `us-chapter-select-${entry.category}-${entry.row}-probe`,
    rom_sha1: recipe.rom_sha1, start: recipe.start, port_mask: 1, frames: selectCallback + 245,
    input: {kind: 'authored', timebase: 'rendered-callback', holds, sha256},
    entry: {description: `Choose US chapter category ${entry.category}, row ${entry.row}, through the unlocked menu.`},
    end: {description: 'Observe the first load and a forward stick input 145 callbacks after selection.'},
  };
}

function portOnePoll(ordinal: number, buttons: number, stick_y: number) {
  return {ordinal_zero_based: ordinal, port: 1, buttons, stick_x: 0, stick_y, error: 0};
}

const descriptions = {
  'player-action': 'Move using controller 1 after player control begins. The neutral trial confirms the change in the player state.',
  cutscene: 'Observe the ending cutscene.',
  'opening-cue': 'Observe the change in the opening cutscene. Classification of this chapter entry remains open.',
  'opening-unclassified': 'Observe the active cutscene at entry. Its later milestone and the entry classification remain open.',
  'needs-action': 'Observe the entry and its opening state. A player action still needs a separate witness.',
};

function renderRecipe(entry: Entry, c: MeasuredCase, neutral: boolean) {
  if (c.canonical && !neutral) {
    return readFileSync(new URL(`./routes/${c.canonical}.json`, import.meta.url), 'utf8');
  }
  const p = probe(entry);
  const [menuFrame, menuCallback, selectPoll] = c.select;
  const [logic, cb, runtimeTask, checkpointLevel, checkpointSpawn] = c.launch;
  const samples = [
    {logic_frame: menuFrame, rendered_callback: menuCallback,
      state: {level: 29, gFrontEndState: 7, gStartedFromListSelection: 0}},
    {logic_frame: logic, rendered_callback: cb,
      state: {level: entry.level, gStartedFromListSelection: 1, gCurrentTaskId: runtimeTask,
        gCheckpointLevel: checkpointLevel, gCheckpointSpawn: checkpointSpawn}},
  ];
  const {input} = p;
  let end: {description: string, samples: Sample[], poll?: ReturnType<typeof portOnePoll>};
  if (neutral) {
    if (!c.neutral) throw new Error('no measured neutral trial for this row');
    input.holds.pop();
    input.sha256 = createHash('sha256').update(input.holds.join(','), 'ascii').digest('hex');
    end = {description: 'Keep controller 1 neutral during the paired player action.',
      samples: [c.observations[0], c.neutral.sample], poll: portOnePoll(c.neutral.poll, 0, 0)};
  } else {
    end = {description: descriptions[c.status], samples: c.observations};
    if (c.actionPoll !== undefined) end.poll = portOnePoll(c.actionPoll, 0, 80);
  }
  const id = `us-chapter-select-${entry.category}-${entry.row}${neutral ? '-neutral' : ''}`;
  const recipe = {...p, id, entry: {...p.entry, samples, poll: portOnePoll(selectPoll, 32768, 0)}, end};
  return JSON.stringify(recipe, null, 2) + '\n';
}

type Hold = [number, number, string];
type ActionMilestone = {
  kind?: 'player-action', menu: [number, number], framesAfterSelect: number,
  common: Hold[], stimulus: Hold, before: Sample, after: Sample, neutral: Sample,
  poll: [number, number, number, number],
};

type CutsceneMilestone = {
  kind: 'cutscene', menu: [number, number], framesAfterSelect: number,
  description: string, observations: Sample[],
};
type Milestone = (ActionMilestone | CutsceneMilestone) & {
  selection?: {delay: number, samples: Sample[], poll: number},
};

function renderMilestone(entry: Entry, c: MeasuredCase, m: Milestone, neutral: boolean) {
  const recipe = JSON.parse(renderRecipe(entry, c, false));
  const {selectCallback, holds} = menuInputs(entry.category, entry.row, m.selection?.delay);
  if (m.selection) {
    recipe.entry.samples = m.selection.samples;
    recipe.entry.poll = portOnePoll(m.selection.poll, 32768, 0);
  }
  if (m.kind === 'cutscene') {
    if (neutral) throw new Error('cutscene milestone has no paired player action');
    recipe.id = `us-chapter-select-${entry.category}-${entry.row}-cutscene`;
    recipe.frames = selectCallback + m.framesAfterSelect;
    recipe.input.holds = holds;
    recipe.input.sha256 = createHash('sha256').update(holds.join(','), 'ascii').digest('hex');
    recipe.end = {description: m.description, samples: m.observations};
    return JSON.stringify(recipe, null, 2) + '\n';
  }
  const suffix = neutral ? m.common : [...m.common, m.stimulus];
  for (const [first, last, button] of suffix) {
    holds.push(`${selectCallback + first}-${selectCallback + last}:${button}`);
  }
  recipe.id = `us-chapter-select-${entry.category}-${entry.row}-action${neutral ? '-neutral' : ''}`;
  recipe.frames = selectCallback + m.framesAfterSelect;
  recipe.input.holds = holds;
  recipe.input.sha256 = createHash('sha256').update(holds.join(','), 'ascii').digest('hex');
  const [ordinal, buttons, stickX, stickY] = m.poll;
  recipe.end = {
    description: neutral ? 'Keep controller 1 neutral during the paired player action.' :
      `Use ${m.stimulus[2]} on controller 1 after the selected opening. The sampled player state differs from the paired neutral trial.`,
    samples: [m.before, neutral ? m.neutral : m.after],
    poll: {ordinal_zero_based: ordinal, port: 1, buttons: neutral ? 0 : buttons,
      stick_x: neutral ? 0 : stickX, stick_y: neutral ? 0 : stickY, error: 0},
  };
  return JSON.stringify(recipe, null, 2) + '\n';
}

function loadMilestones(): Map<string, Milestone> {
  const file = new URL('./chapter_select_milestones.json', import.meta.url);
  const data = JSON.parse(readFileSync(file, 'utf8'));
  if (data.version !== 1) throw new Error('unknown chapter milestone format');
  const rows = new Map<string, Milestone>();
  for (const row of data.cases as Milestone[]) {
    const [category, index] = row.menu;
    const key = row.menu.join('/');
    if (!Number.isInteger(category) || !Number.isInteger(index) || index < 0 ||
        index >= (sizes[category] ?? 0) || rows.has(key)) throw new Error(`invalid milestone row ${key}`);
    if (row.selection && (!Number.isSafeInteger(row.selection.delay) || row.selection.delay < 0)) {
      throw new Error(`invalid milestone selection delay for row ${key}`);
    }
    rows.set(key, row);
  }
  return rows;
}

function loadCases(entries: Entry[]): MeasuredCase[] {
  const data = JSON.parse(readFileSync(new URL('./chapter_select_us.json', import.meta.url), 'utf8'));
  if (data.version !== 1 || data.cases.length !== entries.length) throw new Error('invalid chapter observations');
  const cases: MeasuredCase[] = data.cases;
  for (const [i, e] of entries.entries()) {
    const row = cases[i];
    if (row.menu[0] !== e.category || row.menu[1] !== e.row ||
        row.destination[0] !== e.task || row.destination[1] !== e.level || row.destination[2] !== e.spawn) {
      throw new Error(`ROM identity differs from observations for category ${e.category}, row ${e.row}`);
    }
  }
  return cases;
}

async function main() {
  const [rom, ...args] = process.argv.slice(2);
  const single = ['--inputs', '--probe', '--recipe', '--neutral', '--milestone', '--milestone-neutral'].includes(args[0]) &&
    args.length === 3 && args.slice(1).every(s => /^\d+$/.test(s));
  const list = args.length === 1 && args[0] === '--status';
  const materialize = args.length === 2 && ['--materialize', '--materialize-milestones'].includes(args[0]);
  if (!rom || !(args.length === 0 || single || list || materialize)) {
    throw new Error('usage: node port/oracle/chapter_select.mts ROM [--status | (--materialize | --materialize-milestones) DIR | (--inputs | --probe | --recipe | --neutral | --milestone | --milestone-neutral) CATEGORY ROW]');
  }
  const entries = await inventory(rom);
  if (!args.length) {
    console.log(JSON.stringify(entries, null, 2));
    return;
  }
  if (list || materialize) {
    const cases = loadCases(entries);
    const milestones = args[0] === '--materialize' ? new Map<string, Milestone>() : loadMilestones();
    if (list) {
      console.log(JSON.stringify(entries.map((entry, i) => {
        const row = cases[i];
        const original = row.canonical ?? `us-chapter-select-${entry.category}-${entry.row}`;
        const upgraded = milestones.get(row.menu.join('/'));
        const milestone = upgraded ? original + (upgraded.kind === 'cutscene' ? '-cutscene' : '-action') :
          (row.status === 'player-action' || row.status === 'cutscene' ? original : null);
        const {selectCallback} = menuInputs(entry.category, entry.row);
        const originalFrames = row.canonical ? JSON.parse(renderRecipe(entry, row, false)).frames : selectCallback + 245;
        const milestoneFrames = upgraded ? selectCallback + (upgraded.selection?.delay ?? 0) + upgraded.framesAfterSelect :
          (milestone ? originalFrames : null);
        return {...entry, original, original_frames: originalFrames, original_status: row.status,
          milestone, milestone_frames: milestoneFrames, status: upgraded ? (upgraded.kind ?? 'player-action') : row.status};
      }), null, 2));
      return;
    }
    const files = entries.flatMap((entry, i) => {
      const row = cases[i];
      const m = args[0] === '--materialize-milestones' && milestones.get(row.menu.join('/'));
      if (args[0] === '--materialize-milestones' && !m && row.status !== 'player-action' && row.status !== 'cutscene') return [];
      const contents = m ? renderMilestone(entry, row, m, false) : renderRecipe(entry, row, false);
      const path = join(args[1], JSON.parse(contents).id + '.json');
      if (existsSync(path) && readFileSync(path, 'utf8') !== contents) {
        throw new Error(`existing recipe differs: ${path}`);
      }
      return [{path, contents}];
    });
    mkdirSync(args[1], {recursive: true});
    for (const {path, contents} of files) {
      if (!existsSync(path)) writeFileSync(path, contents, {flag: 'wx'});
    }
    return;
  }
  const index = entries.findIndex(e => e.category === Number(args[1]) && e.row === Number(args[2]));
  if (index < 0) throw new Error('chapter entry outside the US menu');
  const entry = entries[index];
  if (args[0] === '--inputs') {
    const {selectCallback, holds} = menuInputs(entry.category, entry.row);
    console.log(JSON.stringify({entry, selectCallback, holds}, null, 2));
  } else if (args[0] === '--probe') {
    console.log(JSON.stringify(probe(entry), null, 2));
  } else {
    const row = loadCases(entries)[index];
    if (args[0] === '--milestone' || args[0] === '--milestone-neutral') {
      const m = loadMilestones().get(row.menu.join('/'));
      if (m) process.stdout.write(renderMilestone(entry, row, m, args[0] === '--milestone-neutral'));
      else if (row.status === 'player-action' || row.status === 'cutscene') {
        process.stdout.write(renderRecipe(entry, row, args[0] === '--milestone-neutral'));
      } else throw new Error('milestone remains open for this row');
    } else process.stdout.write(renderRecipe(entry, row, args[0] === '--neutral'));
  }
}
main().catch(error => { console.error(error.message); process.exitCode = 1; });
