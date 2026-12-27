/* The Conker GBI's vertex rules against the game's own microcodes.

   Each case is one graphics task with a random scene: a viewport, a projection, a model matrix (sometimes
   a pushed product and a pop), the light-space scale, look-at vectors, lights, the normals block, a
   G_TEXTURE scale and two G_VTX loads. In some tasks a G_LOAD_UCODE comes between the two loads, and only
   a random part of the state is sent again after it, so the second load also tests what the load resets.
   The task runs on the viewer's RSP machine with microcode 0, 1, 4 or 5 from the ROM
   (docs/formats/gfx-ucode.md). After each G_VTX the test reads the shade colour and s and t of each
   loaded slot from the microcode's vertex buffer (DMEM 0x6B8, 0x28 bytes a slot). After each G_MOVEMEM
   index 8 it reads the viewport (DMEM 0x0E0).

   The native probe (ucode_probe.cpp) receives the same commands and payloads and prints the same values:
   - unit, console: the GBI's rules reading the console's big-endian bytes;
   - unit, port: the same rules reading the payloads in the port's layout (port/src/picture/geometry.h);
   - core, port: the port's software core (port/src/picture/geometry.c), for comparison only.
   The two unit runs must equal the microcode in every slot. The core run is reported, not required.

   With RT64_PROBE (conker-gbi-probe, built by port/rt64/build.sh), the tasks also run through RT64's own
   interpreter with the Conker GBI, from RDRAM in an emulator's layout. Its column (rt64) is what reached
   RT64's vertex streams, and it must equal the microcode too. Each task also checks that RT64 recognised
   the build that the task starts on. RT64's copy of the list ends with a tri4 and a G_TRI1 that use some
   slots with no loaded vertex: at the task start, or slots 0 to 8 after a G_LOAD_UCODE of 0x800 bytes
   (measured with the game's microcode on the viewer's RSP machine). RT64 must draw exactly the triangles whose three
   slots hold loaded vertices, and drop the tri4 triangles with two equal indices (docs/formats/displaylist.md).

   Usage: node test_ucode.ts WASM ROM PROBE [CASES_PER_FORM] [SEED] [RT64_PROBE] */
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { spawnSync } from 'node:child_process';

const [wasmPath, romPath, probe, casesArg, seedArg, rt64Probe] = process.argv.slice(2);
assert.ok(wasmPath && romPath && probe, 'expected the RSP wasm, the US ROM and the probe');
const casesPerForm = Number(casesArg ?? 40);
let seed = Number(seedArg ?? 1) >>> 0 || 1;
const rom = readFileSync(romPath);
const module = await WebAssembly.compile(readFileSync(wasmPath));

// gUcodeRomTable entries (docs/formats/gfx-ucode.md, "The eight microcodes"), from ucode_ROM_START.
const UCODE_ROM = 0x2d4b0;
const UCODES: Record<number, { text: number; textSize: number; data: number; name: string }> = {
    0: { text: 0x4560, textSize: 0x1510, data: 0x10460, name: 'F3DEX.NoN' },
    1: { text: 0x6f80, textSize: 0x1530, data: 0x111e0, name: 'F3DEXBS.NoN' },
    4: { text: 0x99e0, textSize: 0x14a0, data: 0x11f60, name: 'F3DEXBG.NoN' },
    5: { text: 0xc320, textSize: 0x14a0, data: 0x12ce0, name: 'F3DEXBGBS.No' },
};
const DATA_SIZE = 0x6c0;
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

function perspective(): Matrix {
    const fovy = (int(30, 80) * Math.PI) / 180, aspect = 4 / 3, near = int(5, 40), far = int(2000, 12000);
    const f = 1 / Math.tan(fovy / 2);
    return [f / aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, (near + far) / (near - far), -1, 0, 0, (2 * near * far) / (near - far), 0];
}

function multiply(a: Matrix, b: Matrix): Matrix {
    const out = new Array(16).fill(0);
    for (let r = 0; r < 4; r++) for (let c = 0; c < 4; c++) for (let k = 0; k < 4; k++) out[r * 4 + c] += a[r * 4 + k] * b[k * 4 + c];
    return out;
}

