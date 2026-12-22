// SPDX-License-Identifier: GPL-3.0-or-later
// TETRA trunked downlink (tetra_dl.h). Bits are kept packed, most significant first. Clauses are EN 300 392-2's
#include <stddef.h>
#include <string.h>
#include "tetra_dl.h"
#include "tetra_code.h"
#include "tetra_fm.h"

#define FILL_MAX	3u		// timeslots without speech filled in a row: past that the call has stopped
#define BURST_BITS	510u
#define N_TRAIN		0x343A74u		// normal training sequence 1 (9.4.4.3.2)
#define P_TRAIN		0x1E90DEu		// ... 2: the burst carries two half-slot blocks
#define Y_TRAIN		0x30673A7067ull		// synchronization training sequence (9.4.4.3.4)
#define Y_END		252u			// bits from a burst's start to the end of its training sequence
#define N_END		266u
#define NEAR_BITS	8u
#define MISSED_MAX	4u			// training sequences not seen in a row before the cadence is given up (8: a bit
					// fewer blocks in noise, 2: fewer speech frames read)
#define COAST_MAX	72u			// past MISSED_MAX the count goes on this long (a multiframe, 1 s): a training
					// sequence on it keeps the time, one off it gives it up
#define COAST_BITS	16u			// how far off the count a burst still is on it
#define BSCH_EVERY	64u			// with the time known, one sync burst in this many is read again

enum { BURST_NONE, BURST_FULL, BURST_HALVES, BURST_SYNC };

static unsigned hist(const tetra_dl_t *m, uint32_t i) { return tetra_get(m->hist, i & (TETRA_HIST_BITS - 1u)); }

static uint8_t hist_sure(const tetra_dl_t *m, uint32_t i)
{
	return (m->hist_sure[(i & (TETRA_HIST_BITS - 1u)) >> 1] >> (i & 1u ? 4 : 0)) & 15u;
}

// Reed-Muller (30,14) (8.2.3.2) by majority: each bit as received and from four sums of parity bits
static uint16_t rm3014(uint32_t w)
{
	static const uint16_t sum[14][4] = {
		{ 0x0474, 0x01B3, 0x031E, 0x06D9 }, { 0x0519, 0x0273, 0x00DE, 0x07B4 }, { 0x0692, 0x0355, 0x01F8, 0x043F },
		{ 0x39C0, 0x3C07, 0x3EAA, 0x3B6D }, { 0x5C19, 0x5EB4, 0x5B73, 0x59DE }, { 0x6B40, 0x6C2A, 0x6E87, 0x69ED },
		{ 0x7434, 0x7699, 0x71F3, 0x735E }, { 0xF952, 0xFC95, 0xFE38, 0xFBFF }, { 0x9906, 0x9CC1, 0x9E6C, 0x9BAB },
		{ 0xA885, 0xAA28, 0xAD42, 0xAFEF }, { 0xB043, 0xB584, 0xB729, 0xB2EE }, { 0xC922, 0xCE48, 0xCCE5, 0xCB8F },
		{ 0xD690, 0xD43D, 0xD357, 0xD1FA }, { 0xE04A, 0xE720, 0xE58D, 0xE2E7 },
	};
	uint16_t out = 0;

	// w: bit i is the i-th received
	for (unsigned i = 0; i < 14; i++) {
		unsigned votes = (w >> i) & 1u;

		for (unsigned j = 0; j < 4; j++)
			votes += tetra_pop32((w >> 14) & sum[i][j]) & 1u;
		out = (uint16_t)((out << 1) | (votes >= 3));
	}
	return out;
}

// Its code word, as received
static uint32_t rm3014_word(uint16_t v)
{
	static const uint16_t parity[14] = {
		0x06D9, 0x07B4, 0x043F, 0x3C07, 0x5C19, 0x6C2A, 0x7434, 0xFBFF,
		0x9CC1, 0xAD42, 0xB584, 0xCE48, 0xD690, 0xE720 };
	uint32_t w = 0;

	for (unsigned i = 0; i < 14; i++)
		if ((v >> (13 - i)) & 1u)
			w ^= 1u << i | (uint32_t)parity[i] << 14;
	return w;
}

