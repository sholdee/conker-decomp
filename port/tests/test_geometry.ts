/* Run the same list twice. The original program executes on the viewer's RSP
   test instrument. The native probe receives its decoded GBI commands and the
   associated input buffers. Compare all loaded vertices and emitted words.
   A capture name with the suffix -modifyN runs that capture with G_MODIFYVTX
   commands after its G_VTX number N: one for each attribute the GBI names. */
import assert from 'node:assert/strict';
import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { spawnSync } from 'node:child_process';
import { gunzipSync } from 'node:zlib';
import { parseRdp, rdpCommandWords } from '../../viewer/src/gfxrsp/rdp.ts';
import type { GfxExports } from '../../viewer/src/gfxrsp/machine.ts';

const [probe, romPath, fixtures, snapshots, ...cases] = process.argv.slice(2);
assert.ok(cases.length, 'expected probe, US ROM, fixture directory, snapshot directory and case names');
const rom = readFileSync(romPath);
const manifest = JSON.parse(readFileSync(join(fixtures, 'manifest.json'), 'utf8'));
const wasm = readFileSync(join(fixtures, 'conker_gfx.wasm'));

for (const name of cases) {
    const { instance } = await WebAssembly.instantiate(wasm, {});
    const x = instance.exports as unknown as GfxExports;
    const mem = Buffer.from(x.memory.buffer);
    const ram = mem.subarray(x.gx_rdram(), x.gx_rdram() + x.gx_rdramSize());
    const dm = mem.subarray(x.gx_spMem(), x.gx_spMem() + 4096);
    const regs = new Uint32Array(x.memory.buffer, x.gx_gpr(), 32);
    const modifyCase = /^(.*)-modify([0-9]+)$/.exec(name);
    const modify = modifyCase ? Number(modifyCase[2]) : 0;
    const snapshot = modifyCase ? modifyCase[1] : name;
    const level = snapshot === 'L6';
    const capture = level || /^g[0-9]+$/.test(snapshot);
    const edgeCase = ['actor-edge-cases', 'actor-horizontal', 'actor-gradients', 'actor-light-overflow'].includes(name);
    const task = 0x100, bootCopy = 0x200;
    let firstVariant: number;
    const variants = new Map<number, number>();
    if (capture) {
        const read = (ext: string) => gunzipSync(readFileSync(join(snapshots, snapshot + '-start.' + ext + '.gz')));
        if (level) {
            readFileSync(join(snapshots, 'pre-sp.ram.bin')).copy(ram);
            const desc = JSON.parse(readFileSync(join(snapshots, 'pre-sp.json'), 'utf8')).ostask;
            Object.values(desc).forEach((value, i) => ram.writeUInt32BE((value as number) >>> 0, task+4*i));
        } else {
            read('ram').copy(ram);
            read('ostask').copy(ram, task);
        }
        for (const u of manifest.ucodes) {
            const addr = ram.indexOf(rom.subarray(u.textRomOffset, u.textRomOffset + u.textSize));
            assert.ok(addr >= 0, 'expected loaded microcode ' + u.name);
            variants.set(addr, u.id);
        }
        firstVariant = variants.get(ram.readUInt32BE(task + 16) & 0x7fffff)!;
        assert.notEqual(firstVariant, undefined);
        if (modify) {
            // Follow the list to G_VTX number N. Call a list at 0x2e0 in its
            // place that loads the same vertices and then modifies five of them.
            // The first command is the one that stopped RT64 free play. After
            // its second G_VTX, g1069 draws vertices 12 to 15.
            const segment = new Uint32Array(16), stack: number[] = [];
            const physical = (a: number) => (a & 0x80000000 ? a : segment[(a >>> 24) & 15] + (a & 0xffffff)) & 0x7fffff;
            let at = ram.readUInt32BE(task + 48) & 0x7fffff;
            for (let n = 0, loads = 0; ram.readUInt32BE(at) >>> 24 !== 1 || ++loads < modify; n++) {
                assert.ok(n < 100000, 'expected G_VTX ' + modify);
                const w0 = ram.readUInt32BE(at), w1 = ram.readUInt32BE(at + 4), op = w0 >>> 24;
                at += 8;
                if (op === 0xdb && ((w0 >>> 16) & 255) === 6) segment[(w0 & 65535) >>> 2] = w1;
                else if (op === 0xde) { if (!((w0 >>> 16) & 255)) stack.push(at); at = physical(w1); }
                else if (op === 0xdf) at = stack.pop()!;
                else if (op === 0xe1 || op === 0xe4) at += 8;
            }
            const inserted = [[ram.readUInt32BE(at), ram.readUInt32BE(at + 4)],
                [0x02140000, 0x24001000], [0x02140018, 0xffff8000], [0x0210001a, 0x11223344],
                [0x0218001c, 0x01000080], [0x021c001e, 0x00123456], [0xdf000000, 0]];
            inserted.forEach(([w0, w1], i) => {
                ram.writeUInt32BE(w0, 0x2e0 + 8*i);
                ram.writeUInt32BE(w1, 0x2e4 + 8*i);
            });
            ram.writeUInt32BE(0xde000000, at);
            ram.writeUInt32BE(0x800002e0, at + 4);
        }
    } else {
        const backgroundTexgen = name === 'background-texgen';
        const fixtureName = backgroundTexgen ? 'background-entry' : edgeCase ? 'actor-entry' : name;
        const fixture = manifest.cases.find(({name: n}) => n === fixtureName);
        firstVariant = fixture.ids[0];
        for (const u of manifest.ucodes) {
            rom.copy(ram, u.textAddress, u.textRomOffset, u.textRomOffset + u.textSize);
            rom.copy(ram, u.dataAddress, u.dataRomOffset, u.dataRomOffset + u.dataSize);
            variants.set(u.textAddress, u.id);
        }
        readFileSync(join(fixtures, fixtureName + '.input.bin')).copy(ram, manifest.loadInputAt);
        const u = manifest.ucodes.find(({id}) => id === firstVariant);
        const words = [1, 4, bootCopy, 0xd0, u.textAddress, 0, u.dataAddress, 0x800,
            0x20000, 0x400, 0x30000, 0x70000, fixture.dlAddress, fixture.dlSize, 0x21000, 0xc00];
        if (backgroundTexgen) {
            const at = fixture.dlAddress;
            const image = Buffer.from(ram.subarray(at, at + fixture.dlSize));
            // Insert the two look-at loads and use signed RGB bytes as the BG normal.
            const lookAt = 0x90000;
            ram.set([100, 0, 80], lookAt + 8);
            ram.set([0, 127, 0], lookAt + 0x30 + 8);
            const mode = image.indexOf(Buffer.from('d900000000220004', 'hex'));
            const texture = image.indexOf(Buffer.from('d7000000ffffffff', 'hex'));
            assert.ok(mode >= 0 && texture >= 0);
            image.writeUInt32BE(0x260004, mode + 4);
            image.writeUInt32BE(0xd7000002, texture);
            for (let i = 0; i < 2; i++) {
                ram.writeUInt32BE(0xdc08000a + 0x600*i, at + 8*i);
                ram.writeUInt32BE(lookAt + 0x30*i, at + 8*i + 4);
            }
            image.copy(ram, at + 16);
            words[13] += 16;
        }
        if (edgeCase) {
            // Replace the controlled draw with single/pair/quad commands in
            // both windings, a repeated index, flat shading and a horizontal edge.
            const at = ram.indexOf(Buffer.from('10040443c0110043', 'hex'), fixture.dlAddress);
            assert.ok(at > fixture.dlAddress && at < fixture.dlAddress + fixture.dlSize);
            if (name === 'actor-horizontal') {
                // Vertices 0 and 1 share a Y value, so permutations exercise
                // the microcode's tie break on both a flat top and a flat bottom.
                const vertices = ram.readUInt32BE(at-4);
                ram.writeInt16BE(ram.readInt16BE(vertices+2), vertices+16+2);
                // Keep the horizontal edge in the interval where the isolated
                // probe and live RSP agree. Wider edges are checked against the
                // original FIFO (g1009 and g1176).
                const x = ram.readInt16BE(vertices);
                ram.writeInt16BE(x + ((ram.readInt16BE(vertices+16)-x) >> 2), vertices+16);
            }
            if (name === 'actor-gradients') {
                // Narrow triangles with large texture-coordinate changes make
                // the edge gradient depend on the full multiply accumulator.
                const vertices = ram.readUInt32BE(at-4);
                const points = [[60, 10, -40, -16000, 0], [45, 10, 15, 0, 24000],
                    [-30, 12, -55, 16000, 24000], [-40, 11, 35, 16000, 24000]];
                const offsets = [0, 2, 4, 8, 10];
                points.forEach((point, i) => point.forEach((value, j) =>
                    ram.writeInt16BE(value, vertices + 16*i + offsets[j])));
                const texture = ram.indexOf(Buffer.from('d7000000ffffffff', 'hex'), fixture.dlAddress);
                assert.ok(texture >= fixture.dlAddress && texture < at);
                ram.writeUInt32BE(0xd7000002, texture);
            }
            if (name === 'actor-light-overflow') {
                // A diagonal normal saturates the unsigned dot-product lane.
                // Low ambient intensity makes its signed use visible in RGB.
                const directional = ram.readUInt32BE(at-28), ambient = ram.readUInt32BE(at-20);
                const normals = ram.readUInt32BE(at-12), vertices = ram.readUInt32BE(at-4);
                for (const off of [0, 4]) {
                    ram.fill(255, directional+off, directional+off+3);
                    ram.fill(1, ambient+off, ambient+off+3);
                }
                ram.set([90, 90, 0], directional+8);
                ram.set([127, 127], normals);
                ram.writeUInt16BE(0, vertices+6);
                ram.fill(255, vertices+12, vertices+15);
            }
            const commands = [[0x05000204, 0], [0x06000204, 0x000406], [0x07000204, 0x000406],
                [0x05000002, 0], [0xd9ffffff, 0x400], [0x06000204, 0x040200],
                [0xd9fffbff, 0x200], [0x06000204, 0x040200], [0xd9dff9ff, 0],
                [0x05000204, 0], [0x05060002, 0], [0x05020600, 0], [0xe9000000, 0], [0xdf000000, 0]];
            commands.forEach(([w0, w1], i) => {
                ram.writeUInt32BE(w0, at + 8*i);
                ram.writeUInt32BE(w1, at + 8*i + 4);
            });
            words[13] = at - fixture.dlAddress + commands.length * 8;
        }
        words.forEach((v, i) => ram.writeUInt32BE(v, task + 4*i));
    }
    rom.copy(ram, bootCopy, 0x290d0, 0x291a0);
    ram.writeUInt32BE(bootCopy, task + 8);
    x.gx_startTask(task);

    const input = [Buffer.from(firstVariant + '\n')];
    const segments = new Uint32Array(16), expectedVertices: string[] = [];
    let lastLoad = 0, lastModify = -1, half1 = 0;
    for (let steps = 0; steps < 2000000; steps++) {
        x.gx_runUntil(0x1198, 1000000);
        if (x.gx_status() & 1) break;
        assert.equal(x.gx_pc() & 4095, 0x198);
        if (lastLoad || lastModify >= 0) {
            const end = lastLoad ? (lastLoad >>> 1) & 127 : lastModify + 1;
            const count = lastLoad ? (lastLoad >>> 12) & 255 : 1;
            for (let i = end-count; i < end; i++) {
                const base = 0x6b8 + i*40;
                const field = (off: number, size: number) => dm.subarray(base+off, base+off+size).toString('hex');
                const clip = [0,2,4,6].map(o => field(o,2) + field(o+8,2));
                expectedVertices.push(['vertex', i, ...clip, field(16,4), field(20,2), field(22,2),
                    field(24,2), field(26,2), field(28,4), field(32,4)].join(' '));
            }
            lastLoad = 0;
            lastModify = -1;
        }
        if (regs[27]) {
            const at = (regs[27] + 0xc60) & 4095;
            const w0 = dm.readUInt32BE(at), w1 = dm.readUInt32BE(at+4), op = w0 >>> 24;
            const addr = (segments[(w1 >>> 24) & 15] + (w1 & 0xffffff)) & 0x7fffff;
            if (op === 0xdb && ((w0 >>> 16) & 255) === 6) segments[(w0 & 65535) >>> 2] = w1;
            if (op === 1) lastLoad = w0;
            if (op === 2) lastModify = (w0 & 65535) >>> 1;
            if (op === 0xe1) half1 = w1;
            if ([1,2,5,6,7,0xd7,0xd8,0xd9,0xda,0xdb,0xdc,0xdd].includes(op) || (op >= 16 && op < 32)) {
                // G_LOAD_UCODE: the payload is the data that it copies, (w0 & 0xFFF) + 1 bytes from the G_RDPHALF_1 address.
                const size = op === 1 ? ((w0 >>> 12) & 255)*16 : op === 0xda ? 64 :
                    op === 0xdc ? (((w0 >>> 19) & 31)+1)*8 : op === 0xdd ? (w0 & 0xfff)+1 : 0;
                const arg = op === 0xdd ? variants.get(addr)! : w1;
                assert.notEqual(arg, undefined, 'unidentified microcode load');
                const from = op === 0xdd ? half1 & 0x7fffff : addr;
                input.push(Buffer.from(w0.toString(16) + ' ' + arg.toString(16) + ' ' + size + '\n'),
                    Buffer.from(ram.subarray(from, from+size)));
            }
        }
        x.gx_run(1);
    }
    assert.equal(x.gx_status() & 0x203, 0x203, 'original task did not finish');
    assert.equal(x.gx_rdpDropped(), 0);
    const rdp = mem.subarray(x.gx_rdpOut(), x.gx_rdpOut() + x.gx_rdpLen());
    if (process.env.CONKER_GEOMETRY_RDP) writeFileSync(join(process.env.CONKER_GEOMETRY_RDP, name + '.rdp'), rdp);
    if (!capture && !edgeCase && name !== 'background-texgen') assert.deepEqual(rdp, readFileSync(join(fixtures, name + '.rdp.bin')));
    const original = process.env.CONKER_LIVE_RDP ?
        readFileSync(join(process.env.CONKER_LIVE_RDP, name + '.rdp')) : rdp;
    const expectedTriangles = parseRdp(original).filter(c => c.tri).map(c => {
        const words = original.subarray(c.at, c.at+8*rdpCommandWords(c.op)).toString('hex').match(/.{8}/g)!;
        return 'triangle ' + words.join(' ');
    });
    const run = spawnSync(probe, [], { input: Buffer.concat(input), encoding: 'utf8', maxBuffer: 64*1024*1024 });
    assert.equal(run.status, 0, String(run.error ?? run.stderr));
    const lines = run.stdout.trim().split('\n');
    assert.deepEqual(lines.filter(l => l.startsWith('vertex ')), expectedVertices);
    assert.deepEqual(lines.filter(l => l.startsWith('triangle ')), expectedTriangles);
    console.log(name + ' matched ' + expectedVertices.length + ' vertices and ' + expectedTriangles.length + ' RDP triangles');
}
