"""Extract only numeric geometry/timing from a local FLOOR prototype, never its text."""
import json
import os
import sys
from tempfile import NamedTemporaryFile
from pathlib import Path

KINDS = ('goal', 'spawn', 'report', 'chat', 'harness', 'call', 'result', 'usage', 'compact', 'thinking')


def project(events):
    rows = []
    start = events[0]['at']
    for e in events:
        stamp, agent, tier = e['at'], e['a'], e['t']
        size = e.get('size', len(e.get('body', '')))
        if any(type(v) is not int for v in (stamp, agent, tier, size)):
            raise ValueError('non-numeric replay field')
        offset = stamp - start
        if not (0 <= offset <= 86400000 and 1 <= agent <= 89 and 1 <= tier <= 4 and 0 <= size <= 2**31-1):
            raise ValueError('out of range')
        if rows and offset < rows[-1][0]:
            raise ValueError('unordered replay')
        rows.append((offset, agent, tier, KINDS.index(e['k']), size, int(e.get('failed') is True)))
    return rows


def validate(rows):
    if (len({r[1] for r in rows}) != 89 or sum(r[3] == 1 for r in rows) != 88 or
            sum(r[5] for r in rows) != 333 or len(rows)-len({r[0] for r in rows}) != 12183 or
            [sum(r[2] <= i for r in rows) for i in range(1, 5)] != [178, 609, 19704, 24933] or
            rows[-1][1:4] != (1, 1, 2)):
        raise ValueError('not the complete expected FLOOR workload')


if __name__ == '__main__':
    raw = Path(sys.argv[1]).read_bytes().split(b'<script id="data" type="application/json">', 1)[1]
    rows = project(json.loads(raw.split(b'</script>', 1)[0])['events'])
    validate(rows)
    output = Path(__file__).resolve().parents[1] / 'build/floor-replay.inc'
    output.parent.mkdir(exist_ok=True)
    # Do not follow a stale symlink or leave a partially written include.
    with NamedTemporaryFile('w', dir=output.parent, encoding='ascii', delete=False) as temp:
        temp.writelines('{%d,%d,%d,%d,%d,%d},\n' % r for r in rows)
    os.replace(temp.name, output)
    print(f'{len(rows)} numeric rows: {output}')
