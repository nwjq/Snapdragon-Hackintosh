#!/usr/bin/env python3
# Stage 5 W4: compile UniXNU Ath12kWifi (Linux ath12k + mac80211 + cfg80211 + MHI + QRTR; GPL-2.0, used as an
# independent component under its own license) into XNU arm64e kernel objects on the Linux host.
#
# Input : build/ath12k/src = copy of refs/UniXNU_Ath12kWifi after tools/fetch-sources.py + tools/prepare.sh
#         (kernel.org timed out here: the copy's source-lock.json points Linux at the GitHub stable mirror;
#          the locked commit is still verified).
# Output: build/ath12k/obj/*.o, objects.json, undefined.txt (symbols the board / XNU must still provide).
#
# Source prefixes follow upstream tools/test-mainline-runtime.py: mac80211/cfg80211/crypto -> out/<tree>/,
# generated -> out/, ath12k -> out/ath12k-src/, mhi -> out/mhi-src/, qmi -> out/os-src/.
import argparse
import fcntl
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "build/ath12k/src"
OBJ = ROOT / "build/ath12k/obj"
CLANG = os.environ.get("CLANG", "clang-23")
AWDL_UNIT = "src/nw_awdl_bridge.c"
MAINLINE_UNIT = "src/nw_mainline.c"
WMI_UNIT = "ath12k:wmi.c"
MAC_UNIT = "ath12k:mac.c"
GROUP_RX_UNIT = "ath12k:wifi7/dp_rx.c"
AWDL_SESSION = ROOT / "patches/drivers/Ath12kWifi-awdl-ba-session.patch"
STANDBY = Path(__file__).with_name("acer-standby.c")

resource = subprocess.check_output([CLANG, "-print-resource-dir"], text=True).strip()
FLAGS = [
    "--target=arm64e-apple-ios26.0", "-mkernel", "-march=armv8.5a+crypto", "-O2",
    "-fno-builtin", "-fno-common", "-fno-strict-aliasing", "-fwrapv", "-ffunction-sections",
    "-fptrauth-function-pointer-type-discrimination",
    "-nostdinc", "-isystem", str(SRC / "shim/libc"), "-isystem", f"{resource}/include",
    "-std=gnu11", "-w", "-g0", "-Wno-incompatible-pointer-types", "-Wno-pointer-sign", "-Wno-macro-redefined",
    "-DCONFIG_CFG80211=1", "-DCONFIG_MAC80211=1", "-DCONFIG_MAC80211_STA_HASH_MAX_SIZE=0",
    '-DCONFIG_MAC80211_RC_DEFAULT=""', "-DCONFIG_ATH12K_DEBUG",
    "-include", "lx_pci.h",
]
for d in ("shim/include", "include", "src", "out/pinned", "out"):
    FLAGS += ["-I", str(SRC / d)]


