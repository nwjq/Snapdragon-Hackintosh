// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Bench build only (X1E_POWER_LAB=1): raw register and RPMh access from a root shell, to weigh one bus or rail vote
// at a time against debug.x1e_power without a rebuild and reboot per try. A read of an unclocked block resets the machine.
//   r <phys> [words]     read registers
//   w <phys> <value>     write one register
//   d                    list every command-database resource with its address and auxiliary data
//   v <name> <value>     replace this processor's active vote
//   m <message>          send a line to the always-on processor (QMP)
namespace x1e_power_lab {
using namespace x1e_adsp_pas;
static char gReply[8192];
static uint8_t *gDb = nullptr;

static bool loadDb()
{
    if (gDb) return true;
    Window w{};
    if (!w.open(kCmdDbPhys, kCmdDbSize)) return false;
    uint8_t *copy = static_cast<uint8_t *>(IOMalloc(kCmdDbSize));
    if (copy)
        for (uint64_t i = 0; i < kCmdDbSize; i += 4u) {
            const uint32_t v = w.rd32(i);
            memcpy(copy + i, &v, 4u);
        }
    w.close();
    gDb = copy;
    return copy != nullptr;
}

static uint32_t u16(size_t at) { return at + 2u <= kCmdDbSize ? gDb[at] | gDb[at + 1u] << 8 : 0u; }
static uint32_t u32(size_t at) { return u16(at) | u16(at + 2u) << 16; }

// Same directory walk as qcom_cmd_db_find: 16-byte slave headers from 8, entries and data relative to 144.
static size_t entry(unsigned slave, unsigned index)
{
    const size_t s = 8u + 16u * slave;
    return u16(s) && index < u16(s + 6u) ? 144u + u16(s + 2u) + 24u * index : 0u;
}

static uint32_t address(const char *name)
{
    QcomRpmhResource r{};
    return qcom_cmd_db_find(gDb, kCmdDbSize, name, &r) == 0 ? r.address : 0u;
}

static int request(uint32_t addr, uint32_t value)
{
    if (!gRscW.va) return ENXIO;
    X1ERpmhLockGuard guard;
    if (!guard.locked) return EBUSY;
    const QcomRscLayout l = qcom_rsc_layout(gRscW.rd32(0));
    constexpr unsigned kTcs = 1u;
    const uint32_t bit = 1u << kTcs;
    QcomRpmhWrite writes[24]{};
    const unsigned n = qcom_rpmh_active_request(&l, kTcs, &addr, &value, 1u, writes, 24u);
    if (!n) return EINVAL;
    const uint32_t enabled = gRscW.rd32(kRscTcsOff);
    if (!(enabled & bit)) gRscW.wr32(kRscTcsOff, enabled | bit);
    gRscW.wr32(kRscTcsOff + l.irq_clear, bit);
    for (unsigned i = 0; i < n; ++i) {
        gRscW.wr32(kRscTcsOff + writes[i].offset, writes[i].value);
    }
    bool done = false;
    for (unsigned t = 0; t < 200u && !done; ++t) {
        done = gRscW.rd32(kRscTcsOff + l.irq_status) & bit;
        if (!done) IODelay(100);
    }
    const unsigned m = qcom_rpmh_finish(&l, kTcs, writes, 24u);
    for (unsigned i = 0; i < m; ++i) gRscW.wr32(kRscTcsOff + writes[i].offset, writes[i].value);
    return done ? 0 : ETIMEDOUT;
}

static const char *word(const char *p, char *out, size_t cap)
{
    while (*p == ' ') ++p;
    size_t n = 0;
    while (*p && *p != ' ' && *p != '\n') { if (n + 1u < cap) out[n++] = *p; ++p; }
    out[n] = 0;
    return p;
}

static int run(const char *line)
{
    char op[4], a[24], b[24];
    const char *p = word(line, op, sizeof(op));
    p = word(p, a, sizeof(a));
    word(p, b, sizeof(b));
    size_t used = 0;
    gReply[0] = 0;
    auto put = [&](const char *fmt, auto... args) {
        if (used < sizeof(gReply) - 1u) {
            const int n = snprintf(gReply + used, sizeof(gReply) - used, fmt, args...);
            if (n > 0) used += static_cast<size_t>(n);
        }
    };
    if (op[0] == 'r' || op[0] == 'w') {
        const uint64_t phys = strtouq(a, nullptr, 0);
        const uint32_t arg = static_cast<uint32_t>(strtouq(b, nullptr, 0));
        const uint32_t words = op[0] == 'w' ? 1u : arg ? arg : 1u;
        if (!phys || (phys & 3u) || words > 512u) return EINVAL;
        Window w{};
        if (!w.open(phys & ~0x3fffULL, 0x8000u)) return ENOMEM;
        const uint64_t base = phys & 0x3fffu;
        if (op[0] == 'w') w.wr32(base, arg);
        for (uint32_t i = 0; i < words; ++i)
            put("%s%08x", i % 8u ? " " : i ? "\n" : "", w.rd32(base + 4u * i));
        w.close();
        return 0;
    }
    if (op[0] == 'm') {
        static QcomQmp qmp;
        qcom_qmp_init(&qmp, reinterpret_cast<volatile uint32_t *>(gAossW.va), kAossSize, kickAop, nullptr);
        for (unsigned t = 0; t < 100u && qcom_qmp_step(&qmp) > 0 && qmp.state != QcomQmpOpen; ++t) IOSleep(5);
        const char *text = line + 1;
        while (*text == ' ') ++text;
        const int rc = qmp.state == QcomQmpOpen ? qcom_qmp_send(&qmp, text) : -1;
        for (unsigned t = 0; rc == QcomQmpSending && t < 100u && qcom_qmp_step(&qmp) != QcomQmpOpen; ++t) IOSleep(5);
        put("qmp state %d rc %d", qmp.state, rc);
        return 0;
    }
    if (!loadDb()) return ENOMEM;
    if (op[0] == 'd') {
        for (unsigned s = 0; s < 8u; ++s)
            for (unsigned i = 0; entry(s, i); ++i) {
                const size_t e = entry(s, i);
                char name[9]{};
                for (unsigned c = 0; c < 8u; ++c) name[c] = static_cast<char>(gDb[e + c]);
                const uint32_t len = u16(e + 20u);
                const size_t data = 144u + u16(8u + 16u * s + 4u) + u16(e + 22u);
                put("%s %05x", name, u32(e + 16u));
                for (uint32_t k = 0; k + 1u < len && k < 32u; k += 2u) put(" %x", u16(data + k));
                put("%s", "\n");
            }
        return 0;
    }
    const uint32_t addr = a[0] == '0' ? static_cast<uint32_t>(strtouq(a, nullptr, 0)) : address(a);
    if (!addr) return ENOENT;
    if (op[0] == 'v' && b[0]) {
        const uint32_t value = static_cast<uint32_t>(strtouq(b, nullptr, 0));
        const int error = request(addr, value);
        put("%s %05x <- %#x%s", a, addr, value, error ? " (no answer)" : "");
        IOLog("[x1e-lab] %s\n", gReply);
        return 0;
    }
    return EINVAL;
}

static int sysctl(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    if (!gX1EEcLock) return ENOMEM;
    if (req->newptr) {
        char line[64]{};
        if (!req->newlen || req->newlen >= sizeof(line)) return EINVAL;
        int error = SYSCTL_IN(req, line, req->newlen);
        if (error) return error;
        IOLockLock(gX1EEcLock);
        error = run(line);
        IOLockUnlock(gX1EEcLock);
        return error;
    }
    return SYSCTL_OUT(req, gReply, strlen(gReply) + 1u);
}
} // namespace x1e_power_lab
SYSCTL_OID_MANUAL(_debug, OID_AUTO, x1e_lab, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED,
                  nullptr, 0, x1e_power_lab::sysctl, "A", "Bench register and RPMh access");
