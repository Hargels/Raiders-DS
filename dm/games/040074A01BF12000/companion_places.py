#!/usr/bin/env python3
"""Where each banana of the companion's table is (android/app/src/main/assets/companion/bananza.tsv), read from your own copy of the game.

Writes back into the table, for each B row, numbers and codes only: how it is got (KINDS below; the words shown for them are the app's own, BananzaHint.java), its place in its stage,
the stage when it is a room of its own, and the place of that room's door in the layer; for each C and G row its place. Nothing else of the game goes into the table.
The game's BananamondInfoList names every banana's stage and object; StageData/<stage> places the object; LevelInfo lists a layer's challenge rooms and battles in the order of their
doors' Index. C and G places are from Savetone's own list of world flags (trulyomega, MIT), by the save flag the rows already have.

Usage: companion_places.py <game>.nup <savetone index.html>"""
import collections, json, re, struct, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'dm/tools'))
import nup
TSV = ROOT / 'android/app/src/main/assets/companion/bananza.tsv'


def unzstd(b):
    import zstandard
    while b[:4] == b'\x28\xb5\x2f\xfd': b = zstandard.ZstdDecompressor().decompress(b, max_output_size=1 << 28)
    return b


def sarc(b):
    if b[:4] != b'SARC': raise ValueError('not a SARC')
    data, = struct.unpack_from('<I', b, 12); h, = struct.unpack_from('<H', b, 4); n, = struct.unpack_from('<H', b, h + 6); names = h + 12 + 16 * n + 8; out = {}
    for i in range(n):
        _, at, s, e = struct.unpack_from('<IIII', b, h + 12 + 16 * i); q = names + 4 * (at & 0xffffff); out[b[q:b.index(b'\0', q)].decode()] = b[data + s:data + e]
    return out


def byml(b):
    """A little-endian BYML of version 7 as Python values"""
    if b[:2] != b'YB': raise ValueError('not a BYML')
    ko, so, ro = struct.unpack_from('<III', b, 4); u32 = lambda o: struct.unpack_from('<I', b, o)[0]; seen = {}

    def table(o):
        r = []
        for i in range(u32(o) >> 8 if o else 0): q = o + u32(o + 4 + 4 * i); r.append(b[q:b.index(b'\0', q)].decode('utf8', 'replace'))
        return r
    keys, strings = table(ko), table(so)

    def value(t, v):
        if t == 0xa0: return strings[v]
        if t == 0xd0: return bool(v)
        if t == 0xd1: return struct.unpack('<i', struct.pack('<I', v))[0]
        if t == 0xd2: return struct.unpack('<f', struct.pack('<I', v))[0]
        if t == 0xd3: return v
        if t in (0xd4, 0xd5, 0xd6): return struct.unpack_from({0xd4: '<q', 0xd5: '<Q', 0xd6: '<d'}[t], b, v)[0]
        if t in (0xc0, 0xc1): return node(v)
        return None   # (null, binary data, hash tables: not used here)

    def node(o):
        if o not in seen:
            n = u32(o) >> 8
            if b[o] == 0xc0: q = o + 4 + (n + 3 & ~3); seen[o] = [value(b[o + 4 + i], u32(q + 4 * i)) for i in range(n)]
            else: seen[o] = {keys[u32(o + 4 + 8 * i) & 0xffffff]: value(b[o + 7 + 8 * i], u32(o + 8 + 8 * i)) for i in range(n)}
        return seen[o]
    return node(ro)


def msbt(b):
    p, labels, texts = 0x20, {}, []
    for _ in range(struct.unpack_from('<H', b, 14)[0]):
        tag, size, d = b[p:p + 4], struct.unpack_from('<I', b, p + 4)[0], p + 16
        if tag == b'LBL1':
            for i in range(struct.unpack_from('<I', b, d)[0]):
                k, o = struct.unpack_from('<II', b, d + 4 + 8 * i); q = d + o
                for _ in range(k): n = b[q]; labels[b[q + 1:q + 1 + n].decode()] = struct.unpack_from('<I', b, q + 1 + n)[0]; q += 5 + n
        elif tag == b'TXT2':
            n = struct.unpack_from('<I', b, d)[0]; at = [struct.unpack_from('<I', b, d + 4 + 4 * i)[0] for i in range(n)] + [size]
            texts = [b[d + at[i]:d + at[i + 1]].decode('utf-16-le', 'replace').split('\0')[0] for i in range(n)]
        p = d + (size + 15 & ~15)
    return {k: texts[v] for k, v in labels.items()}


