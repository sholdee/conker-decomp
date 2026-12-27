"""Cold-boot native pad movies. State i is measured just before input i."""
import hashlib
import json
from pathlib import Path

from live_movie import canonical_json, check_sample, sha256
from route import BLANK_SHA256, SHA256, US_SHA1, read_json


def verified_seed(parent):
    if parent is None:
        return b"\xff" * 2048, None
    from play_movie import check_receipt
    receipt, _ = check_receipt(parent)
    seed = (parent / "final.eep").read_bytes()
    if len(seed) != 2048 or sha256(seed) != receipt["final_eeprom_sha256"]:
        raise ValueError("parent EEPROM differs from the verified receipt")
    return seed, receipt["movie_sha256"]


def verified_image(path, digest):
    data = path.read_bytes()
    if len(data) != 2048 or sha256(data) != digest:
        raise ValueError(f"{path.name} differs from the native movie")
    return data


def f32_values(value, count):
    return isinstance(value, list) and len(value) == count and all(
        type(v) in (int, float) and -3.4028234663852886e38 <= v <= 3.4028234663852886e38 for v in value)


def check_state(state, version=7):
    # US LevelId, a byte-sized checkpoint, the frontend handler table, and cutscene phases.
    limits = {"level": (0, 68), "checkpoint_spawn": (0, 255), "frontend": (0, 11), "cutscene": (0, 2)}
    if type(state) is not dict or set(state) != limits.keys() | {"player"} | ({"view"} if version >= 8 else set()):
        raise ValueError("invalid native movie state fields")
    for key, (low, high) in limits.items():
        if type(state[key]) is not int or not low <= state[key] <= high:
            raise ValueError(f"invalid native state {key}")
    if not f32_values(state["player"], 3):
        raise ValueError("invalid native player coordinates")
    if version >= 8 and not f32_values(state["view"], 6):
        raise ValueError("invalid native view coordinates")


# In place of a parent movie: ordinary play started from the player's save. No recording proves how that save was earned.
PLAYER_SAVE = "player-save"


def check_seed_identity(identity):
    for key in ("parent_movie_sha256", "seed_sha256"):
        value = identity[key]
        if key == "parent_movie_sha256" and value is None:
            if identity["seed_sha256"] != BLANK_SHA256:
                raise ValueError("a native movie without a parent requires the blank EEPROM")
        elif key == "parent_movie_sha256" and value == PLAYER_SAVE:
            continue
        elif type(value) is not str or not SHA256.fullmatch(value):
            raise ValueError(f"invalid {key}")


def wide_view(view):
    """The view to store, from the aspect that the game reports. None is the original 4:3 view, which needs no field."""
    return None if tuple(view) == (292, 216) else list(view)


# The version of a new movie. The launcher gives the game the version whose behavior it has (PORT_LIVE_MOVIE_VERSION).
# Version 3 has the free-play music repair: the reported state of a sequence player after a request, and the stop
# of the old song at a song start (port/src/replay/oracleseq.c, SONG_START_VERSION).
SONG_START_VERSION = 3
# Version 6 records the game's audio inputs, which change the game: "audio", whether the game had its audio path (the
# mixer and the AI length, port/src/platform/sp.c), and "device", each change of the device byte that the game used (the AI
# buffer ordinal, counted from boot). The sound helper sets the byte when the host's device is ahead, and the game then
# makes short audio frames. A replay gives the game the recorded changes and ignores its own device. Without the audio
# path the game reports no change, so changes with "audio" false are refused, in the journal and in the movie. Version 6
# has one controller: each sample is one pad, and it has no pak.
AUDIO_VERSION = 6
# Version 7 is version 6 with up to four controllers, one per port, and their paks. boot_ports is the game's boot mask
# (PORT_LIVE_PADS in port/src/platform/cont.c): a bit for each port with a controller when the game starts, port 1 (bit 0)
# always. Each sample is a list of four pads, one per port: [buttons, x, y], or None for a port that does not answer
# at that read. The launcher gives such a game the four words of each read (pad_words). Versions 4 and 5 were the
# controller ports and paks of two development forms, before they joined version 6. No player build wrote them,
# so no reader takes them.
PORTS_VERSION = 7
# paks: a bit for each port whose controller has a Rumble Pak (PORT_LIVE_PAKS in port/src/platform/cont.c), inside boot_ports,
# 0 for none. A port's pak is there while its controller answers. Without a pak the game behaves as in version 6. The
# launcher reports a pak for a controller that can rumble when the game starts, if the rumble setting is on. Python
# play reads no rumble, so its movies have no pak, and it replays a movie with paks as recorded.
PAKS_VERSION = PORTS_VERSION
CURRENT_VERSION = PORTS_VERSION
# Version 8 is version 7 of an RT64 game with a modern control (port/src/play/play_look.h). A session without
# one still writes version 7. "look" has the revision of the rules, the features (1 the free camera, 2 the modern aiming)
# and five speeds in percent at the start: of stick X for the free camera, of the stick in an aim, of mouse X, of mouse Y
# and of stick Y for the free camera. Each sample has a fifth entry: None
# without look input, else x, y and the C buttons of the right stick of each port and the movement of the mouse, and the
# five speeds after them if they changed at this read. Each state has "view": where player 1's camera is and looks. Only
# the native launcher records and replays it. This reader checks it.
LOOK_VERSION = 8
LOOK_REVISION = 21  # the only one that a launcher with this file replays (port/src/play/play_look.h)
VERSIONS = (1, 2, SONG_START_VERSION, AUDIO_VERSION, PORTS_VERSION, LOOK_VERSION)
# The most device changes between two pad reads (PORT_DEVICE_CHANGES_MAX, port/include/port/oracle.h).
DEVICE_CHANGES_MAX = 4096
ORDINAL_LIMIT = 1 << 32
PORTS = 4
# The live socket's word for a port that does not answer (port/include/port/os.h, PORT_LIVE_PAD_ABSENT).
ABSENT_WORD = 0xFFFFFFFF


