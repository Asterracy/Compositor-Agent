import Foundation
import CoreGraphics

typealias Object = [String: Any]

struct Problem: LocalizedError {
    let message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}

// Consume fields as we read them. A misspelled slider must never silently use a default.
final class Fields {
    var rest: Object
    init(_ object: Object) { rest = object }
    func has(_ key: String) -> Bool { rest[key] != nil }
    func take<T: Decodable>(_ key: String, _ fallback: T? = nil) throws -> T {
        guard let value = rest.removeValue(forKey: key) else {
            if let fallback { return fallback }
            throw Problem("Missing '\(key)'")
        }
        do {
            let data = try JSONSerialization.data(withJSONObject: value, options: .fragmentsAllowed)
            return try JSONDecoder().decode(T.self, from: data)
        } catch { throw Problem("Invalid '\(key)' (expected \(T.self))") }
    }
    func number(_ key: String, _ fallback: Double? = nil, _ range: ClosedRange<Double> = -1e6...1e6) throws -> Double {
        let n = try take(key, fallback)
        guard range.contains(n) else { throw Problem("'\(key)' outside \(range)") }
        return n
    }
    func dimension(_ key: String, _ fallback: Int? = nil) throws -> Int {
        let n = try take(key, fallback)
        guard (1...DocumentLimits.maxSide).contains(n) else { throw Problem("Invalid dimension '\(key)'") }
        return n
    }
    func child(_ key: String) throws -> Fields {
        guard let object = rest.removeValue(forKey: key) as? Object else { throw Problem("Expected object '\(key)'") }
        return Fields(object)
    }
    func finish() throws {
        if !rest.isEmpty { throw Problem("Unexpected keys: \(rest.keys.sorted().joined(separator: ", "))") }
    }
    func color(_ key: String, _ fallback: String) throws -> PaletteColor {
        let value = try take(key, fallback)
        let hex = value.hasPrefix("#") ? String(value.dropFirst()) : value
        guard hex.utf8.count == 6, let n = UInt32(hex, radix: 16) else { throw Problem("Expected #RRGGBB in \(key)") }
        return PaletteColor(red: CGFloat(n >> 16)/255, green: CGFloat(n >> 8 & 255)/255, blue: CGFloat(n & 255)/255)
    }
    func region(_ width: Int, _ height: Int) throws -> DocumentSelection {
        let kind = try take("kind", "ellipse")
        if kind == "polygon" {
            let vertices = try points("points",min:3)
            let path = CGMutablePath()
            path.addLines(between:vertices)
            path.closeSubpath()
            guard path.boundingBoxOfPath.intersects(CGRect(x:0,y:0,width:width,height:height)) else { throw Problem("Polygon outside image") }
            return DocumentSelection(path:path,feather:try number("feather",0,0...1000))
        }
        let box = CGRect(x: try number("x"), y: try number("y"), width: try number("width", nil, 1...30000),
                         height: try number("height", nil, 1...30000))
        guard ["ellipse","rect"].contains(kind), box.intersects(CGRect(x: 0,y: 0,width: width,height: height))
        else { throw Problem("Use ellipse or rect intersecting the pixel grid") }
        let path = kind == "ellipse" ? CGPath(ellipseIn: box, transform: nil) : CGPath(rect: box, transform: nil)
        return DocumentSelection(path: path, feather: try number("feather", 0, 0...1000))
    }

    // Merge scalar controls into native settings, preserving Compositor's defaults.
    func settings<T: Codable>(_ base: T) throws -> T {
        var values = try JSONSerialization.jsonObject(with: JSONEncoder().encode(base)) as! Object
        for key in values.keys where has(key) { values[key] = rest.removeValue(forKey: key) }
        do { return try JSONDecoder().decode(T.self, from: JSONSerialization.data(withJSONObject: values)) }
        catch { throw Problem("Invalid parameter type in \(T.self)") }
    }

