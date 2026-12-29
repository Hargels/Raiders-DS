#!/usr/bin/env python3
"""Prewarm lists of the Vulkan replay (dm/gfx/vk_android/vka_pwlist.h): the pipeline keys a run made, which the next start makes ahead on background threads.

A profile's seed list, dm/games/<id>/vk_prewarm.bin, is compiled into the Android host (dm/games/game.py seed) and gives a first start the keys of our own runs, so the
pipelines of the game's first scenes are made while it plays its logos and menus instead of all at once at its first 3D frame. It is made from the <cache>.keys files
that phone runs of the current host write beside their pipeline cache (DM_VK_PCACHE=<file> writes <file>.keys), one run per driver (the system driver and Turnip may
take different vertex input paths, so their keys differ), the earliest-needed keys first.

Usage:
  vk_prewarm.py show <list>...                      counts by kind, the header's key layout
  vk_prewarm.py merge -o <out> <list>...            the records of every list, each once, in the order of the first list, then the keys the next ones add
  vk_prewarm.py starter <id> <build> <list>...      the profile's starter table dm/games/<id>/vk_starter.tsv (made into the driver's disk cache at a first start, not kept)
  vk_prewarm.py recipes <id> <build> <list>...      the profile's dm/games/<id>/vk_prewarm.tsv in the starter table's form: made ahead at every start like the device's own list
  vk_prewarm.py seed <id> <list>...                 merge into the profile's dm/games/<id>/vk_prewarm.bin (replaced), then show it
A list of another key layout than the first is refused (exit 1): every list must come from the same host build. After a change to vka_gkey (vka_gkey.h) the profiles'
seeds no longer load (the host logs a [RED] line; dm/host/tests t_android_pwlist fails): make them again from runs of the new host.
"""
import re
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
MAGIC1, MAGIC2 = b'NXVKPW1\0', b'NXVKPW2\0'
HDR1, HDR2 = struct.Struct('<8sII'), struct.Struct('<8sIIII')   # pwhdr, pwhdr2
REC = struct.Struct('<BBBBI5Q')                                  # pwrec: kind, bad, inst[2], klen, key[5]
KINDS = {0: 'vertex', 1: 'compute', 2: 'mesh'}


class Error(Exception):
    pass


def parse(data, name='list'):
    """(gkey_size, layout, [(record bytes with bad zeroed, kind)]) of a list's bytes"""
    if data[:8] == MAGIC2 and len(data) >= HDR2.size:
        _, gsz, n, layout, _ = HDR2.unpack_from(data); o = HDR2.size
    elif data[:8] == MAGIC1 and len(data) >= HDR1.size:
        _, gsz, n = HDR1.unpack_from(data); layout = None; o = HDR1.size
    else:
        raise Error(f'{name}: not a prewarm list (NXVKPW1 / NXVKPW2)')
    recs = []
    for index in range(n):   # a bad record still counts towards the header's total.
        if o + REC.size > len(data):
            raise Error(f'{name}: missing or incomplete header for record {index + 1} of {n}')
        kind, bad, i0, i1, klen, *keys = REC.unpack_from(data, o)
        size = REC.size + ((klen + 7) & ~7)
        if klen > gsz or o + size > len(data):
            raise Error(f'{name}: record {index} runs past the file')
        if not bad:   # retained records already have a zero bad flag.
            recs.append((bytes(data[o:o + size]), kind))
        o += size
    return gsz, layout, recs


def merge(lists):
    """[(name, bytes)] → one list's bytes (NXVKPW2): every record once, in first-seen order"""
    if not lists:
        raise Error('no list given')
    gsz0 = layout0 = None; seen = set(); out = []
    for name, data in lists:
        gsz, layout, recs = parse(data, name)
        if layout is None:
            raise Error(f'{name}: an NXVKPW1 list has no key layout fingerprint: take a list written by a current host')
        if gsz0 is None:
            gsz0, layout0 = gsz, layout
        elif (gsz, layout) != (gsz0, layout0):
            raise Error(f'{name}: key layout {layout:08x} (size {gsz}) is not the first list\'s {layout0:08x} (size {gsz0}): lists of different host builds')
        for rec, _ in recs:
            if rec not in seen:
                seen.add(rec); out.append(rec)
    return HDR2.pack(MAGIC2, gsz0, len(out), layout0, 0) + b''.join(out)


# The TSV represents only plain compute and vertex/pixel[/geometry] pipelines.
# Sparse fields name vka_gkey members, in little endian for the Android host.
STATE_FIELDS = {
    'cfmt0': (0, 'I'), 'cfmt1': (4, 'I'), 'dfmt': (32, 'I'), 'sfmt': (36, 'I'),
    'ncolor': (40, 'B'), 'samples': (41, 'B'), 'topo': (42, 'B'), 'depth_clamp': (44, 'B'),
    'gl_depth': (48, 'B'), 'vin_u': (52, 'I'), 'tex_u4': (96, 'Q'), 'vin_static': (208, 'I'),
}
for attachment in range(2):
    for index, field in enumerate(('en', 'src', 'dst', 'op', 'srca', 'dsta', 'opa', 'mask')):
        STATE_FIELDS[f'att{attachment}.{field}'] = (144 + attachment * 8 + index, 'B')
