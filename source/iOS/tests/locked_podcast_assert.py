#!/usr/bin/env python3
"""Verify a real locked queue run using redacted REC fixture /inspect exports.

Save the initial queue as 03-rec-queued.json, then export locked-NN.json every
two seconds without waking the display. Take 13-rec-completed.json before
unlocking. These assertions do not establish that the guest was locked:
capture separate screen-off/lock-screen evidence and record how it was locked.
"""
import argparse
import json
from pathlib import Path


def episodes(path, first, second):
    rows = json.loads(path.read_text())['episodes']
    return tuple(next(ep for ep in rows if ep['title'] == title)
                 for title in (first, second))


def completed(ep):
    return ep['read'] and ep['completedAt'] > 0 and ep['positionMs'] == 0


# @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
def check(directory, first, second):
    before = episodes(directory / '03-rec-queued.json', first, second)
    assert before[0]['published'] < before[1]['published']
    for ep in before:
        assert not ep['read'] and ep['positionMs'] == ep['listenedAt'] == ep['completedAt'] == 0
    locked = [episodes(p, first, second) for p in sorted(directory.glob('locked-*.json'))]
    before_handoff = [(left, right) for left, right in locked if not completed(left)]
    # The two short fixture episodes report listens, never resume positions.
    assert all(ep['positionMs'] == 0 for pair in locked for ep in pair)
    assert any(left['listenedAt'] > 0 and not left['read']
               for left, _ in before_handoff), 'first episode did not start while locked'
    assert all(not right['read'] and right['listenedAt'] == right['completedAt'] == 0
               for _, right in before_handoff
               ), 'successor started before the first episode completed'
    successor_listens = {right['listenedAt'] for left, right in locked if completed(left)
                         and not right['read'] and right['listenedAt'] >= left['completedAt']}
    assert len(successor_listens) >= 2, 'next episode did not advance while locked'
    final = episodes(directory / '13-rec-completed.json', first, second)
    assert all(map(completed, final)), 'both natural ends must reach REC before unlock'
    assert final[0]['completedAt'] < final[1]['completedAt'], 'queue order changed'
# @relation(RF-SWT-HELM-POD-001, scope=range_end)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--first', default='Dawn Dispatch')
    parser.add_argument('--second', default='Bridge Report')
    args = parser.parse_args()
    check(args.directory, args.first, args.second)
    print(f'PASS: {args.first} -> {args.second} progressed and completed in order')
