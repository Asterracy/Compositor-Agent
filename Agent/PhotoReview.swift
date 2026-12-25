import Foundation
import CoreGraphics
import ImageIO

struct PhotoReview {
    static let scopes = ["waveform","parade","vectorscope","falseColor","gamut","histogram"]
    static let toSRGB:[Float] = [1.2249402,-0.2249402,0,-0.042057,1.042057,0,-0.0196376,-0.078636,1.0982736]
    var requested:[String]
    var target = "sRGB"
    var matrix = toSRGB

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

    func measure(_ sample:PhotoBuffer, writing dir:URL? = nil) async throws -> Object {
        var hist = [UInt32](repeating:0,count:16384)
        let m = sample.withFrame { cp_review($0,matrix,&hist) }
        func fraction(_ k:Int64) -> Double { Double(k)/Double(max(1,m.visible)) }
        func density(_ k:Int64) -> Double { Double(k)/Double(max(1,m.transitions)) }
        var info:Object = [
            "sampleSize":[sample.w,sample.h],"gamutTarget":target,"workingRange":[m.low,m.peak],
            "negative":fraction(m.negative),"superwhite":fraction(m.superwhite),"outOfGamut":fraction(m.gamut),
            "channelWhite":[fraction(m.red),fraction(m.green),fraction(m.blue)],"shadowFloor":fraction(m.black),
            "highChroma":fraction(m.chroma),"detail":m.detail/Double(max(1,m.transitions)),
            "bandingCandidates":density(m.steps),"rimCandidates":Double(m.halos)/Double(max(1,m.edges)),
            "strongEdges":m.edges
        ]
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
                    let view = try PhotoBuffer(i>=3 ? sample.w : i==1 ? 768 : 512,i>=3 ? sample.h : i==2 ? 512 : 257)
                    sample.withFrame { a in view.withFrame { cp_scope(a,$0,Int32(i),matrix) } }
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
        if increased("highChroma",0.05) { flags.append("review_saturation") }
        if let c = after["channelWhite"] as? [Double], (c.max() ?? 0)>0.01 { flags.append("review_channel_limits") }
        if metric(after,"shadowFloor")>0.02 { flags.append("review_black_floor") }
        quality["flags"] = flags
        quality["analysis"] = after
        quality["baseline"] = before
        return quality
    }

    static func edges(_ m:[Float], width:Int, height:Int) -> Object {
        var isolated = 0, perimeter = 0, selected = 0, fractional = 0
        for i in m.indices {
            if m[i] > 0.05 && m[i] < 0.95 { fractional += 1 }
            if m[i] < 0.5 { continue }
            selected += 1
            if i%width==0 || i%width==width-1 || i<width || i>=width*(height-1) { continue }
            let count = [m[i-1],m[i+1],m[i-width],m[i+width]].filter { $0 >= 0.5 }.count
            if count == 0 { isolated += 1 }
            if count < 4 { perimeter += 1 }
        }
        var flags = [String]()
        if !m.contains(where:{ $0>0.01 }) { flags.append("empty_mask") }
        if !m.contains(where:{ $0<0.99 }) { flags.append("full_mask") }
        if isolated>4 && isolated*100>selected { flags.append("review_mask_speckles") }
        return ["edgePixels":perimeter,"isolatedPixels":isolated,"softFraction":Double(fractional)/Double(m.count),"flags":flags]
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
            if tag.status==1, let color = image.colorSpace, CFEqual(color,expected.space) { verified=true }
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
