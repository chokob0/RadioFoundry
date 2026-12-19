# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""The Codeplug Editor as an installable app that works offline (docs/dev/codeplug-editor.md "As an app"): the icons, a
web app manifest per language, and the service worker (site/templates/sw.js) with the list of files it keeps.

The list is read from the built pages: what their tags load, every script those import, and the data those scripts
fetch. A file added to the editor is in it without being named here.
"""
import base64
import hashlib
import json
import os
import posixpath
import re
import urllib.parse

from . import repo, social

NAME = "M17Forge CPS"
BACKGROUND = "#121417"	# the link preview image's
SIZES = (192, 512)

TAG = re.compile(r'<(?:script|link|img)\b[^>]*?\s(?:src|href)="([^"]+)"')
IMPORT = re.compile(r'\b(?:from|import)\s*\(?\s*"(\.{1,2}/[^"]+)"')
DATA = re.compile(r'\$\{ROOT\}(data/[\w.-]+)')


def write_icons(out):
	"""The app's icons: the site's own, and one on a background with room for the mask Android cuts it to."""
	with open(repo.path("site", "static", "img", "icon.svg"), encoding="utf-8") as f:
		box, body = social.inner(f.read())
	def png(name, size, scale, background):
		pad = 100 * (1 - scale) / 2
		svg = ('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 100 100">%s'
		       '<svg x="%g" y="%g" width="%g" height="%g" viewBox="%s">%s</svg></svg>'
		       % (size, size, background, pad, pad, 100 * scale, 100 * scale, " ".join("%g" % v for v in box), body))
		with open(os.path.join(out, "static", "img", name), "wb") as f:
			f.write(social.rasterize(svg, width=size))
	for size in SIZES:
		png("app-%d.png" % size, size, 1, "")
	png("app-maskable-512.png", 512, 0.72, '<rect width="100" height="100" fill="%s"/>' % BACKGROUND)


def manifest(lang, description, root, site_url, assets):
	"""A language's manifest, next to its editor page. The id is one for every language: one app, opened in the language
	it was installed from."""
	icon = lambda name, size, purpose: {"src": "%sstatic/img/%s?v=%s" % (root, name, assets), "type": "image/png",
					    "sizes": "%dx%d" % (size, size), "purpose": purpose}
	return json.dumps({
		"id": urllib.parse.urlsplit(site_url).path + "codeplug/", "name": NAME, "short_name": NAME,
		"description": description, "lang": lang, "start_url": "./", "scope": root, "display": "standalone",
		"background_color": BACKGROUND, "theme_color": BACKGROUND,
		# one window: a second one would edit the same draft
		"launch_handler": {"client_mode": "focus-existing"},
		"icons": [icon("app-%d.png" % s, s, "any") for s in SIZES] + [icon("app-maskable-512.png", 512, "maskable")],
	}, indent=1, ensure_ascii=False) + "\n"


def files(out, pages):
	"""{address under the site root, its ?v= included: integrity} of everything the pages need. A page's address is its
	directory's."""
	found, queue = {}, [p + "index.html" for p in pages]
	while queue:
		url = queue.pop()
		if url in found:
			continue
		path = url.partition("?")[0]
		with open(os.path.join(out, path), "rb") as f:
			data = f.read()
		found[url] = "sha256-" + base64.b64encode(hashlib.sha256(data).digest()).decode()
		here = posixpath.dirname(path)
		text = data.decode("utf-8") if path.endswith((".html", ".js")) else ""
		refs = TAG.findall(text) if path.endswith(".html") else IMPORT.findall(text)
		queue += [posixpath.normpath(posixpath.join(here, r)) for r in refs if not re.match(r"[a-z]+:|//", r)]
		if path.endswith(".js"):
			queue += DATA.findall(text)
	return {(u[:-len("index.html")] if u.endswith("index.html") else u): found[u] for u in sorted(found)}


def write_worker(out, pages, build):
	"""sw.js at the site root, so it can serve the editor's pages and the static files. Returns (files, bytes) kept."""
	kept = files(out, pages)
	text = repo.read("site/templates/sw.js")
	for name, value in (("BUILD", build), ("FILES", kept)):
		text, n = re.subn(r"\b%s = [^;\n]*;" % name, lambda m: "%s = %s;" % (name, json.dumps(value, indent=1)), text, count=1)
		if n != 1:
			raise repo.SourceError("site/templates/sw.js: no %s" % name)
	with open(os.path.join(out, "sw.js"), "w", encoding="utf-8") as f:
		f.write(text)
	size = lambda u: os.path.getsize(os.path.join(out, u.partition("?")[0] + ("index.html" if u.endswith("/") else "")))
	return len(kept), sum(size(u) for u in kept)
