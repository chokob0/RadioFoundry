// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// M17 channels in the codeplug (m17_codeplug.h)
#include <string.h>
#include "config.h"
#include "m17/m17_codeplug.h"
#include "codeplug/codeplug_tag.h"
#include "codeplug/codeplug_modes.h"

#if CONFIG_M17

// The M17 alphabet, as m17_callsign_encode takes it (lower case reads as upper)
static bool m17_char(char c)
{
	return c == ' ' || c == '-' || c == '/' || c == '.' || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

void m17_conv_decode(const uint8_t *b, int len, m17_conv_t *out)
{
	unsigned n = 0;

	memset(out, 0, sizeof *out);
	out->can = len >= 1 ? (uint8_t)(b[0] & M17_CP_CAN_MASK) : 0u;
	for (int i = 1; i < len && i <= (int)M17_CALLSIGN_CHARS; i++) {
		char c = (char)b[i];

		if (c >= 'a' && c <= 'z')
			c = (char)(c - 'a' + 'A');
		out->dest[n++] = c >= 0x20 && c <= 0x7E ? c : ' ';
	}
	while (n && out->dest[n - 1] == ' ')
		n--;
	out->dest[n] = '\0';
	// Leading spaces are not part of a call sign either
	unsigned lead = 0;

	while (out->dest[lead] == ' ')
		lead++;
	memmove(out->dest, out->dest + lead, n - lead + 1u);
	if (!out->dest[0] || !strcmp(out->dest, "ALL") || !strcmp(out->dest, "@ALL"))
		strcpy(out->dest, M17_DEST_ALL);
}

bool m17_conv_encode(const m17_conv_t *c, uint8_t out[M17_CP_CONV_LEN])
{
	const char *s = c->dest;

	memset(out, ' ', M17_CP_CONV_LEN);
	out[0] = (uint8_t)(c->can & M17_CP_CAN_MASK);
	while (*s == ' ')
		s++;
	if (!*s || !strcmp(s, "@ALL") || !strcmp(s, "@all") || !strcmp(s, "ALL") || !strcmp(s, "all"))
		return true;	// broadcast: all spaces
	size_t n = strlen(s);

	while (n && s[n - 1] == ' ')
		n--;
	if (n > M17_CALLSIGN_CHARS)
		return false;
	for (size_t i = 0; i < n; i++) {
		char ch = s[i];

		if (ch >= 'a' && ch <= 'z')
			ch = (char)(ch - 'a' + 'A');
		if (!m17_char(ch))
			return false;
		out[1 + i] = (uint8_t)ch;
	}
	return true;
}

bool m17_conv_load(uint16_t number, const channel_t *ch, m17_conv_t *out)
{
	uint8_t b[M17_CP_CONV_LEN + CODEPLUG_TAG_HEAD_MAX];
	int len;

	if (number == 0 || ch->kind != CODEPLUG_KIND_M17)
		return false;
	len = codeplug_tag_params(number, ch, b, (uint16_t)M17_CP_CONV_LEN);
	if (len < 0)
		return false;
	m17_conv_decode(b, len < (int)M17_CP_CONV_LEN ? len : (int)M17_CP_CONV_LEN, out);
	return true;
}

bool m17_conv_save(uint16_t number, const channel_t *ch, const m17_conv_t *conv)
{
	channel_t c = *ch;
	uint8_t blk[M17_CP_CONV_LEN];
	uint8_t system = ch->kind == CODEPLUG_KIND_M17 ? ch->system : CODEPLUG_SYSTEM_NONE;
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_M17, .system = system, .flags = ch->rx_only ? 0u : CODEPLUG_TAG_TX };

	if (!m17_conv_encode(conv, blk))
		return false;
	c.kind = CODEPLUG_KIND_M17;
	c.system = system;
	c.mode = RADIO_MODE_DMR;
	c.bw = RADIO_BW_12K5;
	c.rx_only = true;
	return codeplug_set_channel(number, &c) && (codeplug_tag_rewrite(number, c.name, &t, blk, sizeof blk) ||
						     codeplug_tag_write(number, c.name, &t, blk, sizeof blk));
}

#endif	// CONFIG_M17
