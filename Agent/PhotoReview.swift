import Foundation
import CoreGraphics
import ImageIO

struct PhotoReview {
    static let scopes = ["waveform","parade","vectorscope","falseColor","gamut","histogram"]
    static let toSRGB:[Float] = [1.2249402,-0.2249402,0,-0.042057,1.042057,0,-0.0196376,-0.078636,1.0982736]
    var requested:[String]
    var target = "sRGB"
    var matrix = toSRGB
    var customOutput:PhotoSpace?

    init(_ f:Fields) throws {
        requested = try f.take("scopes",[])
        guard Set(requested).isSubset(of:Self.scopes), Set(requested).count == requested.count else {
            throw Problem("Invalid or duplicate scope")
        }
    }

    static func sample(_ image:CGImage, side:Int) throws -> PhotoBuffer {
        let factor = min(1,Double(min(side,2048))/Double(max(image.width,image.height)))
        let w = max(1,Int((Double(image.width)*factor).rounded()))
        let h = max(1,Int((Double(image.height)*factor).rounded()))
        let result = try PhotoBuffer(w,h)
        result.bitmap.interpolationQuality = .high
        result.bitmap.draw(image,in:result.rect)
        return result
    }

    func measure(_ sample:PhotoBuffer, writing dir:URL? = nil, reference:PhotoBuffer? = nil) async throws -> Object {
        var hist = [UInt32](repeating:0,count:16384)
        var m = sample.withFrame { cp_review($0,matrix,&hist) }
        var customMap:PhotoBuffer?
        if let customOutput {
            let target = try customOutput.convert(sample,bits:16)
            guard target.bytesPerRow==sample.w*8, target.bitsPerComponent==16,
                  let data = target.dataProvider?.data as Data?, data.count>=sample.count*8 else {
                throw ExportError.render
            }
            let display = try PhotoBuffer(target)
            data.withUnsafeBytes { b in sample.withFrame { src in display.withFrame {
                cp_proof_review(src,$0,b.bindMemory(to:UInt16.self).baseAddress,&m)
            } } }
            customMap = display
        }
        func fraction(_ k:Int64) -> Double { Double(k)/Double(max(1,m.visible)) }
        func density(_ k:Int64) -> Double { Double(k)/Double(max(1,m.transitions)) }
        var info:Object = [
            "sampleSize":[sample.w,sample.h],"gamutTarget":target,"workingRange":[m.low,m.peak],
            "gamutMethod":customMap == nil ? "linear RGB bounds" : "16-bit ICC round trip",
            "negative":fraction(m.negative),"superwhite":fraction(m.superwhite),"outOfGamut":fraction(m.gamut),
            "channelWhite":[fraction(m.red),fraction(m.green),fraction(m.blue)],"shadowFloor":fraction(m.black),
            "highChroma":fraction(m.chroma),"detail":m.detail/Double(max(1,m.transitions)),
            "bandingCandidates":density(m.steps),"rimCandidates":Double(m.halos)/Double(max(1,m.edges)),
            "strongEdges":m.edges
        ]
        if let reference, reference.w==sample.w, reference.h==sample.h {
            let stats = reference.withFrame { base in sample.withFrame { cp_skin_shift(base,$0) } }
            info["skinColor"] = ["basis":"Original warm color sample, not face recognition",
                "fraction":stats.mass,"meanHueChange":stats.degrees,
                "over15Degrees":stats.shifted,"saturationDelta":stats.saturation]
        }
        if let dir {
            for name in requested {
                let url = dir.appendingPathComponent("scope-"+name+(name == "histogram" ? ".json" : ".png"))
                if name == "histogram" {
                    var bins:Object = ["encoding":"Display P3","visiblePixels":m.visible]
                    for (i,key) in ["red","green","blue","luma"].enumerated() {
                        bins[key] = Array(hist[i*4096..<(i+1)*4096])
                    }
                    try JSONSerialization.data(withJSONObject:bins,options:.sortedKeys).write(to:url,options:.withoutOverwriting)
                } else {
                    guard let i = Self.scopes.firstIndex(of:name) else { throw Problem("Unknown scope") }
                    let view:PhotoBuffer
                    if name=="gamut",let customMap { view=customMap }
                    else {
                        view = try PhotoBuffer(i>=3 ? sample.w : i==1 ? 768 : 512,i>=3 ? sample.h : i==2 ? 512 : 257)
                        sample.withFrame { a in view.withFrame { cp_scope(a,$0,Int32(i),matrix) } }
                    }
                    let image = try view.sRGBPreview()
                    try await ImageExporter.shared.pngData(ExportRaster(image:image)).write(to:url,options:.withoutOverwriting)
                }
                info[name] = url.lastPathComponent
            }
        }
        return info
    }

