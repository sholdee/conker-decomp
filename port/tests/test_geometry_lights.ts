/* The lighting of port/src/picture/geometry.c against the game's own microcodes 0, 1, 4 and 5
   (docs/formats/gfx-ucode.md, rules 1 to 8).

   Each case is one graphics task with a random scene in the game's forms: a viewport, the perspective
   normalisation, a projection and a model matrix (sometimes a pushed product and a pop), the light-space scale,
   look-at vectors, 1 to 11 lights, the normals block, a G_TEXTURE scale and two G_VTX loads. Some tasks start on
   the other build of the pair and switch with G_LOAD_UCODE. In some tasks a G_LOAD_UCODE comes between the two
   loads, and only a random part of the state is sent again after it, so the second load also tests what the load
   resets (port_geometryLoadUcode). The probe gets the data that each load copies. The task runs on the viewer's RSP machine with the
   microcode from the user's ROM. After each G_VTX the test reads the whole cache entry of each loaded slot
   (DMEM 0x6B8, 0x28 bytes a slot), in the form of test_geometry.ts. geometry_probe.c gets the same commands and
   payloads and prints the same entries. Every slot must be equal.

   Usage: node port/tests/test_geometry_lights.ts WASM ROM PROBE [CASES_PER_FORM] [SEED] [--report]
          node port/tests/test_geometry_lights.ts WASM ROM --vertex-light
          node port/tests/test_geometry_lights.ts WASM ROM --ucode-load
     WASM: viewer/src/wasm/conker_gfx.wasm (viewer/scripts/build-wasm.sh)
     PROBE: geometry_probe.c built with port/src/picture/geometry.c
     --report: print the counts and exit 0 even when slots differ.
     --vertex-light: run the fixed draw of test_vertex_light.c on the microcodes instead, and print the rows of its
       cases table (its expected shades). It needs no probe.
     --ucode-load: run the fixed draw of test_ucode_load.c on the microcodes, with its light-space scale in the data,
       and print the rows of its cases table (the shade, s and t after the load). It needs no probe. */
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { spawnSync } from 'node:child_process';

const args = process.argv.slice(2);
const report = args.includes('--report');
const vertexLight = args.includes('--vertex-light');
const ucodeLoad = args.includes('--ucode-load');
const [wasmPath, romPath, probe, casesArg, seedArg] = args.filter((a) => !['--report', '--vertex-light', '--ucode-load'].includes(a));
assert.ok(wasmPath && romPath && (probe || vertexLight || ucodeLoad), 'expected the RSP wasm, the US ROM and the probe');
const casesPerForm = Number(casesArg ?? 40);
let seed = Number(seedArg ?? 1) >>> 0 || 1;
const rom = readFileSync(romPath);
const module = await WebAssembly.compile(readFileSync(wasmPath));

// gUcodeRomTable entries (docs/formats/gfx-ucode.md, "The eight microcodes"), from ucode_ROM_START.
const UCODE_ROM = 0x2d4b0, DATA_SIZE = 0x6c0;
const UCODES: Record<number, { text: number; textSize: number; data: number; name: string }> = {
    0: { text: 0x4560, textSize: 0x1510, data: 0x10460, name: 'F3DEX.NoN' },
    1: { text: 0x6f80, textSize: 0x1530, data: 0x111e0, name: 'F3DEXBS.NoN' },
    4: { text: 0x99e0, textSize: 0x14a0, data: 0x11f60, name: 'F3DEXBG.NoN' },
    5: { text: 0xc320, textSize: 0x14a0, data: 0x12ce0, name: 'F3DEXBGBS.No' },
};
const TASK = 0x100, BOOT = 0x200, DL = 0x80000, HEAP = 0x90000;
const textAddress = (b: number) => 0x10000 + b * 0x4000;
const dataAddress = (b: number) => textAddress(b) + 0x2000;
for (const [b, u] of Object.entries(UCODES)) {
    const data = rom.subarray(UCODE_ROM + u.data, UCODE_ROM + u.data + DATA_SIZE);
    const id = /ucode (.*?)\s*fifo/.exec(data.subarray(0x138, 0x180).toString('latin1'));
    assert.equal(id?.[1], u.name, 'microcode ' + b + ' is ' + u.name);
}

