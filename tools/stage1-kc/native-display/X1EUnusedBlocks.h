// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Firmware leaves the UFS host, its PHY and the SD controller powered. Linux switches off what no driver claimed at the
// end of boot, this port has no driver for either and boots from NVMe. Register offsets: Linux gcc-x1e80100.c.
namespace x1e_unused_blocks {
constexpr uint64_t kGcc = 0x00100000ULL;
constexpr uint32_t kSdcc2Apps = 0x14004, kSdcc2Ahb = 0x14010;
constexpr uint32_t kUfsClocks[] = { 0x770e4, 0x77018, 0x77024, 0x77074, 0x770b0, 0x77068 }; // enable bits
constexpr uint32_t kUfsHost = 0x77004, kUfsPhy = 0x9e000, kUfsPower[] = { kUfsHost, kUfsPhy };   // power switches
constexpr uint32_t kCollapse = 1u, kPowered = 1u << 31, kEnabled = 1u;

static void powerOff()
{
    uint32_t keep = 0;
    if (PE_parse_boot_argn("x1e-keep-unused", &keep, sizeof(keep)) && keep) return;
    x1e_adsp_pas::Window gcc{};
    if (!gcc.open(kGcc, 0x200000)) return;
    gcc.wr32(kSdcc2Apps, gcc.rd32(kSdcc2Apps) & ~kEnabled);
    gcc.wr32(kSdcc2Ahb, gcc.rd32(kSdcc2Ahb) & ~kEnabled);
    for (uint32_t clock : kUfsClocks) gcc.wr32(clock, gcc.rd32(clock) & ~kEnabled);
    for (uint32_t power : kUfsPower) gcc.wr32(power, gcc.rd32(power) | kCollapse);
    IODelay(100);
    IOLog("[x1e-power] unused UFS %s, UFS PHY %s, SD clock %s\n", gcc.rd32(kUfsHost) & kPowered ? "on" : "off",
          gcc.rd32(kUfsPhy) & kPowered ? "on" : "off", gcc.rd32(kSdcc2Apps) >> 31 ? "off" : "on");
    gcc.close();
}
} // namespace x1e_unused_blocks