# The rest of vka_gkey's first 212 bytes (2.0.744: Donkey Kong Bananza draws into three and more colour targets)
STATE_FIELDS.update({f'cfmt{i}': (4 * i, 'I') for i in range(2, 8)})
STATE_FIELDS.update({'poly_mode': (43, 'B'), 'a2c': (45, 'B'), 'logic_en': (46, 'B'), 'logic_op': (47, 'B'), 'fs_variant': (49, 'B'), 'alpha_func': (50, 'B'), 'gs_fx': (51, 'B'), 'vin_s': (56, 'I')})
STATE_FIELDS.update({f'tex_u{i}': (64 + 8 * i, 'Q') for i in range(4)} | {f'tex_s{i}': (104 + 8 * i, 'Q') for i in range(5)})
STATE_FIELDS.update({f'att{a}.{f}': (144 + a * 8 + i, 'B') for a in range(2, 8) for i, f in enumerate(('en', 'src', 'dst', 'op', 'srca', 'dsta', 'opa', 'mask'))})


def recipe_state(fields):
    state = bytearray(992)
    for field in fields:
        name, value = field.split('=')
        offset, fmt = STATE_FIELDS[name]
        struct.pack_into('<' + fmt, state, offset, int(value))
    return bytes(state if state[208] else state[:212])


def recipe_keys(shader_map):
    keys = {}
    for line in shader_map.read_text(encoding='utf-8').splitlines():
        row = line.split('\t', 4)
        if len(row) >= 4 and row[2] in ('vertex', 'pixel', 'geometry', 'compute'):
            keys[row[3]] = row[2]
    return keys


def recipe_list(profile, path):
    """Compile the reviewable build-specific recipes, checking shader keys and stages."""
    keys = recipe_keys(profile.table('shader_map.tsv'))
    states, records, modules = {}, {}, {}
    for i, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if not line or line.startswith('#'):
            continue
        kind, *args = line.split('\t')
        try:
            if kind == 'build' and not modules:
                version, *ids = args
                modules = dict(pair.split('=') for pair in ids)
                expected = profile.builds()[version].copy()
                del expected['display']
                if modules != expected or 'main' not in modules or any(
                        not re.fullmatch(r'[a-zA-Z0-9_]+', m) or not re.fullmatch(r'[0-9a-f]{32}', b)
                        for m, b in modules.items()):
                    raise ValueError('capture does not match the registered modules')
                continue
            if kind == 'state' and args[0] not in states:
                states[args[0]] = recipe_state(args[1:])
                continue
            if kind == 'compute' and len(args) == 1:
                stages, body = ['compute'], b''
            elif kind == 'draw' and len(args) in (3, 4):
                body = states[args.pop(0)]
                stages = ['vertex', 'pixel', 'geometry'][:len(args)]
            else:
                raise ValueError('unknown or malformed recipe')
            if [keys[k] for k in args] != stages:
                raise ValueError('shader stage mismatch')
            slots = [int(k, 16) for k in args] + [0] * (5 - len(args))
            record = REC.pack(int(kind == 'compute'), 0, 0, 0, len(body), *slots)
            records[record + body + bytes(-len(body) % 8)] = None
        except (ValueError, KeyError, IndexError, struct.error) as e:
            raise ValueError(f'{path}:{i}: invalid pipeline recipe: {e}') from e
    if not modules or not records:
        raise ValueError(f'{path}: expected a build and pipeline recipes')
    return modules, HDR2.pack(MAGIC2, 992, len(records), 0x3710792d, 0) + b''.join(records)


STARTER = struct.Struct('<8sIIII')   # vka_starter.h sthdr


def starter_bytes(modules, data):
    """A recipe list (recipe_list) as the compact starter list of vka_starter.h: the states once, then 32 bytes a record, in the list's order"""
    _, layout, recs = parse(data, 'starter')
    states, out, body_len = {}, [], 212
    for rec, kind in recs:
        *_, klen, k0, k1, k2, k3, k4 = REC.unpack_from(rec)
        if k3 or k4 or klen not in (0, body_len):
            raise Error('starter: a record with tessellation or static vertex input')
        body = rec[REC.size:REC.size + klen]
        s = 0xffffffff if kind == 1 else states.setdefault(body, len(states))
        out.append(struct.pack('<II3Q', s, 0, k0, k1, k2))
    return STARTER.pack(b'NXSTART1', len(states), len(out), body_len, layout) + b''.join(b + bytes(-len(b) % 8) for b in states) + b''.join(out)