    func assess(_ before:Object?, _ after:Object, _ existing:Object?) -> Object {
        var quality = existing ?? [:]
        var flags = quality["flags"] as? [String] ?? []
        let same = before?["sampleSize"] as? [Int] == after["sampleSize"] as? [Int]
        func metric(_ o:Object?, _ key:String) -> Double { o?[key] as? Double ?? 0 }
        func increased(_ key:String,_ threshold:Double) -> Bool {
            metric(after,key) - (same ? metric(before,key) : 0) > threshold
        }
        if increased("outOfGamut",0.005) { flags.append("review_output_gamut") }
        if increased("bandingCandidates",0.003) { flags.append("review_banding") }
        if increased("rimCandidates",0.06), (after["strongEdges"] as? Int64 ?? 0)>30 { flags.append("review_halos") }
        if same, metric(before,"detail")>0.004, metric(after,"detail") < metric(before,"detail")*0.6 {
            flags.append("review_detail_loss")
        }
        if let skin = after["skinColor"] as? Object, metric(skin,"fraction")>0.003,
           metric(skin,"over15Degrees")>0.35 || abs(metric(skin,"saturationDelta"))>0.22 {
            flags.append("review_skin_color")
        }
        if increased("highChroma",0.05) { flags.append("review_saturation") }
        if let c = after["channelWhite"] as? [Double], (c.max() ?? 0)>0.01 { flags.append("review_channel_limits") }
        if metric(after,"shadowFloor")>0.02 { flags.append("review_black_floor") }
        quality["flags"] = flags
        quality["analysis"] = after
        quality["baseline"] = before
        return quality
    }

    static func maskQuality(_ m:[Float], width:Int, height:Int, limit:[Float]? = nil, maxOutside:Double = 0.01) -> Object {
        let stats:CPMaskQuality
        if let limit { stats = cp_mask_quality(m,limit,Int32(width),Int32(height)) }
        else { stats = cp_mask_quality(m,nil,Int32(width),Int32(height)) }
        let n = Double(width*height)
        var flags = [String]()
        if stats.sum<=0.001 { flags.append("empty_mask") }
        if stats.sum>=n-0.001 { flags.append("full_mask") }
        if stats.isolated>4 && stats.isolated*100>stats.selected { flags.append("review_mask_speckles") }
        var info:Object = ["edgePixels":stats.perimeter,"isolatedPixels":stats.isolated,
                           "softFraction":Double(stats.fractional)/n,"coverage":stats.sum/n]
        if limit != nil {
            let fraction = stats.spill/max(1e-9,stats.sum)
            info["outsideFraction"] = fraction
            info["maxOutside"] = maxOutside
            if fraction>maxOutside { flags.append("review_mask_leakage") }
        }
        info["flags"] = flags
        return info
    }

    static func addMaskChecks(_ checks:[Object],to quality:inout Object) {
        if checks.isEmpty { return }
        quality["maskChecks"] = checks
        var flags = quality["flags"] as? [String] ?? []
        for check in checks {
            for flag in check["flags"] as? [String] ?? [] where !flags.contains(flag) { flags.append(flag) }
        }
        quality["flags"] = flags
    }