def check_version(movie):
    """Version 1 is the original 4:3 view. Version 2 adds the widescreen aspect of the recorded game (ADR 0024).
    Version 3 is a movie of a game with the free-play music repair, with or without a widescreen aspect. Versions 1
    and 2 replay without the repair, as they were recorded. Version 6 adds the audio inputs (AUDIO_VERSION). Version 7
    is version 6 with up to four controllers, its boot_ports and its paks (PORTS_VERSION)."""
    version = movie["version"]
    if (type(version) is not int or version not in VERSIONS or
            (version < SONG_START_VERSION and version != (2 if "view_aspect" in movie else 1))):
        raise ValueError("unsupported native movie version")
    if version >= PORTS_VERSION:
        ports = movie.get("boot_ports")
        if type(ports) is not int or not 1 <= ports < 1 << PORTS or not ports & 1:
            raise ValueError("invalid native movie boot_ports")
    elif "boot_ports" in movie:
        raise ValueError("invalid native movie boot_ports")
    if version >= PAKS_VERSION:
        paks = movie.get("paks")
        if type(paks) is not int or not 0 <= paks < 1 << PORTS or paks & ~movie["boot_ports"]:
            raise ValueError("invalid native movie paks")
    elif "paks" in movie:
        raise ValueError("invalid native movie paks")
    if "view_aspect" in movie:
        view = movie["view_aspect"]
        if type(view) is not list or len(view) != 2 or any(type(v) is not int or not 0 < v <= 65535 for v in view):
            raise ValueError("invalid native movie view_aspect")
        # The shapes of wide_stored in src/play/widescreen_math.c that are wider than 292:216. 146:81 is the widest.
        # Older recordings have 16:9 at most.
        width, height = view
        if width * 216 <= height * 292 or (width * 81 >= height * 146 and view != [146, 81]):
            raise ValueError("invalid native movie view_aspect")
    if (type(movie.get("audio")) is not bool) if version >= AUDIO_VERSION else "audio" in movie:
        raise ValueError("invalid native movie audio")
    if version >= LOOK_VERSION:
        check_look(movie.get("look"))
    elif "look" in movie:
        raise ValueError("invalid native movie look")


def good_percent(values):
    return len(values) == 5 and all(type(v) is int and 10 <= abs(v) <= 400 for v in values)


def check_look(look):
    if (type(look) is not dict or set(look) != {"revision", "features", "percent"} or
            type(look["revision"]) is not int or look["revision"] < 1 or
            type(look["features"]) is not int or not 1 <= look["features"] <= 3 or
            type(look["percent"]) is not list):
        raise ValueError("invalid native movie look")
    if look["revision"] != LOOK_REVISION:
        raise ValueError(f"this recording has revision {look['revision']} of the modern controls, and this version of "
                         f"the game replays only revision {LOOK_REVISION}")
    if not good_percent(look["percent"]):  # after the revision, because before revision 16 there were four of them
        raise ValueError("invalid native movie look")


