#!/usr/bin/env python3
"""Inspect the internal SFA14-11 camera probe without opening a video stream."""
import plistlib
import subprocess
import sys


def descriptors(config):
    pos = 0
    while pos < len(config):
        size = config[pos]
        if size < 2 or pos + size > len(config):
            raise ValueError(f"invalid descriptor at byte {pos}")
        yield config[pos:pos + size]
        pos += size


def inspect(manager):
    dev = manager.get("AcerCameraDevice", b"")
    if len(dev) != 18 or dev[8:12] != bytes.fromhex("cf1bc428"):
        raise ValueError("Sunplus 1bcf:28c4 not found on the dedicated controller")
    port = manager["AcerCameraPort"]
    rings = manager["AcerCameraHCS1"] >> 8 & 0x7ff
    print(f"1bcf:28c4 PORTSC={port:#x} interrupters={rings}")
    config = manager.get("AcerCameraConfig", b"")
    if config[:2] != b"\x09\x02" or int.from_bytes(config[2:4], "little") != len(config):
        raise ValueError("incomplete configuration")
    streaming = control = False
    codec = None
    modes = {}
    alts = set()
    for desc in descriptors(config):
        if desc[1] == 4 and len(desc) >= 9:
            control |= desc[5:7] == b"\x0e\x01"
            streaming = desc[5:7] == b"\x0e\x02"
            alt = desc[3]
            codec = None
        elif streaming and desc[1] == 5 and len(desc) >= 7:
            if desc[2] == 0x81 and desc[3] & 3 == 1:
                alts.add(alt)
        elif streaming and desc[1] == 0x24 and len(desc) >= 3:
            if desc[2] == 6 and len(desc) >= 4:
                format_id = desc[3]
                codec = "MJPEG"
            elif desc[2] == 4 and len(desc) >= 9:
                format_id = desc[3]
                codec = desc[5:9].decode("ascii", "replace")
            elif desc[2] in (5, 7) and codec:
                if len(desc) < 30 or len(desc) < 26 + 4 * desc[25]:
                    raise ValueError("truncated frame descriptor")
                width = int.from_bytes(desc[5:7], "little")
                height = int.from_bytes(desc[7:9], "little")
                intervals = [int.from_bytes(desc[i:i+4], "little")
                             for i in range(26, 26 + 4 * (desc[25] or 1), 4)]
                if not min(intervals):
                    raise ValueError("invalid frame interval")
                print(f"{codec} {width}x{height} up to {1e7 / min(intervals):.2f} fps")
                modes[format_id, desc[3]] = (codec, width, height)
    if not control or not modes or not alts:
        raise ValueError("incomplete UVC interfaces")
    print(f"{len(config)} bytes, {len(modes)} advertised modes, {len(alts)} isochronous settings")

    if "AcerCameraStatus" in manager:
        status = manager["AcerCameraStatus"]
        if status:
            stages = {1: "set configuration", 2: "set probe", 3: "get probe",
                      4: "probe parameters", 5: "commit", 6: "buffer allocation",
                      7: "configure endpoint", 8: "set interface", 9: "transfer timeout"}
            stage = stages.get(status, "transfer event")
            raise ValueError(f"UVC stream test stopped at {stage} ({status:#x})")
        if "AcerCameraProbe" in manager:
            probe = manager["AcerCameraProbe"]
            if len(probe) < 26 or (probe[2], probe[3]) not in modes:
                raise ValueError("unrecognized UVC probe response")
            codec, width, height = modes[probe[2], probe[3]]
            interval = int.from_bytes(probe[4:8], "little")
            if not interval:
                raise ValueError("zero negotiated frame interval")
            print(f"Negotiated {codec} {width}x{height} at {1e7 / interval:.2f} fps")
        good = manager["AcerCameraFrames"]
        print(f'MJPEG markers: {good} frames, {manager["AcerCameraBytes"]} bytes, '
              f'{manager["AcerCameraRejected"]} rejected, '
              f'{manager["AcerCameraErrors"]} errors in {manager["AcerCameraPackets"]} events, '
              f'{manager.get("AcerCameraSkipped", 0)} skipped')
        if good < 8:
            raise ValueError("fewer than eight MJPEG frames")


if __name__ == "__main__":
    data = sys.stdin.buffer.read() if sys.argv[1:] == ["-"] else subprocess.check_output(
        ["/usr/sbin/ioreg", "-a", "-r", "-c", "X1EUsbManager", "-d", "1"])
    try:
        inspect(plistlib.loads(data)[0])
    except (ValueError, KeyError, IndexError, plistlib.InvalidFileException) as error:
        sys.exit(f"Camera probe: {error}")
