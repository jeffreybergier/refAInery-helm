import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import floor_replay as replay


class Replay(unittest.TestCase):
    def test_numeric_only(self):
        secret = 'private address, secret key and source code'
        event = dict(k='report', a=2, t=1, at=900000003, body=secret, name=secret)
        rows = replay.project([event, dict(event, k='thinking', t=4, size=100)])
        self.assertEqual([r[0] for r in rows], [0, 0])
        self.assertEqual(rows[0][1:3], (2, 1))
        self.assertEqual(rows[0][4], len(secret))
        self.assertEqual(rows[1][4], 100)
        self.assertTrue(all(type(n) is int for r in rows for n in r))
        for bad in (dict(k=secret), dict(a=90), dict(t=0), dict(at=0), dict(a=True)):
            with self.assertRaises(ValueError):
                replay.project([event, event | bad])
        with self.assertRaises(ValueError):
            replay.validate(rows)


if __name__ == '__main__':
    unittest.main()
