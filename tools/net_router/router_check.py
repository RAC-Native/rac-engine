#!/usr/bin/env python3
"""The open port tried on a real router: opened, reached from outside, closed at exit, closed by the router after a crash.

    router_check.py PATH/rac-net-router [--port 47177] [--no-crash] [--stun HOST[:PORT] ...]

Looks at the router by itself (UPnP's list of ports, read only) before, during and after, and never asks it for anything:
only rac-net-router does. "From outside": a public STUN server is asked to answer from its other address, which a home router
lets in only when the port is open; tried closed first, so an answer means something. Prints no address and nothing of the
other ports in the router's list, only how many and whether they stayed the same. Three minutes, and eleven
more for the crash part.
"""
import argparse
import hashlib
import os
import re
import signal
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

SERVERS = ["stunserver2025.stunprotocol.org:3478", "stun.stunprotocol.org:3478", "stun.sipgate.net:3478", "stun.1und1.de:3478", "stun.nextcloud.com:3478"]


def gateway():
    best = None
    for line in open("/proc/net/route").read().splitlines()[1:]:
        f = line.split()
        if f[1] == "00000000" and f[7] == "00000000" and int(f[3], 16) & 2 and (best is None or int(f[6]) < best[0]):
            best = (int(f[6]), socket.inet_ntoa(struct.pack("<I", int(f[2], 16))))
    return best[1] if best else None


class Upnp:
    """the router's own list of open ports, read"""

    def __init__(self, router):
        self.control = None
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect((router, 9))
        mine = s.getsockname()[0]
        s.close()
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(mine))
        for v in (1, 2):
            s.sendto(f'M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: "ssdp:discover"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:{v}\r\n\r\n'.encode(), ("239.255.255.250", 1900))
        end = time.monotonic() + 3
        while self.control is None and time.monotonic() < end:
            s.settimeout(max(0.01, end - time.monotonic()))
            try:
                data, src = s.recvfrom(4096)
            except socket.timeout:
                break
            m = re.search(rb"(?im)^location:\s*(\S+)", data)
            url = m and m[1].decode("latin1")
            if src[0] != router or not url or urllib.parse.urlsplit(url).hostname != router:
                continue
            xml = self.http(urllib.request.Request(url))[1]
            for part in re.findall(r"<service>.*?</service>", xml, re.S):
                t = re.search(r"<serviceType>\s*(urn:schemas-upnp-org:service:WAN(?:IP|PPP)Connection:\d)\s*<", part)
                c = re.search(r"<controlURL>\s*(.*?)\s*<", part)
                if t and c:
                    at = urllib.parse.urljoin(url, c[1])
                    if urllib.parse.urlsplit(at).hostname == router:
                        self.kind, self.control = t[1], at
                        break
        s.close()

    @staticmethod
    def http(request):
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        try:
            with opener.open(request, timeout=5) as r:
                return r.status, r.read(262144).decode("utf-8", "replace")
        except urllib.error.HTTPError as e:
            return e.code, e.read(262144).decode("utf-8", "replace")

    def entries(self):
        """every entry (protocol, port, client, inside port, name, lease), or None: no list to read"""
        if self.control is None:
            return None
        out = []
        for i in range(512):
            body = (f'<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" s:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
                    f'<u:GetGenericPortMappingEntry xmlns:u="{self.kind}"><NewPortMappingIndex>{i}</NewPortMappingIndex></u:GetGenericPortMappingEntry></s:Body></s:Envelope>')
            code, xml = self.http(urllib.request.Request(self.control, body.encode(), {"Content-Type": 'text/xml; charset="utf-8"', "SOAPAction": f'"{self.kind}#GetGenericPortMappingEntry"'}))
            if code != 200:
                known_end = re.search(r"<errorCode>\s*(713|714)\s*<", xml)
                return out if known_end or i else None
            g = lambda n: (re.search(rf"<{n}[^>]*>(.*?)</{n}>", xml, re.S) or [None, ""])[1].strip()
            out.append((g("NewProtocol"), g("NewExternalPort"), g("NewInternalClient"), g("NewInternalPort"), g("NewPortMappingDescription"), g("NewLeaseDuration")))
        return out


def ours(entries, port):
    return [e for e in entries or [] if e[0] == "UDP" and port in (e[1], e[3])]


def others(entries, port):
    rest = sorted(e[:5] for e in entries if e not in ours(entries, port))
    return len(rest), hashlib.sha256(repr(rest).encode()).hexdigest()