def starter_table(profile, version, lists, skip, what='The starter list (vka_starter.h)', by='starter'):
    """The text of vk_starter.tsv from phone runs' .keys lists: what the format holds and the shader map knows, not in skip (a recipe table), those in every list first, then the
    most recently used first (a list runs from the longest unused to the most recently used)"""
    keys = recipe_keys(profile.table('shader_map.tsv'))
    have = {r for r, _ in parse(recipe_list(profile, skip)[1])[2]} if skip and skip.is_file() else set()
    parsed = [[r for r, _ in parse(d, n)[2]] for n, d in lists]
    order, seen = [], set()
    for recs in parsed:
        order += [r for r in reversed(recs) if r not in seen and not seen.add(r)]
    sets = [set(p) for p in parsed]
    order.sort(key=lambda r: not all(r in s for s in sets))
    states, L, n = {}, [], 0
    for rec in order:
        kind, _, i0, i1, klen, *k = REC.unpack_from(rec)
        body = rec[REC.size:REC.size + klen]
        ks = [f'{x:016x}' for x in k]
        if rec in have or i0 or i1 or k[3] or k[4]:
            continue
        if kind == 1 and not klen and keys.get(ks[0]) == 'compute':
            L.append(f'compute\t{ks[0]}'); n += 1; continue
        stages = ['vertex', 'pixel', 'geometry'][:3 if k[2] else 2]
        if kind != 0 or klen != 212 or [keys.get(x) for x in ks[:len(stages)]] != stages:
            continue
        fields = [f'{name}={v}' for name, (o, fmt) in STATE_FIELDS.items() if o < 212 and (v := struct.unpack_from('<' + fmt, body, o)[0])]
        if recipe_state(fields) != body:
            continue
        if body not in states:
            states[body] = len(states) + 1
            L.append('\t'.join(['state', str(states[body]), *fields]))
        L.append('\t'.join(['draw', str(states[body]), *ks[:len(stages)]])); n += 1
    b = profile.builds()[version].copy(); b.pop('display', None)
    head = ['# SPDX-License-Identifier: GPL-3.0-or-later',
            f'# {what}: pipelines met in play on an AYN Thor Max, made with dm/tools/vk_prewarm.py {by}. Shader library keys and Vulkan state, no code.',
            f'# {n} records, the most useful first. Columns: state (named vka_gkey fields); draw: state, vertex, pixel, geometry; compute: shader.', '\t'.join(['build', version, *(f'{m}={i}' for m, i in b.items())])]
    return '\n'.join(head + L) + '\n'


def show(name, data):
    gsz, layout, recs = parse(data, name)
    by = {}
    for _, k in recs:
        by[KINDS.get(k, f'kind {k}')] = by.get(KINDS.get(k, f'kind {k}'), 0) + 1
    lay = f'{layout:08x}' if layout is not None else 'none (NXVKPW1)'
    return f'{name}: {len(recs)} keys ({", ".join(f"{v} {k}" for k, v in sorted(by.items())) or "none"}), key size {gsz}, layout {lay}, {len(data)} bytes'


def main(argv):
    a = argv[1:]
    try:
        if len(a) >= 2 and a[0] == 'show':
            for p in a[1:]:
                print(show(p, Path(p).read_bytes()))
        elif len(a) >= 4 and a[0] == 'merge' and a[1] == '-o':
            out = Path(a[2]); data = merge([(p, Path(p).read_bytes()) for p in a[3:]])
            tmp = out.with_name(out.name + '.tmp'); tmp.write_bytes(data); tmp.replace(out); print(show(str(out), data))
        elif len(a) >= 3 and a[0] == 'seed':
            sys.path.insert(0, str(REPO / 'dm/games')); import game
            out = game.load(a[1]).dir / game.SEED; data = merge([(p, Path(p).read_bytes()) for p in a[2:]])
            tmp = out.with_name(out.name + '.tmp'); tmp.write_bytes(data); tmp.replace(out); print(show(str(out), data))
        elif len(a) >= 4 and a[0] == 'starter':
            sys.path.insert(0, str(REPO / 'dm/games')); import game
            g = game.load(a[1]); out = g.dir / 'vk_starter.tsv'
            text = starter_table(g, a[2], [(p, Path(p).read_bytes()) for p in a[3:]], g.dir / 'vk_prewarm.tsv')
            tmp = out.with_name(out.name + '.tmp'); tmp.write_text(text, encoding='utf-8'); tmp.replace(out); print(text.splitlines()[2])
        elif len(a) >= 4 and a[0] == 'recipes':
            sys.path.insert(0, str(REPO / 'dm/games')); import game
            g = game.load(a[1]); out = g.dir / 'vk_prewarm.tsv'
            text = starter_table(g, a[2], [(p, Path(p).read_bytes()) for p in a[3:]], None, 'Pipeline recipes (vka_pso.c pw_build_recipes)', 'recipes')
            tmp = out.with_name(out.name + '.tmp'); tmp.write_text(text, encoding='utf-8'); tmp.replace(out); print(text.splitlines()[2])
        else:
            print(__doc__, file=sys.stderr); return 1
    except (Error, OSError) as e:
        print(f'vk_prewarm.py: {e}', file=sys.stderr); return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
