// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Firmware starts the SuperSpeed half of all three USB-C PHYs and leaves the PLLs running with nothing plugged in. Stop
// the ones without a device and start them again when one arrives. The order and the registers are those of Linux
// phy-qcom-qmp-combo.c (usb_power_off, usb_power_on): the PHY keeps its settings, so starting it needs no tables.
// USB 2 runs through another PHY. A device that comes up there first tries SuperSpeed again on the port reset.
namespace x1e_usb_phy {
constexpr uint32_t kPcs = 0x1400, kReset = 0x00, kStatus = 0x14, kPower = 0x40, kStart = 0x44; // PCS, layout v6 n4
constexpr uint32_t kNotReady = 1u << 6, kSerdesAndPcs = 3u;
constexpr unsigned kPartnerDfp = 1; // UCSI connector partner type: the other side is the host or a plain charger

struct Port {
    x1e_adsp_pas::Window regs{};
    bool off = false, bad = false, held = false;
};
static Port gPorts[x1e_typec_dp::kPortCount];
static int gEnabled = -1;

static bool needed(const x1e_batt::UcsiSession &ucsi, unsigned port)
{
    // Without a settled state of the connectors keep everything on.
    if (ucsi.step != x1e_batt::UcsiSession::Idle || !ucsi.numConn) return true;
    if (port >= ucsi.numConn) return false; // no connector, the display half works on its own
    // A display counts even if the connector status lags behind the alternate mode.
    const auto *pan = x1eTypecState();
    if (pan && pan->ports[port].valid && pan->ports[port].mux >= 2u) return true;
    return ucsi.conn[port].connected && ucsi.conn[port].partnerType != kPartnerDfp;
}

// The USB driver rests the controller of a parked socket and stops its clocks. Hold them before touching the PHY again.
static void clocks(unsigned index, bool on)
{
    X1EPlatformShared *shared = x1ePlatformShared();
    if (!shared) return;
    auto hold = __atomic_load_n(&shared->usbSocketHoldFn, __ATOMIC_ACQUIRE);
    if (hold && gPorts[index].held != on) { hold(index, on); gPorts[index].held = on; }
    if (on) __atomic_fetch_and(&shared->usbSocketsParked, ~(1u << index), __ATOMIC_ACQ_REL);
    else __atomic_fetch_or(&shared->usbSocketsParked, 1u << index, __ATOMIC_ACQ_REL);
}

static void set(unsigned index, bool on)
{
    Port &port = gPorts[index];
    if (port.bad || port.off == !on) return;
    if (!port.regs.va && !port.regs.open(x1e_typec_dp::kDpPorts[index].phyBase, x1e_typec_dp::kQmpPhysSize)) return;
    auto rd = [&](uint32_t offset) { return port.regs.rd32(kPcs + offset); };
    auto wr = [&](uint32_t offset, uint32_t value) { port.regs.wr32(kPcs + offset, value); (void)rd(offset); };
    if (!on) {
        // Only stop what the firmware left running and ready.
        if ((rd(kStart) & kSerdesAndPcs) != kSerdesAndPcs || (rd(kStatus) & kNotReady)) { port.bad = true; return; }
        wr(kReset, rd(kReset) | 1u);
        wr(kStart, rd(kStart) & ~kSerdesAndPcs);
        wr(kPower, rd(kPower) & ~1u);
    } else {
        if (x1e_typec_dp::gRetimerPower) x1e_typec_dp::gRetimerPower(index, true);
        clocks(index, true);
        wr(kPower, rd(kPower) | 1u);
        wr(kReset, rd(kReset) & ~1u);
        wr(kStart, rd(kStart) | kSerdesAndPcs);
        unsigned waited = 0;
        while ((rd(kStatus) & kNotReady) && waited < 10000u) { IODelay(20); waited += 20u; }
        if (rd(kStatus) & kNotReady) port.bad = true;
        // The controller needs the clock of the PHY for its reset, so it wakes last.
        if (port.held) __atomic_load_n(&x1ePlatformShared()->usbSocketHoldFn, __ATOMIC_ACQUIRE)(index, 2);
    }
    port.off = !on;
    if (!on) {
        clocks(index, false);
        if (x1e_typec_dp::gRetimerPower) x1e_typec_dp::gRetimerPower(index, false);
    }
    IOLog("[x1e-power] USB-C %u SuperSpeed PHY %s%s\n", index, on ? "on" : "off", port.bad ? ", not ready" : "");
}

static void update(const x1e_batt::UcsiSession &ucsi)
{
    if (gEnabled < 0) {
        uint32_t enabled = 1;
        PE_parse_boot_argn("x1e-usb-phy-off", &enabled, sizeof(enabled));
        gEnabled = enabled != 0;
    }
    // A change being read must not switch a port that stays as it was.
    if (ucsi.active() || ucsi.notified) {
        if (ucsi.notified)
            for (unsigned i = 0; i < x1e_typec_dp::kPortCount && i < ucsi.numConn; ++i) set(i, true);
        return;
    }
    for (unsigned i = 0; i < x1e_typec_dp::kPortCount; ++i) set(i, !gEnabled || needed(ucsi, i));
}
} // namespace x1e_usb_phy
