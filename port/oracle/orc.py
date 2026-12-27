"""orc.py: read and write oracle recordings (README.md, "The recording file").

A recording is a sequence of little-endian 32-bit words: a header, one type code per state entry, then the
records. It holds numbers only. This module has no dependencies outside the Python standard library.
"""
import struct
import zlib

MAGIC = 0x3143524F  # the bytes "ORC1"
VERSION = 2
FIXED_WORDS = 48

# The fixed header, word by word.
#   build_commit0..4: the 20 bytes of the git commit that the test ROM was built from, in order;
#   tree_diff_crc: the CRC32 of the uncommitted changes of that build (git diff HEAD and the untracked files), 0
#     for a clean tree; rom_crc: the CRC32 of the test ROM. A recording belongs to this one build (README.md,
#     "One build").
#   save_type, count_per_op, rdram_bytes: what the emulator core gave the test ROM (README.md, "The emulator").
#   sched_inframe_writes: TICKW records with the in-frame flag; unhooked_init_calls: init-code hooks that ran
#     before dyn_orInit (reads that are not recorded).
#   mode: 0 a recording, 1 the output of a replay, 2 the output of a development replay
#     (port/src/replay/devreplay.h: unmeasured raster modes can draw, so it is never a strict result, also if none
#     drew); replay_of_crc: the CRC32 of the recording that was replayed;
#     replay_error, replay_error_at: the replay's first error (oracle.c) and its input word.
#   code_crc: the CRC32 of the trace code as it is in the RAM at the end of the run (it is not in the test ROM, so
#     rom_crc does not cover it); part of the build, as rom_crc. oracle.py pack fails if it is not the built code's.
#   heap_alloc_failures, sound_alloc_failures: the calls of heap_alloc and audio_allocSoundState that returned NULL,
#     on any thread. Such a result can depend on the timing of the audio thread (README.md, "Values that other
#     threads write"), so the strict reader rejects a recording with one. The one exception is a recording with its
#     heap refusal list (HEAP_REFUSALS below): then it accepts exactly the listed heap_alloc failures.
# Words 35-37 were 0 (reserved) in the first files of version 2; a reader that does not know them can ignore them.
HEADER_FIELDS = (
    "magic", "version", "header_words", "status", "game_version", "scenario", "level", "spawn",
    "frames_requested", "frames_run", "input_crc", "state_crc", "state_count", "record_count", "body_words",
    "emu_mode", "randomize_interrupt", "drops", "build_commit0", "build_commit1", "build_commit2",
    "build_commit3", "build_commit4", "rom_crc", "tree_diff_crc", "save_type", "count_per_op", "rdram_bytes",
    "site_count", "sched_inframe_writes", "unhooked_init_calls", "mode", "replay_of_crc", "replay_error",
    "replay_error_at", "code_crc", "heap_alloc_failures", "sound_alloc_failures",
)
# Normal boot carries the SHA-256 of the recipe. Legacy scenarios leave these reserved words zero.
RECIPE_FIELDS = tuple("recipe_sha256_%d" % i for i in range(8))
HEADER_FIELDS += RECIPE_FIELDS + ("state_table_crc", "capture_version")
assert len(HEADER_FIELDS) <= FIXED_WORDS

STATUS = {0: "complete", 1: "ring overflow", 2: "stalled", 3: "emulator error", 4: "replay error"}
NORMAL = 2
CAPTURE_VERSION = 1
SCENARIO = {0: "attract", 1: "level", NORMAL: "normal"}
SAVE_TYPES = {0: "EEPROM 4K", 1: "EEPROM 16K", 2: "SRAM", 3: "FlashRAM", 4: "controller pak", 5: "none"}

# The record kinds and the length of their payload (None: variable).
MSG, PADS, TICKS, COUNT, TIME, STATE, VALUE, DATA, TICKW, SITES, STALE, END = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 255
KINDS = {MSG: ("MSG", 2), PADS: ("PADS", 5), TICKS: ("TICKS", 1), COUNT: ("COUNT", 2), TIME: ("TIME", 3),
         STATE: ("STATE", None), VALUE: ("VALUE", 2), DATA: ("DATA", None), TICKW: ("TICKW", 2),
         SITES: ("SITES", None), STALE: ("STALE", None), END: ("END", 2)}
