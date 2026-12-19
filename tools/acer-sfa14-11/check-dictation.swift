// swiftc -parse-as-library check-dictation.swift -o /tmp/check-dictation
import AVFAudio
import Foundation
import Speech

@main
struct CheckDictation {
    static func fail(_ message: String) -> Never {
        FileHandle.standardError.write(Data((message + "\n").utf8))
        exit(1)
    }

    static func main() async {
        var args = CommandLine.arguments.dropFirst()
        let install = args.first == "--install"
        if install { args = args.dropFirst() }
        guard args.count == 1, let path = args.first, !path.hasPrefix("--") else {
            fail("用法：check-dictation [--install] 普通话录音.wav")
        }
        let input: AVAudioFile
        do {
            input = try AVAudioFile(forReading: URL(fileURLWithPath: path))
        } catch {
            fail("读取录音失败，\(error.localizedDescription)")
        }
        guard input.length > 0 else { fail("录音为空") }

        let locale = Locale(identifier: "zh_CN")
        guard await DictationTranscriber.supportedLocales.contains(locale) else {
            fail("本机听写不支持 zh_CN")
        }
        let model = DictationTranscriber(locale: locale, preset: .longDictation)
        if install, !(await DictationTranscriber.installedLocales.contains(locale)) {
            do {
                let request = try await AssetInventory.assetInstallationRequest(supporting: [model])
                try await request?.downloadAndInstall()
            } catch {
                let e = error as NSError
                fail("安装失败，\(e.domain) \(e.code) \(e.localizedDescription)")
            }
        }
        let installed = await DictationTranscriber.installedLocales.contains(locale)
        let formats = await model.availableCompatibleAudioFormats
        print("zh_CN 已安装 \(installed)，可用采样率 (Hz) \(formats.map { Int($0.sampleRate) })")
        // 缺少资源时 SpeechAnalyzer 也会报格式错误。先检查系统能否加载模型。
        guard installed else { fail("听写资源未就绪，可加 --install 请求系统安装") }
        guard !formats.isEmpty else { fail("听写模块没有可用的输入格式") }

        let analyzer = SpeechAnalyzer(modules: [model])
        let transcript = Task<String, Error> {
            var text = ""
            for try await result in model.results where result.isFinal {
                text += String(result.text.characters)
            }
            return text.trimmingCharacters(in: .whitespacesAndNewlines)
        }
        do {
            try await analyzer.start(inputAudioFile: input, finishAfterFile: true)
            let text = try await transcript.value
            guard !text.isEmpty else { fail("识别结束，未返回文字") }
            print(text)
        } catch {
            transcript.cancel()
            await analyzer.cancelAndFinishNow()
            let e = error as NSError
            fail("识别失败，\(e.domain) \(e.code) \(e.localizedDescription)")
        }
    }
}
