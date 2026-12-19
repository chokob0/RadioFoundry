# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""The Codeplug Editor as an offline app (site/rfoundrysite/pwa.py): the files its service worker keeps, the manifest.
Needs site/requirements.txt (tools/ci.sh runs it with the site build's Python).

    python3 site/tests/pwa_test.py
"""
import base64
import hashlib
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
from rfoundrysite import pwa  # noqa: E402

PAGE = """<link rel="alternate" href="https://example.org/x/"><link rel="stylesheet" href="{root}static/a.css?v=1">
<a href="{root}docs/index.html">Docs</a><script type="module" src="{root}static/js/app.js?v=1"></script>"""


class Pwa(unittest.TestCase):
	def setUp(self):
		tmp = tempfile.TemporaryDirectory()
		self.addCleanup(tmp.cleanup)
		self.out = tmp.name
		for name, text in {
			"codeplug/index.html": PAGE.format(root="../"), "es/codeplug/index.html": PAGE.format(root="../../"),
			"static/a.css": "a{}", "docs/index.html": "docs",
			"static/js/app.js": 'import { b } from "./sub/b.js?v=1";\nfetch(`${ROOT}data/radios.json`);',
			"static/js/sub/b.js": 'export * from "../c.js?v=1";\nconst m = await import("../late.js");',
			"static/js/c.js": "", "static/js/late.js": "", "static/js/unused.js": "", "data/radios.json": "{}"}.items():
			p = os.path.join(self.out, name)
			os.makedirs(os.path.dirname(p), exist_ok=True)
			with open(p, "w") as f:
				f.write(text)

	def test_files_follow_tags_imports_and_data(self):
		got = pwa.files(self.out, ["codeplug/", "es/codeplug/"])
		self.assertEqual(list(got), ["codeplug/", "data/radios.json", "es/codeplug/", "static/a.css?v=1", "static/js/app.js?v=1",
					     "static/js/c.js?v=1", "static/js/late.js", "static/js/sub/b.js?v=1"])
		self.assertEqual(got["static/a.css?v=1"], "sha256-" + base64.b64encode(hashlib.sha256(b"a{}").digest()).decode())

	def test_a_missing_file_fails_the_build(self):
		os.remove(os.path.join(self.out, "static/js/c.js"))
		with self.assertRaises(FileNotFoundError):
			pwa.files(self.out, ["codeplug/"])

	def test_worker_filled_in(self):
		self.assertEqual(pwa.write_worker(self.out, ["codeplug/"], "abc 1")[0], 7)
		with open(os.path.join(self.out, "sw.js"), encoding="utf-8") as f:
			text = f.read()
		self.assertIn('const BUILD = "abc 1";', text)
		self.assertIn('"static/js/late.js": "sha256-', text)

	def test_one_app_for_every_language(self):
		en, es = (json.loads(pwa.manifest(lang, "x", root, "https://example.org/site/", "1")) for lang, root in (("en", "../"), ("es", "../../")))
		self.assertEqual(en["id"], "/site/codeplug/")
		self.assertEqual(en["id"], es["id"])
		self.assertEqual((en["scope"], es["scope"]), ("../", "../../"))


if __name__ == "__main__":
	unittest.main()
