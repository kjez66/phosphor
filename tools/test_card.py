#!/usr/bin/env python3
"""On-device tests for music from the microSD card, over the board's HTTP API.

    python3 tools/test_card.py http://192.168.1.14 [test ...] [--manual] [--expect N]

With no test names every non-manual test runs, in order. --manual adds the tests that need a hand on the board
(pulling the card, a power cycle). --expect N: the card holds exactly N playable tracks.

A test whose files are not on the card prints SKIP. The full fixture card (FAT32):
    /music/01 short.mp3        CBR, ~20 s, ID3v2.3 title "Short One", artist "Tester"
    /music/02 vbr.mp3          VBR with a Xing header, ~20 s
    /music/Ölü Şarkı.mp3       ~20 s, LAME-encoded (has an Info header)
    /music/sub/deep/03 nested.mp3
    /music/04 tune.m4a
    /music/skip.flac           must not be listed
    /empty/                    an empty folder
    /bad/x1.mp3 .. x6.mp3      zero bytes or random bytes
"""

import http.client
import json
import sys
import time
from urllib.parse import urlencode, urlsplit


class Device:
    def __init__(self, url):
        parsed = urlsplit(url)
        if parsed.scheme != "http" or not parsed.hostname or parsed.path not in ("", "/"):
            raise ValueError("use a device URL such as http://192.168.1.14")
        self.host, self.port = parsed.hostname, parsed.port or 80

    def request(self, method, path, body=None, headers=None, timeout=10):
        client = http.client.HTTPConnection(self.host, self.port, timeout=timeout)
        try:
            client.request(method, path, body=body, headers=headers or {})
            response = client.getresponse()
            return response.status, response.read()
        finally:
            client.close()

    def cmd(self, name, arg=""):
        body = urlencode({"name": name, "arg": arg})
        code, data = self.request("POST", "/cmd", body, {
            "X-Phosphor": "1", "Content-Type": "application/x-www-form-urlencoded"})
        if code != 200:
            raise RuntimeError(f"/cmd {name} {arg}: HTTP {code} {data.decode(errors='replace').strip()}")
        text = data.decode()
        try:
            return json.loads(text)
        except ValueError:
            return {"reply": text.strip()}

    def state(self):
        return self.cmd("state")

    def wait_for(self, pred, seconds, every=0.5):
        """Polls the state until pred(state) is true; returns the last state and whether it matched."""
        end = time.time() + seconds
        s = self.state()
        while not pred(s):
            if time.time() > end:
                return s, False
            time.sleep(every)
            s = self.state()
        return s, True


class Skip(Exception):
    pass


def check(cond, detail):
    if not cond:
        raise AssertionError(detail)


# ---------------------------------------------------------------------------------------------------------------------

def rescan_counts(d, opts):
    d.cmd("sd", "rescan")
    s, ok = d.wait_for(lambda s: s.get("card") in ("ready", "empty", "nocard"), 30)
    check(ok, f"card still {s.get('card')!r} after 30 s")
    check(s["card"] == "ready", f"card {s['card']!r}, track_count {s.get('track_count')}")
    if opts.get("expect") is not None:
        check(s["track_count"] == opts["expect"], f"track_count {s['track_count']}, expected {opts['expect']}")
    else:
        check(s["track_count"] > 0, "no tracks")
    print(f"  {s['track_count']} tracks")


def radio_still_plays(d, opts):
    d.cmd("radio", "3")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing", 15)
    check(ok, f"radio {s.get('radio')!r} after 15 s")
    d.cmd("radio", "stop")
    s, ok = d.wait_for(lambda s: s.get("radio") == "off", 5)
    check(ok, f"radio {s.get('radio')!r} after stop")


TESTS = [
    ("rescan_counts", rescan_counts, False),
    ("radio_still_plays", radio_still_plays, False),
]


def main(argv):
    args = [a for a in argv[1:]]
    opts = {"manual": "--manual" in args, "expect": None}
    if "--expect" in args:
        i = args.index("--expect")
        opts["expect"] = int(args[i + 1])
        del args[i:i + 2]
    args = [a for a in args if a != "--manual"]
    if not args:
        print(__doc__)
        return 2
    d = Device(args[0])
    names = args[1:]
    known = {n for n, _, _ in TESTS}
    for n in names:
        if n not in known:
            print(f"unknown test {n}")
            return 2
    failed = 0
    for name, fn, manual in TESTS:
        if names and name not in names:
            continue
        if not names and manual and not opts["manual"]:
            continue
        try:
            fn(d, opts)
            print(f"PASS {name}")
        except Skip as e:
            print(f"SKIP {name}: {e}")
        except Exception as e:  # an HTTP error is a failure of that test, not of the run
            failed += 1
            print(f"FAIL {name}: {e}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
