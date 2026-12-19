// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The editor as an app (docs/dev/codeplug-editor.md "As an app"): registers the service worker that keeps it for use
// without internet (site/templates/sw.js), offers to install it where the browser can, and says when a new version
// is ready.

import { h, t, ROOT, button } from "../flasher/dom.js";
import * as diag from "../diag.js";

const CHECK_EVERY = 3600 * 1000;	// an app left open asks for a new version this often at most

function askBuild(worker) {
	return new Promise((resolve) => {
		const { port1, port2 } = new MessageChannel();
		port1.onmessage = (ev) => resolve(ev.data);
		worker.postMessage("build", [port2]);
	});
}

// box: the page's element for the install offer and the new version notice (codeplug.html), its data-build the page's
// build. beforeReload: keeps the work in progress; resolves to why the page can't be reloaded now, or null
export function initApp(box, beforeReload) {
	addEventListener("beforeinstallprompt", (ev) => {
		ev.preventDefault();	// no banner of the browser's: the button
		const install = button(t("editor.app.install"), async () => {
			offer.remove();	// the event's prompt works once; the browser sends another event if it can be asked again
			await ev.prompt();
			diag.note("app install", { outcome: (await ev.userChoice).outcome });
		});
		const offer = h("p", { class: "ed-app" }, install, " ", h("span", { class: "small muted" }, t("editor.app.install_help")));
		box.querySelector(".ed-app")?.remove();
		box.append(offer);
	});
	addEventListener("appinstalled", () => box.querySelector(".ed-app")?.remove());

	if (!navigator.serviceWorker) return;	// not over https, or a private window

	async function ready(worker) {
		const activate = (then) => {
			worker.addEventListener("statechange", () => { if (worker.state === "activated") then(); });
			worker.postMessage("activate");
		};
		// the page came from the network and is this version already
		if (await askBuild(worker) === box.dataset.build) return activate(() => {});
		const why = h("span", { class: "small" });
		const reload = button(t("editor.app.reload"), async () => {
			const reason = await beforeReload();
			why.textContent = reason || "";
			if (reason) return;
			reload.disabled = true;
			activate(() => location.reload());
		});
		box.querySelector(".ed-app-update")?.remove();
		box.prepend(h("div", { class: "notice info ed-app-update", role: "status" }, h("p", {}, t("editor.app.update"), " ", reload, " ", why)));
	}

	async function register() {
		const reg = await navigator.serviceWorker.register(`${ROOT}sw.js`);
		if (reg.waiting && reg.active) ready(reg.waiting);
		const follow = (worker) => worker?.addEventListener("statechange", () => {
			if (worker.state === "installed" && reg.active) ready(worker);
		});
		follow(reg.installing);
		reg.addEventListener("updatefound", () => follow(reg.installing));
		let checked = Date.now();
		document.addEventListener("visibilitychange", () => {
			if (document.hidden || Date.now() - checked < CHECK_EVERY) return;
			checked = Date.now();
			reg.update().catch(() => {});	// no network
		});
	}
	register().catch((e) => diag.note("service worker not registered", String(e?.message || e)));
}