function random(): number {
    seed ^= seed << 13; seed >>>= 0;
    seed ^= seed >>> 17;
    seed ^= seed << 5; seed >>>= 0;
    return seed / 4294967296;
}
const int = (lo: number, hi: number) => lo + Math.floor(random() * (hi - lo + 1));

type Matrix = number[]; // 16 values, row-major, v * M

function fixedMtx(m: Matrix): Buffer {
    const out = Buffer.alloc(64);
    m.forEach((value, i) => {
        const fixed = Math.max(-0x80000000, Math.min(0x7fffffff, Math.round(value * 65536)));
        out.writeInt16BE(fixed >> 16, 2 * i);
        out.writeUInt16BE(fixed & 0xffff, 32 + 2 * i);
    });
    return out;
}

function modelMatrix(distance: number): Matrix {
    const axis = [random() - 0.5, random() - 0.5, random() - 0.5];
    const len = Math.hypot(...axis) || 1;
    const [x, y, z] = axis.map((v) => v / len);
    const a = random() * 2 * Math.PI, c = Math.cos(a), s = Math.sin(a), t = 1 - c;
    const scale = 0.25 + random() * 2;
    const r = [t*x*x + c, t*x*y + s*z, t*x*z - s*y, t*x*y - s*z, t*y*y + c, t*y*z + s*x,
        t*x*z + s*y, t*y*z - s*x, t*z*z + c].map((v) => v * scale);
    return [r[0], r[1], r[2], 0, r[3], r[4], r[5], 0, r[6], r[7], r[8], 0, int(-150, 150), int(-150, 150), -distance, 1];
}

function direction(): number[] {
    const v = [random() - 0.5, random() - 0.5, random() - 0.5];
    const len = Math.hypot(...v) || 1;
    return v.map((c) => Math.trunc((c / len) * 127));
}

interface Command { w0: number; w1: number; payload?: Buffer }

// G_RDPHALF_1 and G_LOAD_UCODE as the game sends them: 0x800 bytes of data.
const loadUcode = (b: number): Command[] => [{ w0: 0xe1000000, w1: dataAddress(b) }, { w0: 0xdd0007ff, w1: textAddress(b) }];

