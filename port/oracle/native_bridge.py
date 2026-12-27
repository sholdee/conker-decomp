"""Drive physical port one from the next unread native sample and verify guest receipts."""
import struct

import live_movie
import orc


class GuestInput:
    def __init__(self, samples):
        self.samples = samples
        self.count = 0
        self.difference = None
        self.requests = []

    def physical_request(self, ordinal, callback):
        """Group port-one requests by the number of guest PADS already committed."""
        if not self.requests or self.requests[-1][0] != self.count:
            self.requests.append([self.count, ordinal, ordinal, callback, callback, 1])
        else:
            epoch = self.requests[-1]
            epoch[2], epoch[4] = ordinal, callback
            epoch[5] += 1
        return self.sample()

    def write_requests(self, path):
        with path.open("x") as output:
            output.write("guest_pads_consumed\tfirst_physical_poll\tlast_physical_poll\t"
                         "first_callback\tlast_callback\tport_one_requests\n")
            for epoch in self.requests:
                print(*epoch, sep="\t", file=output)

    def sample(self):
        # A speculative PIF read after EOF must never repeat the last held input.
        return self.samples[self.count] if self.count < len(self.samples) else [0, 0, 0]

    @property
    def done(self):
        return self.count >= len(self.samples)

    def consume(self, actual):
        expected = None
        if not self.done:
            buttons, x, y = self.sample()
            expected = [(buttons << 16) | ((x & 255) << 8) | (y & 255), 0, 0, 0, 0x08080800]
        self.count += 1
        if self.difference is None and actual != expected:
            self.difference = dict(pad=self.count, native=expected, original=actual)

    def observe(self, words):
        # drain() exposes only complete, committed ring records.
        offset = 0
        while offset < len(words):
            header = words[offset]
            end = offset + 1 + ((header >> 8) & 0xffff)
            if (header & 255) == orc.PADS:
                self.consume(words[offset + 1:end])
            offset = end


def bridge_report(native, decoded, columns, final, original_digest):
    fields = dict(level="level", checkpoint_spawn="gCheckpointSpawn",
                  frontend="gFrontEndState", cutscene="gCutsceneStates[0]")
    indices = {name: i for i, name in enumerate(columns)}
    guest = GuestInput(native["samples"])
    previous = None
    first_fields = {}
    action_intervals = []
    active_run = None
    first = None
    transitions = []
    prior_marker = None
    endpoint = native["endpoint"]
    state_counts = {}
    before_next_pad = {}
    for kind, _, p in decoded[2]:
        if kind == orc.PADS:
            guest.consume(p)
        elif kind == orc.STATE:
            state_counts[guest.count] = state_counts.get(guest.count, 0) + 1
            state = {key: p[3 + indices[name]] for key, name in fields.items()}
            state["player"] = [struct.unpack(">f", struct.pack(">I", p[3 + indices[f"player.{axis}pos"]]))[0]
                               for axis in "xyz"]
            previous = dict(pad_count=guest.count, logic=p[0], rendered=p[1], state=state)
            before_next_pad[guest.count] = previous
            marker = tuple(state[key] for key in fields)
            if marker != prior_marker:
                transitions.append(previous)
                prior_marker = marker

    for count, observation in before_next_pad.items():
        if count > len(native["samples"]):
            continue
        state = observation["state"]
        expected = (native["states"][count] if count < len(native["states"])
                    else endpoint["state"])
        for key, value in state.items():
            if value != expected[key] and key not in first_fields:
                first_fields[key] = dict(pad_count=count, logic=observation["logic"],
                                         rendered=observation["rendered"],
                                         native=expected[key], original=value)
        if 0 < count <= len(native["samples"]):
            pad = native["samples"][count - 1]
            if any(pad):
                if active_run is None or active_run["input"] != pad:
                    active_run = dict(input=pad, first=observation, native_first=expected)
                    action_intervals.append(active_run)
                active_run.update(last=observation, native_last=expected)
            else:
                active_run = None
        if first is None and state != expected:
            first = dict(**observation, native=expected)

    if not guest.done and guest.difference is None:
        guest.difference = dict(pad=guest.count + 1, native=guest.sample(), original=None)
    chronology = next((dict(pad_count=n, original_states=state_counts.get(n, 0))
                       for n in range(1, guest.count + 1) if state_counts.get(n, 0) != 1), None)
    observed = before_next_pad.get(endpoint["pad_count"])
    status = "missing"
    if observed is not None:
        status = "matched" if observed["state"] == endpoint["state"] else "different"
    return dict(endpoint_comparison=dict(status=status, original=observed), first_nonunit_state_interval=chronology, native_movie_sha256=native["movie_sha256"], physical_movie_sha256=original_digest,
                native_pad_count=len(native["samples"]), original_pad_count=guest.count,
                first_pad_difference=guest.difference, first_state_difference=first,
                first_difference_by_field=first_fields, action_intervals=action_intervals,
                state_comparison="Last original end-of-logic STATE in each pad interval against native snapshot before next pad",
                native_endpoint=endpoint, original_last_state=previous, original_landmarks=transitions,
                native_final_sha256=native["final_sha256"], original_final_sha256=live_movie.sha256(final))