function modelMatrix(distance: number): Matrix {
    const axis = [random() - 0.5, random() - 0.5, random() - 0.5];
    const len = Math.hypot(...axis) || 1;
    const [x, y, z] = axis.map((v) => v / len);
    const a = random() * 2 * Math.PI, c = Math.cos(a), s = Math.sin(a), t = 1 - c;
    const scale = 0.25 + random() * 2;
    const r = [t * x * x + c, t * x * y + s * z, t * x * z - s * y, t * x * y - s * z, t * y * y + c, t * y * z + s * x,
        t * x * z + s * y, t * y * z - s * x, t * z * z + c].map((v) => v * scale);
    return [r[0], r[1], r[2], 0, r[3], r[4], r[5], 0, r[6], r[7], r[8], 0, int(-150, 150), int(-150, 150), -distance, 1];
}

function direction(): number[] {
    const v = [random() - 0.5, random() - 0.5, random() - 0.5];
    const len = Math.hypot(...v) || 1;
    return v.map((c) => Math.trunc((c / len) * 127));
}

// One task: the commands (w0, w1, payload) and the build it starts with.
interface Command { w0: number; w1: number; payload?: Buffer }

// G_RDPHALF_1 and G_LOAD_UCODE. The game sends 0x800 bytes of data.
const loadUcode = (b: number, size = 0x800): Command[] =>
    [{ w0: 0xe1000000, w1: dataAddress(b) }, { w0: 0xdd000000 + size - 1, w1: textAddress(b) }];