function scene(build: number, mode: number): { start: number; commands: Command[] } {
    const commands: Command[] = [];
    const start = random() < 0.3 ? build ^ 4 : build;
    if (start !== build) commands.push(...loadUcode(build));
    const geometryMode = (): Command => ({ w0: 0xd9000000, w1: 0x00a00005 | mode });
    commands.push(geometryMode());
    // A 320 by 240 viewport, as gSPViewport sends it (index 8), and the perspective normalisation (index 14).
    const vp = Buffer.alloc(16);
    [640, 480, 511, 0, 640, 480, 511, 0].forEach((v, i) => vp.writeInt16BE(v, 2 * i));
    commands.push({ w0: 0xdc080008, w1: 0, payload: vp });
    const fovy = (int(30, 80) * Math.PI) / 180, near = int(5, 40), far = int(2000, 12000), f = 1 / Math.tan(fovy / 2);
    const proj = [f * 3 / 4, 0, 0, 0, 0, f, 0, 0, 0, 0, (near + far) / (near - far), -1, 0, 0, (2 * near * far) / (near - far), 0];
    commands.push({ w0: 0xdb0e0000, w1: Math.max(1, Math.min(0xffff, Math.round(131072 / (near + far)))) });
    commands.push({ w0: 0xda380007, w1: 0, payload: fixedMtx(proj) });
    const distance = int(150, 1500);
    commands.push({ w0: 0xda380003, w1: 0, payload: fixedMtx(modelMatrix(distance)) });
    // light_beginView: one over the projection's diagonal and minus its [3][2] (rule 5), in both lane groups.
    const inv = (v: number) => Math.round(65536 / v) | 0;
    const sx = inv(proj[0]), sy = inv(proj[5]), sz = inv(proj[10]), tz = -Math.round(proj[14]);
    const hi = (v: number) => (v >> 16) & 0xffff, lo = (v: number) => v & 0xffff;
    const lightScale = (): Command[] => [0, 8].flatMap((lanes) => [
        { w0: 0xdb100000 | lanes, w1: ((hi(sx) << 16) | hi(sy)) >>> 0 }, { w0: 0xdb100004 | lanes, w1: (hi(sz) << 16) >>> 0 },
        { w0: 0xdb100010 | lanes, w1: ((lo(sx) << 16) | lo(sy)) >>> 0 }, { w0: 0xdb100014 | lanes, w1: (lo(sz) << 16) >>> 0 },
        { w0: 0xdb100020 | lanes, w1: 0 }, { w0: 0xdb100024 | lanes, w1: ((tz & 0xffff) << 16) >>> 0 }]);
    commands.push(...lightScale());
    // The light table from DMEM 0x260: look-at x, look-at y, point lights, directional, ambient. Odd counts up
    // to 11, as light_pickLights sends them; light_fillGfxLight puts the view-space position at 0x20 and 0x28.
    const lights = [1, 3, 5, 7, 9, 11][int(0, 5)];
    const table = Buffer.alloc((lights + 3) * 48);
    for (let r = 0; r < lights + 3; r++) {
        const rec = table.subarray(48 * r, 48 * r + 48);
        const colour = [int(0, 255), int(0, 255), int(0, 255)];
        rec.set(colour, 0);
        rec.set(colour, 4);
        rec.set(direction().map((v) => v & 255), 8);
        rec[12] = int(1, 255);
        const pos = [int(-400, 400), int(-400, 400), -distance + int(-400, 400)];
        pos.forEach((v, k) => { rec.writeInt16BE(v, 32 + 2 * k); rec.writeInt16BE(v, 40 + 2 * k); });
    }
    const lightTable = (): Command[] => {
        const out: Command[] = [{ w0: 0xdc000000 | (11 << 19) | 10, w1: 0, payload: table.subarray(0, 96) }];
        for (let at = 96; at < table.length;) {
            const bytes = Math.min(table.length - at, 8 * int(1, 32));
            out.push({ w0: (0xdc000000 | ((bytes / 8 - 1) << 19) | ((at / 8) << 8) | 10) >>> 0, w1: 0, payload: table.subarray(at, at + bytes) });
            at += bytes;
        }
        return out;
    };
    const numLight: Command = { w0: 0xdb020000, w1: lights * 48 };
    commands.push(...lightTable(), numLight);
    const normals = (): Command => {
        const block = Buffer.alloc(64);
        for (let i = 0; i < 64; i++) block[i] = int(-128, 127) & 255;
        return { w0: 0xdc38000e, w1: 0, payload: block };
    };
    const texture = (): Command => ({ w0: 0xd7000002, w1: ((int(0, 0xffff) << 16) | int(0, 0xffff)) >>> 0 });
    commands.push(normals(), texture());
    const pushed = random() < 0.3;
    const reload = random() < 0.3;
    for (let load = 0; load < 2; load++) {
        if (reload && load === 1) {
            // A load to the same build or the other one of the pair, then a random part of the state again. A lit
            // mode needs G_MW_NUMLIGHT, which also clears the light directions' valid flag that the load sets
            // (DMEM 0x23C). The load comes before any G_MTX of this load, so the product is valid too (0x239).
            commands.push(...loadUcode(random() < 0.5 ? build : build ^ 4));
            const resendMode = random() < 0.6;
            if (resendMode) commands.push(geometryMode());
            if (random() < 0.5) commands.push(...lightScale());
            if (random() < 0.5) commands.push(...lightTable());
            if (resendMode && mode) commands.push(numLight);
            if (random() < 0.5) commands.push(normals());
            if (random() < 0.5) commands.push(texture());
        }
        if (pushed && load === 1) commands.push({ w0: 0xda380000, w1: 0, payload: fixedMtx(modelMatrix(0)) });
        const count = int(1, 32), end = int(count, 32);
        const vertices = Buffer.alloc(16 * count);
        for (let i = 0; i < count; i++) {
            const v = vertices.subarray(16 * i, 16 * i + 16);
            for (let k = 0; k < 3; k++) v.writeInt16BE(int(-200, 200), 2 * k);
            v.writeUInt16BE((random() < 0.15 ? 0x8000 : 0) | (int(0, 127) << 8) | int(0, 255), 6);
            v.writeInt16BE(int(-32768, 32767), 8);
            v.writeInt16BE(int(-32768, 32767), 10);
            for (let k = 0; k < 4; k++) v[12 + k] = int(0, 255);
        }
        commands.push({ w0: (0x01000000 | (count << 12) | (end << 1)) >>> 0, w1: 0, payload: vertices });
    }
    if (pushed) commands.push({ w0: 0xd8380002, w1: 64 });
    commands.push({ w0: 0xdf000000, w1: 0 });
    return { start, commands };
}