def check_look_entry(entry, pads):
    """The look input of a sample. The buttons that a stick made are in its pad, and a port that does not answer has no
    stick. Input that is all zero has no entry."""
    if entry is None:
        return
    good = isinstance(entry, (list, tuple)) and len(entry) in (14, 19) and all(type(v) is int for v in entry)
    for port, pad in enumerate(pads if good else ()):
        x, y, c = entry[3 * port:3 * port + 3]
        limit = 0 if pad is None else 80
        good = good and abs(x) <= limit and abs(y) <= limit and 0 <= c <= 15 and not c & ~(0 if pad is None else pad[0])
    if not good or any(abs(v) > 32767 for v in entry[12:14]) or (entry[14:] and not good_percent(entry[14:])) or not any(entry):
        raise ValueError("invalid native movie look sample")


def view_fields(view, version=CURRENT_VERSION, audio=False, boot_ports=1, paks=0, look=None):
    """The version, view, audio, port and pak fields of a movie of that version (a recovery keeps the version of its
    journal)."""
    if version >= SONG_START_VERSION:
        fields = dict(version=version) if view is None else dict(version=version, view_aspect=list(view))
        if version >= AUDIO_VERSION:
            fields["audio"] = audio
        if version >= PORTS_VERSION:
            fields["boot_ports"] = boot_ports
        if version >= PAKS_VERSION:
            fields["paks"] = paks
        if version >= LOOK_VERSION:
            fields["look"] = look
        return fields
    return dict(version=1) if view is None else dict(version=2, view_aspect=list(view))


def check_changes(changes, after=-1):
    """The device changes of one read: AI buffer ordinals in increasing order, each above `after`. Returns the last."""
    if not isinstance(changes, list) or not changes or len(changes) > DEVICE_CHANGES_MAX:
        raise ValueError("invalid native device changes")
    for ordinal in changes:
        if type(ordinal) is not int or not after < ordinal < ORDINAL_LIMIT:
            raise ValueError("invalid native device changes")
        after = ordinal
    return after


def check_device(movie, count):
    """Version 6: "device" lists [read, ordinal] pairs. A change of read n came before pad read n (read count is the
    endpoint). Older versions have no device field. The game's byte is 0 until the first read, so a change at read 0 is
    refused. So is a change of a game without its audio path ("audio" false)."""
    if movie["version"] < AUDIO_VERSION:
        if "device" in movie:
            raise ValueError("invalid native movie device")
        return
    device = movie.get("device")
    if not isinstance(device, list) or (device and not movie["audio"]):
        raise ValueError("invalid native movie device")
    read, after, same = -1, -1, 0
    for pair in device:
        if (not isinstance(pair, list) or len(pair) != 2 or type(pair[0]) is not int or
                not max(read, 1) <= pair[0] <= count):
            raise ValueError("invalid native movie device")
        same = same + 1 if pair[0] == read else 1
        if same > DEVICE_CHANGES_MAX:
            raise ValueError("invalid native movie device")
        read = pair[0]
        after = check_changes([pair[1]], after)


def device_rows(movie):
    """The device changes of each read, by read number (version 6), or None (older versions)."""
    if movie["version"] < AUDIO_VERSION:
        return None
    rows = {}
    for read, ordinal in movie["device"]:
        rows.setdefault(read, []).append(ordinal)
    return rows


def check_pads(pads, version):
    """A sample of a movie of that version: one pad before version 7, else one pad or None for each port."""
    if version < PORTS_VERSION:
        if not isinstance(pads, (list, tuple)):
            raise ValueError("native movie sample must be a list")
        check_sample([0, *pads])
        return
    looks = version >= LOOK_VERSION
    if not isinstance(pads, (list, tuple)) or len(pads) != PORTS + looks:
        raise ValueError("native movie sample must list four ports" + (" and the look input" if looks else ""))
    for pad in pads[:PORTS]:
        if pad is not None:
            if not isinstance(pad, (list, tuple)):
                raise ValueError("native movie sample must be a list")
            check_sample([0, *pad])
    if looks:
        check_look_entry(pads[PORTS], pads[:PORTS])


def port_pads(pads, version):
    """The pad of each port (None: no answer) of a sample of a movie of that version."""
    return list(pads[:PORTS]) if version >= PORTS_VERSION else [pads, None, None, None]


def pad_words(pads, version):
    """The live words of a sample for the game: port 1's alone before version 7, else one per port."""
    words = [ABSENT_WORD if pad is None else pad[0] << 16 | (pad[1] & 255) << 8 | (pad[2] & 255)
             for pad in port_pads(pads, version)]
    return words if version >= PORTS_VERSION else words[:1]


def movie_paks(movie):
    """The pak mask that a replay gives the game: the movie's paks, 0 before version 7."""
    return movie["paks"] if movie["version"] >= PAKS_VERSION else 0


