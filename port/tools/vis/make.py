"""Makes vis.bin (gl/vis.h) from the recordings of record.sh.

usage: make.py RECORDINGS vis.bin SET... [--check SET...]

A view is a room, cut and state of the room model, or a cutscene camera. For each view the file has the camera's bounds and the
parts of which nothing was seen (2) or only front faces (1). In play only (1) is used: "never seen" was wrong too often there.
--check: sets recorded with VIS=vis.bin, which was made without them; prints how often that file was wrong.
"""
import glob, struct, sys

OFTEN = 20      # frames in which a view or a part must have been recorded
BACK = 2        # back face pixels that still count as none
ROOM = 0.05     # how far outside the recorded bounds the camera may be
SCENE_ROOM = 1  # the same for cutscenes

recordings, out, sets = sys.argv[1], sys.argv[2], sys.argv[3:]
check = []
if '--check' in sets:
    i = sets.index('--check')
    sets, check = sets[:i], sets[i + 1:]

views, parts, scenes = {}, {}, {}   # key: [bounds, frames]; key: {part: [frames, front, back, pixels]}; key: room, in order


def widen(a, b):
    return [min(a[i], b[i]) if i < 3 else max(a[i], b[i]) for i in range(6)]


def add(key, part, frames, front, back, pixels):
    p = parts.setdefault(key, {}).setdefault(part, [0, 0, 0, 0])
    p[0] += frames
    p[1] = max(p[1], front)
    p[2] = max(p[2], back)
    p[3] += pixels


for s in sets:
    for f in sorted(glob.glob('%s/%s/*.txt' % (recordings, s))):
        for line in open(f):
            c = line.split()
            if len(c) == 9 and c[0] in 'KS':
                k, box, n = int(c[1], 16), [float(x) for x in c[2:8]], int(c[8])
                if c[0] == 'S':
                    scenes.setdefault(k, f[-8:-4])
                views[k] = [widen(views[k][0], box), views[k][1] + n] if k in views else [box, n]
            elif len(c) == 7 and c[0] == 'P':
                add(int(c[1], 16), int(c[2], 16) & ~3, int(c[3]), int(c[4]), int(c[5]), float(c[6]))

# A cut has two views: the camera as the cut's areas move it (odd key), and from anywhere in the room (even). The second has the first in it.
for k in [k for k in views if not k & 1 and k | 1 in views]:
    views[k] = [widen(views[k][0], views[k | 1][0]), views[k][1] + views[k | 1][1]]
    for n, p in parts.get(k | 1, {}).items():
        add(k, n, *p)


# Cutscenes: neighbours in time share one list (what holds in all of them) as long as it keeps nine tenths of what each could leave out.
def claims(k):
    return {n: (2 if p[1] <= 0 and p[2] <= 0 and not n & 8 else 1 if p[2] <= 0 else 0, p[3]) for n, p in parts.get(k, {}).items()}


def worth(claim, states):
    return sum(px * (1 if states.get(n, 0) == 2 else 0.4 if states.get(n, 0) else 0) for n, (_, px) in claim.items())


def common(keys):
    r = {}
    for k in keys:
        for n, (state, _) in claim[k].items():
            r[n] = min(r.get(n, 2), state)
    return r


claim, lists, group, own, room, shared = {}, {}, [], 0, None, ()


def close():
    if sum(views[k][1] for k in group) >= 4:
        for k in group:
            lists[k] = shared


for k in scenes:
    if k not in views:
        continue
    claim[k] = claims(k)
    mine = worth(claim[k], {n: state for n, (state, _) in claim[k].items()})
    r = common(group + [k])
    if group and (scenes[k] != room or len(group) >= 200 or sum(worth(claim[x], r) for x in group + [k]) < 0.9 * (own + mine)):
        close()
        group, own, r = [], 0, common([k])
    group.append(k)
    own += mine
    room = scenes[k]
    shared = tuple(sorted(n | state for n, state in r.items() if state))
close()

entries, names, at = [], [], {}


def entry(k, room, first, n):
    b = views[k][0]
    entries.append(struct.pack('<I6f2I', k, *[x - room for x in b[:3]], *[x + room for x in b[3:]], first, n))


for k in sorted(views):
    if k in scenes:
        e = lists.get(k)
        if e:
            if e not in at:
                at[e] = len(names)
                names += e
            entry(k, SCENE_ROOM, at[e], len(e))
        continue
    e = sorted(n | 1 for n, p in parts.get(k, {}).items() if p[0] >= OFTEN and p[2] <= BACK)
    if e and views[k][1] >= OFTEN:
        entry(k, ROOM, len(names), len(e))
        names += e
with open(out, 'wb') as f:
    f.write(struct.pack('<4I', 0x31535643, len(entries), len(names), 0) + b''.join(entries) + struct.pack('<%dI' % len(names), *names))
print('%d views, %d parts' % (len(entries), len(names)))

if check:
    left = known = frames = wrong = 0
    rooms = {}
    for s in check:
        for f in glob.glob('%s/%s/*.txt' % (recordings, s)):
            for line in open(f):
                c = line.split()
                if c[0] == 'C':
                    left, known, frames = left + int(c[1]), known + int(c[2]), frames + int(c[3])
                elif c[0] == 'E':
                    wrong += int(c[4])
                    r = rooms.setdefault(f[-8:-4], [0, 0, 0])
                    r[0], r[1], r[2] = r[0] + 1, r[1] + int(c[4]), max(r[2], int(c[5]))
    print('checked: view known in %d of %d frames; parts left out or without backs: %d, wrong: %d (%.4f %%)'
          % (known, frames, left, wrong, 100.0 * wrong / max(1, left)))
    for r in sorted(rooms, key=lambda r: -rooms[r][1])[:12]:
        print('  room %s: %d parts, %d times, at most %d pixels' % (r, *rooms[r]))