function scene(build: number, mode: number): { start: number; commands: Command[] } {
    const commands: Command[] = [];
    const start = random() < 0.3 ? build ^ 4 : build;
    if (start !== build) commands.push(...loadUcode(build));
    const geometryMode = (): Command => ({ w0: 0xd9000000, w1: 0x00a00005 | mode });
    commands.push(geometryMode());
    const vp = Buffer.alloc(16);
    for (let k = 0; k < 8; k++) vp.writeInt16BE(int(-32768, 32767), 2 * k);
    commands.push({ w0: 0xdc080008, w1: 0, payload: vp });
    const proj = perspective();
    commands.push({ w0: 0xda380007, w1: 0, payload: fixedMtx(proj) });
    const distance = int(150, 1500);
    const model = modelMatrix(distance);
    commands.push({ w0: 0xda380003, w1: 0, payload: fixedMtx(model) });
    // light_beginView: one over the projection's diagonal, and minus its [3][2] (rule 5).
    const inv = (v: number) => Math.round(65536 / v) | 0;
    const sx = inv(proj[0]), sy = inv(proj[5]), sz = inv(proj[10]), tz = -Math.round(proj[14]);
    const hi = (v: number) => (v >> 16) & 0xffff, lo = (v: number) => v & 0xffff;
    // The game writes each value twice, for the two lights of a pair (lanes 0-3 and 4-7).
    const lightScale = (): Command[] => [0, 8].flatMap((lanes) => [
        { w0: 0xdb100000 | lanes, w1: ((hi(sx) << 16) | hi(sy)) >>> 0 }, { w0: 0xdb100004 | lanes, w1: (hi(sz) << 16) >>> 0 },
        { w0: 0xdb100010 | lanes, w1: ((lo(sx) << 16) | lo(sy)) >>> 0 }, { w0: 0xdb100014 | lanes, w1: (lo(sz) << 16) >>> 0 },
        { w0: 0xdb100020 | lanes, w1: 0 }, { w0: 0xdb100024 | lanes, w1: ((tz & 0xffff) << 16) >>> 0 }]);
    commands.push(...lightScale());

    // The light table from DMEM 0x260: look-at x, look-at y, points, directional, ambient (rule 5).
    // At most 11: the table ends before the normals at DMEM 0x510 (light_pickLights, gViewGfxLightMax 11).
    const lights = [1, 3, 5, 7, 9, 11][int(0, 5)];
    const table = Buffer.alloc((lights + 3) * 48);
    for (let r = 0; r < lights + 3; r++) {
        const rec = table.subarray(48 * r, 48 * r + 48);
        const colour = [int(0, 255), int(0, 255), int(0, 255)];
        rec.set(colour, 0);
        rec.set(colour, 4);
        rec.set(direction().map((v) => v & 255), 8);
        rec[12] = int(1, 255);
        // light_fillGfxLight: the view-space position at 0x20 and again at 0x28.
        const pos = [int(-400, 400), int(-400, 400), -distance + int(-400, 400)];
        pos.forEach((v, k) => { rec.writeInt16BE(v, 32 + 2 * k); rec.writeInt16BE(v, 40 + 2 * k); });
    }
    // Look-at vectors in one command, the lights in chunks of up to 256 bytes that cross records.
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
            // The load resets what the unit keeps, but the matrices (measured with the game's microcode on the viewer's RSP
            // machine). Send a random part again. A lit mode needs G_MW_NUMLIGHT, or its light count is outside the game's forms.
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

// The payloads as the port stores them (port/src/picture/geometry.h): halfwords and words in host order.
function portPayload(w0: number, payload: Buffer): Buffer {
    const out = Buffer.from(payload);
    const op = w0 >>> 24;
    const swapHalf = (at: number) => out.writeUInt16LE(payload.readUInt16BE(at), at);
    if (op === 0x01) {
        for (let v = 0; v < out.length; v += 16) for (let at = 0; at < 12; at += 2) swapHalf(v + at);
    } else if (op === 0xda) {
        for (let at = 0; at < 64; at += 4) out.writeUInt32LE(payload.readUInt32BE(at), at);
    } else if (op === 0xdc && (w0 & 255) === 8) {
        for (let at = 0; at < 16; at += 2) swapHalf(at);
    } else if (op === 0xdc && (w0 & 255) === 10) {
        const offset = ((w0 >>> 8) & 255) * 8;
        for (let at = 0; at < out.length; at += 2) if ((offset + at) % 48 >= 32) swapHalf(at);
    }
    return out;
}

interface Run { input: Buffer[]; lines: string[]; rt64: Buffer[]; triangles: number }

// The RDRAM that a task reads: the four microcodes, then the display list and the payloads.
const UCODE_AREA = [0x10000, dataAddress(5) + 0x800];

function rt64Task(start: number, list: Buffer, payloads: Buffer): Buffer[] {
    const chunk = (at: number, bytes: Buffer) => [Buffer.from(`ram ${at.toString(16)} ${bytes.length}\n`), bytes];
    return [...chunk(DL, list), ...chunk(HEAP, payloads),
        Buffer.from(`task ${textAddress(start).toString(16)} ${dataAddress(start).toString(16)} ${DL.toString(16)} ${list.length / 8}\n`)];
}

async function runTask(start: number, commands: Command[]): Promise<Run> {
    const instance = await WebAssembly.instantiate(module, {});
    const x = instance.exports as Record<string, any>;
    const mem = () => Buffer.from(x.memory.buffer);
    const ram = mem().subarray(x.gx_rdram(), x.gx_rdram() + x.gx_rdramSize());
    for (const [b, u] of Object.entries(UCODES)) {
        rom.copy(ram, textAddress(Number(b)), UCODE_ROM + u.text, UCODE_ROM + u.text + u.textSize);
        rom.copy(ram, dataAddress(Number(b)), UCODE_ROM + u.data, UCODE_ROM + u.data + DATA_SIZE);
    }
    rom.copy(ram, BOOT, 0x290d0, 0x291a0);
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
    // Only with RT64_PROBE, so that the random cases of the other columns stay as before.
    const rt64: Buffer[] = [];
    let triangles = 0;
    if (rt64Probe) {
        const copy = rt64Triangles(commands, Buffer.from(ram.subarray(DL, DL + 8 * commands.length)));
        triangles = copy.triangles;
        rt64.push(...rt64Task(start, copy.list, Buffer.from(ram.subarray(HEAP, heap))));
    }
    const words = [1, 4, BOOT, 0xd0, textAddress(start), 0, dataAddress(start), 0x800,
        0x20000, 0x400, 0x30000, 0x70000, DL, commands.length * 8, 0x21000, 0xc00];
    words.forEach((v, i) => ram.writeUInt32BE(v >>> 0, TASK + 4 * i));
    x.gx_startTask(TASK);

    const image = (b: number, size: number) => Buffer.from(ram.subarray(dataAddress(b), dataAddress(b) + size));
    const input = [Buffer.from(start + ' ' + 0x800 + '\n'), image(start, 0x800)];
    const lines: string[] = [];
    let lastLoad = 0, viewport = false, half1 = 0;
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
                const hex = (off: number, size: number) => dm.subarray(base + off, base + off + size).toString('hex');
                lines.push(['vertex', i, hex(16, 4), hex(20, 2), hex(22, 2)].join(' '));
            }
            lastLoad = 0;
        }
        if (viewport) {
            lines.push('viewport ' + dm.subarray(0xe0, 0xf0).toString('hex'));
            viewport = false;
        }
        if (regs[27]) {
            const at = (regs[27] + 0xc60) & 4095;
            const w0 = dm.readUInt32BE(at), w1 = dm.readUInt32BE(at + 4), op = w0 >>> 24;
            if (op === 1) lastLoad = w0;
            if (op === 0xdc && (w0 & 255) === 8) viewport = true;
            if (op === 0xe1) half1 = w1;
            if (op === 0xdd) {
                const b = Number(Object.keys(UCODES).find((k) => textAddress(Number(k)) === (w1 & 0x7fffff)));
                assert.ok(!Number.isNaN(b) && (half1 & 0x7fffff) === dataAddress(b), 'unidentified microcode load');
                const size = (w0 & 0xffff) + 1;
                input.push(Buffer.from((w0 >>> 0).toString(16) + ' ' + b.toString(16) + ' ' + size + '\n'), image(b, size));
            } else if ([1, 0xd7, 0xd8, 0xd9, 0xda, 0xdb, 0xdc].includes(op)) {
                const size = op === 1 ? ((w0 >>> 12) & 255) * 16 : op === 0xda ? 64 : op === 0xdc ? (((w0 >>> 19) & 31) + 1) * 8 : 0;
                input.push(Buffer.from((w0 >>> 0).toString(16) + ' ' + (w1 >>> 0).toString(16) + ' ' + size + '\n'),
                    Buffer.from(ram.subarray(w1 & 0x7fffff, (w1 & 0x7fffff) + size)));
            }
        }
        x.gx_run(1);
    }
    assert.equal(x.gx_status() & 0x203, 0x203, 'the task did not finish');
    return { input, lines, rt64, triangles };
}