// Run one task on the RSP. Returns the probe's input (test_geometry.ts form) and the cache entries after each G_VTX.
async function runTask(start: number, commands: Command[], patch?: (ram: Buffer) => void): Promise<{ input: Buffer[]; vertices: string[] }> {
    const instance = await WebAssembly.instantiate(module, {});
    const x = instance.exports as Record<string, any>;
    const mem = () => Buffer.from(x.memory.buffer);
    const ram = mem().subarray(x.gx_rdram(), x.gx_rdram() + x.gx_rdramSize());
    for (const [b, u] of Object.entries(UCODES)) {
        rom.copy(ram, textAddress(Number(b)), UCODE_ROM + u.text, UCODE_ROM + u.text + u.textSize);
        rom.copy(ram, dataAddress(Number(b)), UCODE_ROM + u.data, UCODE_ROM + u.data + DATA_SIZE);
    }
    rom.copy(ram, BOOT, 0x290d0, 0x291a0);
    patch?.(ram);
    let heap = HEAP;
    commands.forEach((c, i) => {
        let w1 = c.w1;
        if (c.payload) {
            c.payload.copy(ram, heap);
            w1 = heap;
            heap = (heap + c.payload.length + 15) & ~15;
        }
        ram.writeUInt32BE(c.w0 >>> 0, DL + 8 * i);
        ram.writeUInt32BE(w1 >>> 0, DL + 8 * i + 4);
    });
    const words = [1, 4, BOOT, 0xd0, textAddress(start), 0, dataAddress(start), 0x800,
        0x20000, 0x400, 0x30000, 0x70000, DL, commands.length * 8, 0x21000, 0xc00];
    words.forEach((v, i) => ram.writeUInt32BE(v >>> 0, TASK + 4 * i));
    x.gx_startTask(TASK);
    const input = [Buffer.from(start + '\n')];
    const vertices: string[] = [];
    let lastLoad = 0, half1 = 0;
    for (let steps = 0; steps < 100000; steps++) {
        x.gx_runUntil(0x1198, 10000000);
        if (x.gx_status() & 1) break;
        assert.equal(x.gx_pc() & 4095, 0x198);
        const dm = mem().subarray(x.gx_spMem(), x.gx_spMem() + 4096);
        const regs = new Uint32Array(x.memory.buffer, x.gx_gpr(), 32);
        if (lastLoad) {
            const end = (lastLoad >>> 1) & 127, count = (lastLoad >>> 12) & 255;
            for (let i = end - count; i < end; i++) {
                const base = 0x6b8 + i * 40;
                const field = (off: number, size: number) => dm.subarray(base + off, base + off + size).toString('hex');
                const clip = [0, 2, 4, 6].map((o) => field(o, 2) + field(o + 8, 2));
                vertices.push(['vertex', i, ...clip, field(16, 4), field(20, 2), field(22, 2),
                    field(24, 2), field(26, 2), field(28, 4), field(32, 4)].join(' '));
            }
            lastLoad = 0;
        }
        if (regs[27]) {
            const at = (regs[27] + 0xc60) & 4095;
            const w0 = dm.readUInt32BE(at), w1 = dm.readUInt32BE(at + 4), op = w0 >>> 24;
            if (op === 1) lastLoad = w0;
            if (op === 0xe1) half1 = w1;
            if ([1, 0xd7, 0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xdd].includes(op)) {
                // G_LOAD_UCODE: the payload is the data that it copies, (w0 & 0xFFF) + 1 bytes from the G_RDPHALF_1 address.
                const size = op === 1 ? ((w0 >>> 12) & 255) * 16 : op === 0xda ? 64 : op === 0xdc ? (((w0 >>> 19) & 31) + 1) * 8 :
                    op === 0xdd ? (w0 & 0xfff) + 1 : 0;
                const arg = op === 0xdd ? Number(Object.keys(UCODES).find((b) => textAddress(Number(b)) === (w1 & 0x7fffff))) : w1;
                assert.ok(!Number.isNaN(arg), 'unidentified microcode load');
                const from = (op === 0xdd ? half1 : w1) & 0x7fffff;
                input.push(Buffer.from((w0 >>> 0).toString(16) + ' ' + (arg >>> 0).toString(16) + ' ' + size + '\n'),
                    Buffer.from(ram.subarray(from, from + size)));
            }
        }
        x.gx_run(1);
    }
    assert.equal(x.gx_status() & 0x203, 0x203, 'the task did not finish');
    return { input, vertices };
}

