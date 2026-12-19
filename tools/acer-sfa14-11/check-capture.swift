// Run in the logged-in desktop session. No preview, audio or media files.
import AppKit
import AVFoundation

func report(_ line: String) {
    FileHandle.standardOutput.write(Data((line + "\n").utf8))
}

final class CaptureProbe: NSObject, AVCaptureVideoDataOutputSampleBufferDelegate {
    private let session = AVCaptureSession()
    private let queue = DispatchQueue(label: "acer.camera.frames")
    private var frames = 0
    private var first = 0.0
    private var last = 0.0

    func captureOutput(_ output: AVCaptureOutput, didOutput sample: CMSampleBuffer,
                       from connection: AVCaptureConnection) {
        guard CMSampleBufferDataIsReady(sample),
              let buffer = CMSampleBufferGetImageBuffer(sample) else { return }
        let timestamp = CMSampleBufferGetPresentationTimeStamp(sample).seconds
        guard timestamp.isFinite, frames == 0 || timestamp > last else { return }
        if frames == 0 {
            report("size=\(CVPixelBufferGetWidth(buffer))x\(CVPixelBufferGetHeight(buffer))")
            first = timestamp
        }
        last = timestamp
        frames += 1
    }

    func run() {
        let devices = AVCaptureDevice.DiscoverySession(
            deviceTypes: [.external, .builtInWideAngleCamera], mediaType: .video, position: .unspecified
        ).devices.filter { $0.localizedName == "PC Camera" }
        guard devices.count == 1, let device = devices.first else {
            report("PC Camera count=\(devices.count)")
            exit(2)
        }
        let hd = CommandLine.arguments.contains("--1080p")
        let preset: AVCaptureSession.Preset = hd ? .hd1920x1080 : .vga640x480
        guard let input = try? AVCaptureDeviceInput(device: device), session.canAddInput(input) else {
            report("input unavailable")
            exit(2)
        }
        let video = AVCaptureVideoDataOutput()
        session.beginConfiguration()
        session.addInput(input)
        guard session.canAddOutput(video) else { report("output unavailable"); exit(2) }
        video.setSampleBufferDelegate(self, queue: queue)
        session.addOutput(video)
        guard session.canSetSessionPreset(preset) else { report("preset unavailable"); exit(2) }
        session.sessionPreset = preset
        session.commitConfiguration()
        session.startRunning()
        report("preset=\(preset.rawValue) running=\(session.isRunning)")
        Thread.sleep(forTimeInterval: 12)
        let (count, span) = queue.sync { (frames, last - first) }
        report(String(format: "frames=%d span=%.3f", count, span))
        session.stopRunning()
        exit(count >= 2 && span >= 10 ? 0 : 1)
    }
}

let app = NSApplication.shared
let probe = CaptureProbe()
AVCaptureDevice.requestAccess(for: .video) { allowed in
    guard allowed else { report("camera permission denied"); exit(2) }
    DispatchQueue.global().async { probe.run() }
}
app.run()
