/*
 * Host test of osfmk/arm64/x1e_rpmh_sleep.h (0056). Addresses, clock domains and TCS contents are the ones read on the SFA14-11.
 * clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I <patched xnu>/osfmk/arm64 test_sleep_votes.c -o /tmp/votes && /tmp/votes
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "x1e_rpmh_sleep.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

/* ---- command database ---- */
struct entry { const char *name; uint32_t addr; int domain; };      /* domain -1: rail */
static const struct entry acer_db[] = {
	{ "cx.lvl", 0x30000, -1 }, { "mx.lvl", 0x30010, -1 }, { "ebi.lvl", 0x30020, -1 }, { "lcx.lvl", 0x30030, -1 },
	{ "lmx.lvl", 0x30040, -1 }, { "gfx.lvl", 0x30050, -1 }, { "ddr.lvl", 0x30070, -1 }, { "mmcx.lvl", 0x30080, -1 },
	{ "nsp.lvl", 0x30090, -1 }, { "mxc.lvl", 0x300a0, -1 }, { "lnoc.lvl", 0x300b0, -1 }, { "gmxc.lvl", 0x300c0, -1 },
	{ "xo2.lvl", 0x300d0, -1 }, { "xo.lvl", 0x300e0, -1 },
	{ "MC0", 0x50000, 0 }, { "SH0", 0x50004, 1 }, { "SH1", 0x50008, 1 }, { "PC0", 0x5000c, 2 }, { "SN0", 0x50010, 3 },
	{ "SN1", 0x50014, 3 }, { "SN2", 0x50018, 3 }, { "SN3", 0x5001c, 3 }, { "SN4", 0x50020, 3 }, { "MM0", 0x50024, 4 },
	{ "MM1", 0x50028, 4 }, { "CN0", 0x5002c, 5 }, { "CN1", 0x50030, 5 }, { "CE0", 0x50034, 6 }, { "QUP0", 0x50038, 8 },
	{ "QUP1", 0x5003c, 8 }, { "QUP2", 0x50040, 8 }, { "CO0", 0x50044, 9 }, { "LP0", 0x50048, 10 }, { "ALC", 0x5004c, 11 },
	{ "ACV", 0x50068, 12 }, { "MC1", 0x50074, 0 }, { "MC2", 0x5007c, 0 }, { "SH2", 0x50078, 1 },
};
#define ENTRIES (sizeof(acer_db) / sizeof(acer_db[0]))
static uint32_t db_words[X1E_CMD_DB_SIZE / 4];

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

static void
make_db(const char *without)
{
	uint8_t *b = (uint8_t *)db_words;
	size_t at = 144;
	memset(db_words, 0, sizeof(db_words));
	put32(b + 4, X1E_CMD_DB_MAGIC);
	for (int bus = 0; bus < 2; bus++) {
		uint8_t *slave = b + 8 + 16 * bus;
		size_t n = 0, k = 0;
		for (size_t i = 0; i < ENTRIES; i++) {
			n += (acer_db[i].domain >= 0) == bus && (!without || strcmp(acer_db[i].name, without));
		}
		const size_t data = at + 24 * n;
		put16(slave, bus ? 5 : 3); put16(slave + 2, (unsigned)(at - 144)); put16(slave + 4, (unsigned)(data - 144)); put16(slave + 6, (unsigned)n);
		for (size_t i = 0; i < ENTRIES; i++) {
			if ((acer_db[i].domain >= 0) != bus || (without && !strcmp(acer_db[i].name, without))) {
				continue;
			}
			uint8_t *e = b + at + 24 * k;
			memcpy(e, acer_db[i].name, strlen(acer_db[i].name));
			put32(e + 16, acer_db[i].addr); put16(e + 20, 8); put16(e + 22, (unsigned)(8 * k));
			if (bus) {
				b[data + 8 * k + 6] = (uint8_t)acer_db[i].domain;
			}
			k++;
		}
		at = data + 8 * n;
	}
}

/* ---- RSC ---- */
static uint32_t regs[X1E_RSC_SIZE / 4];
static struct { uint32_t reg, value; } wlog[512];
static unsigned writes, reads, stuck_reg, stuck_left;

