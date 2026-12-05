#!/usr/bin/env python3
"""ds-gateway - pont HTTP -> HTTPS pour "Google for DS".

La Nintendo DS (librairie dswifi) ne peut PAS faire de HTTPS : aucun TLS
n'existe en homebrew DS. Or toutes les instances SearXNG publiques imposent
desormais HTTPS. Ce mini-serveur (100% Python standard, aucune dependance)
expose du HTTP simple sur votre reseau local et relaye :

  /search?q=...&categories=...&format=json   ->  instance SearXNG (HTTPS)
  /ds/search?q=...&categories=...            ->  JSON converti "pour DS"
                                                 (ASCII pur, champs tronques,
                                                 ~10x plus leger)
  /ds/page?url=<url>                         ->  contenu d'une page converti
                                                 (titre + paragraphes ASCII)
  /img?url=<https url>                       ->  proxy d'images (miniatures)

Lancement (n'importe quelle machine allumee du foyer : NAS, Raspberry Pi,
vieille tour, ou telephone sous Termux) :

    python3 ds-gateway.py                # instance par defaut
    SEARX_INSTANCE=https://searx.be python3 ds-gateway.py
    PORT=8080 python3 ds-gateway.py

Sur la DS, dans l'app : REGLAGES -> http://<ip-de-cette-machine>:8080
"""
import html as htmllib
import json
import unicodedata
import os
import re
import sys
import urllib.parse
import urllib.request
from html.parser import HTMLParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SEARX_INSTANCE = os.environ.get(
    "SEARX_INSTANCE", "https://searx.tiekoetter.com"
).rstrip("/")
PORT = int(os.environ.get("PORT", "8080"))
UA = "Mozilla/5.0 (GoogleForDS gateway)"

MAX_BYTES = 1_500_000

BLOCK_TAGS = {
    "p", "h1", "h2", "h3", "h4", "h5", "h6", "li", "blockquote",
    "pre", "figcaption", "dd", "dt", "caption",
}
SKIP_TAGS = {
    "script", "style", "noscript", "template", "svg", "iframe", "form",
    "button", "select", "option", "label", "nav", "footer", "aside",
    "dialog", "figure", "sup", "nav",
}


class PageReader(HTMLParser):
    """Extrait le texte lisible d'une page : titre + paragraphes de blocs."""

    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.title = ""
        self.blocks = []
        self._skip = 0
        self._buf = []
        self._in_title = False
        self._any_text = []

    def handle_starttag(self, tag, attrs):
        if tag in SKIP_TAGS:
            self._skip += 1
        elif tag == "title":
            self._in_title = True
        elif tag in BLOCK_TAGS:
            self._flush()

    def handle_startendtag(self, tag, attrs):
        pass

    def handle_endtag(self, tag):
        if tag in SKIP_TAGS and self._skip:
            self._skip -= 1
        elif tag == "title":
            self._in_title = False
        elif tag in BLOCK_TAGS:
            self._flush()

    def handle_data(self, data):
        if self._skip:
            return
        if self._in_title:
            self.title += data
        else:
            self._buf.append(data)
            self._any_text.append(data)

    def _flush(self):
        text = " ".join("".join(self._buf).split())
        self._buf = []
        if text:
            self.blocks.append(text)

    def close(self):
        super().close()
        self._flush()
        self.title = " ".join(self.title.split())


def decode_html(data):
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return data.decode("latin-1", "replace")


def ds_page(url):
    """Recupere la page, extrait le texte lisible, convertit pour la DS."""
    raw = fetch(url, timeout=25)
    reader = PageReader()
    reader.feed(decode_html(raw))
    reader.close()

    paras = []
    for b in reader.blocks:
        t = clean_text(b, 300)
        if len(t) >= 25:
            paras.append(t)
    if len(paras) < 2:
        # repli : tout le texte de la page, decoupe en morceaux
        whole = clean_text(" ".join(reader._any_text), 100000)
        paras = [whole[i:i + 280] for i in range(0, len(whole), 280)]
        paras = [p for p in paras if len(p) >= 25]
    return json.dumps({
        "t": clean_text(reader.title, 90),
        "p": paras[:120],
    }).encode()


def fetch(url, timeout=25):
    req = urllib.request.Request(url, headers={
        "User-Agent": UA,
        "Accept": "application/json,text/html,*/*",
        "Accept-Language": "fr,fr-FR;q=0.9,en;q=0.7",
    })
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def clean_text(v, limit):
    """Conversion 'pour DS' : sans HTML, ASCII pur, une ligne, tronque."""
    if not isinstance(v, str):
        return ""
    v = htmllib.unescape(re.sub(r"<[^>]*>", " ", v))
    v = unicodedata.normalize("NFKD", v)
    v = "".join(ch for ch in v if not unicodedata.combining(ch))
    v = v.encode("ascii", "replace").decode("ascii")
    v = " ".join(v.split())
    return v[:limit]


def to_ds_format(raw):
    """Mode notpipe : le serveur convertit tout, la DS ne fait qu'afficher."""
    out = []
    for r in raw.get("results", [])[:30]:
        if not isinstance(r, dict):
            continue
        url = ""
        if isinstance(r.get("url"), str):
            url = r["url"][:220]
        if not url:
            continue
        host = ""
        if isinstance(r.get("parsed_url"), dict):
            host = str(r["parsed_url"].get("host", ""))[:60]
        out.append({
            "t": clean_text(r.get("title"), 90) or "(sans titre)",
            "u": url,
            "s": clean_text(r.get("content"), 180),
            "i": (r.get("img_src") or "")[:220],
            "h": (r.get("thumbnail_src") or r.get("thumbnail") or "")[:220],
            "p": clean_text(r.get("price"), 22),
            "l": clean_text(r.get("length"), 10),
            "n": host,
        })
    return json.dumps({"r": out}).encode()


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

        if parsed.path in ("/search", "/ds/search"):
            compact = parsed.path == "/ds/search"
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
                if compact:
                    body = to_ds_format(json.loads(body))
                self._send(200, "application/json; charset=utf-8", body)
            except Exception as e:
                msg = "Erreur passerelle: %s (instance %s)" % (e, SEARX_INSTANCE)
                self._send(502, "text/plain; charset=utf-8",
                           msg.encode("utf-8", "replace"))

        elif parsed.path == "/ds/page":
            target = qs.get("url", [""])[0]
            if not target.startswith(("http://", "https://")):
                self._send(400, "text/plain", b"bad url")
                return
            try:
                self._send(200, "application/json; charset=utf-8", ds_page(target))
            except Exception as e:
                msg = "Erreur lecture page: %s" % e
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
                "Endpoints: /search?q=...  /ds/search?q=...  "
                "/ds/page?url=...  /img?url=...\n" % SEARX_INSTANCE
            ).encode()
            self._send(200, "text/plain; charset=utf-8", body)


if __name__ == "__main__":
    print("ds-gateway sur 0.0.0.0:%d  ->  %s" % (PORT, SEARX_INSTANCE))
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
