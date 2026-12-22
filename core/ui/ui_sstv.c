// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Tools > SSTV (CONFIG_SSTV, docs/spec/sstv.md): the picture coming in on the FM channel, the mode and its progress
// under it. The radio keeps receiving the channel. OK ends the picture coming in and listens for the next; Back
// leaves (the picture goes: its memory is the air modes').
#include "config.h"
#if CONFIG_SSTV
#include <string.h>
#include "ui_nav.h"
#include "ui_screens.h"
#include "ui_svc.h"
#include "gfx.h"
#include "fmt.h"
#include "i18n.h"
#include "radio/radio_sstv.h"

static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

// A 3-3-2 pixel on this panel: as it is on a color one; on a 16-color one dithered to the 8 corners of the color cube
// (the rest of the palette stays the UI's); on a monochrome one dithered to ink and paper
static color_t pixel(uint8_t p, int x, int y)
{
	unsigned r = (p >> 5) & 7u, g = (p >> 2) & 7u, b = p & 3u, t = bayer[y & 3][x & 3];

	switch (gfx_bpp()) {
	case 16:
		return sstv_rgb565(p);
	case 1:
		return (r * 2u * 16u / 7u + g * 5u * 16u / 7u + b * 16u / 3u) / 8u > t ? ui_col.fg : ui_col.bg;
	default:
		return RGB565(r * 16u / 7u > t ? 0xFF : 0, g * 16u / 7u > t ? 0xFF : 0, b * 16u / 3u > t ? 0xFF : 0);
	}
}

static tr_id_t status(const sstv_view_t *v)
{
	if (!v->running) {
		switch (v->why) {
		case SSTV_WHY_NOT_FM:
			return TRN(SSTV_NEED_FM, "Needs an FM channel");
		case SSTV_WHY_NO_MEM:
			return TRN(SSTV_NO_MEM, "Busy: a digital mode runs");
		case SSTV_WHY_NO_AUDIO:
			return TRN(SSTV_NO_AUDIO, "No receive audio");
		default:
			return TRN(SSTV_STARTING, "Starting...");
		}
	}
	if (v->state == SSTV_RX)
		return TR_NONE;
	return TRN(SSTV_LISTENING, "Listening for a picture");
}

static void sstv_draw(void)
{
	const font_t *sm = ui_layout.small;
	sstv_view_t v;
	uint8_t row[SSTV_W_MAX];
	char buf[40];
	sbuf_t b;
	int w = gfx_width(), y, end = ui_layout.hint_y;
	bool ok = ui_svc_sstv_view(&v);
	tr_id_t st = status(&v);

	gfx_clear(ui_col.bg);
	y = ui_draw_top(ui_view(), &ui_st, tr(TRX(WORD_SSTV, "SSTV")), ok ? v.mode : "") + 2;
	// The status line: what it waits for, or the picture's progress and the audio's tone
	sb_init(&b, buf, sizeof buf);
	if (st != TR_NONE) {
		gfx_text(sm, 0, y, tr(st), ok ? ui_col.dim : ui_col.fg);
	} else {
		sb_u32(&b, v.lines_done, 1);
		sb_chr(&b, '/');
		sb_u32(&b, v.lines, 1);
		gfx_text(sm, 0, y, buf, ui_col.rx);
	}
	if (ok && v.hz) {
		sb_init(&b, buf, sizeof buf);
		sb_u32(&b, v.hz, 1);
		sb_str(&b, " Hz");
		gfx_text(sm, w - gfx_text_width(sm, buf), y, buf, ui_col.dim);
	}
	y += sm->h + 2;
	// The picture, as large as fits at 4:3 (nearest pixel)
	if (ok && v.w && v.h && end - y > 8) {
		int dh = end - y - 1, dw = dh * 4 / 3;

		if (dw > w) {
			dw = w;
			dh = w * 3 / 4;
		}
		int x0 = (w - dw) / 2, have = -1;

		for (int dy = 0; dy < dh; dy++) {
			int sy = dy * v.h / dh;

			if (sy != have) {
				if (!ui_svc_sstv_row((uint16_t)sy, row, sizeof row))
					break;
				have = sy;
			}
			for (int dx = 0; dx < dw; dx++)
				gfx_pixel(x0 + dx, y + dy, pixel(row[dx * v.w / dw], x0 + dx, y + dy));
		}
		if (v.state == SSTV_RX && v.lines)	// how far the picture has come, at its side
			gfx_vline(x0 > 1 ? x0 - 2 : 0, y, dh * v.lines_done / v.lines, ui_col.rx);
	}
	ui_draw_bottom(&ui_st, TR(SSTV_HINT, "OK next picture"));
	ui_draw_banner(&ui_st);
}

static bool sstv_key(const input_event_t *ev)
{
	if (ev->gesture == GESTURE_PRESS && ev->action == ACT_SELECT) {
		ui_svc_sstv_rearm();
		ui_dirty();
		return true;
	}
	return false;
}

const ui_scr_def_t ui_sstv_screen = {
	.name = "sstv", .flags = SF_FIELD, .draw = sstv_draw, .key = sstv_key,
};
#endif