// The fixed draw of test_vertex_light.c: the same matrices, light records, normals and vertices, in the same
// command order. Prints one row of its cases table per build and mode: the shade of each of the eight slots.
async function printVertexLight(): Promise<void> {
    const proj = [1,0,0,0, 0,1,0,0, 0,0,-1,-1, 0,0,-20,0];
    const model = [0.8,0,-0.6,0, 0,1,0,0, 0.6,0,0.8,0, 0,0,-500,1];
    // Look-at x, look-at y, two point lights, the directional light, the ambient.
    const recs = [
        { c: [0,0,0], d: [127,0,0], r: 0, p: [0,0,0] },
        { c: [0,0,0], d: [0,127,0], r: 0, p: [0,0,0] },
        { c: [200,100,0], d: [0,0,127], r: 2, p: [150,-120,-380] },
        { c: [40,220,0], d: [90,0,90], r: 4, p: [-150,140,-620] },
        { c: [150,130,200], d: [60,60,-80], r: 0, p: [0,0,0] },
        { c: [96,120,0], d: [0,0,0], r: 0, p: [0,0,0] },
    ];
    const table = Buffer.alloc(recs.length * 48);
    recs.forEach((q, r) => {
        const rec = table.subarray(48 * r, 48 * r + 48);
        rec.set(q.c, 0); rec.set(q.c, 4); rec.set(q.d.map((v) => v & 255), 8); rec[12] = q.r;
        q.p.forEach((v, k) => { rec.writeInt16BE(v, 32 + 2 * k); rec.writeInt16BE(v, 40 + 2 * k); });
    });
    // Object position, Vtx.flag, normal x and y (the normals block), colour.
    const verts = [
        { ob: [10,20,30], flag: 0x0040, n: [40,50], cn: [255,255,255,255] },
        { ob: [-40,0,10], flag: 0x00c0, n: [-70,20], cn: [200,40,120,128] },
        { ob: [5,5,5], flag: 0x8030, n: [10,10], cn: [12,34,56,78] },
        { ob: [15,-10,0], flag: 0x00dd, n: [120,75], cn: [175,159,147,238] },
        { ob: [0,0,0], flag: 0x0000, n: [0,0], cn: [128,128,128,255] },
        { ob: [25,-30,-15], flag: 0x0050, n: [-60,-60], cn: [90,180,30,200] },
        { ob: [30,10,-20], flag: 0x007f, n: [127,127], cn: [255,0,128,1] },
        { ob: [-20,-20,20], flag: 0x00ce, n: [30,-90], cn: [64,64,255,255] },
    ];
    const normals = Buffer.alloc(64);
    verts.forEach((v, i) => { normals.writeInt8(v.n[0], 2 * i); normals.writeInt8(v.n[1], 2 * i + 1); });
    const vb = Buffer.alloc(16 * verts.length);
    verts.forEach((v, i) => {
        const b = vb.subarray(16 * i, 16 * i + 16);
        v.ob.forEach((o, k) => b.writeInt16BE(o, 2 * k)); b.writeUInt16BE(v.flag, 6); b.set(v.cn, 12);
    });
    const inv = (v: number) => Math.round(65536 / v) | 0;
    const sx = inv(proj[0]), sy = inv(proj[5]), sz = inv(proj[10]), tz = -Math.round(proj[14]);
    const hi = (v: number) => (v >> 16) & 0xffff, lo = (v: number) => v & 0xffff;
    const rows: string[] = [];
    for (const build of [0, 1, 4, 5]) {
        for (const mode of [0x20000, 0x420000]) {
            const c: Command[] = [{ w0: 0xd9000000, w1: 0x00a00005 | mode },
                { w0: 0xda380007, w1: 0, payload: fixedMtx(proj) }, { w0: 0xda380003, w1: 0, payload: fixedMtx(model) }];
            for (const lanes of [0, 8]) c.push(
                { w0: 0xdb100000 | lanes, w1: ((hi(sx) << 16) | hi(sy)) >>> 0 }, { w0: 0xdb100004 | lanes, w1: (hi(sz) << 16) >>> 0 },
                { w0: 0xdb100010 | lanes, w1: ((lo(sx) << 16) | lo(sy)) >>> 0 }, { w0: 0xdb100014 | lanes, w1: (lo(sz) << 16) >>> 0 },
                { w0: 0xdb100020 | lanes, w1: 0 }, { w0: 0xdb100024 | lanes, w1: ((tz & 0xffff) << 16) >>> 0 });
            c.push({ w0: (0xdc000000 | ((96 / 8 - 1) << 19) | 10) >>> 0, w1: 0, payload: table.subarray(0, 96) });
            c.push({ w0: (0xdc000000 | ((192 / 8 - 1) << 19) | (12 << 8) | 10) >>> 0, w1: 0, payload: table.subarray(96) });
            c.push({ w0: 0xdb020000, w1: 3 * 48 }, { w0: 0xdc38000e, w1: 0, payload: normals }, { w0: 0xd7000002, w1: 0xffffffff });
            c.push({ w0: (0x01000000 | (verts.length << 12) | (verts.length << 1)) >>> 0, w1: 0, payload: vb }, { w0: 0xdf000000, w1: 0 });
            const run = await runTask(build, c);
            const rgba = run.vertices.map((l) => '0x' + l.split(' ')[6]);
            rows.push(`        {${build}, 0x${mode.toString(16)}, {${rgba.join(', ')}}},`);
        }
    }
    console.log(rows.join('\n'));
}

