// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The hotspot screen's list of recent callers (hs_history.h)
#include "hs_history.h"

#if CONFIG_HOTSPOT_HISTORY
#include <stddef.h>
#include <string.h>

// The view's caller as a new entry; false when the view names nobody
static bool caller(const hotspot_view_t *v, hs_history_entry_t *c)
{
	memset(c, 0, sizeof(*c));
#if CONFIG_HOTSPOT_YSF
	if (v->ysf) {
		memcpy(c->call, v->ysf_call, sizeof(c->call));
		c->ysf = true;
		return c->call[0] != '\0';
	}
#endif
	c->id = v->src;
	return c->id != 0;
}

static bool same(const hs_history_entry_t *a, const hs_history_entry_t *b)
{
#if CONFIG_HOTSPOT_YSF
	if (a->ysf || b->ysf) {
		return a->ysf == b->ysf && strcmp(a->call, b->call) == 0;
	}
#endif
	return a->id == b->id;
}

void hs_history_note(hs_history_t *h, const hotspot_view_t *v, uint32_t now_ms)
{
	hs_history_entry_t c;
	uint8_t i;
	bool live;

	for (i = 0; i < h->n; i++) {
		h->e[i].live = false;
	}
	if (!caller(v, &c)) {
		return;
	}
	live = hotspot_view_on_air(v);
	for (i = 0; i < h->n && !same(&h->e[i], &c); i++) {
	}
	// The view keeps a call's IDs after it (also across a session switch): only a call on the air moves an entry up
	if (i > 0 && i < h->n && !live) {
		return;
	}
	if (i < h->n) {
		c = h->e[i];
	} else {
		c.ms = now_ms;
		c.net = v->from_net;
		if (h->n < HS_HISTORY_MAX) {
			h->n++;
		} else {
			i--;		// the oldest goes
		}
	}
	memmove(&h->e[1], &h->e[0], i * sizeof(h->e[0]));
	c.live = live;
	if (c.live) {
		c.net = v->from_net;	// only a call on the air says where the caller is heard
		c.ms = now_ms;
	}
	h->e[0] = c;
}

uint8_t hs_history_count(const hs_history_t *h)
{
	return h->n;
}

const hs_history_entry_t *hs_history_get(const hs_history_t *h, uint8_t i)
{
	return i < h->n ? &h->e[i] : NULL;
}
#endif