// What a slot is for: no CRC tells a wrong one, and the majority above gives in to a few errors. A cell says the same few
// things over and over, so one of the last seen whole may be nearer to what came, by how sure each bit is
static uint16_t access(tetra_dl_t *m, uint32_t w, const uint8_t sure[30])
{
	uint16_t best = rm3014(w);
	uint32_t word = rm3014_word(best);
	unsigned least = 0;

	m->aach_ok = word == w;
	if (word == w) {
		for (unsigned i = 0; i < TETRA_AACH_SEEN; i++)
			if (m->aach[i] == w)
				return best;
		m->aach[m->aach_at] = w;
		m->aach_at = (uint8_t)((m->aach_at + 1u) % TETRA_AACH_SEEN);
		return best;
	}
	for (unsigned k = 0; k <= TETRA_AACH_SEEN; k++) {
		uint32_t c = k ? m->aach[k - 1] : word;
		unsigned cost = 0;

		if (k && !c)
			continue;
		for (unsigned i = 0; i < 30; i++)
			if (((c ^ w) >> i) & 1u)
				cost += 1u + sure[i];
		if (k && cost >= least)
			continue;
		least = cost;
		if (k)
			best = rm3014(c);
	}
	return best;
}

uint32_t tetra_dl_hz(const tetra_dl_t *m, uint16_t carrier, uint8_t band, uint8_t offset)
{
	static const int16_t off[4] = { 0, 6250, -6250, 12500 };

	if (!band) {
		band = m->band;
		offset = m->offset;
	}
	if (band < 1 || band > 9)
		return 0;
	return (uint32_t)((int32_t)(band * 100000000u + carrier * 25000u) + off[offset & 3u]);
}

void tetra_dl_neighbors(tetra_dl_t *m, const tetra_nb_t *nb, unsigned n)
{
	tetra_nb_t keep[TETRA_NB_MAX];
	unsigned kept = n < TETRA_NB_MAX ? n : TETRA_NB_MAX;

	memcpy(keep, nb, kept * sizeof *nb);
	// The neighbors named before and not now stay after these, the oldest dropped first: a cell with many neighbors
	// names only some of them in each broadcast
	for (unsigned i = 0; i < m->nb_n && kept < TETRA_NB_MAX; i++) {
		bool named = false;

		for (unsigned k = 0; k < n && !named; k++)
			named = nb[k].carrier == m->nb[i].carrier && nb[k].band == m->nb[i].band &&
				nb[k].offset == m->nb[i].offset;
		if (!named)
			keep[kept++] = m->nb[i];
	}
	memcpy(m->nb, keep, kept * sizeof *keep);
	m->nb_n = (uint8_t)kept;
}

// D-NWRK-BROADCAST (18.4.1.4.1): the neighbor cells
static void nwrk_broadcast(tetra_dl_t *m, const uint8_t *b, unsigned q, unsigned end)
{
	static const uint8_t width[10] = { 10, 10, 14, 14, 3, 4, 16, 12, 5, 6 };	// 18.5.17's optional elements
	tetra_nb_t nb[TETRA_NB_PDU];
	unsigned n = 0, resel;

	memset(nb, 0, sizeof nb);
	if (q + 19 > end)
		return;
	resel = tetra_val(b, q, 16);
	q += 18;
	if (tetra_get(b, q++)) {
		q += q < end && tetra_get(b, q) ? 49 : 1;		// network time
		if (q + 4 <= end && tetra_get(b, q)) {
			n = tetra_val(b, q + 1, 3);
			q += 4;
			for (unsigned i = 0; i < n; i++) {
				if (q + 23 > end)
					return;
				nb[i].cell_id = (uint8_t)tetra_val(b, q, 5);
				nb[i].carrier = (uint16_t)tetra_val(b, q + 10, 12);
				q += 22;
				if (!tetra_get(b, q++))
					continue;
				for (unsigned k = 0; k < 10; k++) {
					if (q >= end)
						return;
					if (!tetra_get(b, q++))
						continue;
					if (q + width[k] > end)
						return;
					if (k == 0) {
						nb[i].band = (uint8_t)tetra_val(b, q, 4);
						nb[i].offset = (uint8_t)tetra_val(b, q + 4, 2);
					} else if (k == 3) {
						nb[i].la = (uint16_t)tetra_val(b, q, 14);
					}
					q += width[k];
				}
			}
		}
	}
	tetra_dl_neighbors(m, nb, n);
	m->resel = (uint16_t)resel;
}