def port1_samples(movie):
    """Port 1's pads, for a reader that plays one controller (native_bridge). Refuses a movie with input on another
    port or a port 1 that does not answer."""
    version = movie["version"]
    if version >= LOOK_VERSION:
        raise ValueError("the native movie has the look input of the modern controls")
    samples = []
    for pads in movie["samples"]:
        pads = port_pads(pads, version)
        if pads[0] is None or any(pad is not None for pad in pads[1:]):
            raise ValueError("the native movie has more than one controller")
        samples.append(pads[0])
    if version >= PORTS_VERSION and movie["boot_ports"] != 1:
        raise ValueError("the native movie has more than one controller")
    if movie_paks(movie):
        raise ValueError("the native movie has a Rumble Pak")
    return samples


def check_payload(movie):
    check_version(movie)
    if movie["rom_sha1"] != US_SHA1:
        raise ValueError("unsupported native movie ROM")
    check_seed_identity(movie)
    if type(movie["final_sha256"]) is not str or not SHA256.fullmatch(movie["final_sha256"]):
        raise ValueError("invalid final_sha256")
    if not isinstance(movie["samples"], list) or not isinstance(movie["states"], list):
        raise ValueError("native movie requires ordered samples and states")
    endpoint = movie["endpoint"]
    if type(endpoint) is not dict or set(endpoint) != {"pad_count", "state"} or type(endpoint["pad_count"]) is not int:
        raise ValueError("invalid native movie endpoint")
    n = len(movie["samples"])
    if not n or len(movie["states"]) != n or endpoint["pad_count"] != n:
        raise ValueError("native movie pad count differs")
    for pad, state in zip(movie["samples"], movie["states"]):
        check_pads(pad, movie["version"])
        check_state(state, movie["version"])
    check_state(endpoint["state"], movie["version"])
    check_device(movie, n)


def save_session(directory, parent, samples, states, endpoint, final, seed, view=None, version=CURRENT_VERSION,
                 audio=False, device=None, boot_ports=1, paks=0, look=None):
    """Version 6 also stores `audio` and `device`, the [read, ordinal] pairs of the device changes (none by default).
    Version 7 also stores `boot_ports` and `paks`, and version 8 `look`."""
    seed_digest = sha256(seed)
    if len(seed) != 2048:
        raise ValueError("incomplete native starting EEPROM")
    if len(final) != 2048:
        raise ValueError("incomplete native final EEPROM")
    payload = dict(**view_fields(view, version, audio, boot_ports, paks, look), rom_sha1=US_SHA1,
                   parent_movie_sha256=parent,
                   seed_sha256=seed_digest, final_sha256=sha256(final),
                   samples=samples, states=states, endpoint=endpoint)
    if version >= AUDIO_VERSION:
        payload["device"] = list(device or [])
    check_payload(payload)
    payload["movie_sha256"] = sha256(canonical_json(payload))
    (directory / "final.eep").write_bytes(final)
    tmp = directory / ".native-movie.tmp"
    tmp.write_bytes(canonical_json(payload))
    verified_image(directory / "start.eep", seed_digest)
    tmp.rename(directory / "native-movie.json")


def load_session(directory):
    directory = Path(directory)
    movie = read_json(directory / "native-movie.json")
    required = {"version", "rom_sha1", "parent_movie_sha256", "seed_sha256", "final_sha256",
                "samples", "states", "endpoint", "movie_sha256"}
    if type(movie) is not dict or set(movie) - {"view_aspect", "audio", "device", "boot_ports", "paks", "look"} != required:
        raise ValueError("invalid native movie fields")
    digest = movie.pop("movie_sha256")
    if sha256(canonical_json(movie)) != digest:
        raise ValueError("native movie digest differs")
    check_payload(movie)
    for name, key in (("start.eep", "seed_sha256"), ("final.eep", "final_sha256")):
        verified_image(directory / name, movie[key])
    movie["movie_sha256"] = digest
    return movie


JOURNAL_NAME = "native-partial.jsonl"
JOURNAL_FORMAT = "native-pad-boundaries"