# The kinds that the main thread reads in replay mode (oracle.c, orc_in), in the order of the recording.
INPUT_KINDS = (MSG, PADS, COUNT, TIME, VALUE, DATA)
# The kinds that the host writes. They are not in the game's ring (stream.bin). STALE comes from the stale-value
# observer (stale.py, README.md "Stale stack values"), not from the test ROM, and the test ROM's replay does not
# read it.
HOST_KINDS = (SITES, STALE, END)
MAIN_THREAD = 3

# The sites of STALE records: reads of a local that the original code never writes, and
# results that depend on the bits of a heap address. The port hook port_staleBytes
# (port/src/replay/oracle.c) names the same site. The bytes are in N64 memory order.
STALE_SITES = {1: ("swarm_createSwarm template: steer, subX, subZ, subY", 7),
               2: ("camera_updateFocus slow: the low byte of ext->ropePtr | ext->ladder", 1),
               3: ("camera_easeHeight cappedByCeiling: the word at 68($sp), when the routine did not write it", 4),
               4: ("mp3_startTrackAt pan: the word at 60($sp), when sound_getPanVolumeAt did not write it", 4),
               5: ("func_150B19E0 drip template: subX, subZ, subY, which the routine never writes", 3),
               6: ("camera_collide wall probe: character_type, drawtype, inwater, noshove, which the routine never "
                   "writes", 7),
               8: ("swarm actor sound: the u16 of the heap block that swarm_spawnRing or swarm_spawnScattered leaves "
                   "unset", 2),
               9: ("rope soundHandle: the u16 of the heap block that rope_create leaves unset", 2),
               10: ("blood strip sound: desc.sound, which effect_spawnTaskPulse, particle_attachBloodStrip, "
                    "effect_attachBone8SegmentStrip or blood_attachMirroredStrips never writes", 2),
               11: ("falling stream soundTimer: state.soundTimer, which effect_createFallingStream never writes", 1),
               12: ("actor_startSpawnCutscene type: the word at 56($sp), when player_getSpawnPoint did not write it",
                    4),
               13: ("sound_computePathPanVolume afterBestDist: the word at 168($sp), when the loop did not set it", 4),
               14: ("music_updateSeq34 pan: the word at 72($sp), when sound_getPanVolumeAt did not write it", 4),
               15: ("billboard template fractions: subX, subZ, subY, which particle_spawnFallingParticle or "
                    "particle_spawnWakePuff never writes", 3),
               16: ("particle_updateActorEmitter spawnFlag: the byte at 174($sp), at the call of "
                    "particle_pickPaletteTexture", 1),
               17: ("area sprite SteamWobble flags: the byte at 165($sp) or 157($sp), which particle_spawnAreaSprites "
                    "or particle_spawnAreaLargeSprites never writes, at the memcpy into each particle", 1),
               19: ("particle_drawFloorSprite othermodeH and othermodeL: the words at 132($sp) and 128($sp), unset "
                    "when the cycle type is already current", 8),
               20: ("gActorQuadAnchor x, y, z: the 6 bytes at 0x800C3FC4, over which model_allocActorQuadVtx stores "
                    "the pointers of views 1 and 2, at the first model_placeActorQuadAnchor after it", 6),
               21: ("actor beam soundHandle2: the u16 at 298($sp), which effect_spawnActorBeam never writes, at the "
                    "memcpy into the particle", 2)}

# The sources of VALUE and DATA records (hooks.tsv). An EEPROM block read is 0x10 | block << 8.
SOURCES = {1: "mp3_getPlayState", 2: "sound_isPlaying", 3: "sound_isLooping", 4: "sound_isSoundPlaying",
           5: "sound_startVoice", 6: "osEepromProbe", 7: "EEPROM timer poll", 8: "mp3_popMessage",
           9: "music marker queue", 10: "audio_getSeqState", 11: "audio_getChannelFade",
           12: "func_10008B2C (tempo)", 0x10: "osEepromRead"}

# The state entry types (state.us.tsv, column type).
TYPES = {"u8": 1, "s8": 2, "u16": 3, "s16": 4, "u32": 5, "s32": 6, "f32": 7}
TYPE_NAMES = {v: k for k, v in TYPES.items()}


