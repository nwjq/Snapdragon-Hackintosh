// SPDX-License-Identifier: MIT
// Return the transcript through the invoking app's Services pasteboard.
#import <AVFoundation/AVFoundation.h>
#import <Cocoa/Cocoa.h>
#include <sherpa-onnx/c-api/cxx-api.h>
#include <algorithm>
#include <atomic>
#include <optional>
#include <vector>

namespace asr = sherpa_onnx::cxx;
static constexpr int sampleRate = 16000;

// Keep a short margin on each side. Silero only supplies the boundaries,
// so the recognizer receives unmodified audio, including soft syllables.
class Utterance {
    static constexpr size_t window = 512;
    std::optional<asr::VoiceActivityDetector> detector;
    std::vector<float> samples;
    size_t cursor = 0;
    bool heard = false;
public:
    bool failed = true, done = false;
    double level = 0;
    Utterance() {
        NSString *path = [NSBundle.mainBundle pathForResource:@"silero-v6.2" ofType:@"onnx"];
        if (!path)
            return;
        asr::VadModelConfig config;
        config.silero_vad.model = path.fileSystemRepresentation;
        config.silero_vad.min_speech_duration = .18f;
        config.silero_vad.min_silence_duration = 1.35f;
        config.silero_vad.max_speech_duration = 25;
        detector.emplace(asr::VoiceActivityDetector::Create(config, 30));
        failed = !detector->Get();
    }
    void append(const float *data, size_t count) {
        if (!count || done || failed)
            return;
        samples.insert(samples.end(), data, data + count);
        while (cursor + window <= samples.size()) {
            const float *frame = samples.data() + cursor;
            double energy = 0;
            for (size_t j = 0; j < window; ++j)
                energy += frame[j] * frame[j];
            level = std::clamp((10 * log10(energy / window + 1e-12) + 65) / 50, 0., 1.);
            detector->AcceptWaveform(frame, window);
            cursor += window;
            heard |= detector->IsDetected();
            if (!detector->IsEmpty() || (!heard && cursor >= 8 * sampleRate) || cursor >= 24 * sampleRate) {
                done = true;
                break;
            }
        }
    }
    double elapsed() const { return double(cursor) / sampleRate; }
    std::vector<float> speech() {
        if (failed)
            return {};
        detector->Flush();
        if (detector->IsEmpty())
            return {};
        const auto segment = detector->Front();
        if (segment.start < 0 || static_cast<size_t>(segment.start) >= samples.size())
            return {};
        const size_t start = segment.start, margin = sampleRate / 4;
        const size_t first = start > margin ? start - margin : 0;
        const size_t end = std::min(samples.size(), start + segment.samples.size() + margin);
        return {samples.begin() + first, samples.begin() + end};
    }
};