// The fixed draw of test_ucode_load.c: the draw of test_vertex_light.c with G_TEXTURE scale 0xFFFF in slots 0-7, then
// a G_LOAD_UCODE to the same build whose data holds the test's light-space scale, then the geometry mode, the light
// records and G_MW_NUMLIGHT again (not the normals, the G_TEXTURE scale or the light-space scale), and the same
// vertices in slots 16-23. Prints one row of its cases table per build: the shade, then s and t, of slots 16-23.
async function printUcodeLoad(): Promise<void> {
    const proj = [1,0,0,0, 0,1,0,0, 0,0,-1,-1, 0,0,-20,0];
    const model = [0.8,0,-0.6,0, 0,1,0,0, 0.6,0,0.8,0, 0,0,-500,1];
    const recs = [
        { c: [0,0,0], d: [127,0,0], r: 0, p: [0,0,0] },
        { c: [0,0,0], d: [0,127,0], r: 0, p: [0,0,0] },
        { c: [200,100,0], d: [0,0,127], r: 2, p: [150,-120,-380] },
        { c: [40,220,0], d: [90,0,90], r: 4, p: [-150,140,-620] },
        { c: [150,130,200], d: [60,60,-80], r: 0, p: [0,0,0] },
        { c: [96,120,0], d: [0,0,0], r: 0, p: [0,0,0] },
    ];
    const table = Buffer.alloc(recs.length * 48);
    recs.forEach((q, r) => {
        const rec = table.subarray(48 * r, 48 * r + 48);
        rec.set(q.c, 0); rec.set(q.c, 4); rec.set(q.d.map((v) => v & 255), 8); rec[12] = q.r;
        q.p.forEach((v, k) => { rec.writeInt16BE(v, 32 + 2 * k); rec.writeInt16BE(v, 40 + 2 * k); });
    });
    const verts = [
        { ob: [10,20,30], flag: 0x0040, n: [40,50], cn: [255,255,255,255] },
        { ob: [-40,0,10], flag: 0x00c0, n: [-70,20], cn: [200,40,120,128] },
        { ob: [5,5,5], flag: 0x8030, n: [10,10], cn: [12,34,56,78] },
        { ob: [15,-10,0], flag: 0x00dd, n: [120,75], cn: [175,159,147,238] },
        { ob: [0,0,0], flag: 0x0000, n: [0,0], cn: [128,128,128,255] },
        { ob: [25,-30,-15], flag: 0x0050, n: [-60,-60], cn: [90,180,30,200] },
        { ob: [30,10,-20], flag: 0x007f, n: [127,127], cn: [255,0,128,1] },
        { ob: [-20,-20,20], flag: 0x00ce, n: [30,-90], cn: [64,64,255,255] },
    ];
    // The normals of slots 0-7, and the same normals again for slots 16-23: the load must clear them.
    const normals = Buffer.alloc(64);
    verts.forEach((v, i) => {
        for (const slot of [i, 16 + i]) { normals.writeInt8(v.n[0], 2 * slot); normals.writeInt8(v.n[1], 2 * slot + 1); }
    });
    const vb = Buffer.alloc(16 * verts.length);
    verts.forEach((v, i) => {
        const b = vb.subarray(16 * i, 16 * i + 16);
        v.ob.forEach((o, k) => b.writeInt16BE(o, 2 * k)); b.writeUInt16BE(v.flag, 6); b.set(v.cn, 12);
        b.writeInt16BE(100 * i - 300, 8); b.writeInt16BE(-50 * i + 200, 10);
    });
    // The light-space scale in the data (DMEM 0x1D0): integer x, y, z 1, 1, -1, fraction 0x4000, z translation 30, in
    // both lane groups. The draw before the load sends 1, 1, -1, fraction 0 and translation 20 (test_vertex_light.c).
    const dataScale = Buffer.alloc(48);
    for (const lanes of [0, 8]) {
        [1, 1, 0xffff].forEach((v, k) => dataScale.writeUInt16BE(v, lanes + 2 * k));
        [0x4000, 0x4000, 0x4000].forEach((v, k) => dataScale.writeUInt16BE(v, 16 + lanes + 2 * k));
        dataScale.writeUInt16BE(30, 32 + lanes + 4);
    }
    const scale: [number, number][] = [[0, 0x00010001], [4, 0xffff0000], [0x10, 0], [0x14, 0], [0x20, 0], [0x24, 0x00140000]];
    const rows: string[] = [];
    for (const build of [0, 1, 4, 5]) {
        const mode: Command = { w0: 0xd9000000, w1: 0x00a00005 | 0x20000 };
        const lightRecords: Command[] = [{ w0: (0xdc000000 | ((96 / 8 - 1) << 19) | 10) >>> 0, w1: 0, payload: table.subarray(0, 96) },
            { w0: (0xdc000000 | ((192 / 8 - 1) << 19) | (12 << 8) | 10) >>> 0, w1: 0, payload: table.subarray(96) },
            { w0: 0xdb020000, w1: 3 * 48 }];
        const c: Command[] = [mode, { w0: 0xda380007, w1: 0, payload: fixedMtx(proj) }, { w0: 0xda380003, w1: 0, payload: fixedMtx(model) }];
        for (const lanes of [0, 8]) for (const [off, w1] of scale) c.push({ w0: 0xdb100000 | (off + lanes), w1: w1 >>> 0 });
        c.push(...lightRecords, { w0: 0xdc38000e, w1: 0, payload: normals }, { w0: 0xd7000002, w1: 0xffffffff });
        c.push({ w0: (0x01000000 | (verts.length << 12) | (verts.length << 1)) >>> 0, w1: 0, payload: vb });
        c.push(...loadUcode(build), mode, ...lightRecords);
        c.push({ w0: (0x01000000 | (verts.length << 12) | ((16 + verts.length) << 1)) >>> 0, w1: 0, payload: vb }, { w0: 0xdf000000, w1: 0 });
        const run = await runTask(build, c, (ram) => dataScale.copy(ram, dataAddress(build) + 0x1d0));
        const after = run.vertices.filter((l) => Number(l.split(' ')[1]) >= 16).map((l) => l.split(' '));
        assert.equal(after.length, verts.length);
        rows.push(`        {${build}, {${after.map((f) => '0x' + f[6]).join(', ')}},\n         {${after.map((f) => '0x' + f[7] + f[8]).join(', ')}}},`);
    }
    console.log(rows.join('\n'));
}