// The party that talks: presence bit, type, address
static uint32_t party(const uint8_t *b, unsigned q, unsigned end)
{
	if (q + 27 > end || !tetra_get(b, q) || tetra_val(b, q + 1, 2) == 0)
		return 0;
	return tetra_val(b, q + 3, 24);
}

// A clear TM-SDU: LLC basic link (21.2) -> MLE (18.5) -> CMCE (14.7)
static void sdu(tetra_dl_t *m, tetra_res_t *r, const uint8_t *b, unsigned q, unsigned end)
{
	unsigned llc, pd;

	if (q + 4 > end)
		return;
	llc = tetra_val(b, q, 4);
	q += 4;
	if (llc > 6 || llc == 3)
		return;					// not the basic link's data
	q += (llc & 3u) == 0 ? 2 : (llc & 3u) == 1 ? 1 : 0;	// N(R), N(S)
	if (llc >= 4) {					// with a frame check sequence
		if (end < q + 32)
			return;
		end -= 32;
	}
	if (q + 6 > end)
		return;
	pd = tetra_val(b, q, 3);
	if (pd == 5 && tetra_val(b, q + 3, 3) == 2)
		nwrk_broadcast(m, b, q + 6, end);
	if (pd != 2 || q + 8 > end)
		return;
	r->pdu = (uint8_t)tetra_val(b, q + 3, 5);
	q += 8;
	if (r->pdu == TETRA_D_SETUP) {
		if (q + 40 > end)
			return;
		r->call_id = (uint16_t)tetra_val(b, q, 14);
		r->service = (uint8_t)tetra_val(b, q + 20, 8);
		q += 35;
		if (!tetra_get(b, q++))
			return;
		q += q < end && tetra_get(b, q) ? 7 : 1;	// notification indicator
		q += q < end && tetra_get(b, q) ? 25 : 1;	// temporary address
		r->party = party(b, q, end);
	} else if (r->pdu == TETRA_D_TX_GRANTED) {
		if (q + 20 > end)
			return;
		r->call_id = (uint16_t)tetra_val(b, q, 14);
		q += 19;
		if (!tetra_get(b, q++))
			return;
		q += q < end && tetra_get(b, q) ? 7 : 1;
		r->party = party(b, q, end);
	} else if (r->pdu == TETRA_D_CONNECT || r->pdu == TETRA_D_TX_CEASED || r->pdu == TETRA_D_RELEASE) {
		if (q + 14 <= end)
			r->call_id = (uint16_t)tetra_val(b, q, 14);
	}
}

// A decrypted TM-SDU with an MLE protocol discriminator there isn't (18.5.21) was decrypted with the wrong key, or the
// wrong time; so is a CMCE PDU type there isn't (14.7.1): of those that come out at random, nearly one in two. Advanced
// link PDUs say nothing
static void judge(tetra_dl_t *m, const uint8_t *b, unsigned q, unsigned end)
{
	unsigned llc, pd;

	if (q + 4 > end)
		return;
	llc = tetra_val(b, q, 4);
	if (llc > 7)
		return;
	q += 4 + ((llc & 3u) == 0 ? 2u : (llc & 3u) == 1 ? 1u : 0u);
	if (q + 3 > end)
		return;
	pd = tetra_val(b, q, 3);
	if (pd == 0 || pd == 3 || pd == 7 || (pd == 2 && q + 8 <= end && tetra_val(b, q + 3, 5) - 17u < 14u))
		m->key_bad = (uint8_t)(m->key_bad + 4u > 16u ? 16u : m->key_bad + 4u);	// or a CMCE PDU there isn't
	else if (m->key_bad)
		m->key_bad--;
	if (m->key_bad >= TETRA_KEY_BAD)
		m->key_wrong = true;
	else if (!m->key_bad)
		m->key_wrong = false;
}

static void frag_add(tetra_dl_t *m, unsigned from, unsigned to)
{
	for (; from < to; from++) {
		if (m->frag_len >= sizeof m->frag * 8) {
			m->frag_on = false;
			return;
		}
		tetra_put(m->frag, m->frag_len++, tetra_get(m->bits, from));
	}
}