static uint32_t rd(void *ctx, uint32_t off) { reads++; CHECK(off < X1E_RSC_SIZE && !(off & 3)); return ((uint32_t *)ctx)[off / 4]; }
static void
wr(void *ctx, uint32_t off, uint32_t v)
{
	/* Only sleep and wake sets may ever be written. */
	CHECK(off >= x1e_tcs_reg(X1E_TCS_SLEEP, 0) && off < x1e_tcs_reg(X1E_TCS_N, 0) && !(off & 3));
	CHECK(writes < 512);
	wlog[writes].reg = off; wlog[writes++].value = v;
	if (off == stuck_reg && stuck_left) { stuck_left--; return; }
	((uint32_t *)ctx)[off / 4] = v;
}
static const struct x1e_rsc_io io = { regs, rd, wr, NULL };

static void slot(unsigned tcs, unsigned c, uint32_t addr, uint32_t data)
{
	regs[x1e_tcs_cmd(tcs, c, X1E_TCS_ADDR) / 4] = addr;
	regs[x1e_tcs_cmd(tcs, c, X1E_TCS_DATA) / 4] = data;
}

static void
reset(unsigned cmds)
{
	static const uint32_t boot[16][2] = {
		{ 0x50000, 0x610726ac }, { 0x50008, 0x21145356 }, { 0x50004, 0x610726ac }, { 0x50020, 0x2190c140 },
		{ 0x50010, 0x6190c140 }, { 0x5002c, 0x60000001 }, { 0x50068, 0x60000008 }, { 0x50010, 0x60a08140 },
		{ 0x50028, 0x20000001 }, { 0x50024, 0x61edd09f }, { 0x50030, 0 }, { 0x5002c, 0x60000001 },
		{ 0x50034, 0x40000000 }, { 0x50040, 0 }, { 0x5003c, 0x20004001 }, { 0x50038, 0x40000000 },
	};
	memset(regs, 0, sizeof(regs));
	writes = reads = stuck_reg = stuck_left = 0;
	regs[X1E_RSC_ID / 4] = 0x30000;
	regs[X1E_RSC_SOLVER / 4] = 0x04010100;
	regs[X1E_RSC_CONFIG / 4] = 0x000c8104 | cmds << 27;
	for (unsigned t = 0; t < 8; t++) {
		regs[x1e_tcs_reg(t, X1E_TCS_STATUS) / 4] = 1;
	}
	for (unsigned c = 0; c < 16; c++) {
		slot(0, c, boot[c][0], boot[c][1]);
	}
	slot(1, 0, 0x50004, 0x60000800); slot(1, 1, 0x50000, 0x60000400);   /* memory governor, below the boot vote */
	slot(1, 2, 0x30090, 0); slot(1, 3, 0x300e0, 3);                     /* left by the NPU loader */
	slot(2, 0, 0x40504, 1);
}

static struct x1e_rpmh_db db;
static struct x1e_rpmh_report rep;

static int
target(const char *name)
{
	for (unsigned t = 0; t < X1E_RPMH_TARGETS; t++) {
		if (!strcmp(x1e_rpmh_targets[t].name, name)) {
			return (int)t;
		}
	}
	printf("no target %s\n", name);
	exit(1);
}

struct want { const char *name; uint32_t sleep, wake; };
static void
expect(uint32_t mask, const struct want *w, unsigned n)
{
	reset(16);
	CHECK(x1e_rpmh_arm(&io, &db, mask, false, &rep) == X1E_RPMH_OK);
	uint32_t bits = 0;
	for (unsigned i = 0; i < n; i++) {
		const int t = target(w[i].name);
		bits |= 1u << t;
		if (rep.plan.sleep_data[t] != w[i].sleep || rep.plan.wake_data[t] != w[i].wake) {
			printf("mask %#x %s: %#x>%#x, expected %#x>%#x\n", mask, w[i].name, rep.plan.sleep_data[t], rep.plan.wake_data[t], w[i].sleep, w[i].wake);
			exit(1);
		}
	}
	CHECK(rep.plan.in_sleep == bits && rep.plan.in_wake == bits);
}