// Fields of a cache entry line: 2-5 clip, 6 shade, 7-8 s and t, 9-10 screen x and y, 11 z, 12 1/w.
const MODES: [string, number][] = [
    ['unlit', 0], ['lit', 0x20000], ['lit+pointNL', 0x420000],
    ['lit+texgen', 0x60000], ['lit+texgen+pointNL', 0x460000],
];
if (vertexLight) await printVertexLight();
else if (ucodeLoad) await printUcodeLoad();
else {
let differing = 0;
for (const build of [0, 1, 4, 5]) {
    for (const [name, mode] of MODES) {
        let slots = 0, all = 0, shade = 0, st = 0, position = 0;
        const firstDiff: string[] = [];
        for (let c = 0; c < casesPerForm; c++) {
            const { start, commands } = scene(build, mode);
            const run = await runTask(start, commands);
            const native = spawnSync(probe, [], { input: Buffer.concat(run.input), encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 });
            assert.equal(native.status, 0, String(native.error ?? native.stderr));
            const lines = native.stdout.trim().split('\n').filter((l) => l.startsWith('vertex '));
            assert.equal(lines.length, run.vertices.length);
            run.vertices.forEach((rsp, i) => {
                const a = rsp.split(' '), b = lines[i].split(' ');
                slots++;
                if (rsp === lines[i]) all++;
                else if (firstDiff.length < 3) firstDiff.push('rsp ' + rsp + '\n      port ' + lines[i]);
                if (a[6] === b[6]) shade++;
                if (a[7] === b[7] && a[8] === b[8]) st++;
                if ([2, 3, 4, 5, 9, 10, 11, 12].every((k) => a[k] === b[k])) position++;
            });
        }
        if (all !== slots) differing++;
        console.log(`build ${build} ${name}: ${slots} slots; equal ${all}, shade ${shade}, s and t ${st}, position ${position}` +
            (all === slots ? '' : '  DIFFER'));
        for (const d of firstDiff) console.log('    ' + d);
    }
}
console.log(differing ? differing + ' forms differ from the microcodes' : 'all forms match the microcodes');
process.exitCode = differing && !report ? 1 : 0;
}