// RT64's copy of the list: the final G_ENDDL becomes a tri4, a G_TRI1 and a G_ENDDL. Half of the indices
// come from slots that hold a loaded vertex at that point. Returns the list and the triangles to draw.
function rt64Triangles(commands: Command[], list: Buffer): { list: Buffer; triangles: number } {
    let loaded = 0;
    for (const c of commands) {
        const op = c.w0 >>> 24;
        if (op === 0xdd) for (let s = 0; s < 32 && 0x6b8 + s * 0x28 < (c.w0 & 0xffff) + 1; s++) loaded &= ~(1 << s);
        if (op === 1) {
            const count = (c.w0 >>> 12) & 255, end = (c.w0 >>> 1) & 127;
            for (let s = end - count; s < end; s++) loaded |= 1 << s;
        }
    }
    const slots = [...Array(32).keys()].filter((s) => (loaded >>> s) & 1);
    const pick = () => (slots.length && random() < 0.5 ? slots[int(0, slots.length - 1)] : int(0, 31));
    const live = (t: number[]) => t.every((s) => (loaded >>> s) & 1);
    const quad = [0, 1, 2, 3].map(() => {
        const t = [pick(), pick(), pick()];
        if (random() < 0.2) t[2] = t[0];
        return t;
    });
    const [t1, t2, t3, t4] = quad;
    const w0 = (0x10000000 | (t4[0] << 23) | (t4[1] << 18) | ((t4[2] >> 2) << 15) | (t3[0] << 10) | (t3[1] << 5) | t3[2]) >>> 0;
    const w1 = (((t4[2] & 3) << 30) | (t1[0] << 25) | (t1[1] << 20) | (t1[2] << 15) | (t2[0] << 10) | (t2[1] << 5) | t2[2]) >>> 0;
    let one = [pick(), pick(), pick()];
    while (new Set(one).size < 3) one = [pick(), pick(), int(0, 31)];
    const triangles = quad.filter((t) => new Set(t).size === 3 && live(t)).length + (live(one) ? 1 : 0);
    const tail = Buffer.alloc(24);
    tail.writeUInt32BE(w0, 0);
    tail.writeUInt32BE(w1, 4);
    tail.writeUInt32BE((0x05000000 | (one[0] << 17) | (one[1] << 9) | (one[2] << 1)) >>> 0, 8);
    tail.writeUInt32BE(0xdf000000, 16);
    assert.equal(list.readUInt32BE(list.length - 8) >>> 24, 0xdf, 'the list ends with G_ENDDL');
    return { list: Buffer.concat([list.subarray(0, list.length - 8), tail]), triangles };
}