// The pending timeslot's key stream (EN 300 392-7 6.3): the key changed by TB5 for this carrier, location area and color
// code, the timeslot's time as its initial value; up to bit upto, made again from the start if it goes on further. False:
// no key, or the hyperframe not known yet
static bool keystream(tetra_dl_t *m, unsigned upto)
{
	static const int16_t off[4] = { 0, 6250, -6250, 12500 };
	const tetra_key_t *k = m->key;
	uint8_t eck[TETRA_KEY_BYTES];
	unsigned cn = m->main_cn;

	unsigned n = upto > 432u ? TETRA_KS_BYTES : (upto + 7u) / 8u;

	if (m->ks_state == 2 || (m->ks_state == 1 && n <= m->ks_len))
		return m->ks_state == 1;
	m->ks_state = 2;
	if (!k || k->alg == TETRA_TEA_NONE || !m->hyper_ok || !m->sysinfo || !m->pend_tn)
		return false;
	if (m->hz && m->band) {
		int32_t d = (int32_t)(m->hz - m->band * 100000000u) - off[m->offset & 3u];

		if (d < 0)
			return false;
		cn = (unsigned)((d + 12500) / 25000);
	}
	tetra_tb5(k->ck, cn, m->la, m->cc, eck);
	if (!tetra_tea(k->alg, eck, tetra_tea_iv(m->pend_tn, m->pend_fn, m->pend_mn, m->pend_hn), m->ks, n))
		return false;
	m->ks_state = 1;
	m->ks_len = (uint8_t)n;
	return true;
}

// Bits from to to of the block decoded, with the key stream from its start on: each TM-SDU starts it again (6.4.2.2)
static void decrypt(tetra_dl_t *m, unsigned from, unsigned to)
{
	for (unsigned i = 0, k = m->ks_base; from + i < to && k < 432; i++, k++)
		tetra_put(m->bits, from + i, tetra_get(m->bits, from + i) ^ tetra_get(m->ks, k));
}

static void tell(tetra_dl_t *m, const tetra_res_t *r)
{
	if (r->addr_type == 6 && r->usage_marker >= 4) {	// its traffic is as this PDU (6.7.1.3)
		uint32_t bit = 1u << (r->usage_marker & 31u);

		if (r->enc)
			m->um_enc[r->usage_marker >> 5] |= bit;
		else
			m->um_enc[r->usage_marker >> 5] &= ~bit;
	}
	m->resources++;
	if (m->on_res)
		m->on_res(m->res_ctx, r);
}

// MAC-RESOURCE at bit p. Returns where the next PDU starts, 0 nothing more to read
static unsigned resource(tetra_dl_t *m, unsigned p, unsigned nbits)
{
	const uint8_t *b = m->bits;
	bool fill = tetra_get(b, p + 2);
	unsigned li = tetra_val(b, p + 7, 6), at = tetra_val(b, p + 13, 3), q = p + 16, end;
	tetra_res_t r = { .pdu = TETRA_PDU_NONE };
	bool clear;

	if (!at)
		return 0;				// Null PDU
	if (li >= 62) {
		end = nbits;				// 62 the second half slot is stolen too, 63 a first fragment
		if (li == 62)
			m->second_stolen = true;
	} else if (!li || li > 58) {
		return 0;
	} else {
		end = p + li * 8 < nbits ? p + li * 8 : nbits;
	}
	r.addr_type = (uint8_t)at;
	r.enc = (uint8_t)tetra_val(b, p + 4, 2);
	r.tn = m->pend_tn;
	// The address fits whatever the length says: 16 + 24 + 10 bits at most, and the element bits after it
	if (q + 37 > nbits)
		return 0;
	if (at != 2) {
		r.ssi = tetra_val(b, q, 24);
		q += 24;
	}
	if (at == 2 || at == 5 || at == 7)
		q += 10;				// event label
	if (at == 6) {
		r.usage_marker = (uint8_t)tetra_val(b, q, 6);
		q += 6;
	}
	if (q + 3 > end)
		return 0;
	if (tetra_get(b, q++))
		q += 4;					// power control
	if (q < end && tetra_get(b, q++))
		q += 8;					// slot granting
	// Encrypted: what follows the channel allocation flag (6.7.1.2), but the fill bits; and the address is the ESI
	if (r.enc && q < end) {
		unsigned stop = tetra_no_fill(b, q + 1, end, fill);

		if (keystream(m, m->ks_base + stop - (q + 1))) {
			decrypt(m, q + 1, stop);
			r.dec = true;
		}
	}
	clear = r.enc == 0 || r.dec;
	if (q < end && tetra_get(b, q++)) {
		r.alloc = clear && q + 22 <= end;
		if (r.alloc) {				// channel allocation (21.5.2)
			unsigned up_down = tetra_val(b, q + 6, 2);

			r.timeslots = (uint8_t)tetra_val(b, q + 2, 4);
			r.carrier = (uint16_t)tetra_val(b, q + 10, 12);
			q += 22;
			if (q < end && tetra_get(b, q))
				q += 10;		// extended carrier numbering
			q++;
			if (q + 2 <= end && tetra_val(b, q, 2) == 0)
				q += 2;			// frame 18's monitoring pattern
			q += 2;
			if (!up_down)
				clear = false;		// an augmented one is not followed
		} else {
			clear = false;
		}
	}
	if (r.dec) {
		judge(m, b, q, tetra_no_fill(b, q, end, fill));
		if (m->key_wrong) {
			r.dec = r.alloc = false;	// as without the key
			clear = false;
		} else {
			m->decrypted++;
			if (at == 1 || at == 5 || at == 6)
				r.ssi = tetra_ssi(m->key->esi, r.ssi);
		}
	}
	if (li == 63) {
		m->frag_on = clear;
		m->frag_len = 0;
		m->frag_tn = m->pend_tn;
		m->frag_res = r;
		if (clear)
			frag_add(m, q, tetra_no_fill(b, q, end, fill));
	} else if (clear) {
		sdu(m, &r, b, q, tetra_no_fill(b, q, end, fill));
	}
	tell(m, &r);
	return li >= 62 ? 0 : end;
}