def stun(server, port, change, wait=3.0):
    """a binding request from the port; change: answer from the other address. (answered, the external port, has another address)"""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.bind(("0.0.0.0", port))
        ident = b"\x21\x12\xa4\x42" + os.urandom(12)
        attr = struct.pack(">HHI", 3, 4, 6) if change else b""
        end = time.monotonic() + wait
        while time.monotonic() < end:
            s.sendto(struct.pack(">HH", 1, len(attr)) + ident + attr, server)
            again = min(end, time.monotonic() + 0.7)
            while time.monotonic() < again:
                s.settimeout(max(0.01, again - time.monotonic()))
                try:
                    d, src = s.recvfrom(2048)
                except socket.timeout:
                    break
                if len(d) < 20 or d[4:20] != ident or d[:2] != b"\x01\x01" or (change and src[0] == server[0]):
                    continue
                at, seen, other = 20, 0, False
                while at + 4 <= len(d):
                    kind, size = struct.unpack(">HH", d[at:at + 4])
                    if kind == 0x20 and size >= 8:
                        seen = struct.unpack(">H", d[at + 6:at + 8])[0] ^ 0x2112
                    if kind in (5, 0x802c) and size >= 8:
                        other = d[at + 8:at + 12] not in (socket.inet_aton(server[0]), bytes(4))
                    at += 4 + (size + 3 & ~3)
                return True, seen, other
        return False, 0, False
    finally:
        s.close()


def main():
    p = argparse.ArgumentParser()
    p.add_argument("tool")
    p.add_argument("--port", type=int, default=47177)
    p.add_argument("--no-crash", action="store_true")
    p.add_argument("--stun", action="append")
    p.add_argument("--exit-wait", type=int, default=190, help=argparse.SUPPRESS)
    p.add_argument("--crash-wait", type=int, default=630, help=argparse.SUPPRESS)
    a = p.parse_args()
    port, bad = str(a.port), []

    def say(ok, text):
        print({True: "ok    ", False: "FAILED", None: "note  "}[ok], text, flush=True)
        if ok is False:
            bad.append(text)

    router = gateway()
    if not router:
        sys.exit("no default route")
    upnp = Upnp(router)
    before = upnp.entries()
    say(None, "the router's list of ports cannot be read (UPnP off, or not answering)" if before is None else f"the router's list has {len(before)} open ports before")
    if ours(before, port):
        sys.exit(f"port {port} is in the router's list already: choose another with --port")

    # an outside that can answer from another address, and does not get in while the port is closed. (An answer that gets in
    # now: a router that lets anyone in, where this says nothing)
    server = None
    for name in a.stun or SERVERS:
        host, _, at = name.partition(":")
        try:
            candidate = (socket.gethostbyname(host), int(at or 3478))
        except OSError:
            continue
        answered, _, other = stun(candidate, a.port, False)
        if answered and other:
            server = candidate
            break
    outside = False
    if server is None:
        say(None, "no STUN server with a second address answered: not looked at from outside")
    else:
        time.sleep(1)
        outside = not stun(server, a.port, True)[0]
        if outside:
            say(True, "closed before: the outside does not get in")
        else:
            say(None, "the outside gets in with the port closed too, or the server's other address does not count: not looked at from outside")

    def start():
        c = subprocess.Popen([a.tool, port], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        line = c.stdout.readline().strip()
        return c, line

    def listed(want, when):
        now = upnp.entries()
        if now is None:
            return None
        mine = ours(now, port)
        say(bool(mine) == want, f"{when}: " + (f"in the router's list, {mine[0][5]} s left" if mine else "not in the router's list"))
        return mine

    def from_outside(want, when):
        if outside:
            got = stun(server, a.port, True)[0]
            if want and not got and stun(server, a.port, False)[1] not in (0, int(line.split()[1])):
                say(None, f"{when}: this router sends from another number than the open one: not looked at from outside")
                return
            say(got == want, f"{when}: the outside " + ("gets in" if got else "does not get in"))

    child, line = start()
    try:
        if not line.startswith("open "):
            say(None, "not opened: " + line)
            print("\nRESULT: the router does not open ports for programs; nothing was changed")
            return 3
        say(True, f"opened by {line.split(' ', 2)[2]}, {'the same number' if line.split()[1] == port else 'another number'} outside")
        listed(True, "open")
        from_outside(True, "open")
        child.stdin.close()
        child.wait(10)
        time.sleep(1)
        listed(False, "after a normal exit")
        if outside:  # (a router lets the last one in go on for up to three minutes)
            print(f"       waiting {a.exit_wait} s for the router to forget the last datagram", flush=True)
            time.sleep(a.exit_wait)
        from_outside(False, "after a normal exit")

        if not a.no_crash:
            child, line = start()
            say(line.startswith("open "), "opened again: " + line.split(" ")[0])
            child.send_signal(signal.SIGKILL)
            child.wait(10)
            listed(True, "just after a crash")
            print(f"       waiting {a.crash_wait} s for the router to close it", flush=True)
            time.sleep(a.crash_wait)
            listed(False, "ten minutes after a crash")
            from_outside(False, "ten minutes after a crash")
    finally:
        # whatever happened: a run that ends normally takes the port over and closes it
        if child.poll() is None:
            child.stdin.close()
            child.wait(10)
        if ours(upnp.entries(), port):
            child, line = start()
            child.stdin.close()
            child.wait(10)
            say(None, "closed what was left")
        after = upnp.entries()
        if before is not None and after is not None:
            say(not ours(after, port), "at the end: none of ours in the router's list")
            same = others(before, port) == others(after, port)
            say(True if same else None, "the router's other ports are as before" if same else "the router's other ports changed meanwhile (other programs change theirs too)")
    print("\nRESULT: " + (f"{len(bad)} FAILED" if bad else "all as it should be" + ("" if outside else ", but not looked at from outside")))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