    func adjustment(_ op: String) throws -> LayerAdjustment {
        var a = LayerAdjustment(kind: .invert)
        switch op {
        case "invert": break
        case "exposure": a.kind = .exposure; a.exposure = try settings(ExposureSettings())
        case "balance": a.kind = .colorBalance; a.colorBalance = try settings(ColorBalanceSettings())
        case "bw": a.kind = .blackWhite; a.blackWhite = try settings(BlackWhiteSettings())
        case "grain": a.kind = .grain; a.grain = try settings(GrainSettings())
        case "hsl":
            a.kind = .hsv
            a.hue = try number("hue", 0)
            a.saturation = try number("saturation", 0)
            a.lightness = try number("lightness", 0)
            a.colorize = try take("colorize", false)
        case "blur": a.kind = .gaussianBlur; a.gaussianRadius = try number("radius")
        case "motion":
            a.kind = .motionBlur
            a.resolvedMotionAngle = try number("angle", 0)
            a.resolvedMotionDistance = try number("distance")
        case "noise":
            a.kind = .addNoise
            a.resolvedNoiseAmount = try number("amount")
            a.resolvedNoiseGaussian = try take("gaussian", false)
            a.resolvedNoiseMonochromatic = try take("mono", false)
            a.resolvedNoiseSeed = try take("seed", UInt32(0))
        case "gradient":
            a.kind = .gradientMap
            let low = try color("shadows", "#000000"), high = try color("highlights", "#ffffff")
            a.gradientMap.shadows = AdjustmentColor(red: low.red, green: low.green, blue: low.blue)
            a.gradientMap.highlights = AdjustmentColor(red: high.red, green: high.green, blue: high.blue)
        case "levels", "curves":
            let channel: LevelsChannel = try take("channel", LevelsChannel.rgb)
            if op == "levels" {
                a.kind = .levels
                a.levels.ranges[channel.index] = try settings(LevelRange())
            } else {
                a.kind = .curves
                let pairs: [[Double]] = try take("points")
                guard pairs.allSatisfy({ $0.count == 2 }) else { throw Problem("Use [[x,y], ...]") }
                a.curves.channels[channel.index] = pairs.map { CurvePoint(x: $0[0], y: $0[1]) }
            }
        default: throw Problem("Unknown op '\(op)'. Run compositor-agent schema")
        }
        guard a.isValid else { throw Problem("Invalid \(op) parameters. Check ranges in schema") }
        return a
    }
    func camera() throws -> CameraRawSettings {
        guard CameraRawTables.tables != nil, CameraRawShadows.tables != nil else { throw Problem("Camera Raw resources missing") }
        var c = CameraRawSettings()
        let controls: [String: WritableKeyPath<CameraRawSettings, Double>] = [
            "temperature": \.temperature, "tint": \.tint, "exposure": \.exposure, "contrast": \.contrast,
            "highlights": \.highlights, "shadows": \.shadows, "whites": \.whites, "blacks": \.blacks,
            "vibrance": \.vibrance, "saturation": \.saturation, "texture": \.texture, "clarity": \.clarity,
            "dehaze": \.dehaze, "glow": \.glow, "glowRange": \.glowRange, "glowSpread": \.glowSpread,
            "glowWarmth": \.glowWarmth, "vignette": \.vignetteAmount, "vignetteMidpoint": \.vignetteMidpoint,
            "vignetteFeather": \.vignetteFeather, "grain": \.grainAmount, "sharpen": \.detail.sharpenAmount,
            "sharpenRadius": \.detail.sharpenRadius, "sharpenMasking": \.detail.sharpenMasking,
            "denoise": \.detail.noiseLuminance, "colorDenoise": \.detail.noiseColor
        ]
        for (key,path) in controls where has(key) { c[keyPath: path] = try number(key) }
        if has("mixer") {
            let mixer = try child("mixer")
            for (i, name) in CameraRawMixerSettings.names.enumerated() where mixer.has(name) {
                let band = try mixer.child(name)
                c.mixer.hue[i] = try band.number("hue",0,-100...100)
                c.mixer.saturation[i] = try band.number("saturation",0,-100...100)
                c.mixer.luminance[i] = try band.number("luminance",0,-100...100)
                try band.finish()
            }
            try mixer.finish()
        }
        if has("grading") {
            let grading = try child("grading")
            let paths: [String: WritableKeyPath<CameraRawGradingSettings,CameraRawGradeWheel>] = [
                "shadows": \.shadows, "midtones": \.midtones, "highlights": \.highlights, "global": \.global]
            for (name,path) in paths where grading.has(name) {
                let wheel = try grading.child(name)
                c.grading[keyPath:path] = CameraRawGradeWheel(hue:try wheel.number("hue",0,0...360),
                    saturation:try wheel.number("saturation",0,0...100),luminance:try wheel.number("luminance",0,-100...100))
                try wheel.finish()
            }
            c.grading.balance = try grading.number("balance",0,-100...100)
            c.grading.blending = try grading.number("blending",50,0...100)
            try grading.finish()
        }
        try advanced(&c)
        guard c.isValid, c.detail == c.detail.normalized else { throw Problem("Camera control out of range") }
        return c
    }
}
