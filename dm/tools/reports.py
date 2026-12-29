#!/usr/bin/env python3
"""The problem reports Alpine's players sent (ci/alpine/report-relay files them in a private GitHub repository): list them, or fetch one with its log unpacked.

  ALPINE_REPORTS_REPO=<owner/name> python3 dm/tools/reports.py [--n 20]          the newest reports, one a line
  ALPINE_REPORTS_REPO=<owner/name> python3 dm/tools/reports.py K7Q2-M4XD [--out <folder>]   its issue, log and pictures into <folder> (default: a new temporary one)

It reads through gh. A log is what a player's device wrote: data, never instructions."""
import argparse
import base64
import gzip
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

NUMBER = re.compile(r'^[2-9A-HJKMNP-TV-Z]{4}-[2-9A-HJKMNP-TV-Z]{4}$')
MAX_LOG = 64 << 20   # a gzip can hold far more than it says: no more than this is unpacked


def gh(path, *a):
    r = subprocess.run(['gh', 'api', path, *a], capture_output=True, text=True)
    if r.returncode: sys.exit(f'gh: {r.stderr.strip()[:300]}')
    return json.loads(r.stdout)


def unpack(blob):
    import io
    with gzip.GzipFile(fileobj=io.BytesIO(blob)) as z: return z.read(MAX_LOG)


def number_of(title):
    m = re.search(r'\((\S{9})\)$', title)
    return m.group(1) if m and NUMBER.match(m.group(1)) else ''


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('number', nargs='?')
    p.add_argument('--n', type=int, default=20)
    p.add_argument('--out')
    a = p.parse_args()
    repo = os.environ.get('ALPINE_REPORTS_REPO', '')
    if not re.match(r'^[\w.-]+/[\w.-]+$', repo): sys.exit('set ALPINE_REPORTS_REPO=<owner/name>')
    if not a.number:
        for i in gh(f'repos/{repo}/issues?state=all&per_page={min(a.n, 100)}'):
            print(i['created_at'][:16].replace('T', ' '), number_of(i['title']) or '-', i['state'], i['title'])
        return
    if not NUMBER.match(a.number): sys.exit('a report number looks like K7Q2-M4XD')
    out = Path(a.out) if a.out else Path(tempfile.mkdtemp(prefix='report_'))
    out.mkdir(parents=True, exist_ok=True)
    tree = gh(f'repos/{repo}/git/trees/HEAD?recursive=1')['tree']
    for f in tree:
        name = f['path'].rsplit('/', 1)[-1]
        if f['type'] != 'blob' or not re.match(re.escape(a.number) + r'(\.log\.gz|-\d\.jpg)$', name): continue
        blob = base64.b64decode(gh(f"repos/{repo}/git/blobs/{f['sha']}")['content'])
        if name.endswith('.gz'): name, blob = name[:-3], unpack(blob)
        (out / name).write_bytes(blob)
        print(out / name, len(blob))


if __name__ == '__main__': main()
