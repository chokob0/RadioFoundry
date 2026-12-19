// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The Codeplug Editor's service worker: keeps the editor in this browser so it opens without an internet connection
// (docs/dev/codeplug-editor.md "As an app"). The site build (site/rfoundrysite/pwa.py) fills in BUILD and FILES.
//
// Only the files in FILES are answered here; the rest of the site goes to the network as if there were no worker.
// The editor's page and data come from the network first, so an online visit always gets the current release, and
// from the cache when there is no network or it doesn't answer soon. Scripts and styles carry their version in the
// address (?v=), so the cached copy is always the right one.

const BUILD = "";
const FILES = {};	// address under the site root: integrity

const PREFIX = "m17forge-cps:";	// the origin may hold other sites' caches
const CACHE = PREFIX + BUILD;
const ROOT = self.registration.scope;
const NETWORK_WAIT_MS = 4000;

// All or nothing, and each file checked against the build: a host still serving some of the last release's files
// fails the install, which the browser tries again later
self.addEventListener("install", (ev) => {
	ev.waitUntil((async () => {
		const cache = await caches.open(CACHE);
		try {
			await cache.addAll(Object.entries(FILES).map(([url, integrity]) => new Request(ROOT + url, { integrity, cache: "reload" })));
		} catch (e) {
			await caches.delete(CACHE);
			throw e;
		}
	})());
});

self.addEventListener("activate", (ev) => {
	ev.waitUntil((async () => {
		for (const name of await caches.keys()) {
			if (name.startsWith(PREFIX) && name !== CACHE) await caches.delete(name);
		}
	})());
});

// From the page (editor/installapp.js): which build this is, and to take over from the one before
self.addEventListener("message", (ev) => {
	if (ev.data === "build") ev.ports[0]?.postMessage(BUILD);
	if (ev.data === "activate") ev.waitUntil(self.skipWaiting());
});

// A request's entry in FILES, or null
function fileOf(request) {
	if (request.method !== "GET" || !request.url.startsWith(ROOT)) return null;
	const url = new URL(request.url);
	const path = (url.origin + url.pathname).slice(ROOT.length);
	if (request.mode === "navigate") {
		// the page under any of its addresses, whatever its query
		const page = path.replace(/index\.html$/, "").replace(/([^/])$/, "$1/");
		return page in FILES ? page : null;
	}
	return path + url.search in FILES ? path + url.search : null;
}

async function networkFirst(request, kept) {
	// past the browser's own cache, which may hold the last release's page for minutes
	const network = fetch(request.url, { cache: "no-cache", redirect: request.mode === "navigate" ? "manual" : "follow" });
	network.catch(() => {});	// may fail after the wait is over
	let timer;
	const late = new Promise((resolve) => { timer = setTimeout(resolve, NETWORK_WAIT_MS); });
	try {
		const r = await Promise.race([network, late]);
		// a redirect is the browser's to follow
		if (r && (r.ok || r.type === "opaqueredirect")) return r;
	} catch { /* no network */ } finally {
		clearTimeout(timer);
	}
	return (await kept()) || network;
}

self.addEventListener("fetch", (ev) => {
	const file = fileOf(ev.request);
	if (file === null) return;
	const kept = async () => {
		// without its slash the page's relative links would miss: to the right address, as the host does
		if (ev.request.mode === "navigate" && !/\/(index\.html)?$/.test(new URL(ev.request.url).pathname)) return Response.redirect(ROOT + file);
		return (await caches.open(CACHE)).match(ROOT + file);
	};
	if (file.includes("?v=")) ev.respondWith(kept().then((r) => r || fetch(ev.request)));
	else ev.respondWith(networkFirst(ev.request, kept));
});
