// SPDX-License-Identifier: MIT
// Run in the console user's session. Report aggregate events and control levels, never key codes.
import Foundation
import CoreGraphics
import IOKit
import AudioToolbox

typealias Counters = [String: Int]
let fields = ["X1EHidBus", "X1EHidIrq", "X1EKeyboard", "X1ETrackpad"]
let metrics = Set(["reports", "badDesc", "badRdesc", "transfersFailed", "reinits", "dropped",
                   "keyReports", "consumerReports", "otherReports", "downs", "modifiers",
                   "consumers", "transitions", "rollovers", "rejected", "ptp", "two", "three", "fourPlus",
                   "releases", "hybridLost", "bad",
                   "failed", "sent", "ptpPalms", "mtPalms", "fallbackTaps", "typingBlocked"])

func parse(_ properties: [String: String]) -> Counters {
    var tokens = [String: String]()
    for field in fields {
        for pair in (properties[field] ?? "").split(separator: " ") {
            let parts = pair.split(separator: "=", maxSplits: 1)
            if parts.count == 2 { tokens[String(parts[0])] = String(parts[1]) }
        }
    }
    let device: String
    switch tokens["addr"] {
    case "0x3a": device = "keyboard"
    case "0x2c": device = "pad"
    default: return [:]
    }
    var result = [device + ".running": tokens["state"] == "running" ? 1 : 0]
    for key in metrics.union(["native"]) {
        if let text = tokens[key], let value = Int(text) { result[device + "." + key] = value }
    }
    return result
}

func buses() -> Counters {
    var it: io_iterator_t = 0
    guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("SnapI2CHIDBus"), &it)
            == KERN_SUCCESS else { return [:] }
    defer { IOObjectRelease(it) }
    var result: Counters = [:]
    while true {
        let service = IOIteratorNext(it)
        if service == 0 { break }
        defer { IOObjectRelease(service) }
        var properties = [String: String]()
        for field in fields {
            properties[field] = IORegistryEntryCreateCFProperty(service, field as CFString, nil, 0)?
                .takeRetainedValue() as? String
        }
        result.merge(parse(properties)) { _, new in new }
    }
    return result
}

func events() -> Counters {
    let types: [String: CGEventType] = ["keys": .keyDown, "left": .leftMouseDown,
                                        "right": .rightMouseDown, "scroll": .scrollWheel,
                                        "drag": .leftMouseDragged, "motion": .mouseMoved]
    return types.mapValues { Int(CGEventSource.counterForEventType(.combinedSessionState, eventType: $0)) }
}

// B15. Read what the system applied, independent of which keyboard sent a command.
func audioWord(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector,
               _ scope: AudioObjectPropertyScope) -> UInt32? {
    var address = AudioObjectPropertyAddress(mSelector: selector, mScope: scope,
                                             mElement: kAudioObjectPropertyElementMain)
    var word: UInt32 = 0
    var size = UInt32(MemoryLayout.size(ofValue: word))
    guard AudioObjectGetPropertyData(object, &address, 0, nil, &size, &word) == noErr,
          size == MemoryLayout.size(ofValue: word) else { return nil }
    return word
}

func controls() -> Counters {
    var values: Counters = [:]
    var brightness: Int32 = 0
    var size = MemoryLayout.size(ofValue: brightness)
    if sysctlbyname("debug.x1e_brightness", &brightness, &size, nil, 0) == 0 {
        values["brightness"] = Int(brightness)
    }
    guard let device = audioWord(AudioObjectID(kAudioObjectSystemObject),
                                 kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal),
          device != kAudioObjectUnknown else { return values }
    let scope = kAudioDevicePropertyScopeOutput
    if let bits = audioWord(device, kAudioHardwareServiceDeviceProperty_VirtualMainVolume, scope) {
        let volume = Float(bitPattern: bits)
        if (0...1).contains(volume) { values["volume"] = Int((100 * volume).rounded()) }
    }
    if let mute = audioWord(device, kAudioDevicePropertyMute, scope) {
        values["muted"] = mute == 0 ? 0 : 1
    }
    return values
}

func delta(_ current: Counters, since start: Counters) -> Counters {
    var result: Counters = [:]
    for (key, value) in current {
        if key.hasSuffix(".running") || key.hasSuffix(".native") {
            result[key] = value
        } else if let base = start[key] {
            result[key] = value >= base ? value - base : -1
        }
    }
    return result
}

func log(_ values: Counters) throws {
    var data = try JSONSerialization.data(withJSONObject: values, options: .sortedKeys)
    data.append(10)
    FileHandle.standardOutput.write(data)
}

let args = CommandLine.arguments
guard args.count == 2, let seconds = Int(args[1]), (1...3600).contains(seconds) else {
    fputs("Usage: check-input SECONDS\n", stderr)
    exit(2)
}
let start = buses()
guard start["keyboard.reports"] != nil, start["pad.reports"] != nil else {
    fputs("Missing SFA14-11 keyboard or touchpad counters\n", stderr)
    exit(1)
}
let baseline = start.merging(events()) { first, _ in first }
var pointerValid = true
let origin = CGEvent(source: nil)?.location
let clock = ProcessInfo.processInfo
let began = clock.systemUptime
var peak = 0.0
var levels = controls()
var changes: Counters = [:]
var nextRead = began
for second in 0...seconds {
    while true {
        if clock.systemUptime >= nextRead {
            let current = controls()
            for (key, value) in current {
                if let old = levels[key], old != value {
                    changes[key + (value > old ? ".up" : ".down"), default: 0] += 1
                }
            }
            levels = current
            nextRead = clock.systemUptime + 0.1
        }
        if let from = origin, let to = CGEvent(source: nil)?.location {
            peak = max(peak, hypot(to.x - from.x, to.y - from.y))
        } else {
            pointerValid = false
        }
        let left = began + Double(second) - clock.systemUptime
        if left <= 0 { break }
        Thread.sleep(forTimeInterval: min(left, 1.0 / 60))
    }
    let current = buses().merging(events()) { first, _ in first }
    var values = delta(current, since: baseline)
    values.merge(levels) { _, new in new }
    values.merge(changes) { _, new in new }
    values["seconds"] = second
    values["maxDistancePt"] = pointerValid ? Int(peak.rounded()) : -1
    try log(values)
    if current["keyboard.reports"] == nil || current["pad.reports"] == nil { exit(1) }
}