def job(line):
    tree, _, name = line.partition(":") if ":" in line else ("", "", line)
    extra = []
    if tree in ("mac80211", "cfg80211", "crypto"):
        source = SRC / "out" / tree / name
    elif tree == "generated":
        source = SRC / "out" / name
    elif tree == "ath12k":
        source = SRC / "out/ath12k-src" / name
        extra += ["-I", str(SRC / "out/ath12k-src"), "-I", str(SRC / "out/ath12k-src/wifi7")]
    elif tree == "mhi":
        source = SRC / "out/mhi-src" / name
        extra += ["-I", str(SRC / "out/mhi-src")]
    elif tree == "qmi":
        source = SRC / "out/os-src" / name
    else:
        source = SRC / name
    if tree in ("mac80211", "cfg80211"):
        extra += ["-I", str(SRC / "out" / tree)]
    if tree == "crypto" or name == "src/nw_crypto_mac80211.c":
        extra += ["-I", str(SRC / "shim/crypto"), "-I", str(SRC / "out/crypto")]
    if name in ("src/nw_fils.c", "src/nw_crypto_mac80211.c"):
        extra += ["-I", str(SRC / "out/mac80211")]
    if name.startswith("src/nw_cfg80211_") or name == "src/nw_awdl_bridge.c":
        extra += ["-I", str(SRC / "out/cfg80211")]
    if name.startswith("src/nw_mhi") or name == "shim/src/mhi_hook.c" or name.startswith("src/nw_qrtr"):
        extra += ["-I", str(SRC / "out/mhi-src")]
    if name == "src/nw_wifi.c":
        # nw_wifi_start() zeroes ath12k_debug_mask; send that store to a board-owned sink so X1EWifi can
        # enable BOOT/QMI/PCI/HTC/MAC debug lines during bring-up (x1e-wifi-debug).
        extra += ["-Dath12k_debug_mask=nw_board_debug_mask_sink"]
    if name.startswith("src/") and not name.startswith("src/nw_cfg80211_") and name not in ("src/nw_awdl_bridge.c", "src/nw_fils.c", "src/nw_crypto_mac80211.c"):
        extra += ["-I", str(SRC / "out/ath12k-src"), "-I", str(SRC / "out/ath12k-src/wifi7")]
    if tree == "crypto" and name == "aes-siv.c":
        extra += ["-Daes_siv_encrypt=nw_aes_siv_encrypt", "-Daes_siv_decrypt=nw_aes_siv_decrypt"]
    stem = name.replace("/", "_").removesuffix(".c")
    dest = OBJ / ((tree + "_" if tree else "") + stem + ".o")
    return source, dest, extra


def patched_bridge(source):
    # Patch the prepared tree in memory so repeated builds use the same input.
    result = subprocess.run(
        ["patch", "-s", "-f", "-F0", "-r", os.devnull, "-o", "-", source, AWDL_SESSION],
        capture_output=True, text=True,
    )
    if result.returncode:
        raise ValueError(f"cannot apply {AWDL_SESSION.name}: {result.stderr.strip()}")
    return result.stdout


def scan_priority_source(source):
    # The pinned ath12k sets the host priority for 11d and normal scans,
    # but leaves the corresponding WMI field at VERY_LOW (zero).
    text = source.read_text()
    event = "cmd->notify_scan_events = cpu_to_le32(arg->notify_scan_events);"
    assign = "cmd->scan_priority = cpu_to_le32(arg->scan_priority);"
    if text.count(event) != 1:
        raise ValueError("unexpected WMI start-scan command")
    before = text.split(event, 1)[0].rstrip()
    if before.endswith(assign):
        return text
    if not before.endswith("arg->scan_priority = WMI_SCAN_PRIORITY_LOW;"):
        raise ValueError("unexpected WMI scan priority selection")
    return text.replace(event, assign + "\n\t" + event)


def wake_scan_source(source):
    # Keep pending scan requests in the existing queue while WMI is down.
    # Returning success to the supplicant here loses the first wake scan.
    text = source.read_text()
    anchor = '  if (pending.operation) {'
    include = '#include "lx_pci.h"'
    if text.count(anchor) != 1 or text.count(include) != 1:
        raise ValueError("unexpected mainline control queue")
    gate = """  if (pending.operation == NW_CONTROL_SCAN_REQUEST && scan_dev && scan_dev->ieee80211_ptr) {
    struct ieee80211_hw *hw = wiphy_to_ieee80211_hw(scan_dev->ieee80211_ptr->wiphy);
    if (hw && hw->priv) {
      struct ath12k_base *ab = ath12k_ah_to_ar(hw->priv, 0)->ab;
      if (test_bit(ATH12K_FLAG_CRASH_FLUSH, &ab->dev_flags) ||
          test_bit(ATH12K_FLAG_RECOVERY, &ab->dev_flags)) {
        memzero_explicit(&pending, sizeof(pending));
        nw_mainline_poll();
        return;
      }
    }
  }
"""
    text = text.replace(include, include + '\n#include "ath12k-src/core.h"').replace(anchor, gate + anchor)
    return text + '\n' + STANDBY.read_text()