# What holds the banana (the object that links to it, the link) -> the kind; the rest by the object itself
KINDS = {('TimerBreaker', 'Bananamond'): 'smash', ('Npc2KongTalkerCrankyKong', 'BananamondSub'): 'cranky', ('Npc2VoxelBreakAchievement', 'BananamondSub'): 'stats',
         ('YocchiController', 'Bananamond'): 'frag1', ('YocchiController', 'BananamondBonus'): 'frag3', ('VoxelNpcHideGameWatcher', 'Bananamond'): 'hide',
         ('GrowNpc', 'Bananamond0'): 'grow1', ('GrowNpc', 'Bananamond1'): 'grow2', ('GrowNpc', 'Bananamond2'): 'grow3', ('Npc2VoxelQuizChan', 'BananamondSub'): 'quiz',
         ('Npc2VoxelTalkerDefault', 'BananamondSub'): 'outfit', ('Npc2VoxelSunbath', 'BananamondSub'): 'light', ('ContinuousBattleWatcher', 'Bananamond'): 'fights',
         ('NpcRaceReception', 'BananamondSub'): 'race', ('CollectChipWatcher', 'BananamondSub'): 'balloons', ('MinecartBoss', 'BananamondSub'): 'cart', ('Npc2VoxelAmiibo', 'BananamondSub'): 'fossils',
         ('Npc2VoxelTalkerSoundA', 'BananamondSub'): 'music', ('SoundMainSpeaker', 'Banana1'): 'music', ('SoundMainSpeaker', 'Banana2'): 'music', ('SoundMainSpeaker', 'Banana3'): 'music',
         ('Npc2KongTalkerPoppyKong', 'BananamondSub'): 'gift', ('Npc2KongTalkerBossKong', 'BananamondSub'): 'gift', ('VoxelPartsBrokenRateChecker', 'Bananamond'): 'wreck',
         ('VoxelPartsBrokenRateChecker', 'BananamondBonus'): 'wreckfast', ('ChallengeCourseSetting', 'Bananamond'): 'goal', ('ChallengeCourseSetting', 'BananamondBonus'): 'goalfast',
         ('ChallengeCourseSettingIceDigLeading', 'Bananamond'): 'deliver', ('ChallengeCourseSettingIceDigLeading', 'BananamondBonus'): 'deliverfast', ('MeltLevelRisingModel00', 'ConnectedBananamond'): 'story'}


