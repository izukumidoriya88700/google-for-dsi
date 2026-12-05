#!/usr/bin/env python3
"""ds-gateway - pont HTTP -> HTTPS pour "Google for DS".

La Nintendo DS (librairie dswifi) ne peut PAS faire de HTTPS : aucun TLS
n'existe en homebrew DS. Or toutes les instances SearXNG publiques imposent
desormais HTTPS. Ce mini-serveur (100% Python standard, aucune dependance)
expose du HTTP simple sur votre reseau local et relaye :

  /search?q=...&categories=...&format=json   ->  instance SearXNG (HTTPS)
  /img?url=<https url>                       ->  proxy d'images (miniatures)

Lancement (n'importe quelle machine allumee du foyer : NAS, Raspberry Pi,
vieille tour, ou telephone sous Termux) :

    python3 ds-gateway.py                # instance par defaut
    SEARX_INSTANCE=https://searx.be python3 ds-gateway.py
    PORT=8080 python3 ds-gateway.py

Sur la DS, dans l'app : REGLAGES -> http://<ip-de-cette-machine>:8080
"""
import os
import sys
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SEARX_INSTANCE = os.environ.get(
    "SEARX_INSTANCE", "https://searx.tiekoetter.com"
).rstrip("/")
PORT = int(os.environ.get("PORT", "8080"))
UA = "Mozilla/5.0 (GoogleForDS gateway)"

MAX_BYTES = 1_500_000


def fetch(url, timeout=25):
    req = urllib.request.Request(url, headers={
        "User-Agent": UA,
        "Accept": "application/json,text/html,*/*",
        "Accept-Language": "fr,fr-FR;q=0.9,en;q=0.7",
    })
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("[ds-gateway] %s\n" % (fmt % args))

    def _send(self, code, ctype, body):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)

        if parsed.path == "/search":
            q = qs.get("q", [""])[0]
            if not q:
                self._send(400, "text/plain", b"missing q")
                return
            params = {
                "q": q,
                "format": "json",
                "safesearch": qs.get("safesearch", ["1"])[0],
                "language": qs.get("language", ["fr"])[0],
            }
            if "categories" in qs:
                params["categories"] = qs["categories"][0]
            url = SEARX_INSTANCE + "/search?" + urllib.parse.urlencode(params)
            try:
                body = fetch(url)
                self._send(200, "application/json; charset=utf-8", body)
            except Exception as e:
                msg = "Erreur passerelle: %s (instance %s)" % (e, SEARX_INSTANCE)
                self._send(502, "text/plain; charset=utf-8",
                           msg.encode("utf-8", "replace"))

        elif parsed.path == "/img":
            target = qs.get("url", [""])[0]
            if not target.startswith(("http://", "https://")):
                self._send(400, "text/plain", b"bad url")
                return
            try:
                body = fetch(target, timeout=20)
                ctype = "image/jpeg"
                low = target.lower()
                if low.endswith(".png"):
                    ctype = "image/png"
                elif low.endswith(".webp"):
                    ctype = "image/webp"
                self._send(200, ctype, body[:MAX_BYTES])
            except Exception as e:
                self._send(502, "text/plain; charset=utf-8",
                           ("img error: %s" % e).encode())

        else:
            body = (
                "ds-gateway actif\nInstance SearXNG: %s\n"
                "Endpoints: /search?q=...  /img?url=...\n" % SEARX_INSTANCE
            ).encode()
            self._send(200, "text/plain; charset=utf-8", body)


if __name__ == "__main__":
    print("ds-gateway sur 0.0.0.0:%d  ->  %s" % (PORT, SEARX_INSTANCE))
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
