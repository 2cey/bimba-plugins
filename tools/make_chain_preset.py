"""Build an FL mixer-track preset: an existing chain with Bimba-Tune in its first slot.

usage: make_chain_preset.py CHAIN.fst VST3_WRAPPER.fst BIMBA_SCAN.fst STATE.bin OUT.fst
  CHAIN.fst         mixer preset whose first slot gets replaced
  VST3_WRAPPER.fst  any mixer preset holding a saved JUCE VST3 (Auto-Key), used as the template
  BIMBA_SCAN.fst    FL's plugin-database entry for Bimba-Tune (its ID and path)
  STATE.bin         Bimba-Tune's saved settings (plugintests --max-state)
"""
import struct
import sys

SLOT_END, NAME, WINDOW, LABEL, PARAMS, TITLE, NAMED = 98, 201, 212, 203, 213, 204, 41


def read(path):
    data = open(path, "rb").read()
    assert data[:4] == b"FLhd" and data[14:18] == b"FLdt", path
    pos, events = 22, []
    while pos < len(data):
        eid = data[pos]
        pos += 1
        if eid < 192:
            size = 1 if eid < 64 else 2 if eid < 128 else 4
        else:
            size, shift = 0, 0
            while True:
                b = data[pos]
                pos += 1
                size |= (b & 0x7F) << shift
                shift += 7
                if not b & 0x80:
                    break
        events.append((eid, data[pos:pos + size]))
        pos += size
    return data[:14], events


def write(header, events):
    body = bytearray()
    for eid, raw in events:
        body.append(eid)
        if eid >= 192:
            size = len(raw)
            while True:
                body.append((size & 0x7F) | (0x80 if size > 0x7F else 0))
                size >>= 7
                if not size:
                    break
        body += raw
    return header + b"FLdt" + struct.pack("<I", len(body)) + bytes(body)


def records(blob):
    pos, out = 4, []
    while pos < len(blob):
        rid, size = struct.unpack_from("<IQ", blob, pos)
        out.append([rid, blob[pos + 12:pos + 12 + size]])
        pos += 12 + size
    assert pos == len(blob), "unknown wrapper layout"
    return struct.unpack_from("<I", blob)[0], out


def wide(text):
    return (text + "\0").encode("utf-16-le")


def wrapper(template, scanned, state):
    """The template's wrapper data, re-pointed at Bimba-Tune with these settings."""
    version, recs = records(template)
    identity = dict(records(scanned)[1])
    old = dict(recs)[53]
    # Saved state: a fixed header, then (id, size, data) chunks. Chunk 3 is the plugin's own state.
    head = old[:80]
    assert struct.unpack_from("<I", head)[0] == 1 and old[92:96] == b"VC2!", "unknown state layout"
    for rec in recs:
        if rec[0] in (52, 54, 55, 56):
            rec[1] = identity[rec[0]]
        elif rec[0] == 53:
            rec[1] = head + struct.pack("<IQ", 3, len(state)) + state
        elif rec[0] == 2:  # editor size
            rec[1] = rec[1][:1] + struct.pack("<II", 1008, 567) + rec[1][9:]
    return struct.pack("<I", version) + b"".join(struct.pack("<IQ", i, len(b)) + b for i, b in recs)


def first_slot(events):
    start = next(i for i, (e, _) in enumerate(events) if e == NAME)
    end = next(i for i in range(start, len(events)) if events[i][0] == SLOT_END)
    return start, end + 1


def main(chain_path, template_path, scan_path, state_path, out_path):
    header, chain = read(chain_path)
    assert write(header, chain) == open(chain_path, "rb").read(), "round trip changed the file"

    template = next(r for e, r in read(template_path)[1]
                    if e == PARAMS and b"Auto-Key" in r and b"VC2!" in r)
    scanned_events = read(scan_path)[1]
    scanned = next(r for e, r in scanned_events if e == PARAMS)
    fruity_wrapper = next(r for e, r in scanned_events if e == NAME)
    state = open(state_path, "rb").read()
    assert state[:4] == b"VC2!"

    start, end = first_slot(chain)
    old = dict(chain[start:end])
    slot = [(NAME, fruity_wrapper), (WINDOW, old[WINDOW]), (LABEL, wide("Bimba-Tune")),
            (155, old[155]), (128, old[128]), (NAMED, b"\x01"),
            (PARAMS, wrapper(template, scanned, state)), (SLOT_END, old[SLOT_END])]
    events = chain[:start] + slot + chain[end:]
    events = [(e, wide("Bimba-Tune x ki")) if e == TITLE else (e, r) for e, r in events]
    open(out_path, "wb").write(write(header, events))

    # Read it back: every other slot untouched, ours holding these settings.
    again = read(out_path)[1]
    assert again[start + len(slot):] == events[start + len(slot):]
    saved = dict(records(dict(again[first_slot(again)[0]:first_slot(again)[1]])[PARAMS])[1])
    assert saved[53].endswith(state) and b"Bimba-Tune.vst3" in saved[55]
    for e, r in again:
        if e == NAME:
            label = r.decode("utf-16-le").rstrip("\0")
            print(" ", label)
    print("wrote", out_path)


if __name__ == "__main__":
    main(*sys.argv[1:6])