// One conker-gbi-probe run for the tasks of a form. Returns each task's "build" and "vertex" lines.
function rt64Run(tasks: { start: number; run: Run }[]): string[][] {
    const ram = Buffer.alloc(UCODE_AREA[1] - UCODE_AREA[0]);
    for (const [b, u] of Object.entries(UCODES)) {
        rom.copy(ram, textAddress(Number(b)) - UCODE_AREA[0], UCODE_ROM + u.text, UCODE_ROM + u.text + u.textSize);
        rom.copy(ram, dataAddress(Number(b)) - UCODE_AREA[0], UCODE_ROM + u.data, UCODE_ROM + u.data + DATA_SIZE);
    }
    // Select tile 3, level 2, then draw with or without a switch to build 4. No G_TEXTURE follows
    // the switch. The data image clears the selection at 0x24e. RT64 counts levels from one.
    const textureTask = (size: number) => {
        const commands = [{ w0: 0xd7001302, w1: 0xffffffff }, ...(size ? loadUcode(4, size) : []),
            { w0: 0x01003006, w1: HEAP }, { w0: 0x05000204, w1: 0 }, { w0: 0xdf000000, w1: 0 }];
        const list = Buffer.alloc(8 * commands.length);
        commands.forEach(({ w0, w1 }, i) => {
            list.writeUInt32BE(w0, 8 * i);
            list.writeUInt32BE(w1, 8 * i + 4);
        });
        return rt64Task(0, list, Buffer.alloc(3 * 16));
    };
    // Then two tasks that start at one address, first with build 4 there and then with build 5: the game reads
    // both into gAltUcodeText, and they have the same length. RT64 must recognise each.
    const shared = Buffer.alloc(UCODES[4].textSize + DATA_SIZE);
    const sharedAt = UCODE_AREA[1], sharedData = sharedAt + UCODES[4].textSize;
    const sharedTask = (b: number) => {
        rom.copy(shared, 0, UCODE_ROM + UCODES[b].text, UCODE_ROM + UCODES[b].text + UCODES[b].textSize);
        rom.copy(shared, UCODES[b].textSize, UCODE_ROM + UCODES[b].data, UCODE_ROM + UCODES[b].data + DATA_SIZE);
        return [Buffer.from(`ram ${sharedAt.toString(16)} ${shared.length}\n`), Buffer.from(shared),
            Buffer.from(`ram ${DL.toString(16)} 8\n`), Buffer.from('df00000000000000', 'hex'),
            Buffer.from(`task ${sharedAt.toString(16)} ${sharedData.toString(16)} ${DL.toString(16)} 1\n`)];
    };
    const input = [Buffer.from(`ram ${UCODE_AREA[0].toString(16)} ${ram.length}\n`), ram, ...tasks.flatMap((t) => t.run.rt64),
        ...textureTask(0), ...textureTask(0x800), ...textureTask(0x24f), ...sharedTask(4), ...sharedTask(5)];
    const run = spawnSync(rt64Probe, [], { input: Buffer.concat(input), encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 });
    assert.equal(run.status, 0, 'conker-gbi-probe: ' + run.stderr.trim());
    const out: string[][] = [[]];
    for (const line of run.stdout.split('\n')) {
        if (line === 'end') out.push([]);
        else if (line.startsWith('texture ') && out.length > tasks.length) out[out.length - 1].push(line);
        else if (line.startsWith('build ') || line.startsWith('vertex ') || line.startsWith('triangles ')) out[out.length - 1].push(line);
    }
    out.pop();
    assert.equal(out.length, tasks.length + 5, 'conker-gbi-probe task count');
    assert.deepEqual(out[tasks.length].slice(-2), ['texture 3 3 1', 'triangles 1'], 'G_TEXTURE before G_TRI1');
    assert.deepEqual(out[tasks.length + 1].slice(-2), ['texture 0 1 0', 'triangles 1'], 'G_LOAD_UCODE before G_TRI1');
    assert.deepEqual(out[tasks.length + 2].slice(-2), ['texture 0 1 1', 'triangles 1'], 'a short load preserves the enable bit');
    assert.deepEqual(out.slice(-2), [['build 4', 'triangles 0'], ['build 5', 'triangles 0']],
        'builds 4 and 5 at one address');
    return out.slice(0, tasks.length);
}