// MAC-FRAG and MAC-END (21.4.3.2, 21.4.3.3)
static unsigned fragment(tetra_dl_t *m, unsigned p, unsigned nbits)
{
	const uint8_t *b = m->bits;
	bool fill = tetra_get(b, p + 3), ours = m->frag_on && m->frag_tn == m->pend_tn;
	unsigned li, end, q = p + 11;

	bool enc = ours && m->frag_res.enc;

	if (enc && !keystream(m, m->ks_base + nbits)) {
		m->frag_on = ours = false;
		enc = false;
	}
	if (!tetra_get(b, p + 2)) {			// MAC-FRAG: all of it is the TM-SDU's
		if (ours) {
			unsigned stop = tetra_no_fill(b, p + 4, nbits, fill);

			if (enc)
				decrypt(m, p + 4, stop);
			frag_add(m, p + 4, stop);
		}
		return 0;
	}
	li = tetra_val(b, p + 5, 6);
	if (!li || li > 58)
		return 0;
	end = p + li * 8 < nbits ? p + li * 8 : nbits;
	if (tetra_get(b, q++))
		q += 8;					// slot granting
	if (enc && q < end)
		decrypt(m, q + 1, tetra_no_fill(b, q + 1, end, fill));	// MAC-END: as MAC-RESOURCE
	if (q < end && tetra_get(b, q++))
		ours = false;				// a channel allocation here is not followed
	if (ours && q <= end) {
		frag_add(m, q, tetra_no_fill(b, q, end, fill));
		if (m->frag_on) {
			tetra_res_t r = m->frag_res;

			sdu(m, &r, m->frag, 0, m->frag_len);
			if (r.pdu != TETRA_PDU_NONE)
				tell(m, &r);
		}
	}
	m->frag_on = false;
	return end;
}

// SYSINFO (21.4.4.1), with the D-MLE-SYSINFO behind it
static void sysinfo(tetra_dl_t *m, unsigned p)
{
	const uint8_t *b = m->bits;
	uint8_t band = (uint8_t)tetra_val(b, p + 16, 4);

	if (band >= 1 && band <= 9) {
		m->band = band;
		m->offset = (uint8_t)tetra_val(b, p + 20, 2);
		m->main_cn = (uint16_t)tetra_val(b, p + 4, 12);
		m->main_hz = tetra_dl_hz(m, m->main_cn, band, m->offset);
	}
	if (!tetra_get(b, p + 43) && m->pend_tn) {	// the hyperframe, not the CCK's identifier
		m->hn = (uint16_t)tetra_val(b, p + 44, 16);
		m->pend_hn = m->hn;
		m->hyper_ok = true;
	}
	m->la = (uint16_t)tetra_val(b, p + 82, 14);
	m->services = (uint16_t)tetra_val(b, p + 112, 12);
	m->sysinfo = true;
}

