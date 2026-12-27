#!/usr/bin/env python3
"""Check a stock record.sh attract output and pack its repeated audio observations."""

import argparse
import json
from pathlib import Path
import struct
import sys
import zlib

import audiotiming
import oracle
import orc


STOCK_FRAMES = 2400
EXTENDED_FRAMES = 2404
RUNS = ('stock', 'disabled', 'observe-1', 'observe-2')
AI_LENGTH, AUDIO_CALL, AUDIO_RETURN = 0x100095D4, 0x100096B4, 0x100096BC
FIRST_SYNTH_CLIENT = 0x1001C700  # n_alSynAddSndPlayer
STARTUP = {0x100126D0: audiotiming.STARTUP_ENTRY, 0x151F2B50: audiotiming.STARTUP_TABLES,
           0x100126D8: audiotiming.STARTUP_RETURN}
# Check the instructions being observed and the load/call instructions that give them their meaning.
GUEST_WORDS = {
    FIRST_SYNTH_CLIENT: 0x27BDFFE0,
    0x100095D0: 0x8DC30004, AI_LENGTH: 0x8FA20044,
    AUDIO_CALL: 0x0C006526, 0x100096B8: 0x8C84E388, AUDIO_RETURN: 0x8FAA0034,
    0x100126D0: 0x0D47CA58, 0x100126D8: 0x8FBF0014,
    # Already-loaded tables branch to the same continuation as the return from mp3_initTables.
    0x151F299C: 0x1700006C, 0x151F2B48: 0x0D47CF78, 0x151F2B50: 0x8FA80018,
}


def check_guest(elf):
    image, sections, _ = oracle.elf_parts(elf)
    for pc, expected in GUEST_WORDS.items():
        for section in sections:
            offset = pc - section['addr']
            if section['flags'] & 4 and 0 <= offset <= section['size'] - 4:
                if struct.unpack_from('>I', image, section['offset'] + offset)[0] == expected:
                    break
        else:
            raise ValueError(f'{elf}: unexpected instruction at 0x{pc:08x}')


def read_run(directory, header, frames):
    raw = (directory / 'stream.bin').read_bytes()
    info = json.loads((directory / 'run.json').read_text())
    expected = dict(status=0, mode=0, drops=0, code_crc=header['code_crc'], bytes=len(raw), frames_run=frames,
                    heap_alloc_failures=0, sound_alloc_failures=0)
    for key, value in expected.items():
        if info.get(key) != value:
            raise ValueError(f'{directory}: {key}={info.get(key)!r}, expected {value!r}')
    audiotiming.check_core_settings(info, header)
    return raw, info


def stock_recording(directory):
    recording = directory / 'attract.orc'
    header, _, records = orc.read(recording)
    if (header['scenario'], header['game_version'], header['mode'], header['input_crc'], header['frames_requested'],
        header['frames_run'], header['emu_mode'], header['randomize_interrupt']) != (
            0, 0, 0, 0, STOCK_FRAMES, STOCK_FRAMES, 2, 0):
        raise ValueError('use an unmodified US attract recording from stock mode 2 at 2400 rendered frames')
    build = directory / 'build'
    for key, file in (('rom_crc', build / 'test.z64'), ('code_crc', build / 'load/trace.bin')):
        if zlib.crc32(file.read_bytes()) != header[key]:
            raise ValueError(f'{file}: CRC does not match {recording}')
    check_guest(build / 'tree/conker/build/conker.us.elf')
    raw, _ = read_run(directory / 'runs/attract', header, STOCK_FRAMES)

    sites = orc.sites(records)
    frames = 0
    expected = []
    for kind, thread, payload in records:
        if kind not in orc.HOST_KINDS:
            if kind in (orc.COUNT, orc.TIME):
                payload = [sites[payload[0]][3], *payload[1:]]
            expected.append((kind, thread, payload))
            frames += kind == orc.STATE
    actual = orc.split_stream([word for word, in struct.iter_unpack('<I', raw)], header['state_count'])
    if expected != actual:
        raise ValueError(f'{recording}: the complete stock stream differs from the packed records')
    return recording, header, raw, frames