def main(game, savetone):
    n = nup.Nup(game); pkg = max((p for p in n.packages if p.kind == nup.UPDATE), key=lambda p: p.version)

    def walk(k, at):
        for name, kid in n.children(k): yield from walk(kid, at + name + '/') if n.is_dir(kid) else ((at + name, kid),)
    files = dict(walk(pkg.romfs, '')); read = lambda path: sarc(unzstd(n.read(files[path])))
    names, info = read(next(p for p in files if p.startswith('Mals/USen.'))), read('BananamondInfoList.alsarc.zs')
    level = {k.split('.')[0]: byml(v) for k, v in read('LevelInfo.alsarc.zs').items() if '__LevelInfo' in k}
    stage = lambda p: p.split('/')[-1].split('.')[0]
    rows = [l.split('\t') for l in TSV.read_text(encoding='utf8').splitlines()]; layers = [r[1] for r in rows if r[0] == 'L']
    gems = collections.defaultdict(list); said = {}
    for k, v in info.items():
        lay = k.split('.')[0]
        for e in byml(v)['Bananamond'] if lay in layers else ():
            if not e.get('ObjId'): continue
            m = e['Mstxt'].replace('.mstxt', '.msbt'); said.setdefault(m, None) or said.update({m: msbt(names[m])})
            gems[lay].append(dict(stage=e['Stage'], id=e['ObjId'], name=said[m][e['Label']], late=e.get('IsOpenAfterClear')))
    stages = {}

    def objects(st):
        """Every object of a stage: (scenario, its holder, the link, the object)"""
        if st not in stages:
            out = []

            def visit(o, holder, link, sc):
                out.append((sc, holder, link, o))
                for k, l in (o.get('Links') or {}).items():
                    for q in l: visit(q, o, k, sc)
            for sc, y in enumerate(byml(read(f'StageData/{st}.alsarc.zs')[st + '.byml'])):
                for l in y.values():
                    for o in l if isinstance(l, list) else ():
                        if isinstance(o, dict): visit(o, None, None, sc)
            stages[st] = out
        return stages[st]
    at = lambda o: ','.join(str(round(o['Translate'][a])) for a in 'XYZ'); flat = lambda s: s.replace('\u2019', "'").replace('\u2018', "'").replace('\xa0', ' ')

    def door(lay, st):
        L = level[lay]; kind, i = None, None
        for key, obj in (('ChallengeCourseList', 'DoorChallengeCourse'), ('BattleStageList', 'RandomShelter')):
            l = [stage(p) for p in L.get(key) or []]
            if st in l: kind, i = obj, l.index(st)
        if st.startswith('Rush'): kind = 'DoorBattleRush'
        for _, _, _, o in objects(lay + 'LevelStage') if kind else ():
            if o.get('ObjectName') == kind and (i is None or (o.get('Index') == i and not o.get('IsDummy'))): return at(o), o.get('PlayerPowerUpStyleType') or 'Default'
        return None, None

    def row(lay, g):
        own = g['stage'] == lay + 'LevelStage'; hits = [(h, k, o) for _, h, k, o in objects(g['stage']) if o.get('Id') == g['id'] and 'Translate' in o]
        o = hits[0][2]; held = [(h['ObjectName'], k) for h, k, _ in hits if h]; links = {k for _, _, q in hits for k, l in (q.get('Links') or {}).items() if l}
        kind = next((KINDS[x] for x in held if x in KINDS), None); teller = next((h['ObjectName'] for h, k, _ in hits if h and k == 'HintBananamondSub'), None)
        if not kind:
            kind = 'boss' if o['ObjectName'] == 'BananamondBoss' else 'story' if o['ObjectName'] == 'Bananamond' else 'buried' if o.get('IsUnderGround') else 'void' if 'VoidSwitchSave' in links else 'hangs' if o['ObjectName'] == 'BananamondSubHang' else 'free'
        if teller and kind in ('free', 'buried', 'hangs'): kind += '+told'
        if g['late']: kind += '+late'   # it opens after the story
        if own: return [kind, at(o)]
        d, style = door(lay, g['stage']); room = 'trial' if 'Trial' in g['stage'] else 'rush' if g['stage'].startswith('Rush') else 'battle' if g['stage'].startswith('Versus') else 'room'
        return [f'{room}:{kind}' + (f':{style}' if style and style != 'Default' else ''), at(o), g['stage'], d or '-']
    text = Path(savetone).read_text(encoding='utf8'); i = text.index('WORLD=['); world = {w[0]: w for w in json.loads(text[i + 6:text.index('];', i) + 1])}
    out, lost, layer = [], [], 0
    left = {l: list(v) for l, v in gems.items()}; bs = [r for r in rows if r[0] == 'B' and r[3][0] != 'x']
    pair = {}
    for r in bs:
        lay = layers[int(r[1])]; g = [x for x in left[lay] if flat(x['name']) == flat(r[5])]
        if len(g) == 1: pair[id(r)] = g[0]; left[lay].remove(g[0])
    for r in bs:   # names the table had wrong: the layer's only ones left, in order
        if id(r) not in pair: lay = layers[int(r[1])]; pair[id(r)] = left[lay].pop(0); lost.append((r[5], flat(pair[id(r)]['name']))); r[5] = flat(pair[id(r)]['name'])
    for r in rows:
        if r[0] == 'B': r = r[:6] + (row(layers[int(r[1])], pair[id(r)]) if id(r) in pair else ['shop'])
        elif r[0] in 'CG' and len(r[0]) == 1: w = world.get(r[2]); r = r[:4] + ([','.join(map(str, w[3:6]))] if w else [])
        out.append('\t'.join(r))
    TSV.write_text('\n'.join(out) + '\n', encoding='utf8'); print(f'{len(bs)} bananas placed; names put right: {lost}; left over: {sum(map(len, left.values()))}')


if __name__ == '__main__': main(*sys.argv[1:3])