// A signaling block: SCH/F (n 432) or SCH/HD, BNCH, STCH (216) at bits a and b of the history
static void block(tetra_dl_t *m, uint32_t a, uint32_t b, unsigned n, unsigned ks_base)
{
	uint8_t c[54];
	unsigned nbits = n * 2 / 3 - 20, p = 0;

	m->second_stolen = false;
	m->ks_base = (uint16_t)ks_base;
	for (unsigned i = 0; i < n; i++) {
		uint32_t at = i < 216 ? a + i : b + i - 216;

		tetra_put(c, i, hist(m, at) ^ tetra_get(m->seq, i));
		m->sure[i] = hist_sure(m, at);
	}
	if (!tetra_decode(c, m->sure, n, m->surv, m->bits)) {
		if (!m->guess)
			m->crc_bad++;		// a guessed burst's is no measure of the reception
		return;
	}
	m->crc_good++;
	while (p + 16 <= nbits) {
		unsigned type = tetra_val(m->bits, p, 2);

		if (type == 2 && !p && nbits == 124 && tetra_val(m->bits, 2, 2) == 0)
			sysinfo(m, 0);
		p = type == 0 ? resource(m, p, nbits) : type == 1 ? fragment(m, p, nbits) : 0;
		if (!p)
			return;				// nothing follows
	}
}

// The synchronization burst's BSCH (21.4.4.2): time and scrambling code
static void bsch(tetra_dl_t *m, uint32_t start)
{
	uint8_t seq[15], d[10];
	uint32_t fn, mn;

	tetra_scramble(seq, 120, 3);
	for (unsigned i = 0; i < 120; i++) {
		tetra_put(seq, i, hist(m, start + 94 + i) ^ tetra_get(seq, i));
		m->sure[i] = hist_sure(m, start + 94 + i);
	}
	if (!tetra_decode(seq, m->sure, 120, m->surv, d))
		return;
	fn = tetra_val(d, 12, 5);
	mn = tetra_val(d, 17, 6);
	if (fn < 1 || fn > 18 || mn < 1 || mn > 60)
		return;
	// This burst's time; the one being received now, if its training is already in, is counted on from it
	m->tn = (uint8_t)(tetra_val(d, 10, 2) + 1);
	m->fn = (uint8_t)fn;
	m->mn = (uint8_t)mn;
	m->time_ok = true;
	m->bsch++;
	m->cc = (uint8_t)tetra_val(d, 4, 6);
	m->mcc = (uint16_t)tetra_val(d, 31, 10);
	m->mnc = (uint16_t)tetra_val(d, 41, 14);
	// 8.2.5.2: the code is the 30-bit extended color code and two ones
	tetra_scramble(m->seq, 432, ((((uint32_t)m->mcc << 20) | ((uint32_t)m->mnc << 6) | m->cc) << 2) | 3u);
	m->valid = true;
}

static void traffic(tetra_dl_t *m, uint32_t s, uint8_t um, bool stolen)
{
	uint8_t slot[54];

	m->traffic++;
	if (!m->on_slot || (m->only_um && m->only_um != um))
		return;
	for (unsigned i = 0; i < 432; i++) {
		uint32_t at = i < 216 ? s + 14 + i : s + 282 + i - 216;

		tetra_put(slot, i, hist(m, at));
		m->sure[i] = hist_sure(m, at);
	}
	for (unsigned i = 0; i < sizeof slot; i++)
		slot[i] ^= m->seq[i];
	m->talk_um = um;
	m->talk_tn = m->pend_tn;
	m->fills = 0;
	m->slot_ks = (m->um_enc[um >> 5] >> (um & 31u)) & 1u && !m->key_wrong && keystream(m, stolen ? 353u : 274u) ? m->ks : NULL;
	m->on_slot(m->res_ctx, um, slot, m->sure, stolen);
	m->slot_ks = NULL;
}

// Timeslot tn of frame fn brought no speech. The listener's decoder carries the sound on over a lost one (a burst not
// seen, both halves signaling); without it the queue to the speaker runs dry and the hole is heard, later
static void fill(tetra_dl_t *m, uint8_t tn, uint8_t fn)
{
	if (!m->talk_um || m->talk_um != m->only_um || tn != m->talk_tn || fn == 18 || !m->on_slot || m->fills >= FILL_MAX)
		return;
	m->fills++;
	m->filled++;
	m->on_slot(m->res_ctx, m->talk_um, NULL, NULL, false);
}