def measurements(raw):
    lines = raw.decode('ascii').splitlines()
    if (len(lines) < 3 or lines[0] != '# pc frame stream_byte value ready' or
            lines[-1] != f'# end {len(lines) - 2} overflow 0'):
        raise ValueError('invalid or incomplete observer log')
    dispatch, startup = [], []
    ai = audio = None
    started = False
    first_client = None
    for line in lines[1:-1]:
        pc, frame, cursor, value, ready = line.split()
        pc = int(pc, 16)
        frame, cursor, value = (int(word) for word in (frame, cursor, value))
        if ready not in ('0', '1'):
            raise ValueError(f'invalid ready flag at byte {cursor}')
        if pc == AI_LENGTH:
            if ai is not None or audio is not None or value % 4:
                raise ValueError(f'invalid AI length sample at byte {cursor}')
            ai = value // 4
        elif pc == AUDIO_CALL:
            if ai is None or audio is not None:
                raise ValueError(f'audio dispatch has no paired AI length at byte {cursor}')
            audio, ai = (cursor, value, frame, ai, ready), None
        elif pc == AUDIO_RETURN:
            if audio is None:
                raise ValueError(f'audio return has no paired dispatch at byte {cursor}')
            begin, samples, begin_frame, input_left, tracked = audio
            if tracked == '1':
                if ready != '1' or begin > cursor:
                    raise ValueError(f'audio dispatch lost its stream cursor at byte {cursor}')
                dispatch.append([begin, cursor, samples, begin_frame, input_left])
            audio = None
        elif pc == FIRST_SYNTH_CLIENT:
            if first_client is None:
                if ready != '1' or audio is not None:
                    raise ValueError('first synth client is outside the observed boot')
                first_client = [cursor, len(dispatch), frame]
        elif pc in STARTUP:
            phase = STARTUP[pc]
            if started == (phase == audiotiming.STARTUP_ENTRY):
                raise ValueError(f'unpaired MP3 startup at byte {cursor}')
            started = phase != audiotiming.STARTUP_RETURN
            # The observer gives the running thread. An older observer gives 0, and then the
            # dispatch bracket alone tells the audio thread: only it calls n_alAudioFrame.
            thread = value or (audiotiming.AUDIO_THREAD if audio is not None else audiotiming.MAIN_THREAD)
            if thread not in (audiotiming.MAIN_THREAD, audiotiming.AUDIO_THREAD) or (
                    (thread == audiotiming.AUDIO_THREAD) != (audio is not None)):
                raise ValueError(f'MP3 startup on thread {thread} at byte {cursor} '
                                 f'{"inside" if audio is not None else "outside"} a synth dispatch')
            if ready == '1':
                startup.append([cursor, len(dispatch), frame, phase, thread])
        else:
            raise ValueError(f'unknown observer PC 0x{pc:08x}')
    return {'dispatch': dispatch, 'startup': startup, 'first_client': first_client}


def pack_captures(recording, header, original, frames, directory):
    paths = [directory / name for name in RUNS]
    if len({path.resolve() for path in paths}) != len(paths):
        raise ValueError('use four separate capture directories')
    if any((control / 'events.tsv').exists() for control in paths[:2]):
        raise ValueError('a control contains observer events')
    stock, _ = read_run(paths[0], header, EXTENDED_FRAMES)
    if not stock.startswith(original):
        raise ValueError('extended stock stream differs from the complete original prefix')
    for path in paths[1:]:
        raw, _ = read_run(path, header, EXTENDED_FRAMES)
        if raw != stock:
            raise ValueError(f'{path}: extended stream differs from stock')
    observer, repeat = paths[2:]
    event_log = (observer / 'events.tsv').read_bytes()
    if event_log != (repeat / 'events.tsv').read_bytes():
        raise ValueError('duplicate observer logs differ')
    measured = json.dumps(measurements(event_log), indent=1) + '\n'
    for path in (observer, repeat):
        (path / 'audio-capture.json').write_text(measured)
        metadata = path / 'run.json'
        info = json.loads(metadata.read_text())
        info['audio_dispatch_layout'] = 'frame-and-ai-length'
        metadata.write_text(json.dumps(info, indent=1) + '\n')
    data, boundaries, dispatches = audiotiming.pack(recording, observer, repeat, start_frame=0, frames=frames)
    output = directory / 'audio-timing.bin'
    output.write_bytes(data)
    print(f'{frames} STATE records checked, {boundaries} timing boundaries, {dispatches} measured dispatches')
    print(f'{output}: {len(data)} bytes from four identical extended streams and duplicate observer logs')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path, help='output directory of record.sh attract --frames 2400')
    parser.add_argument('--captures', type=Path, help='pack these four extended runs into audio-timing.bin')
    args = parser.parse_args()
    try:
        recording, header, original, frames = stock_recording(args.reference)
        print(f'{recording}: {frames} STATE records, {len(original)} original stream bytes')
        if args.captures is not None:
            pack_captures(recording, header, original, frames, args.captures)
    except (OSError, ValueError, orc.FormatError) as error:
        print(f'audio capture: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