class RecordJournal:
    """Append confirmed game boundaries without Python buffering or per-pad fsync."""
    def __init__(self, directory, parent, seed):
        self.path = directory / JOURNAL_NAME
        self.pad_count = 0
        self.view = None  # The launcher sets a widescreen aspect before the first boundary.
        self.audio = False  # and, from version 6, whether the game has its audio path
        self.ordinal = -1  # the last device change
        self.version = CURRENT_VERSION  # A recording has the current version. Tests write older journals with it.
        self.boot_ports = 1  # The launcher sets the game's boot mask before the first boundary (version 7)
        self.paks = 0  # and its pak mask.
        self.look = None  # version 8
        self.identity = dict(format=JOURNAL_FORMAT, version=1, rom_sha1=US_SHA1,
                             status="incomplete", parent_movie_sha256=parent, seed_sha256=sha256(seed))
        check_seed_identity(self.identity)
        verified_image(directory / "start.eep", self.identity["seed_sha256"])

    def __enter__(self):
        self.file = self.path.open("xb", buffering=0)
        return self

    def __exit__(self, *exc):
        self.file.close()

    def write(self, value):
        row = canonical_json(value)
        if self.file.write(row) != len(row):
            raise OSError(f"short write to {self.path}")

    def boundary(self, state, previous_pad, device=()):
        """`device`: the device changes that the game reported with this state (version 6)."""
        check_state(state, self.version)
        row = dict(state=state)
        if device:
            # The game reports no change at its first read or without its audio path (check_device).
            if self.version < AUDIO_VERSION or not self.audio or previous_pad is None:
                raise ValueError("invalid native device changes")
            self.ordinal = check_changes(list(device), self.ordinal)
            row["device"] = list(device)
        if previous_pad is not None:
            check_pads(previous_pad, self.version)
            self.write(dict(row, pad_count=self.pad_count + 1, previous_pad=previous_pad))
            self.pad_count += 1
        else:
            # The game reports its view when it starts, so the header waits for the first boundary.
            self.identity.update(view_fields(self.view, self.version, self.audio, self.boot_ports, self.paks,
                                             self.look))
            check_version(self.identity)
            self.write(dict(identity=self.identity, sha256=sha256(canonical_json(self.identity))))
            self.write(dict(row, pad_count=0, previous_pad=None))


def journal_row(line):
    row = json.loads(line)
    if canonical_json(row) != line or type(row) is not dict:
        raise ValueError("invalid native journal row")
    return row


def load_prefix(directory):
    """Recover only pads followed by a complete measured boundary."""
    directory = Path(directory)
    path = directory / JOURNAL_NAME
    samples, states = [], []
    endpoint = None
    digest = hashlib.sha256()
    discarded = 0
    with path.open("rb") as file:
        line = file.readline()
        if not line.endswith(b"\n"):
            raise ValueError(f"{path} has no complete journal header")
        header = journal_row(line)
        identity = header.get("identity")
        required = {"format", "version", "rom_sha1", "status", "parent_movie_sha256", "seed_sha256"}
        if (set(header) != {"identity", "sha256"} or type(identity) is not dict or
                set(identity) - {"view_aspect", "audio", "boot_ports", "paks", "look"} != required or
                header["sha256"] != sha256(canonical_json(identity)) or
                identity["format"] != JOURNAL_FORMAT or identity["rom_sha1"] != US_SHA1 or
                identity["status"] != "incomplete"):
            raise ValueError("invalid native journal identity")
        check_version(identity)
        verified_image(directory / "start.eep", identity["seed_sha256"])
        check_seed_identity(identity)
        digest.update(line)
        fields = {"pad_count", "state", "previous_pad"}
        audio = identity["version"] >= AUDIO_VERSION
        changing = audio and identity["audio"]  # rows after the first may have device changes (check_device)
        device, ordinal = [], -1
        for n, line in enumerate(file):
            if not line.endswith(b"\n"):
                discarded = len(line)
                break
            row = journal_row(line)
            if (set(row) - ({"device"} if changing and n else set()) != fields or
                    type(row["pad_count"]) is not int or row["pad_count"] != n):
                raise ValueError(f"invalid native journal boundary {n}")
            if "device" in row:
                ordinal = check_changes(row["device"], ordinal)
                device.extend([n, k] for k in row["device"])
            state, pad = row["state"], row["previous_pad"]
            check_state(state, identity["version"])
            if endpoint is not None:
                if type(pad) is not list:
                    raise ValueError(f"missing pad at native journal boundary {n}")
                check_pads(pad, identity["version"])
                states.append(endpoint["state"])
                samples.append(pad)
            elif pad is not None:
                raise ValueError("unexpected pad at the initial native journal boundary")
            endpoint = dict(pad_count=n, state=state)
            digest.update(line)
    if not samples:
        raise ValueError(f"{path} has no confirmed game input")
    extra = dict(device=device) if audio else {}
    return dict(**identity, samples=samples, states=states, endpoint=endpoint, **extra,
                confirmed_prefix_sha256=digest.hexdigest(), discarded_tail_bytes=discarded)
