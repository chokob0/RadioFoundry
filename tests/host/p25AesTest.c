// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// P25 AES-256 voice decryption (core/p25/p25_aes.c): the MI's LFSR both ways, the IV, the key stream against vectors
// made with a separate AES implementation (OpenSSL's, in OFB mode), and where each voice frame takes its bytes.

#include <stdio.h>
#include <string.h>
#include "p25/p25_aes.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void hex(const char *s, uint8_t *out, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		unsigned v;
		sscanf(&s[2 * i], "%2x", &v);
		out[i] = (uint8_t)v;
	}
}

// A test key, made up for this test (random, never a network's)
static const char KEY[] = "0f13c5fe00082e38ffe8ec3b5b1c4c6cf9fef00d5b0c3fbba78b591680d94436";
#define MI 0x1234567890abcdefull

static void test_lfsr(void)
{
	uint8_t iv[16], want[16];

	p25_aes_iv(MI, iv);
	hex("1234567890abcdef6fe2802aa403828b", want, 16);
	CHECK(!memcmp(iv, want, 16), "IV");
	CHECK(p25_mi_next(MI) == 0x6fe2802aa403828bull, "next MI");
	CHECK(p25_mi_prev(p25_mi_next(MI)) == MI, "MI back");
	uint64_t m = 0xfedcba9876543210ull;
	for (int i = 0; i < 20; i++)
		m = p25_mi_next(m);
	for (int i = 0; i < 20; i++)
		m = p25_mi_prev(m);
	CHECK(m == 0xfedcba9876543210ull, "20 superframes on and back");
	uint8_t mi9[9] = { 0x12, 0x34, 0x56, 0x78, 0x90, 0xab, 0xcd, 0xef, 0x00 };
	CHECK(p25_mi_get(mi9) == MI, "MI from its octets");
	uint8_t put[9];
	memset(put, 0xFF, sizeof put);
	p25_mi_put(put, MI);
	CHECK(!memcmp(put, mi9, 9), "MI to its octets");
}

static void test_stream(void)
{
	static p25_aes_t a;
	uint8_t key[32], buf[32], want[32];

	hex(KEY, key, 32);
	p25_aes_clear(&a);
	CHECK(!p25_aes_use(&a, 1), "no key");
	CHECK(p25_aes_add(&a, 1, key), "add");
	CHECK(p25_aes_use(&a, 1), "use");
	p25_aes_start(&a, MI);
	memset(buf, 0, sizeof buf);
	p25_aes_apply(&a, 0, buf, 32);
	hex("fb995e323f9b3b69c89db25197f4f4c6d4d10354209244a2b5b2d39c193ae9e3", want, 32);
	CHECK(!memcmp(buf, want, 32), "the first two blocks");

	// The frames' offsets, out of order (going back makes the stream again)
	struct { uint16_t off; const char *ks; } v[] = {
		{ 128, "62a626c1613d2b3d0ff607" }, { 27, "9c193ae9e333b54621ebb4" }, { 226, "91996fda3b661c1157d73b" },
	};
	for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
		memset(buf, 0, 11);
		p25_aes_apply(&a, v[i].off, buf, 11);
		hex(v[i].ks, want, 11);
		CHECK(!memcmp(buf, want, 11), "key stream at %u", v[i].off);
	}
	// Past the end: untouched
	memset(buf, 0x5a, 4);
	p25_aes_apply(&a, 254, buf, 4);
	CHECK(buf[2] == 0x5a && buf[3] == 0x5a, "past 256");

	// A key ID not held: nothing applied
	CHECK(!p25_aes_use(&a, 7), "other key ID");
	memset(buf, 0, 4);
	p25_aes_apply(&a, 0, buf, 4);
	CHECK(!buf[0] && !buf[1] && !buf[2] && !buf[3], "no key, no XOR");

	// Four key IDs fit, a fifth doesn't; the same one again replaces it
	for (uint16_t k = 2; k <= 4; k++)
		CHECK(p25_aes_add(&a, k, key), "add %u", k);
	CHECK(!p25_aes_add(&a, 5, key), "full");
	CHECK(p25_aes_add(&a, 3, key), "again");
	p25_aes_wipe(&a);
	CHECK(!p25_aes_use(&a, 1), "wiped");
}

static void test_offsets(void)
{
	CHECK(p25_aes_ldu_offset(false, 0) == 27, "LDU1 frame 0");
	CHECK(p25_aes_ldu_offset(false, 7) == 104, "LDU1 frame 7");
	CHECK(p25_aes_ldu_offset(false, 8) == 117, "LDU1 frame 8");
	CHECK(p25_aes_ldu_offset(true, 0) == 128, "LDU2 frame 0");
	CHECK(p25_aes_ldu_offset(true, 8) == 218, "LDU2 frame 8");
	CHECK(p25_aes_lsd_offset(false) == 115 && p25_aes_lsd_offset(true) == 216, "low speed data");
	CHECK(p25_aes_ldu_offset(true, 8) + 11u <= P25_AES_KS_BYTES, "fits");
}

int main(void)
{
	test_lfsr();
	test_stream();
	test_offsets();
	printf("p25AesTest: %d checks, %d failures\n", checks, failures);
	if (failures)
		return 1;
	printf("p25AesTest: all passed\n");
	return 0;
}
