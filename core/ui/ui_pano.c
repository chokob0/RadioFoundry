// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Tools > Panorama (CONFIG_PANORAMA, docs/spec/panorama.md): the receiver swept around the channel's frequency, a
// spectrum of the last sweep over a waterfall of the ones before. Up / Down and the knob move the cursor, 1 to 6 (or
// Left / Right) set the span, OK centers on the cursor, Back leaves (the channel comes back).
#include "config.h"
#if CONFIG_PANORAMA
#include <string.h>
#include "ui_nav.h"
#include "ui_screens.h"
#include "ui_svc.h"
#include "gfx.h"
#include "fmt.h"
#include "i18n.h"
#include "radio/radio_pano.h"

#define RANGE_DB	60		// floor to top of the colors and the spectrum's height

static uint8_t cursor = PANO_BINS / 2;

// Heat colors from the noise floor up, few enough for a 16-color panel
static color_t heat(uint8_t level, int floor_dbm)
{
	static const color_t c[] = {
		RGB565(0x00, 0x00, 0x30), RGB565(0x00, 0x30, 0xA0), RGB565(0x00, 0xA0, 0xC0),
		RGB565(0x40, 0xD0, 0x40), RGB565(0xF0, 0xE0, 0x20), RGB565(0xF0, 0x30, 0x10),
	};
	int d;

	if (level == 0)
		return ui_col.bg;		// out of the radio's bands
	d = (pano_dbm(level) - floor_dbm) * (int)(sizeof c / sizeof c[0]) / RANGE_DB;
	if (gfx_bpp() == 1)
		return d >= 2 ? ui_col.fg : ui_col.bg;
	return c[d < 0 ? 0 : d >= (int)(sizeof c / sizeof c[0]) ? (int)(sizeof c / sizeof c[0]) - 1 : d];
}

// The lowest level in the row, against which the colors go: radios' levels differ by tens of dB
static int floor_of(const uint8_t *r)
{
	uint8_t lo = 0xFF;

	for (unsigned i = 0; i < PANO_BINS; i++)
		if (r[i] && r[i] < lo)
			lo = r[i];
	return lo == 0xFF ? -125 : pano_dbm(lo) + 3;
}

static uint32_t cursor_hz(const pano_view_t *v)
{
	return v->center_hz + (uint32_t)(((int32_t)cursor - (int32_t)(PANO_BINS / 2u)) * (int32_t)v->step_hz);
}