/* What the hardware would send must be complete, committed once per domain and free of forbidden addresses. */
static void
check_armed(uint32_t mask)
{
	uint32_t seen[2] = { 0, 0 };
	for (unsigned set = 0; set < 2; set++) {
		unsigned commits[16] = { 0 }, last[16], home[16];
		memset(home, 0xff, sizeof(home)); memset(last, 0, sizeof(last));
		for (unsigned s = 0; s < 2; s++) {
			const unsigned tcs = (set ? X1E_TCS_WAKE : X1E_TCS_SLEEP) + s;
			const uint32_t enable = regs[x1e_tcs_reg(tcs, X1E_TCS_ENABLE) / 4];
			CHECK((enable & (enable + 1)) == 0);
			for (unsigned c = 0; enable >> c; c++) {
				const uint32_t addr = regs[x1e_tcs_cmd(tcs, c, X1E_TCS_ADDR) / 4];
				const uint32_t data = regs[x1e_tcs_cmd(tcs, c, X1E_TCS_DATA) / 4];
				const uint32_t id = regs[x1e_tcs_cmd(tcs, c, X1E_TCS_MSGID) / 4];
				unsigned t = 0;
				while (t < X1E_RPMH_TARGETS && db.addr[t] != addr) t++;
				CHECK(t < X1E_RPMH_TARGETS);
				CHECK(addr != 0x30080 && addr != 0x300b0 && addr != 0x300d0 && addr != 0x300e0);
				CHECK(!(seen[set] & (1u << t)));
				seen[set] |= 1u << t;
				if (x1e_rpmh_targets[t].bus) {
					const unsigned d = db.domain[t];
					CHECK(home[d] == ~0u || home[d] == tcs);
					CHECK(!commits[d]);                    /* nothing of the domain follows its commit */
					home[d] = tcs; last[d] = 1;
					commits[d] += (data >> 30) & 1;
					CHECK(id == ((set && (data & X1E_BCM_COMMIT)) ? X1E_RPMH_WRITE_WAIT : X1E_RPMH_WRITE));
				} else {
					CHECK(data <= X1E_ARC_MAX);
					CHECK(id == (set ? X1E_RPMH_WRITE_WAIT : X1E_RPMH_WRITE));
				}
			}
		}
		for (unsigned d = 0; d < 16; d++) {
			CHECK(commits[d] == last[d]);
		}
	}
	CHECK(seen[0] == rep.plan.in_sleep && seen[1] == rep.plan.in_wake);
	const uint32_t forever = seen[0] & ~seen[1];
	CHECK(!(seen[1] & ~seen[0]));
	CHECK(!forever || (mask & X1E_RPMH_BLIND));
	for (unsigned t = 0; t < X1E_RPMH_TARGETS; t++) {
		CHECK(!(forever & (1u << t)) || (!x1e_rpmh_targets[t].bus && strcmp(x1e_rpmh_targets[t].name, "mxc.lvl")));
	}
}

