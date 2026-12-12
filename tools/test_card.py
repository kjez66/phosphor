#!/usr/bin/env python3
"""On-device tests for music from the microSD card, over the board's HTTP API.

    python3 tools/test_card.py http://192.168.1.14 [test ...] [--manual] [--expect N]

With no test names every non-manual test runs, in order. --manual adds the tests that need a hand on the board
(pulling the card, a power cycle). --expect N: the card holds exactly N playable tracks.

A test whose files are not on the card prints SKIP: any card with a few MP3s runs most of them (an MP3 encoded
with LAME or another encoder that writes a Xing/Info header lets the tests start near a track's end). The full fixture card (FAT32):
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


def heap(d):
    code, body = d.request("GET", "/status")
    return json.loads(body).get("heap_free")


def need_tracks(d, n=1):
    s = d.state()
    if s.get("card") != "ready":
        d.cmd("sd", "rescan")
        s, _ = d.wait_for(lambda s: s.get("card") in ("ready", "empty", "nocard"), 30)
    if s.get("card") != "ready" or s.get("track_count", 0) < n:
        raise Skip(f"needs {n} tracks, card {s.get('card')!r} with {s.get('track_count')}")
    return s["track_count"]


def all_tracks(d):
    tracks, start = [], 0
    while True:
        page = d.cmd("sdlist", f"{start},50")
        check(page.get("from") == start, f"sdlist from {page.get('from')}, asked {start}")
        tracks += page["tracks"]
        if len(page["tracks"]) < 50:
            return tracks
        start += 50


def play_card(d, arg, seconds=10):
    d.cmd("sd", arg)
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", seconds)
    check(ok, f"sd {arg}: radio {s.get('radio')!r}, source {s.get('source')!r} after {seconds} s")
    return s


def plays_first(d, opts):
    need_tracks(d)
    before = heap(d)
    s = play_card(d, "0")
    check(s["track"] == 0, f"track {s['track']}")
    check(s["track_title"], "no track title")
    time.sleep(5)
    print(f"  {s['track_title']!r} by {s['track_artist']!r}; heap_free {before} idle, {heap(d)} playing")


def advances_at_eof(d, opts):
    need_tracks(d, 2)
    play_card(d, "0")
    s, ok = d.wait_for(lambda s: s.get("duration_s", 0) > 0, 10)
    if not ok:
        raise Skip("track 0 reports no duration")
    if s["duration_s"] > 10:
        play_card(d, f"0@{s['duration_s'] - 6}")
    s, ok = d.wait_for(lambda s: s.get("track") == 1 and s.get("radio") == "playing", 40)
    check(ok, f"track {s.get('track')}, radio {s.get('radio')!r}, position {s.get('position_s')}")


def pause_holds(d, opts):
    need_tracks(d)
    play_card(d, "0")
    time.sleep(3)
    d.cmd("sd", "pause")
    s, ok = d.wait_for(lambda s: s.get("radio") == "paused", 3)
    check(ok, f"radio {s.get('radio')!r} after pause")
    pos = s["position_s"]
    time.sleep(15)
    s = d.state()
    check(s["radio"] == "paused", f"radio {s['radio']!r} 15 s into the pause")
    check(abs(s["position_s"] - pos) <= 1, f"position moved {pos} -> {s['position_s']} while paused")
    d.cmd("sd", "pause")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing", 5)
    check(ok, f"radio {s.get('radio')!r} after resume")
    s, ok = d.wait_for(lambda s: s.get("position_s", 0) >= pos + 2, 6)
    check(ok, f"position {s.get('position_s')} did not grow from {pos}")


def next_prev_wrap(d, opts):
    n = need_tracks(d, 2)
    play_card(d, "0")
    d.cmd("sd", "prev")
    s, ok = d.wait_for(lambda s: s.get("track") == n - 1 and s.get("radio") == "playing", 10)
    check(ok, f"prev from 0: track {s.get('track')}, expected {n - 1}")
    d.cmd("sd", "next")
    s, ok = d.wait_for(lambda s: s.get("track") == 0 and s.get("radio") == "playing", 10)
    check(ok, f"next from last: track {s.get('track')}")


def shuffle_keeps_track(d, opts):
    n = need_tracks(d, 3)
    s = play_card(d, str(min(3, n - 1)))
    title = s["track_title"]
    d.cmd("sd", "shuffle")
    s, ok = d.wait_for(lambda s: s.get("shuffle") is True, 5)
    check(ok, "shuffle not on")
    check(s["track_title"] == title, f"track changed: {title!r} -> {s['track_title']!r}")
    check(s["radio"] == "playing", f"radio {s['radio']!r} after shuffle")
    tracks = all_tracks(d)
    paths = [t["path"] for t in tracks]
    check(len(paths) == n and len(set(paths)) == n, f"sdlist gave {len(paths)} paths, {len(set(paths))} distinct, of {n}")
    check([t["i"] for t in tracks] == list(range(n)), "sdlist indices are not 0..n-1")
    check(not [p for p in paths if p.lower().endswith(".flac")], "a .flac file is listed")
    d.cmd("sd", "unshuffle")
    s, ok = d.wait_for(lambda s: s.get("shuffle") is False, 5)
    check(ok and s["track_title"] == title, "unshuffle changed the track or did not turn off")


def m4a_after_stream(d, opts):
    need_tracks(d)
    m4a = [t["i"] for t in all_tracks(d) if t["path"].lower().endswith(".m4a")]
    if not m4a:
        raise Skip("no .m4a on the card")
    d.cmd("radio", "3")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing", 15)
    check(ok, "the station did not play")
    play_card(d, str(m4a[0]))


def play_after_boot(d, opts):
    input("  power-cycle the board, wait for the clock, then press Enter ")
    play_card(d, "0", 20)


def app_resumes_card(d, opts):
    need_tracks(d, 3)
    play_card(d, "2")
    time.sleep(8)
    d.cmd("app", "blackjack")
    s, ok = d.wait_for(lambda s: s.get("radio") in ("off", "paused"), 5)
    check(ok, f"radio {s.get('radio')!r} with the app open")
    time.sleep(2)
    d.cmd("app", "close")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 10)
    check(ok, f"after the app: radio {s.get('radio')!r}, source {s.get('source')!r}")
    check(s["track"] == 2, f"track {s['track']}")
    check(s["position_s"] >= 6, f"position {s['position_s']}: started over")


def all_bad_files(d, opts):
    d.cmd("sd", "root:/bad")
    s, _ = d.wait_for(lambda s: s.get("card") in ("ready", "empty", "nocard"), 30)
    try:
        if s.get("card") != "ready":
            raise Skip("no /bad folder of broken MP3s on the card")
        d.cmd("sd", "play")
        s, ok = d.wait_for(lambda s: s.get("radio") == "failed", 60, every=1)
        check(ok, f"radio {s.get('radio')!r}, track {s.get('track')} after 60 s")
        track = s["track"]
        time.sleep(5)
        check(d.state()["track"] == track, "still skipping after failed")
    finally:
        d.cmd("sd", "stop")
        d.cmd("sd", "rescan")
        d.wait_for(lambda s: s.get("card") != "unknown", 30)


def card_pulled(d, opts):
    need_tracks(d)
    play_card(d, "0")
    input("  pull the card out now, then press Enter ")
    s, ok = d.wait_for(lambda s: s.get("card") == "nocard" and s.get("radio") == "off", 15)
    check(ok, f"card {s.get('card')!r}, radio {s.get('radio')!r}")
    input("  put the card back, then press Enter ")
    d.cmd("sd", "rescan")


def stop_all(d, opts):
    d.cmd("sd", "stop")
    s, ok = d.wait_for(lambda s: s.get("radio") == "off", 5)
    check(ok, f"radio {s.get('radio')!r} after sd stop")


TESTS = [
    ("rescan_counts", rescan_counts, False),
    ("radio_still_plays", radio_still_plays, False),
    ("plays_first", plays_first, False),
    ("advances_at_eof", advances_at_eof, False),
    ("pause_holds", pause_holds, False),
    ("next_prev_wrap", next_prev_wrap, False),
    ("shuffle_keeps_track", shuffle_keeps_track, False),
    ("m4a_after_stream", m4a_after_stream, False),
    ("app_resumes_card", app_resumes_card, False),
    ("all_bad_files", all_bad_files, False),
    ("play_after_boot", play_after_boot, True),
    ("card_pulled", card_pulled, True),
    ("stop_all", stop_all, False),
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