def station_dtim_source(source):
    # With power save on and no DTIM policy the WCN7850 firmware wakes only once per listen interval, five beacons, so a
    # packet for this machine waits about 300 ms. Linux selects the policy "stick" (3) when the station link comes up. That
    # brings it to 67 to 100 ms. A policy set later, on a link that is already up, has no effect.
    text = source.read_text()
    anchor = "\tarvif->is_up = true;\n\tarvif->rekey_data.enable_offload = false;\n"
    if text.count(anchor) != 1:
        raise ValueError("unexpected ath12k station association")
    return text.replace(anchor, anchor + """
	if (ar->ab->hw_params->supports_sta_ps && ahvif->vdev_type == WMI_VDEV_TYPE_STA &&
	    ahvif->vdev_subtype == WMI_VDEV_SUBTYPE_NONE) {
		ret = ath12k_wmi_vdev_set_param_cmd(ar, arvif->vdev_id, WMI_VDEV_PARAM_DTIM_POLICY, 3);
		if (ret)
			ath12k_warn(ar->ab, "failed to set the DTIM policy of vdev %d: %d\\n", arvif->vdev_id, ret);
	}
""")


def group_peer_source(source):
    # With power save on the WCN7850 reports most group frames with peer id 0. No peer is found, the frame counts as
    # unprotected and mac80211 drops it, so ARP requests and Bonjour queries go missing. Fall back to the transmitter's
    # address. Whether the frame is decrypted still comes from the hardware alone.
    text = source.read_text()
    old = "\tpeer = ath12k_dp_peer_find_by_peerid(dp_pdev, rxcb->peer_id);\n\tif (peer) {\n\t\t/* resetting mcbc bit"
    if text.count(old) != 1:
        raise ValueError("unexpected ath12k group receive")
    return text.replace(old, """	peer = ath12k_dp_peer_find_by_peerid(dp_pdev, rxcb->peer_id);
	if (!peer && rxcb->is_mcbc && rx_info->decap_type == DP_RX_DECAP_TYPE_NATIVE_WIFI &&
	    msdu->len >= sizeof(struct ieee80211_hdr_3addr)) {
		struct ath12k_dp *dp = dp_pdev->dp;
		struct ath12k_dp_link_peer *link_peer;

		hdr = (struct ieee80211_hdr *)msdu->data;
		spin_lock_bh(&dp->dp_lock);
		link_peer = ath12k_dp_link_peer_find_by_addr(dp, hdr->addr2);
		if (link_peer && link_peer->dp_peer) {
			peer = link_peer->dp_peer;
			rxcb->peer_id = link_peer->peer_id;
			rx_info->peer_id = link_peer->peer_id;
		}
		spin_unlock_bh(&dp->dp_lock);
	}
	if (peer) {
		/* resetting mcbc bit""")


def compile_one(j):
    source, dest, extra = j
    unit = [str(source)]
    contents = None
    if source in (SRC / AWDL_UNIT, SRC / MAINLINE_UNIT, SRC / "out/ath12k-src/wmi.c", SRC / "out/ath12k-src/mac.c",
                  SRC / "out/ath12k-src/wifi7/dp_rx.c"):
        try:
            if source == SRC / MAINLINE_UNIT:
                contents = wake_scan_source(source)
            elif source == SRC / "out/ath12k-src/mac.c":
                contents = station_dtim_source(source)
            elif source == SRC / "out/ath12k-src/wifi7/dp_rx.c":
                contents = group_peer_source(source)
            else:
                contents = patched_bridge(source) if source == SRC / AWDL_UNIT else scan_priority_source(source)
        except ValueError as error:
            return str(error)
        unit = ["-x", "c", "-"]
    cmd = [CLANG, "-c", *extra, *FLAGS, *unit, "-o", str(dest)]
    r = subprocess.run(cmd, input=contents, capture_output=True, text=True, cwd=SRC)
    if r.returncode:
        return f"{source.relative_to(SRC)}:\n" + "\n".join(l for l in r.stderr.splitlines() if "error" in l)[:1500]
    return None