int
main(void)
{
	make_db(NULL);
	CHECK(x1e_rpmh_parse_cmddb(&db, db_words, sizeof(db_words)));
	for (unsigned t = 0; t < X1E_RPMH_TARGETS; t++) {
		unsigned i = 0;
		while (i < ENTRIES && strcmp(acer_db[i].name, x1e_rpmh_targets[t].name)) i++;
		CHECK(i < ENTRIES && db.addr[t] == acer_db[i].addr);
		CHECK(!x1e_rpmh_targets[t].bus || db.domain[t] == acer_db[i].domain);
	}

	/* 1. Each step of the ladder, word for word. SN0 has two leftovers in TCS 0, the lower slot is the live one. */
#define BUS \
	{ "MC0", 0x60000001, 0x610726ac }, { "SH0", 0x20000001, 0x210726ac }, { "SH1", 0x60000001, 0x61145356 }, \
	{ "SN0", 0, 0x2190c140 }, { "SN4", 0x40000000, 0x6190c140 }, { "CN0", 0x40000000, 0x60000001 }, \
	{ "QUP1", 0x40000000, 0x60004001 }
#define DISPLAY { "MM0", 0, 0x21edd09f }, { "MM1", 0x40000000, 0x60000001 }
	const struct want w02[] = { BUS }, w42[] = { BUS, DISPLAY };
	const struct want w146[] = {
		{ "MC0", 0x40000000, 0x610726ac }, { "SH0", 0, 0x210726ac }, { "SH1", 0x40000000, 0x61145356 },
		{ "SN0", 0, 0x2190c140 }, { "SN4", 0x40000000, 0x6190c140 }, { "CN0", 0x40000000, 0x60000001 },
		{ "QUP1", 0x40000000, 0x60004001 }, DISPLAY, { "ACV", 0x40000000, 0x60000008 },
	};
	const uint32_t rails = 1u << target("cx.lvl") | 1u << target("mx.lvl") | 1u << target("ebi.lvl") |
	    1u << target("ddr.lvl") | 1u << target("gfx.lvl") | 1u << target("gmxc.lvl");
	expect(0x02, w02, 7); check_armed(0x02);
	CHECK(rep.plan.same == (1u << target("QUP0") | 1u << target("QUP2")));
	CHECK(rep.plan.sleep[0].count == 7 && rep.plan.sleep[1].count == 0);
	expect(0x42, w42, 9); check_armed(0x42);
	expect(0x142, w42, 9); check_armed(0x142);
	CHECK(rep.plan.unknown == rails);          /* nobody voted for them through this RSC, so there is nothing to lower */
	CHECK(rep.plan.same & (1u << target("nsp.lvl")));
	expect(0x146, w146, 10); check_armed(0x146);
	const struct want w200[] = { { "ACV", 0x40000000, 0x60000008 } };
	expect(0x200, w200, 1); check_armed(0x200);

	/* 2. A rail with a visible vote is lowered and comes back. */
	reset(16); slot(1, 2, 0x30000, 5);
	CHECK(x1e_rpmh_arm(&io, &db, 0x142, false, &rep) == X1E_RPMH_OK); check_armed(0x142);
	CHECK(rep.plan.wake_data[target("cx.lvl")] == 5 && (rep.plan.in_wake >> target("cx.lvl") & 1));
	reset(16); slot(1, 2, 0x300a0, 9);
	CHECK(x1e_rpmh_arm(&io, &db, 0x400, false, &rep) == X1E_RPMH_OK); check_armed(0x400);
	CHECK(rep.plan.wake_data[target("mxc.lvl")] == 9);
	reset(16);
	CHECK(x1e_rpmh_arm(&io, &db, 0x400, false, &rep) == X1E_RPMH_NOTHING && !writes);
	CHECK(x1e_rpmh_arm(&io, &db, 0x1400, false, &rep) == X1E_RPMH_NOTHING && !writes);   /* never blind: the video engine keeps its vote */

	/* 3. The PR's behaviour on request: rails with an unknown vote go to 0 and stay there. */
	reset(16);
	CHECK(x1e_rpmh_arm(&io, &db, 0x1146, false, &rep) == X1E_RPMH_OK); check_armed(0x1146);
	CHECK((rep.plan.in_sleep & ~rep.plan.in_wake) == rails);
	CHECK(rep.plan.sleep[0].count == 16 && rep.plan.sleep[1].count == 0);

	/* 4. A kext vote above the boot vote wins, one below it does not, and a high slot is an old vote. */
	reset(16); slot(1, 0, 0x50004, 0x60003000); slot(1, 3, 0x50004, 0x6fffffff); slot(1, 2, 0x50028, 0x60040041);
	CHECK(x1e_rpmh_arm(&io, &db, 0x42, false, &rep) == X1E_RPMH_OK); check_armed(0x42);
	CHECK(rep.plan.wake_data[target("SH0")] == (X1E_BCM_VALID | 0x41cu << 14 | 0x3000));
	CHECK(rep.plan.wake_data[target("MM1")] == 0x60040041);
	reset(16); slot(1, 2, 0x50000, 0x40000000);          /* a withdrawn vote never wakes the memory at 0 */
	slot(1, 1, 0, 0);
	CHECK(x1e_rpmh_arm(&io, &db, 0x146, false, &rep) == X1E_RPMH_OK);
	CHECK(rep.plan.wake_data[target("MC0")] == 0x610726ac);
	reset(16); slot(0, 3, 0, 0);                         /* a bus without a visible vote is left alone */
	CHECK(x1e_rpmh_arm(&io, &db, 0x1002, false, &rep) == X1E_RPMH_OK); check_armed(0x1002);
	CHECK(rep.plan.unknown == 1u << target("SN4") && !(rep.plan.in_sleep >> target("SN4") & 1));
	CHECK(rep.plan.sleep_data[target("SN0")] == 0x40000000);
	reset(16); slot(1, 2, 0x30000, 0x60000400);          /* no rail level, a request stopped half way */
	CHECK(x1e_rpmh_arm(&io, &db, 0x142, false, &rep) == X1E_RPMH_OK && (rep.plan.unknown >> target("cx.lvl") & 1));

	/* 5. Forbidden and undefined bits: refused before the RSC is even read. */
	const uint32_t bad[] = { 0x10, 0x80, 0x800, 0x7ff, 0x146 | 0x10, 0x146 | 0x80, 0x147 | 0x800, 0x2000, 0x80000000u, ~0u };
	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		reset(16);
		CHECK(!x1e_rpmh_mask_ok(bad[i]));
		CHECK(x1e_rpmh_arm(&io, &db, bad[i], false, &rep) == X1E_RPMH_BAD_MASK && !writes && !reads && !rep.wrote);
	}

	/* 6. Every allowed mask, armed and rehearsed. The rehearsal writes nothing and shows the same plan. */
	unsigned masks = 0;
	size_t longest = 0;
	for (uint32_t mask = 1; mask <= X1E_RPMH_ALLOWED; mask++) {
		static struct x1e_rpmh_report real;
		char line[2048];
		if (!x1e_rpmh_mask_ok(mask) || (mask & X1E_RPMH_REHEARSE)) {
			continue;
		}
		masks++;
		reset(16);
		const enum x1e_rpmh_result r = x1e_rpmh_arm(&io, &db, mask, false, &rep);
		CHECK(r == X1E_RPMH_OK || (r == X1E_RPMH_NOTHING && !writes));
		if (r == X1E_RPMH_OK) {
			check_armed(mask);
		}
		real = rep;
		reset(16);
		CHECK(x1e_rpmh_arm(&io, &db, mask | X1E_RPMH_REHEARSE, false, &rep) == r);
		CHECK(!writes && !rep.wrote && !memcmp(&rep.plan, &real.plan, sizeof(rep.plan)));
		CHECK(x1e_rpmh_disarm(&io, &rep) && !writes);
		const size_t n = x1e_rpmh_format(&real, "preview", line, sizeof(line));
		CHECK(n == strlen(line));
		longest = n > longest ? n : longest;
		for (size_t len = 1; len < 700; len += 13) {
			char *small = malloc(len);
			CHECK(x1e_rpmh_format(&real, "sleep", small, len) == strlen(small));
			free(small);
		}
	}
	CHECK(2 * longest + 2 < 2048);

	/* 7. Somebody else on the RSC. */
	for (unsigned tcs = 0; tcs < X1E_TCS_ACTIVE_N; tcs++) {
		for (unsigned how = 0; how < 3; how++) {
			reset(16);
			regs[x1e_tcs_reg(tcs, how == 0 ? X1E_TCS_STATUS : how == 1 ? X1E_TCS_CONTROL : X1E_TCS_ENABLE) / 4] = how ? 3 : 0;
			CHECK(x1e_rpmh_arm(&io, &db, 0x146, false, &rep) == X1E_RPMH_BUSY && !writes && rep.busy == 1u << tcs);
			CHECK(x1e_rpmh_arm(&io, &db, 0x166, false, &rep) == X1E_RPMH_BUSY && !writes);
		}
	}
	for (unsigned tcs = X1E_TCS_SLEEP; tcs < X1E_TCS_N; tcs++) {
		reset(16); regs[x1e_tcs_reg(tcs, X1E_TCS_ENABLE) / 4] = 3;
		CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_ARMED_BEFORE && !writes && rep.foreign == 1u << tcs);
		CHECK(x1e_rpmh_arm(&io, &db, 0x22, false, &rep) == X1E_RPMH_OK); check_armed(0x22);
		reset(16); regs[x1e_tcs_reg(tcs, X1E_TCS_CONTROL) / 4] = 1u << 16;
		CHECK(x1e_rpmh_arm(&io, &db, 0x22, false, &rep) == X1E_RPMH_BUSY && !writes);
	}

	/* 8. Hardware that is not what the code was written for. */
	reset(16); regs[X1E_RSC_SOLVER / 4] |= 1u << 24;
	CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_HW_SOLVER && !writes);
	reset(16); regs[X1E_RSC_ID / 4] = 0x20000;
	CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_LAYOUT && !writes);
	reset(0);
	CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_LAYOUT && !writes);
	reset(16); regs[X1E_RSC_CONFIG / 4] = 16u << 27 | 6u << 12;
	CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_LAYOUT && !writes);
	const struct x1e_rsc_io unmapped = { NULL, rd, wr, NULL };
	CHECK(x1e_rpmh_arm(&unmapped, &db, 0x02, false, &rep) == X1E_RPMH_NO_MAP);

	/* 9. Small TCSes: a domain is never split, and what does not fit stops everything. */
	reset(5); CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_OK); check_armed(0x02);
	reset(10); CHECK(x1e_rpmh_arm(&io, &db, 0x146, false, &rep) == X1E_RPMH_OK); check_armed(0x146);
	reset(4);       /* two of three slots taken, so the pair of the next domain has to move on */
	for (unsigned c = 0; c < 4; c++) {
		slot(0, c, (const uint32_t[]){ 0x50000, 0x50004, 0x50008, 0x50010 }[c], 0x60040041);
		slot(1, c, 0x50020, 0x60040041);
	}
	CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_OK); check_armed(0x02);
	CHECK(rep.plan.sleep[0].count == 3 && rep.plan.sleep[1].count == 2);
	reset(1); slot(0, 0, 0x50000, 0x60040041); slot(1, 0, 0x5003c, 0x60040041); slot(2, 0, 0x5002c, 0x60040041);
	CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_FULL && !writes);

	/* 10. Order: clear, fill, wake sets on, sleep sets on. */
	reset(16); CHECK(x1e_rpmh_arm(&io, &db, 0x1146, false, &rep) == X1E_RPMH_OK);
	for (unsigned i = 0; i < 4; i++) {
		CHECK(wlog[i].reg == x1e_tcs_reg(X1E_TCS_SLEEP + i, X1E_TCS_ENABLE) && wlog[i].value == 0);
		CHECK(wlog[writes - 4 + i].reg == x1e_tcs_reg((const unsigned[]){ 5, 6, 3, 4 }[i], X1E_TCS_ENABLE));
	}
	CHECK(rep.writes == writes);

	/* 11. A register that does not take its value: nothing stays armed. A failed clear blocks the next sleep. */
	const unsigned total = writes;
	unsigned faults = 0;
	for (unsigned i = 0; i < total; i++) {
		reset(16); CHECK(x1e_rpmh_arm(&io, &db, 0x1146, false, &rep) == X1E_RPMH_OK);
		const uint32_t reg = wlog[i].reg;
		if (wlog[i].value == 0) {
			continue;       /* reads 0 without the write */
		}
		reset(16); stuck_reg = reg; stuck_left = ~0u;
		CHECK(x1e_rpmh_arm(&io, &db, 0x1146, false, &rep) == X1E_RPMH_WRITE_FAILED);
		CHECK(rep.cleared && rep.bad_reg == reg);
		for (unsigned t = X1E_TCS_SLEEP; t < X1E_TCS_N; t++) CHECK(!regs[x1e_tcs_reg(t, X1E_TCS_ENABLE) / 4]);
		faults++;
	}
	CHECK(faults > 60);
	reset(16); CHECK(x1e_rpmh_arm(&io, &db, 0x42, false, &rep) == X1E_RPMH_OK && !rep.cleared);
	for (unsigned c = 0; c < rep.plan.sleep[0].count; c++) regs[x1e_tcs_cmd(3, c, X1E_TCS_CMD_STATUS) / 4] = 0x10100;
	regs[x1e_tcs_cmd(5, 0, X1E_TCS_CMD_STATUS) / 4] = 0x100;
	CHECK(x1e_rpmh_disarm(&io, &rep) && rep.cleared);
	CHECK(rep.sleep_sent[0] == 0 && rep.sleep_sent[1] == 9 && rep.wake_sent[1] == 1);
	for (unsigned t = X1E_TCS_SLEEP; t < X1E_TCS_N; t++) CHECK(!regs[x1e_tcs_reg(t, X1E_TCS_ENABLE) / 4]);
	reset(16); CHECK(x1e_rpmh_arm(&io, &db, 0x42, false, &rep) == X1E_RPMH_OK);
	stuck_reg = x1e_tcs_reg(3, X1E_TCS_ENABLE); stuck_left = 1000;
	CHECK(!x1e_rpmh_disarm(&io, &rep) && !rep.cleared && rep.bad_reg == stuck_reg);
	reset(16); CHECK(x1e_rpmh_arm(&io, &db, 0x42, true, &rep) == X1E_RPMH_NOT_CLEARED && !writes);

	/* 12. Command database: one entry gone, a bus without its domain, a broken header, a table cut short. */
	for (unsigned t = 0; t < X1E_RPMH_TARGETS; t++) {
		make_db(x1e_rpmh_targets[t].name);
		CHECK(x1e_rpmh_parse_cmddb(&db, db_words, sizeof(db_words)) && db.addr[t] == 0);
		reset(16); CHECK(x1e_rpmh_arm(&io, &db, 0x1746, false, &rep) == X1E_RPMH_OK); check_armed(0x1746);
		if (x1e_rpmh_targets[t].mask & 0x1746) {
			CHECK(rep.plan.missing == 1u << t && !(rep.plan.in_sleep >> t & 1));
		}
	}
	make_db(NULL);
	for (size_t i = 0; i < sizeof(db_words) - 8; i += 4) {
		if (!memcmp((uint8_t *)db_words + i, "SN4\0\0\0\0\0", 8)) {
			put16((uint8_t *)db_words + i + 20, 4);
			break;
		}
	}
	CHECK(x1e_rpmh_parse_cmddb(&db, db_words, sizeof(db_words)) && db.addr[target("SN4")] == 0 && db.addr[target("SN0")]);
	make_db(NULL); db_words[1] ^= 1;
	CHECK(!x1e_rpmh_parse_cmddb(&db, db_words, sizeof(db_words)));
	reset(16); CHECK(x1e_rpmh_arm(&io, &db, 0x02, false, &rep) == X1E_RPMH_NO_DB && !writes && !reads);
	CHECK(!x1e_rpmh_parse_cmddb(&db, NULL, sizeof(db_words)));
	make_db(NULL);
	for (size_t bytes = 0; bytes < 2048; bytes += 4) {
		uint32_t *cut = malloc(bytes ? bytes : 4);
		memcpy(cut, db_words, bytes);
		(void)x1e_rpmh_parse_cmddb(&db, cut, bytes);
		free(cut);
	}

	make_db(NULL); CHECK(x1e_rpmh_parse_cmddb(&db, db_words, sizeof(db_words)));
	const uint32_t show[] = { 0x03, 0x43, 0x143, 0x147, 0x1147 };
	for (unsigned i = 0; i < sizeof(show) / sizeof(show[0]); i++) {
		char line[2048];
		reset(16); (void)x1e_rpmh_arm(&io, &db, show[i], false, &rep);
		x1e_rpmh_format(&rep, "preview", line, sizeof(line));
		puts(line);
	}
	printf("sleep votes: all checks passed, %u masks, longest line %zu\n", masks, longest);
	return 0;
}