static void burst_read(tetra_dl_t *m)
{
	uint32_t s = m->pending, w = 0;
	uint8_t sure[30];
	unsigned aach, f1;
	bool control;

	if (m->pend_type == BURST_SYNC) {
		if (!m->time_ok || (m->sb_count++ % BSCH_EVERY) == 0)
			bsch(m, s);
		return;
	}
	if (!m->valid)
		return;
	for (unsigned i = 0; i < 30; i++) {	// the broadcast block, around the training sequence
		uint32_t at = i < 14 ? s + 230 + i : s + 252 + i;

		w |= (uint32_t)(hist(m, at) ^ tetra_get(m->seq, i)) << i;
		sure[i] = hist_sure(m, at);
	}
	aach = access(m, w, sure);
	f1 = (aach >> 6) & 0x3Fu;
	if (m->talk_um && m->talk_um == m->only_um && m->pend_tn == m->talk_tn && m->pend_fn != 18) {
		// The call's own timeslot. With errors, the assignment may have been taken for another call's: it is still this
		// one's, and the speech's CRC says whether it was
		if (!m->aach_ok) {
			f1 = m->talk_um;
			aach = 1u << 12 | f1 << 6;
		} else if ((aach >> 12) == 0 || f1 != m->talk_um) {
			m->talk_um = 0;			// the call left it
		}
	}
	control = m->pend_fn == 18 || (aach >> 12) == 0 || f1 < 4;	// frame 18 is control whatever it says
	if (m->pend_tn && m->pend_fn != 18)
		m->slot[m->pend_tn - 1] = (uint8_t)((aach >> 12) == 0 ? 2 : f1);
	if (!control)
		m->um_seen[f1 >> 5] |= 1u << (f1 & 31u);
	if (control && m->pend_type == BURST_FULL) {
		block(m, s + 14, s + 282, 432, 0);
	} else if (control) {
		block(m, s + 14, 0, 216, 0);
		block(m, s + 282, 0, 216, 216);
	} else if (m->pend_type == BURST_HALVES) {	// a stolen half slot, and maybe the other one
		block(m, s + 14, 0, 216, 0);
		if (m->second_stolen)
			block(m, s + 282, 0, 216, 216);
		else
			traffic(m, s, (uint8_t)f1, true);
	} else {
		traffic(m, s, (uint8_t)f1, false);
	}
}

static void burst(tetra_dl_t *m)
{
	uint8_t tn = m->pend_tn, fn = m->pend_fn;
	uint32_t before = m->traffic;

	m->ks_state = 0;
	burst_read(m);
	if (m->traffic == before)
		fill(m, tn, fn);
}

static void next_slot(tetra_dl_t *m)
{
	if (!m->time_ok || ++m->tn <= 4)
		return;
	m->tn = 1;
	if (++m->fn <= 18)
		return;
	m->fn = 1;
	if (++m->mn > 60) {
		m->mn = 1;
		m->hn++;
	}
}