def patch_bhie_hooks():
    # W4e: board hooks around the BHIe doorbell in the generated copy of MHI boot.c (GPL component copy under
    # build/, regenerated by prepare.sh): log the vector table, then let the board hold off all BAR access.
    p = SRC / "out/mhi-src/boot.c"
    s = p.read_text()
    if "nw_board_bhie" in s:
        return
    old = "\tret = mhi_write_reg_field(mhi_cntrl, base, BHIE_TXVECDB_OFFS,"
    assert s.count(old) == 1, "bhie doorbell mark"
    s = s.replace(old, "\t{ extern void nw_board_bhie(const void *, unsigned long long, unsigned long); "
                       "nw_board_bhie(mhi_buf->buf, mhi_buf->dma_addr, mhi_buf->len); }\n" + old, 1)
    old = "\tread_unlock_bh(pm_lock);\n\n\tif (ret)\n\t\treturn ret;\n\n\t/* Wait for the image download to complete */"
    assert s.count(old) == 1, "bhie quiet mark"
    s = s.replace(old, old.replace("/* Wait for", "{ extern void nw_board_bhie_quiet(void); nw_board_bhie_quiet(); }\n\t/* Wait for"), 1)
    p.write_text(s)


def patch_reg_freq_range():
    # W4m: after a regulatory update ath12k recomputes ar->freq_range and filters the WMI scan channel list with it
    # (ath12k_reg_update_chan_list). A pdev with supports_6ghz skips the 5 GHz branch and takes 5 GHz from the
    # 6 GHz rules only; for a country without 6 GHz rules (11d -> CN, 4.31l) the range shrinks to 2402-2482 MHz and
    # the firmware never scans 5 GHz again. WCN7850 is single_pdev_only (2/5/6 GHz on one pdev): add the 5 GHz range
    # for it too (update_freq_range takes the union). Edits only the generated copy under build/ (the out/ symlink is
    # replaced by a patched file; prepare.sh recreates the link).
    p = SRC / "out/ath12k-src/reg.c"
    s = p.read_text()
    if "W4m" in s:
        return
    old = "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP && !ar->supports_6ghz) {"
    assert s.count(old) == 1, "reg 5 GHz branch mark"
    s = s.replace(old, "\t/* W4m (X1E board build): single-pdev chips also need the 5 GHz range */\n"
                       "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP &&\n"
                       "\t    (!ar->supports_6ghz || ab->hw_params->single_pdev_only)) {", 1)
    if p.is_symlink():
        p.unlink()
    p.write_text(s)


def patch_dp_peer_id_zero():
    # W11: WCN7850 firmware validly assigns peer_id 0 on radio power/reconnect rotation;
    # ath12k_dp_peer_find_by_peerid() mistakenly rejected !peer_id as invalid, dropping all RX/TX data-plane frames.
    p = SRC / "out/ath12k-src/dp_peer.c"
    s = p.read_text()
    if "W11 (X1E board build)" in s:
        return
    old = "\tif (!peer_id || peer_id >= ATH12K_DP_PEER_ID_INVALID)\n\t\treturn NULL;"
    if old not in s and "\tif (peer_id >= ATH12K_DP_PEER_ID_INVALID)\n\t\treturn NULL;" in s:
        return
    assert s.count(old) == 1, "dp_peer_find_by_peerid !peer_id mark"
    s = s.replace(
        old,
        "\t/* W11 (X1E board build): peer_id 0 is valid on WCN7850 firmware */\n"
        "\tif (peer_id >= ATH12K_DP_PEER_ID_INVALID)\n"
        "\t\treturn NULL;",
        1,
    )
    if p.is_symlink():
        p.unlink()
    p.write_text(s)