class FormatError(Exception):
    pass


# The heap refusal list (README.md, "Heap refusals"): the calls of heap_alloc that the
# original refused at its mode 1 threshold test, recorded as input. It is a file of its own next to the recording
# (HEAP_REFUSALS_NAME), of little-endian words:
#   magic "HRF1", version, the row count, then the binding words: frames_run, pads_crc (pads_crc below) and the 8
#   words of recipe_sha256, as in the recording's header;
#   one row of HEAP_REFUSAL_WORDS words for each refused call, sorted by (frame, ordinal):
#     frame: the logic frame (the STATE records before the call); ordinal: the call's place among the main thread's
#     mode 1 calls of that frame, from 0; size: the requested size, before heap_alloc rounds it;
#     tag | align << 8 | fromEnd << 16; caller and outer: the N64 return addresses (for people only).
# A strict reader accepts a recording with heap_alloc_failures only with its list: the row count must equal
# heap_alloc_failures, and the binding words must be the recording's. The port takes the list from
# PORT_ORACLE_HEAP_REFUSALS (port/src/replay/heaprefusal.c). port/oracle/heaprefusals.py makes it from a heap observer log.
HEAP_REFUSALS_MAGIC = 0x31465248  # the bytes "HRF1"
HEAP_REFUSALS_VERSION = 1
HEAP_REFUSALS_HEADER_WORDS = 13
HEAP_REFUSAL_WORDS = 6
HEAP_REFUSALS_NAME = "heap-refusals.bin"


def recipe_fields(digest):
    return dict(zip(RECIPE_FIELDS, struct.unpack(">8I", bytes.fromhex(digest))))


def recipe_digest(header):
    return struct.pack(">8I", *(header[f] for f in RECIPE_FIELDS)).hex()


def pads_crc(records):
    """The CRC32 of the main thread's PADS records, in order, each with its kind word, as little-endian words: the
    controller input of the run. A binding word of the heap refusal list. STALE records do not change it."""
    crc = 0
    for kind, thread, payload in records:
        if kind == PADS and thread == MAIN_THREAD:
            crc = zlib.crc32(struct.pack("<%dI" % (1 + len(payload)), kind | len(payload) << 8 | thread << 24,
                                         *payload), crc)
    return crc


def heap_binding(header, records):
    """The binding words of a heap refusal list for this recording: frames_run, pads_crc, recipe_sha256."""
    return [header["frames_run"], pads_crc(records)] + [header[f] for f in RECIPE_FIELDS]


def encode_heap_refusals(binding, rows):
    """The bytes of a heap refusal list. binding: the words of heap_binding. rows: (frame, ordinal, size, tag,
    align, fromEnd, caller, outer)."""
    words = [HEAP_REFUSALS_MAGIC, HEAP_REFUSALS_VERSION, len(rows)] + list(binding)
    for frame, ordinal, size, tag, align, from_end, caller, outer in rows:
        words += [frame, ordinal, size, tag | align << 8 | from_end << 16, caller, outer]
    return struct.pack("<%dI" % len(words), *words)


