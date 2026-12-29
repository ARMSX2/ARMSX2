// PS2DvdSettings.swift — the DVD player's Setup, where each video was left, and how its picture is laid
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import simd

/// The DVD player's Setup, each setting a choice as the console's lists them. The console's has more
/// (menu and subtitle languages, parental control, digital out): left out until they do something here.
@MainActor
enum PS2DvdSetting: String {
    case audioLanguage = "audioLang", tvType, display, autoAudio, volume

    struct Page {
        let title: String
        let settings: [PS2DvdSetting]
    }

    static var pages: [Page] {
        [
            Page(title: ps2Text("Language Setup"), settings: [.audioLanguage]),
            Page(title: ps2Text("Screen Setup"), settings: [.tvType, .display]),
            Page(title: ps2Text("Audio Setup"), settings: [.autoAudio, .volume]),
        ]
    }

    var title: String {
        switch self {
        case .audioLanguage: ps2Text("Audio Language")
        case .tvType: ps2Text("TV Type")
        case .display: ps2Text("Display")
        case .autoAudio: ps2Text("Audio Track Auto Select")
        case .volume: ps2Text("DVD Volume")
        }
    }

    var choices: [String] {
        switch self {
        case .audioLanguage: [ps2Text("English"), ps2Text("French"), ps2Text("German"), ps2Text("Italian"), ps2Text("Spanish"), ps2Text("Japanese"), ps2Text("Original")]
        case .tvType: ["16:9", ps2Text("4:3 Letter Box"), ps2Text("4:3 Pan Scan")]
        case .display, .autoAudio: [ps2Text("On"), ps2Text("Off")]
        case .volume: [ps2Text("Normal"), ps2Text("Max")]
        }
    }

    var value: Int {
        get {
            let kept = UserDefaults.standard.object(forKey: "ps2.dvd.\(rawValue)") as? Int
            return min(max(kept ?? (self == .audioLanguage ? 6 : 0), 0), choices.count - 1)
        }
        nonmutating set { UserDefaults.standard.set(newValue, forKey: "ps2.dvd.\(rawValue)") }
    }

    /// The language wanted of a video's sound, as its tracks name it; nil leaves it to the video.
    static var soundLanguage: String? {
        let codes = ["en", "fr", "de", "it", "es", "ja"], wanted = audioLanguage.value
        return autoAudio.value == 0 && codes.indices.contains(wanted) ? codes[wanted] : nil
    }
}

@MainActor
enum PS2DvdPicture {
    static var screenModes: [String] { [ps2Text("Normal"), ps2Text("Full Screen"), ps2Text("Zoom"), ps2Text("Original")] }
    static var aspects: [String] { [ps2Text("Auto"), "4:3", "16:9", "21:9"] }

    /// Kept for every video.
    static var screenMode: Int {
        get { min(max(UserDefaults.standard.integer(forKey: "ps2.dvd.screenMode"), 0), 3) }
        set { UserDefaults.standard.set(newValue, forKey: "ps2.dvd.screenMode") }
    }

    /// Kept for each video.
    static func aspect(of video: String) -> Int {
        min(max((UserDefaults.standard.dictionary(forKey: "ps2.dvd.aspect")?[video] as? Int) ?? 0, 0), 3)
    }

    static func setAspect(_ aspect: Int, of video: String) {
        var all = UserDefaults.standard.dictionary(forKey: "ps2.dvd.aspect") ?? [:]
        all[video] = aspect == 0 ? nil : aspect
        UserDefaults.standard.set(all, forKey: "ps2.dvd.aspect")
    }

    struct Place: Equatable {
        /// What shows of the picture on the screen, in its pixels, and that part of the picture (0...1).
        var from, to, uvFrom, uvTo: SIMD2<Float>
        /// The whole picture's size there.
        var size: SIMD2<Float>
    }

    /// Where a `video` of so many pixels goes on a `screen`. TV Type gives the area, the whole screen or a
    /// 4:3 one in its middle. In it Normal fits the picture whole, or on Pan Scan fills it with the sides
    /// cut; Full Screen stretches it across; Zoom fills with its shape kept; Original is one to one.
    static func place(_ video: SIMD2<Float>, on screen: SIMD2<Float>, tvType: Int, mode: Int, aspect: Int) -> Place {
        let own = video.x > 0 && video.y > 0 ? video.x / video.y : 16.0 / 9
        let shape: Float = [own, 4.0 / 3, 16.0 / 9, 21.0 / 9][min(max(aspect, 0), 3)]
        var area = screen
        if tvType != 0 {
            area.x = min(screen.x, screen.y * 4 / 3)
            area.y = area.x * 3 / 4
        }
        let isWider = area.x / area.y > shape
        let fitted = isWider ? SIMD2(area.y * shape, area.y) : SIMD2(area.x, area.x / shape)
        let filled = isWider ? SIMD2(area.x, area.x / shape) : SIMD2(area.y * shape, area.y)
        let size = switch mode {
        case 1: area
        case 2: filled
        case 3: video.y > 0 ? SIMD2(video.y * shape, video.y) : fitted
        default: tvType == 2 ? filled : fitted
        }
        let shown = simd_min(size, area), cut = (size - shown) / 2 / size
        return Place(from: (screen - shown) / 2, to: (screen + shown) / 2, uvFrom: cut, uvTo: 1 - cut, size: size)
    }
}

/// Where each video was left. It picks up there next time, however little was seen; one watched to its
/// last second starts from the beginning again.
enum PS2DvdResume {
    private static let key = "ps2.dvd.resume", most = 200

    /// The video and its place, the latest last.
    private static var all: [(video: String, seconds: Double)] {
        get {
            (UserDefaults.standard.array(forKey: key) as? [[Any]] ?? []).compactMap { pair in
                guard pair.count == 2, let video = pair[0] as? String, let seconds = pair[1] as? Double else { return nil }
                return (video, seconds)
            }
        }
        set { UserDefaults.standard.set(newValue.suffix(most).map { [$0.video, $0.seconds] as [Any] }, forKey: key) }
    }

    static func place(of video: String) -> Double { all.last { $0.video == video }?.seconds ?? 0 }

    static func forget(_ video: String) { all.removeAll { $0.video == video } }

    static func keep(_ seconds: Double, of duration: Double, for video: String) {
        let isOver = duration > 0 && seconds >= duration - 1
        all = all.filter { $0.video != video } + (seconds < 1 || isOver ? [] : [(video, seconds)])
    }
}
#endif