    static func outputFlags(_ checks:Object) -> [String] {
        var flags = Set<String>()
        for case let item as Object in checks.values {
            if item["depthMatches"] as? Bool == false { flags.insert("review_output_depth") }
            if item["profileMatches"] as? Bool == false || item["profileTag"] as? String == "invalid" {
                flags.insert("review_output_profile")
            }
        }
        return flags.sorted()
    }

    // ColorSync may re-encode a built-in profile (notably Adobe RGB).
    // Compare the decoded color transforms, without trusting profile names.
    static func profileError(_ expected:CGColorSpace,_ decoded:CGColorSpace) -> Double? {
        let axis:[CGFloat] = [0,0.04,0.18,0.5,0.8,1]
        func convert(_ v:[CGFloat],_ space:CGColorSpace) -> [CGFloat]? {
            guard let color = CGColor(colorSpace:space,components:v) else { return nil }
            return color.converted(to:PhotoBuffer.space,intent:.relativeColorimetric,options:nil)?.components
        }
        var error:CGFloat = 0
        for r in axis { for g in axis { for b in axis {
            let rgb = [r,g,b,1]
            guard let a = convert(rgb,expected), let z = convert(rgb,decoded), a.count>=3, z.count>=3 else { return nil }
            for i in 0..<3 {
                let delta = abs(a[i]-z[i])
                guard delta.isFinite else { return nil }
                error = max(error,delta)
            }
        } } }
        return Double(error)
    }

    static func inspect(_ data:Data, width:Int, height:Int, format:String, expected:PhotoSpace? = nil) throws -> Object {
        guard let source = CGImageSourceCreateWithData(data as CFData,nil),
              let image = CGImageSourceCreateImageAtIndex(source,0,nil), image.width == width, image.height == height,
              !format.hasSuffix("16") || image.bitsPerComponent == 16 else { throw ExportError.encode }
        let props = CGImageSourceCopyPropertiesAtIndex(source,0,nil) as? [CFString:Any]
        let profile = props?[kCGImagePropertyProfileName] as? String
        let bits = props?[kCGImagePropertyDepth] as? Int ?? image.bitsPerComponent
        var report:Object = ["bits":bits,"float":image.bitmapInfo.contains(.floatComponents),
                            "profile":profile ?? "unreported","width":width,"height":height]
        if format=="exr" { return report }
        let decoded = image.colorSpace?.copyICCData() as Data?
        let target = (expected?.space.copyICCData() as Data?) ?? decoded ?? Data()
        let tag = data.withUnsafeBytes { file in target.withUnsafeBytes { reference in
            cp_icc(file.bindMemory(to:UInt8.self).baseAddress,file.count,
                   reference.bindMemory(to:UInt8.self).baseAddress,reference.count)
        } }
        report["decodedICCBytes"] = decoded?.count ?? 0
        report["embeddedICCBytes"] = tag.bytes
        report["profileTag"] = tag.status==1 ? "ICC" : tag.status==2 ? "sRGB" : tag.status==0 ? "none" : "invalid"
        let expectedBits = format.hasSuffix("16") ? 16 : 8
        report["expectedBits"] = expectedBits
        report["depthMatches"] = bits==expectedBits
        if let expected {
            report["expectedProfile"] = expected.name
            var verified = tag.matches==1 || (tag.status==2 && expected.name=="sRGB")
            if tag.status==1 && !verified, let color=image.colorSpace,
               let delta = profileError(expected.space,color) {
                report["maxProfileError"] = delta
                verified = delta<0.002
            }
            report["profileMatches"] = verified
        }
        return report
    }
}

extension PhotoBuffer {
    func sRGBPreview() throws -> CGImage {
        guard let ctx = CGContext(data:nil,width:w,height:h,bitsPerComponent:8,bytesPerRow:w*4,
                space:CGColorSpace(name:CGColorSpace.sRGB)!,bitmapInfo:CGImageAlphaInfo.premultipliedLast.rawValue) else {
            throw ExportError.render
        }
        ctx.draw(try image(),in:rect)
        guard let result = ctx.makeImage() else { throw ExportError.render }
        return result
    }
}