static NSString *transcribe(const std::vector<float> &audio, const std::atomic_bool &cancel) {
    if (audio.empty() || cancel)
        return nil;
    NSString *model = [NSBundle.mainBundle pathForResource:@"model.int8" ofType:@"onnx"];
    NSString *tokens = [NSBundle.mainBundle pathForResource:@"tokens" ofType:@"txt"];
    if (!model || !tokens)
        return nil;
    asr::OfflineRecognizerConfig config;
    config.model_config.paraformer.model = model.fileSystemRepresentation;
    config.model_config.tokens = tokens.fileSystemRepresentation;
    config.model_config.num_threads = 4;
    auto recognizer = asr::OfflineRecognizer::Create(config);
    if (!recognizer.Get() || cancel)
        return nil;
    auto stream = recognizer.CreateStream();
    if (!stream.Get())
        return nil;
    stream.AcceptWaveform(sampleRate, audio.data(), (int32_t)audio.size());
    recognizer.Decode(&stream);
    if (cancel)
        return nil;
    const auto result = recognizer.GetResult(&stream);
    NSString *text = [NSString stringWithUTF8String:result.text.c_str()];
    return [text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
}

static NSString *checkFile(NSURL *url, NSError **error) {
    AVAudioFile *file = [[AVAudioFile alloc] initForReading:url error:error];
    if (!file || file.length < sampleRate / 4 || file.length > 30 * sampleRate ||
        file.processingFormat.sampleRate != sampleRate ||
        file.processingFormat.channelCount != 1)
        return nil;
    AVAudioPCMBuffer *pcm = [[AVAudioPCMBuffer alloc] initWithPCMFormat:file.processingFormat
                                                         frameCapacity:(AVAudioFrameCount)file.length];
    if (![file readIntoBuffer:pcm error:error] || !pcm.floatChannelData)
        return nil;
    Utterance input;
    input.append(pcm.floatChannelData[0], pcm.frameLength);
    auto audio = input.speech();
    std::atomic_bool cancel{false};
    return transcribe(audio, cancel);
}

// Queue samples in memory. Speech detection and the service UI run on the
// caller's thread. No microphone data is kept in the temporary directory.
@interface Microphone : NSObject <AVCaptureAudioDataOutputSampleBufferDelegate>
- (BOOL)drain:(Utterance &)input;
@end

@implementation Microphone {
    std::vector<float> _pending;
    BOOL _failed;
}
- (void)captureOutput:(AVCaptureOutput *)output didOutputSampleBuffer:(CMSampleBufferRef)buffer
       fromConnection:(AVCaptureConnection *)connection {
    const auto *format = CMAudioFormatDescriptionGetStreamBasicDescription(CMSampleBufferGetFormatDescription(buffer));
    auto block = CMSampleBufferGetDataBuffer(buffer);
    @synchronized (self) {
        if (!block || !format || format->mFormatID != kAudioFormatLinearPCM ||
            !(format->mFormatFlags & kAudioFormatFlagIsFloat) ||
            format->mChannelsPerFrame != 1 || format->mSampleRate != sampleRate ||
            format->mBytesPerFrame != sizeof(float)) {
            _failed = YES;
            return;
        }
        size_t start = _pending.size(), size = CMBlockBufferGetDataLength(block);
        if (!size)
            return;
        if (size % sizeof(float) || start + size / sizeof(float) > 3 * sampleRate) {
            _failed = YES;
            return;
        }
        _pending.resize(start + size / sizeof(float));
        if (CMBlockBufferCopyDataBytes(block, 0, size, _pending.data() + start))
            _failed = YES;
    }
}
- (BOOL)drain:(Utterance &)input {
    std::vector<float> data;
    @synchronized (self) {
        if (_failed)
            return NO;
        data.swap(_pending);
    }
    input.append(data.data(), data.size());
    return !input.failed;
}
@end

@interface Dictation : NSObject <NSApplicationDelegate>
@end

@implementation Dictation {
    BOOL _busy, _stop;
    std::atomic_bool _cancel;
    NSPanel *_panel;
    NSTextField *_label;
    NSButton *_finish;
    NSProgressIndicator *_meter;
}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    [NSApp setServicesProvider:self];
}
- (void)cancel:(id)sender { _cancel = YES; }
- (void)finish:(id)sender { _stop = YES; }

- (void)showPanel {
    if (!_panel) {
        _panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 344, 92)
                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskNonactivatingPanel
                    backing:NSBackingStoreBuffered defer:NO];
        _panel.title = @"普通话离线听写";
        _panel.hidesOnDeactivate = NO;
        _panel.level = NSFloatingWindowLevel;
        _label = [NSTextField labelWithString:@""];
        _label.frame = NSMakeRect(18, 53, 310, 23);
        _meter = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(18, 24, 145, 10)];
        _meter.indeterminate = NO;
        _meter.maxValue = 1;
        NSButton *cancel = [NSButton buttonWithTitle:@"取消" target:self action:@selector(cancel:)];
        cancel.frame = NSMakeRect(176, 10, 74, 34);
        _finish = [NSButton buttonWithTitle:@"完成" target:self action:@selector(finish:)];
        _finish.frame = NSMakeRect(248, 10, 80, 34);
        for (NSView *item in @[_label, _meter, cancel, _finish])
            [_panel.contentView addSubview:item];
        [_panel center];
    }
    _cancel = _stop = NO;
    _meter.doubleValue = 0;
    _finish.enabled = NO;
    _label.stringValue = @"正在准备麦克风…";
    [_panel orderFrontRegardless];
}