function probeRun(mode: string, layout: string, input: Buffer[]): { lines: string[]; error: string } {
    const run = spawnSync(probe, [mode, layout], { input: Buffer.concat(input), encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 });
    return { lines: run.stdout.split('\n').filter((l) => l.startsWith('vertex ') || l.startsWith('viewport ')), error: run.status ? run.stderr.trim() : '' };
}

// Port layout input: rewrite each payload after its command line. The data images stay in the ROM's order.
function toPort(input: Buffer[]): Buffer[] {
    const out = [input[0], input[1]];
    for (let i = 2; i < input.length; i += 2) {
        const [w0hex] = input[i].toString().split(' ');
        out.push(input[i], portPayload(parseInt(w0hex, 16), input[i + 1]));
    }
    return out;
}

const MODES: [string, number][] = [
    ['unlit', 0], ['lit', 0x20000], ['lit+pointNL', 0x420000],
    ['lit+texgen', 0x60000], ['lit+texgen+pointNL', 0x460000],
];
let failures = 0;
const summary: string[] = [];
for (const build of [0, 1, 4, 5]) {
    for (const [name, mode] of MODES) {
        let slots = 0, viewports = 0, reloads = 0, unitConsole = 0, unitPort = 0, core = 0, rt64 = 0, triangles = 0;
        const firstDiff: string[] = [];
        const tasks: { start: number; run: Run }[] = [];
        for (let c = 0; c < casesPerForm; c++) {
            const { start, commands } = scene(build, mode);
            const run = await runTask(start, commands);
            tasks.push({ start, run });
            const a = probeRun('unit', 'console', run.input);
            const p = probeRun('unit', 'port', toPort(run.input));
            const r = probeRun('core', 'port', toPort(run.input));
            assert.equal(a.error, '', 'unit console: ' + a.error);
            assert.equal(p.error, '', 'unit port: ' + p.error);
            assert.equal(r.error, '', 'core port: ' + r.error);
            // Each probe must print one line for each line of the microcode, in the same order.
            assert.equal(a.lines.length, run.lines.length, 'unit console line count');
            assert.equal(p.lines.length, run.lines.length, 'unit port line count');
            assert.equal(r.lines.length, run.lines.length, 'core port line count');
            slots += run.lines.length;
            viewports += run.lines.filter((l) => l.startsWith('viewport ')).length;
            if (commands.some((c) => c.w0 >>> 24 === 0xdd && commands.indexOf(c) > commands.findIndex((d) => d.w0 >>> 24 === 1))) reloads++;
            run.lines.forEach((v, i) => {
                if (a.lines[i] === v) unitConsole++;
                else if (firstDiff.length < 3) firstDiff.push('rsp ' + v + ' | unit ' + a.lines[i]);
                if (p.lines[i] === v) unitPort++;
                if (r.lines[i] === v) core++;
            });
        }
        assert.ok(slots - viewports > 0, 'no vertex slots');
        if (rt64Probe) {
            rt64Run(tasks).forEach((lines, t) => {
                assert.equal(lines[0], 'build ' + tasks[t].start, 'RT64 recognised the wrong build');
                assert.equal(lines[lines.length - 1], 'triangles ' + tasks[t].run.triangles, 'RT64 triangles');
                triangles += tasks[t].run.triangles;
                const expected = tasks[t].run.lines.filter((l) => l.startsWith('vertex '));
                assert.equal(lines.length - 2, expected.length, 'rt64 line count');
                expected.forEach((v, i) => {
                    if (lines[i + 1] === v) rt64++;
                    else if (firstDiff.length < 3) firstDiff.push('rsp ' + v + ' | rt64 ' + lines[i + 1]);
                });
            });
        }
        const ok = unitConsole === slots && unitPort === slots && (!rt64Probe || rt64 === slots - viewports);
        if (!ok) failures++;
        const line = `build ${build} ${name}: ${slots - viewports} slots, ${viewports} viewports, ${reloads} tasks with a load between the G_VTX; ` +
            `unit console ${unitConsole}, unit port ${unitPort}, core ${core}` + (rt64Probe ? `, rt64 ${rt64} (${triangles} triangles)` : '') + (ok ? '' : '  FAIL');
        summary.push(line);
        console.log(line);
        for (const d of firstDiff) console.log('    ' + d);
    }
}
console.log(failures ? failures + ' forms differ' : 'all forms match the microcodes');
process.exitCode = failures ? 1 : 0;