static void rx_bit(tetra_dl_t *m, unsigned bit, unsigned sure)
{
	uint32_t t22, end = 0;
	unsigned en, ep, ey;
	bool at_y, at_n, open;
	uint8_t type = BURST_NONE;

	uint8_t *h = &m->hist_sure[(m->w & (TETRA_HIST_BITS - 1u)) >> 1];

	tetra_put(m->hist, m->w & (TETRA_HIST_BITS - 1u), bit);
	*h = (uint8_t)(m->w & 1u ? (*h & 15u) | sure << 4 : (*h & 0xF0u) | sure);
	m->w++;
	m->since++;
	m->sr = (m->sr << 1) | bit;
	t22 = (uint32_t)m->sr & 0x3FFFFFu;
	en = tetra_pop32(t22 ^ N_TRAIN);
	ep = tetra_pop32(t22 ^ P_TRAIN);
	ey = tetra_pop32((uint32_t)(m->sr ^ Y_TRAIN)) + tetra_pop32((uint32_t)((m->sr ^ Y_TRAIN) >> 32) & 0x3Fu);
	// since: bits since the last burst's start. Errors are taken where a training sequence is due, hardly any near
	// it (a sample lost moves the cadence). In between nothing is, until one didn't come: speech looks like one now and
	// then, and a burst too many costs the next blocks and puts the slot count out
	at_y = m->synced && m->since == BURST_BITS + Y_END;
	at_n = m->synced && m->since == BURST_BITS + N_END;
	if (at_n) {
		m->at_en = (uint8_t)en;
		m->at_ep = (uint8_t)ep;
	}
	open = !m->synced || m->missed || m->since >= BURST_BITS + Y_END - NEAR_BITS;
	if (open && ey <= (at_y ? 9u : 2u)) {
		type = BURST_SYNC;
		end = Y_END;
	} else if (open && en <= ep && en <= (at_n ? 6u : 1u)) {
		type = BURST_FULL;
		end = N_END;
	} else if (open && ep <= (at_n ? 6u : 1u)) {
		type = BURST_HALVES;
		end = N_END;
	}
	if (type != BURST_NONE) {
		// Bursts lost for a while: the time counted on holds if this one falls on the count (the one counted last, seen
		// late, or the next); off it, past MISSED_MAX, the count went astray (samples lost) and the time is given up
		int32_t d = (int32_t)(m->since - end), off = d >= (int32_t)(BURST_BITS / 2) ? d - (int32_t)BURST_BITS : d;
		bool near = off <= (int32_t)COAST_BITS && off >= -(int32_t)COAST_BITS, same = m->missed && near && d == off;

		if (m->missed > MISSED_MAX && !near) {
			m->time_ok = false;
			memset(m->slot, 0xFF, sizeof m->slot);
		}
		m->train_err = (uint8_t)(type == BURST_SYNC ? ey : type == BURST_FULL ? en : ep);
		m->slip = (int8_t)(!m->synced ? 0 : off > 99 ? 99 : off < -99 ? -99 : off);
		m->guess = false;
		m->synced = true;
		m->missed = 0;
		m->since = end;
		m->bursts++;
		if (!same)
			next_slot(m);
		m->pending = m->w - end;
		m->pend_type = type;
		m->have_pend = true;
		m->pend_tn = m->time_ok ? m->tn : 0;
		m->pend_fn = m->time_ok ? m->fn : 0;
		m->pend_mn = m->mn;
		m->pend_hn = m->hn;
	} else if (m->synced && m->since > BURST_BITS + N_END + 2) {
		m->since -= BURST_BITS;		// not seen: the cadence holds for a few
		next_slot(m);
		if (++m->missed > COAST_MAX) {
			m->synced = false;
			m->time_ok = false;
			memset(m->slot, 0xFF, sizeof m->slot);
		} else if (m->missed <= MISSED_MAX && m->time_ok && !m->have_pend) {
			// Read anyway: errors in the training sequence leave the rest to the codes. The speech's and the blocks'
			// CRCs say whether it was one, and a timeslot of the call that isn't comes out filled as before
			m->guess = true;
			m->train_err = m->at_en < m->at_ep ? m->at_en : m->at_ep;
			m->slip = 0;
			m->pending = m->w - m->since;
			m->pend_type = m->at_en <= m->at_ep ? BURST_FULL : BURST_HALVES;
			m->have_pend = true;
			m->pend_tn = m->tn;
			m->pend_fn = m->fn;
			m->pend_mn = m->mn;
			m->pend_hn = m->hn;
		} else {
			fill(m, m->tn, m->fn);
		}
	}
	if (m->have_pend && m->w - m->pending >= BURST_BITS) {
		m->have_pend = false;
		burst(m);
	}
}

void tetra_dl_rx(tetra_dl_t *m, uint8_t dibit)
{
	rx_bit(m, (dibit >> 1) & 1u, TETRA_SURE(dibit, true));
	rx_bit(m, dibit & 1u, TETRA_SURE(dibit, false));
}

void tetra_dl_init(tetra_dl_t *m, tetra_res_fn fn, void *ctx)
{
	memset(m, 0, sizeof *m);
	memset(m->slot, 0xFF, sizeof m->slot);
	m->on_res = fn;
	m->res_ctx = ctx;
}

void tetra_dl_retune(tetra_dl_t *m, bool same_cell)
{
	m->hz = 0;
	if (!same_cell) {
		tetra_slot_fn on_slot = m->on_slot;
		const tetra_key_t *key = m->key;

		tetra_dl_init(m, m->on_res, m->res_ctx);
		m->on_slot = on_slot;
		m->key = key;
		return;
	}
	m->synced = m->have_pend = m->time_ok = m->frag_on = false;
	m->talk_um = 0;
	m->missed = m->sb_count = 0;
	memset(m->slot, 0xFF, sizeof m->slot);
}