// The Services call is synchronous. Keep buttons and authorization responsive.
- (void)processEvents {
    @autoreleasepool {
        NSDate *end = [NSDate dateWithTimeIntervalSinceNow:0.04];
        while (end.timeIntervalSinceNow > 0) {
            NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:end
                                                    inMode:NSDefaultRunLoopMode dequeue:YES];
            if (event)
                [NSApp sendEvent:event];
        }
        [NSApp updateWindows];
    }
}
- (NSString *)record:(std::vector<float> &)audio {
    if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] == AVAuthorizationStatusNotDetermined) {
        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL allowed) { (void)allowed; }];
        NSDate *until = [NSDate dateWithTimeIntervalSinceNow:18];
        while (!_cancel && until.timeIntervalSinceNow > 0 &&
               [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] == AVAuthorizationStatusNotDetermined)
            [self processEvents];
    }
    if (_cancel)
        return nil;
    if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio] != AVAuthorizationStatusAuthorized)
        return @"请在系统设置的“麦克风”中允许宏碁听写。";
    NSError *error = nil;
    AVCaptureDevice *device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeAudio];
    if (!device)
        return @"请检查默认麦克风。";
    AVCaptureDeviceInput *source = [AVCaptureDeviceInput deviceInputWithDevice:device error:&error];
    AVCaptureSession *session = [AVCaptureSession new];
    AVCaptureAudioDataOutput *out = [AVCaptureAudioDataOutput new];
    out.audioSettings = @{AVFormatIDKey:@(kAudioFormatLinearPCM), AVSampleRateKey:@(sampleRate),
                          AVNumberOfChannelsKey:@1, AVLinearPCMBitDepthKey:@32,
                          AVLinearPCMIsFloatKey:@YES, AVLinearPCMIsBigEndianKey:@NO};
    if (!source || ![session canAddInput:source])
        return error.localizedDescription ?: @"无法连接麦克风。";
    [session addInput:source];
    if (![session canAddOutput:out])
        return @"无法配置麦克风。";
    [session addOutput:out];
    Microphone *mic = [Microphone new];
    dispatch_queue_t queue = dispatch_queue_create("acer.dictation.input", DISPATCH_QUEUE_SERIAL);
    [out setSampleBufferDelegate:mic queue:queue];
    Utterance input;
    if (input.failed)
        return @"无法加载语音检测模型。";
    [session startRunning];
    _finish.enabled = YES;
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:26];
    NSString *failure = nil;
    while (session.running && !_stop && !_cancel && !input.done && limit.timeIntervalSinceNow > 0) {
        if (![mic drain:input]) {
            failure = @"无法读取麦克风音频。";
            break;
        }
        _meter.doubleValue = input.level;
        _label.stringValue = [NSString stringWithFormat:@"请说普通话，停顿后自动写入    %.0f 秒", input.elapsed()];
        [self processEvents];
    }
    [session stopRunning];
    [out setSampleBufferDelegate:nil queue:nullptr];
    _finish.enabled = NO;
    if (_cancel || failure)
        return failure;
    if (![mic drain:input] || input.elapsed() == 0)
        return @"没有收到麦克风音频。";
    audio = input.speech();
    return audio.empty() ? @"没有听到语音，请靠近麦克风重试。" : nil;
}
- (void)dictate:(NSPasteboard *)pasteboard userData:(NSString *)userData error:(NSString **)error {
    if (_busy) {
        if (error) *error = @"听写正在进行。";
        return;
    }
    _busy = YES;
    [self showPanel];
    __block std::vector<float> audio;
    NSString *failure = [self record:audio];
    if (!_cancel && !failure) {
        _label.stringValue = @"正在本机识别…";
        _meter.doubleValue = 0;
        __block NSString *text = nil;
        dispatch_group_t job = dispatch_group_create();
        dispatch_group_async(job, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            @autoreleasepool {
                text = transcribe(audio, self->_cancel);
            }
        });
        while (dispatch_group_wait(job, DISPATCH_TIME_NOW))
            [self processEvents];
        if (text.length && !_cancel) {
            [pasteboard clearContents];
            if (![pasteboard setString:text forType:NSPasteboardTypeString])
                failure = @"无法向当前应用返回文字。";
        } else {
            failure = @"没有识别到文字。";
        }
    }
    if (failure && !_cancel) {
        _label.stringValue = failure;
        NSDate *end = [NSDate dateWithTimeIntervalSinceNow:2];
        while (!_cancel && end.timeIntervalSinceNow > 0)
            [self processEvents];
    }
    if (error && (_cancel || failure))
        *error = _cancel ? @"已取消听写。" : failure;
    [_panel orderOut:nil];
    _busy = NO;
}
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc == 3 && !strcmp(argv[1], "--check")) {
            NSError *error = nil;
            NSString *text = checkFile([NSURL fileURLWithPath:@(argv[2])], &error);
            if (!text.length) {
                fprintf(stderr, "%s\n", error.localizedDescription.UTF8String ?: "No transcript");
                return 1;
            }
            puts(text.UTF8String);
            return 0;
        }
        [NSApplication sharedApplication];
        Dictation *service = [Dictation new];
        NSApp.delegate = service;
        [NSApp run];
        return 0;
    }
}