static void pano_draw(void)
{
	const font_t *sm = ui_layout.small;
	pano_view_t v;
	uint8_t row[PANO_BINS];
	char buf[40], span[16];
	sbuf_t b;
	int w = gfx_width(), y, top, spec_h, end = ui_layout.hint_y, floor_dbm = -125;
	bool ok = ui_svc_pano_view(&v);

	gfx_clear(ui_col.bg);
	sb_init(&b, span, sizeof span);
	if (ok) {
		sb_chr(&b, '+');		// the width either side of the center
		sb_u32(&b, v.step_hz * (PANO_BINS / 2u) / 1000u, 1);
		sb_str(&b, "k");
	}
	y = ui_draw_top(ui_view(), &ui_st, TR(PANO_TITLE, "Panorama"), span) + 2;
	if (!ok) {
		gfx_text(sm, 0, y, TR(PANO_STARTING, "Starting..."), ui_col.dim);
		ui_draw_bottom(&ui_st, TR(HINT_BACK, "Back"));
		return;
	}
	// The cursor's frequency and level
	{
		bool have = ui_svc_pano_row(0, row);
		int x;

		if (have)
			floor_dbm = floor_of(row);
		sb_init(&b, buf, sizeof buf);
		sb_freq(&b, cursor_hz(&v));
		x = gfx_text(sm, 0, y, buf, ui_col.fg);
		if (have && row[cursor]) {
			sb_init(&b, buf, sizeof buf);
			sb_i32(&b, pano_dbm(row[cursor]));
			sb_str(&b, " dBm");
			gfx_text(sm, w - gfx_text_width(sm, buf), y, buf, ui_col.dim);
		}
		(void)x;
		y += sm->h + 2;
	}
	top = y;
	spec_h = (end - top) / 3;
	if (spec_h < 8)
		spec_h = (end - top) / 2;
	// The spectrum of the last sweep
	if (ui_svc_pano_row(0, row)) {
		for (unsigned i = 0; i < PANO_BINS; i++) {
			int x0 = (int)(i * (unsigned)w / PANO_BINS), x1 = (int)((i + 1u) * (unsigned)w / PANO_BINS);
			int h = row[i] ? (pano_dbm(row[i]) - floor_dbm) * spec_h / RANGE_DB : 0;

			h = h < 1 ? (row[i] ? 1 : 0) : h > spec_h ? spec_h : h;
			if (h)
				gfx_fill(x0, top + spec_h - h, x1 - x0 > 1 ? x1 - x0 - 1 : 1, h, ui_col.rx);
		}
	}
	gfx_hline(0, top + spec_h, w, ui_col.line);
	// The waterfall, newest on top: a row a pixel or two
	{
		int wf = top + spec_h + 1, rows = end - wf, px = gfx_height() >= 200 ? 3 : 2;

		for (unsigned age = 0; (int)(age * (unsigned)px) < rows && ui_svc_pano_row((uint8_t)age, row); age++) {
			int x = 0;

			for (unsigned i = 0; i < PANO_BINS; i++) {
				int x1 = (int)((i + 1u) * (unsigned)w / PANO_BINS);
				color_t c = heat(row[i], floor_dbm);

				if (c != ui_col.bg)
					gfx_fill(x, wf + (int)age * px, x1 - x, px, c);
				x = x1;
			}
		}
	}
	// The cursor, and the sweep's progress at the spectrum's foot
	{
		int cx = (int)((cursor * 2u + 1u) * (unsigned)w / (PANO_BINS * 2u));

		gfx_vline(cx, top, spec_h, ui_col.focus);
		gfx_hline(0, top + spec_h, (int)(v.bin * (unsigned)w / PANO_BINS), ui_col.rx);
	}
	ui_draw_bottom(&ui_st, TR(PANO_HINT, "Up/Dn tune  1-6 span"));
	ui_draw_banner(&ui_st);
}

static bool pano_key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_REPEAT;
	pano_view_t v;
	int step = 0;

	if (!ui_svc_pano_view(&v))
		return false;
	if (ev->action == ACT_ENC_STEP)
		step = ev->value > 0 ? 1 : ev->value < 0 ? -1 : 0;
	else if (press && ev->action == ACT_NAV_UP)
		step = 1;
	else if (press && ev->action == ACT_NAV_DOWN)
		step = -1;
	if (step) {
		int c = (int)cursor + step;

		cursor = (uint8_t)(c < 0 ? 0 : c >= (int)PANO_BINS ? PANO_BINS - 1u : (unsigned)c);
		ui_dirty();
		return true;
	}
	if (ev->gesture != GESTURE_PRESS)
		return false;
	// The span: Left / Right a step, or 1 (narrowest) to 6 (widest) where there are no arrows sideways
	if ((ev->action == ACT_NAV_LEFT && v.span > 0) || (ev->action == ACT_NAV_RIGHT && v.span + 1u < PANO_SPANS) ||
	    (ev->action >= ACT_DIGIT_1 && ev->action < ACT_DIGIT_1 + PANO_SPANS)) {
		uint8_t s = ev->action == ACT_NAV_LEFT ? (uint8_t)(v.span - 1u) : ev->action == ACT_NAV_RIGHT ?
			    (uint8_t)(v.span + 1u) : (uint8_t)(ev->action - ACT_DIGIT_1);

		ui_svc_pano_set(cursor_hz(&v), s);
		cursor = PANO_BINS / 2;		// the cursor's frequency stays under it
		ui_dirty();
		return true;
	}
	if (ev->action == ACT_SELECT) {
		ui_svc_pano_set(cursor_hz(&v), v.span);
		cursor = PANO_BINS / 2;
		ui_dirty();
		return true;
	}
	return false;
}

static void pano_enter(void) { cursor = PANO_BINS / 2; }

const ui_scr_def_t ui_pano_screen = {
	.name = "panorama", .flags = SF_FIELD, .draw = pano_draw, .key = pano_key, .enter = pano_enter,
};
#endif