def unit_signature(source, extra):
    digest = hashlib.sha256()
    digest.update(json.dumps([CLANG, *extra, *FLAGS]).encode())
    digest.update(subprocess.check_output([CLANG, "--version"]))
    patches = (AWDL_SESSION,) if source == SRC / AWDL_UNIT else ()
    if source == SRC / MAINLINE_UNIT:
        patches = (STANDBY,)
    for path in (source, *patches, Path(__file__)):
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def refresh_unit(unit):
    source, dest, extra = job(unit)
    signature = unit_signature(source, extra)
    stamp = dest.with_suffix(".sha256")
    if dest.is_file() and stamp.is_file():
        if stamp.read_text().split() == [signature, hashlib.sha256(dest.read_bytes()).hexdigest()]:
            return 0
    with tempfile.TemporaryDirectory(dir=OBJ) as directory:
        candidate = Path(directory) / dest.name
        error = compile_one((source, candidate, extra))
        if error:
            print(error, file=sys.stderr)
            return 1
        if signature != unit_signature(source, extra):
            raise RuntimeError("编译期间无线驱动输入改变，保留旧对象")
        updated = Path(directory) / stamp.name
        updated.write_text(f"{signature} {hashlib.sha256(candidate.read_bytes()).hexdigest()}\n")
        candidate.replace(dest)
        updated.replace(stamp)
    print(f"rebuilt {dest.name}")
    return 0


def build(incremental):
    lines = [line.strip() for line in (SRC / "tools/sources.txt").read_text().splitlines()]
    jobs = [job(line) for line in lines if line and not line.startswith("#")]
    manifest = OBJ / "objects.json"
    objects = [str(dest) for _, dest, _ in jobs]
    if incremental and manifest.is_file() and json.loads(manifest.read_text()) == objects:
        if all(dest.is_file() or source == SRC / AWDL_UNIT for source, dest, _ in jobs):
            return any(refresh_unit(unit) for unit in (AWDL_UNIT, WMI_UNIT, MAC_UNIT, GROUP_RX_UNIT, MAINLINE_UNIT))
    patch_bhie_hooks()
    patch_reg_freq_range()
    patch_dp_peer_id_zero()
    with tempfile.TemporaryDirectory(dir=OBJ) as directory:
        staging = Path(directory)
        staged = [(source, staging / dest.name, extra) for source, dest, extra in jobs]
        with ThreadPoolExecutor(os.cpu_count() or 8) as pool:
            errors = [error for error in pool.map(compile_one, staged) if error]
        for error in errors:
            print(error, file=sys.stderr)
        print(f"compiled {len(jobs) - len(errors)}/{len(jobs)} units, {len(errors)} failed")
        if errors:
            return 1
        missing = missing_symbols([dest for _, dest, _ in staged])
        (staging / "undefined.txt").write_text("\n".join(missing) + "\n")
        (staging / "objects.json").write_text(json.dumps(objects, indent=2) + "\n")
        for _, dest, _ in jobs:
            (staging / dest.name).replace(dest)
        (staging / "undefined.txt").replace(OBJ / "undefined.txt")
        (staging / "objects.json").replace(manifest)
    print(f"{len(missing)} symbols left for board / XNU -> {OBJ / 'undefined.txt'}")
    return 0


def missing_symbols(objs):
    nm = os.environ.get("NM", "llvm-nm")
    defined, undefined = set(), set()
    for o in objs:
        for l in subprocess.check_output([nm, "-g", o], text=True).splitlines():
            p = l.split()
            if len(p) >= 2 and p[-2] == "U":
                undefined.add(p[-1])
            elif len(p) >= 3:
                defined.add(p[-1])
    return sorted(undefined - defined)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--incremental", "--incremental-awdl", action="store_true")
    args = parser.parse_args()
    OBJ.mkdir(parents=True, exist_ok=True)
    with (OBJ / ".build.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return build(args.incremental)


if __name__ == "__main__":
    sys.exit(main())
