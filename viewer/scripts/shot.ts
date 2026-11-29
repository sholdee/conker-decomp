// Headless screenshot helper for checking views (used by humans and agents).
//   node scripts/shot.ts --hash '/a/tex/12' --out /tmp/x.png [--rom us] [--theme dark] [--url http://localhost:5317/]
//   [--wait 1500] [--size 1600x1000] [--eval 'js run in the page before the shot']
// Loads the ROM through the drop screen's file input, then opens the hash route. Prints console errors.

import { chromium } from 'playwright';
import { resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const args = new Map<string, string>();
for (let i = 2; i < process.argv.length; i += 2) args.set(process.argv[i].replace(/^--/, ''), process.argv[i + 1]);
const url = args.get('url') ?? 'http://localhost:5317/';
const ver = args.get('rom') ?? 'us';
const romFile = resolve(process.env.CONKER_ROM_DIR ?? resolve(here, '../..'), `baserom.${ver}.z64`);
const [w, h] = (args.get('size') ?? '1600x1000').split('x').map(Number);
const out = args.get('out') ?? '/tmp/conker-shot.png';

const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
const page = await browser.newPage({ viewport: { width: w, height: h }, colorScheme: args.get('theme') === 'dark' ? 'dark' : 'light' });
const logs: string[] = [];
page.on('console', (m) => (m.type() === 'error' || m.type() === 'warning') && logs.push(`${m.type()}: ${m.text()}`));
page.on('pageerror', (e) => logs.push(`pageerror: ${e.message}`));
await page.goto(url);
await page.locator('input[type=file]').setInputFiles(romFile);
await page.locator('.topbar').waitFor({ timeout: 60_000 });
if (args.get('hash')) await page.evaluate((hh) => (location.hash = hh), args.get('hash')!);
await page.waitForTimeout(Number(args.get('wait') ?? 1500));
if (args.get('eval')) console.log('eval:', await page.evaluate(args.get('eval')!));
await page.screenshot({ path: out });
console.log(`saved ${out}`);
for (const l of logs) console.log(l);
await browser.close();