def decode_heap_refusals(data):
    """(binding words, rows) of a heap refusal list, each row (frame, ordinal, size, tag, align, fromEnd, caller,
    outer). Raises FormatError on a bad magic, version or size, a row that is not after the one before it by
    (frame, ordinal), a row in logic frame 0 (the heap observer misses the first call of each hook), or an align over
    4 or a fromEnd over 1 (the high bits of the word)."""
    if len(data) % 4 or len(data) < HEAP_REFUSALS_HEADER_WORDS * 4:
        raise FormatError("not a heap refusal list: %d bytes" % len(data))
    words = struct.unpack("<%dI" % (len(data) // 4), data)
    if words[0] != HEAP_REFUSALS_MAGIC or words[1] != HEAP_REFUSALS_VERSION:
        raise FormatError("not a heap refusal list of version %d" % HEAP_REFUSALS_VERSION)
    count = words[2]
    if len(words) != HEAP_REFUSALS_HEADER_WORDS + count * HEAP_REFUSAL_WORDS:
        raise FormatError("heap refusal list: %d words for %d rows" % (len(words), count))
    rows, previous = [], None
    for i in range(count):
        frame, ordinal, size, fields, caller, outer = words[HEAP_REFUSALS_HEADER_WORDS + i * HEAP_REFUSAL_WORDS:
                                                            HEAP_REFUSALS_HEADER_WORDS + (i + 1) * HEAP_REFUSAL_WORDS]
        tag, align, from_end = fields & 0xFF, fields >> 8 & 0xFF, fields >> 16
        if align > 4 or from_end > 1:
            raise FormatError("heap refusal row %d: align and fromEnd out of range (0x%08X)" % (i, fields))
        if frame == 0:
            raise FormatError("heap refusal row %d is in logic frame 0" % i)
        if previous is not None and (frame, ordinal) <= previous:
            raise FormatError("heap refusal row %d (frame %d call %d) is not after the row before it"
                              % (i, frame, ordinal))
        previous = (frame, ordinal)
        rows.append((frame, ordinal, size, tag, align, from_end, caller, outer))
    return list(words[3:HEAP_REFUSALS_HEADER_WORDS]), rows


def check_heap_refusals(data, header, records):
    """The rows of the heap refusal list `data` of this recording. Raises FormatError unless its row count equals
    the header's heap_alloc_failures, its binding words are the recording's, and each row's frame is a logic frame
    of the recording (before its last STATE record)."""
    binding, rows = decode_heap_refusals(data)
    if len(rows) != header["heap_alloc_failures"]:
        raise FormatError("the heap refusal list has %d rows, and %d heap allocations failed"
                          % (len(rows), header["heap_alloc_failures"]))
    names = ["frames_run", "pads_crc"] + list(RECIPE_FIELDS)
    for name, listed, own in zip(names, binding, heap_binding(header, records)):
        if listed != own:
            raise FormatError("the heap refusal list belongs to another recording: %s 0x%08X, the recording's 0x%08X"
                              % (name, listed, own))
    states = sum(1 for kind, thread, _ in records if kind == STATE and thread == MAIN_THREAD)
    if rows and rows[-1][0] >= states:
        raise FormatError("heap refusal row in logic frame %d of a recording with %d STATE records"
                          % (rows[-1][0], states))
    return rows


def source_name(src):
    if src & 0xFF == 0x10:
        return "osEepromRead block %d" % (src >> 8)
    return SOURCES.get(src, "source %d" % src)


def state_masks(n):
    """The number of invalid-entry mask words of a STATE record with n entries."""
    return (n + 31) // 32


def state_payload_words(n):
    return 3 + n + state_masks(n)


def site_entry(path, function, ordinal, code):
    """The four words of a call site in the SITES record: the CRC32 of the path below conker/src, the CRC32 of the
    function's name, the site's ordinal in the function (0 first, in source order), and the build's site code
    (the file index << 16 | line, oracle.py gen)."""
    return [zlib.crc32(path.encode()), zlib.crc32(function.encode()), ordinal, code]


def decode_value(type_code, word):
    """A state value as a Python number of its type. The game writes the entry's bytes zero-extended to 32 bits
    (oracle.c, orc_state)."""
    t = TYPE_NAMES.get(type_code)
    if t == "f32":
        return struct.unpack("<f", struct.pack("<I", word))[0]
    bits = {"u8": 8, "s8": 8, "u16": 16, "s16": 16}.get(t, 32)
    word &= (1 << bits) - 1
    if t in ("s8", "s16", "s32") and word >> (bits - 1):
        return word - (1 << bits)
    return word


def check_record(kind, payload, n_state):
    if kind not in KINDS:
        raise FormatError("unknown record kind %d" % kind)
    if kind == STATE:
        want = state_payload_words(n_state)
    elif kind == DATA:
        if len(payload) < 3:
            raise FormatError("DATA record with %d payload words" % len(payload))
        want = 3 + (payload[2] + 3) // 4
    elif kind == SITES:
        want = len(payload) - len(payload) % 4
    elif kind == STALE:
        if len(payload) < 2:
            raise FormatError("STALE record with %d payload words" % len(payload))
        want = 2 + (payload[1] + 3) // 4
    else:
        want = KINDS[kind][1]
    if len(payload) != want:
        raise FormatError("%s record with %d payload words, expected %d" % (KINDS[kind][0], len(payload), want))


def encode(header, types, records):
    """The bytes of a recording. header: a dict of HEADER_FIELDS values (missing fields are 0; magic, version,
    header_words, state_count, record_count and body_words are filled in). types: the type code of each state
    entry. records: (kind, thread, payload words)."""
    body = []
    for kind, thread, payload in records:
        check_record(kind, payload, len(types))
        body.append(kind | (len(payload) << 8) | ((thread & 0xFF) << 24))
        body.extend(payload)
    h = dict(header)
    h.update(magic=MAGIC, version=VERSION, header_words=FIXED_WORDS + len(types), state_count=len(types),
             record_count=len(records), body_words=len(body))
    fixed = [h.get(f, 0) & 0xFFFFFFFF for f in HEADER_FIELDS]
    fixed += [0] * (FIXED_WORDS - len(fixed))
    words = fixed + list(types) + body
    return struct.pack("<%dI" % len(words), *(w & 0xFFFFFFFF for w in words))


def decode(data, allow_incomplete=False, heap_refusals=None):
    """(header dict, types, records) from the bytes of a recording. Raises FormatError when the file is not a
    well-formed recording of this version: bad magic or version, a header count that the body does not match, an
    unknown state type code, a record of an unknown kind or of the wrong length, an input or STALE record of a
    thread other than the main thread, END missing, not last or with another status than the header, or a call
    site outside the SITES table. Unless allow_incomplete, it also raises when the run did not complete (status not
    0), the game dropped records or an allocation failed. heap_refusals: None, or the bytes of the recording's heap
    refusal list (check_heap_refusals, which must pass). Then the listed heap_alloc failures do not count as
    failed allocations."""
    if len(data) % 4 or len(data) < FIXED_WORDS * 4:
        raise FormatError("not a recording: %d bytes" % len(data))
    words = struct.unpack("<%dI" % (len(data) // 4), data)
    h = dict(zip(HEADER_FIELDS, words))
    if h["magic"] != MAGIC:
        raise FormatError("bad magic 0x%08X" % h["magic"])
    if h["version"] != VERSION:
        raise FormatError("format version %d; this reader knows %d" % (h["version"], VERSION))
    n = h["state_count"]
    if h["header_words"] != FIXED_WORDS + n:
        raise FormatError("header_words %d does not match state_count %d" % (h["header_words"], n))
    types = list(words[FIXED_WORDS:FIXED_WORDS + n])
    for i, t in enumerate(types):
        if t not in TYPE_NAMES:
            raise FormatError("unknown state type code %d (entry %d)" % (t, i))
    body = words[FIXED_WORDS + n:]
    if len(body) != h["body_words"]:
        raise FormatError("body has %d words, the header says %d (truncated?)" % (len(body), h["body_words"]))
    records = []
    i = 0
    while i < len(body):
        w = body[i]
        kind, length, thread = w & 0xFF, (w >> 8) & 0xFFFF, w >> 24
        payload = list(body[i + 1:i + 1 + length])
        if len(payload) != length:
            raise FormatError("record at word %d runs past the end" % (FIXED_WORDS + n + i))
        check_record(kind, payload, n)
        if (kind in INPUT_KINDS or kind == STALE) and thread != MAIN_THREAD:
            # the port replays the input on the main thread only (oracle.c, orc_in): such a read is not replayed
            raise FormatError("a %s record of thread %d at word %d: an input record must be of the main thread (%d)"
                              % (KINDS[kind][0], thread, FIXED_WORDS + n + i, MAIN_THREAD))
        records.append((kind, thread, payload))
        i += 1 + length
    if len(records) != h["record_count"]:
        raise FormatError("%d records, the header says %d" % (len(records), h["record_count"]))
    ends = [k for k, (kind, _, _) in enumerate(records) if kind == END]
    if ends != [len(records) - 1]:
        raise FormatError("END is missing or not the last record (END at %s of %d records)" % (ends, len(records)))
    if records[-1][2][1] != h["status"]:
        raise FormatError("END status %d, the header says %d" % (records[-1][2][1], h["status"]))
    n_sites = sum(len(p) // 4 for kind, _, p in records if kind == SITES)
    if n_sites != h["site_count"]:
        raise FormatError("%d call sites, the header says %d" % (n_sites, h["site_count"]))
    for kind, _, p in records:
        if kind in (COUNT, TIME) and p[0] >= n_sites:
            raise FormatError("a %s record names site %d of %d" % (KINDS[kind][0], p[0], n_sites))
    if heap_refusals is not None:
        check_heap_refusals(heap_refusals, h, records)
    if not allow_incomplete:
        if h["status"] != 0:
            raise FormatError("an incomplete recording: status %d (%s)" % (h["status"],
                                                                          STATUS.get(h["status"], "?")))
        if h["drops"] != 0:
            raise FormatError("an incomplete recording: the game dropped %d records" % h["drops"])
        if (h["heap_alloc_failures"] and heap_refusals is None) or h["sound_alloc_failures"]:
            raise FormatError("an incomplete recording: %d heap and %d sound-state allocations failed, and such a "
                              "result can depend on the timing of the audio thread"
                              % (h["heap_alloc_failures"], h["sound_alloc_failures"]))
    return h, types, records


def sites(records):
    """The call-site table: a list of (path CRC32, function CRC32, ordinal, build code)."""
    out = []
    for kind, _, p in records:
        if kind == SITES:
            out.extend(tuple(p[i:i + 4]) for i in range(0, len(p), 4))
    return out


def generated_sites(gen, mapped_lines=None):
    """Encode each generated site in order, optionally moving its line to the edited source used by pack."""
    entries = []
    for i, site in enumerate(gen["sites"]):
        file_index, line = site["file"], site["line"]
        if not 1 <= file_index <= len(gen["files"]) or gen["files"][file_index - 1] != site["path"]:
            raise ValueError(f"SITES entry {i} file index and path disagree")
        if mapped_lines is not None:
            line = mapped_lines[file_index][line]
        code = (file_index << 16) | line
        entries.append(tuple(site_entry(site["path"], site["function"], site["ordinal"], code)))
    return entries


def site_difference(expected, actual):
    for i, (before, after) in enumerate(zip(expected, actual)):
        if before != after:
            return f"SITES entry {i} differs: expected {before}, found {after}"
    if len(expected) != len(actual):
        return f"SITES entry count differs: expected {len(expected)}, found {len(actual)}"
    return None


def payload_bytes(words, size):
    """The bytes of a DATA or STALE payload: `size` bytes, first byte in the high bits of the first word."""
    return b"".join(struct.pack(">I", w) for w in words)[:size]


def bytes_payload(data):
    """The payload words of `data`, first byte in the high bits, the last word padded with zero bytes."""
    padded = bytes(data) + b"\0" * (-len(data) % 4)
    return list(struct.unpack(">%dI" % (len(padded) // 4), padded))


def input_words(records):
    """The words of the replay input (oracle.c, orc_in): the main thread's input records, as the game wrote them,
    with each call site's table index put back to the build's site code."""
    table = sites(records)
    out = []
    for kind, thread, payload in records:
        if kind not in INPUT_KINDS or thread != MAIN_THREAD:
            continue
        if kind in (COUNT, TIME):
            payload = [table[payload[0]][3]] + payload[1:]
        out.append(kind | (len(payload) << 8) | (thread << 24))
        out.extend(payload)
    return out


def split_stream(words, n_state):
    """Splits the words that the game wrote into the ring into (kind, thread, payload) records."""
    records = []
    i = 0
    while i < len(words):
        w = words[i]
        kind, length, thread = w & 0xFF, (w >> 8) & 0xFFFF, w >> 24
        payload = list(words[i + 1:i + 1 + length])
        if len(payload) != length:
            raise FormatError("the stream ends inside a record at word %d" % i)
        check_record(kind, payload, n_state)
        records.append((kind, thread, payload))
        i += 1 + length
    return records


def read(path, allow_incomplete=False, heap_refusals=None):
    """decode of the file at path. heap_refusals: None, or the path of the recording's heap refusal list."""
    refusals = None
    if heap_refusals is not None:
        with open(heap_refusals, "rb") as f:
            refusals = f.read()
    with open(path, "rb") as f:
        return decode(f.read(), allow_incomplete, refusals)


def write(path, header, types, records):
    with open(path, "wb") as f:
        f.write(encode(header, types, records))
