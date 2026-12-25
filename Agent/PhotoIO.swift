import Foundation
import CoreImage
import CoreGraphics
import ImageIO
import UniformTypeIdentifiers

struct PhotoSpace {
    let name:String
    let space:CGColorSpace
    let matrix:[Float]?

    init(_ name:String) throws {
        self.name = name
        let id: CFString
        switch name {
        case "sRGB": id = CGColorSpace.sRGB; matrix = PhotoReview.toSRGB
        case "displayP3": id = CGColorSpace.displayP3; matrix = [1,0,0,0,1,0,0,0,1]
        case "adobeRGB":
            id = CGColorSpace.adobeRGB1998
            matrix = [0.863913,0.135980,0,-0.042058,1.042081,0,-0.020565,-0.032514,1.053310]
        case "proPhoto":
            id = CGColorSpace.rommrgb
            matrix = [0.631687,0.213930,0.154383,0.083204,0.885865,0.030931,-0.001273,0.050755,0.950518]
        default: throw Problem("Unknown RGB output space")
        }
        guard let space = CGColorSpace(name:id) else { throw Problem("Profile unavailable: \(name)") }
        self.space = space
    }
    init(icc:Fields) throws {
        let url = URL(fileURLWithPath:try icc.take("path"))
        try icc.finish()
        guard let bytes = try url.resourceValues(forKeys:[.fileSizeKey]).fileSize, bytes <= 16*1024*1024,
              let space = CGColorSpace(iccData:try Data(contentsOf:url) as CFData), space.model == .rgb else {
            throw Problem("Supply an RGB ICC profile of at most 16 MiB")
        }
        self.space = space
        name = "customICC"
        matrix = nil
    }

    func convert(_ input:PhotoBuffer, bits:Int, opaque:Bool = false) throws -> CGImage {
        var flags = opaque ? CGImageAlphaInfo.noneSkipLast.rawValue : CGImageAlphaInfo.premultipliedLast.rawValue
        if bits == 16 { flags |= CGBitmapInfo.byteOrder16Little.rawValue }
        guard let context = CGContext(data:nil,width:input.w,height:input.h,bitsPerComponent:bits,
                bytesPerRow:input.w*bits/2,space:space,bitmapInfo:flags) else { throw ExportError.render }
        if opaque { context.setFillColor(gray:1,alpha:1); context.fill(input.rect) }
        context.setRenderingIntent(.relativeColorimetric)
        context.draw(try input.image(),in:input.rect)
        guard let result = context.makeImage() else { throw ExportError.render }
        return result
    }

    func encode(_ frame:PhotoBuffer, _ format:String, _ quality:Double) throws -> Data {
        let type:UTType = format == "jpg" ? .jpeg : format.hasPrefix("png") ? .png : .tiff
        let data = NSMutableData()
        guard let destination = CGImageDestinationCreateWithData(data,type.identifier as CFString,1,nil) else {
            throw ExportError.encode
        }
        let converted = try convert(frame,bits:format.hasSuffix("16") ? 16 : 8,opaque:format == "jpg")
        var props = [CFString:Any]()
        if type == .jpeg { props[kCGImageDestinationLossyCompressionQuality] = quality }
        if type == .tiff { props[kCGImagePropertyTIFFDictionary] = [kCGImagePropertyTIFFCompression:5] }
        CGImageDestinationAddImage(destination,converted,props as CFDictionary)
        guard CGImageDestinationFinalize(destination) else { throw ExportError.encode }
        return data as Data
    }
}

extension PhotoBuffer {
    static let context = CIContext(options:[.workingColorSpace:space, .workingFormat:CIFormat.RGBAf,
                                            .cacheIntermediates:false])

    func copy() throws -> PhotoBuffer {
        let result = try PhotoBuffer(w,h)
        memcpy(result.bitmap.data!,bitmap.data!,count*16)
        return result
    }
    static func decode(_ input:CIImage) throws -> PhotoBuffer {
        let bounds = input.extent.integral
        guard let w = Int(exactly:bounds.width), let h = Int(exactly:bounds.height) else { throw ExportError.render }
        try surface(w,h)
        guard let image = context.createCGImage(input,from:bounds,format:.RGBAf,colorSpace:space) else {
            throw ExportError.render
        }
        return try PhotoBuffer(image)
    }

    static func load(_ url:URL, raw:Fields? = nil, limit:Int? = nil, job:DocumentJob? = nil) throws -> PhotoBuffer {
        if RawImporter.matches(url) {
            let sliders = raw ?? Fields([:])
            var noise = sliders.has("aiDenoise") ? try NoisePass(sliders.child("aiDenoise"),raw:true) : nil
            if var pass=noise, pass.domain=="joint" {
                return try pass.joint(url,sliders,limit:limit,job:job)
            }
            let rawFilter = noise != nil ? try noise?.decoder(url) : CIRAWFilter(imageURL:url)
            guard let filter = rawFilter else { throw Problem("Apple RAW decoder unavailable for this file") }
            let native = filter.nativeSize
            guard let w=Int(exactly:native.width), let h=Int(exactly:native.height) else { throw ExportError.render }
            try surface(w,h)
            if noise != nil {
                if filter.isLuminanceNoiseReductionSupported { filter.luminanceNoiseReductionAmount = 0 }
                if filter.isColorNoiseReductionSupported { filter.colorNoiseReductionAmount = 0 }
                if filter.isSharpnessSupported { filter.sharpnessAmount = 0 }
            }
            filter.isGamutMappingEnabled = false
            filter.boostAmount = Float(try sliders.number("boost",0,0...1))
            filter.boostShadowAmount = 0
            if filter.isLocalToneMapSupported { filter.localToneMapAmount = 0 }
            filter.extendedDynamicRangeAmount = Float(try sliders.number("edr",1,0...2))
            filter.exposure = Float(try sliders.number("exposure",0,-5...5))
            let temp = Double(filter.neutralTemperature), tint = Double(filter.neutralTint)
            if sliders.has("temperature") { filter.neutralTemperature = Float(try sliders.number("temperature",nil,1000...50000)) }
            if sliders.has("tint") { filter.neutralTint = Float(try sliders.number("tint",nil,-200...200)) }
            if filter.isLensCorrectionSupported, sliders.has("lensCorrection") {
                filter.isLensCorrectionEnabled = try sliders.take("lensCorrection")
            }
            if filter.isHighlightRecoverySupported, sliders.has("highlightRecovery") {
                filter.isHighlightRecoveryEnabled = try sliders.take("highlightRecovery")
            }
            if filter.isLuminanceNoiseReductionSupported, sliders.has("noiseReduction") {
                filter.luminanceNoiseReductionAmount = Float(try sliders.number("noiseReduction",nil,0...1))
            }
            if filter.isColorNoiseReductionSupported, sliders.has("colorNoiseReduction") {
                filter.colorNoiseReductionAmount = Float(try sliders.number("colorNoiseReduction",nil,0...1))
            }
            if filter.isMoireReductionSupported, sliders.has("moireReduction") {
                filter.moireReductionAmount = Float(try sliders.number("moireReduction",nil,0...1))
            }
            try sliders.finish()
            if let limit, max(w,h)>limit {
                filter.scaleFactor = Float(limit)/Float(max(w,h))
                filter.isDraftModeEnabled = true
            }
            guard let ci = filter.outputImage else { throw Problem("Apple RAW development failed") }
            var frame = try decode(ci)
            if let limit {
                let tall = frame.h > frame.w
                job?.originalSize = CGSize(width:tall ? min(w,h) : max(w,h),height:tall ? max(w,h) : min(w,h))
                if max(frame.w,frame.h)>limit {
                    let k = Double(limit)/Double(max(frame.w,frame.h))
                    frame = try frame.resized(max(1,Int((Double(frame.w)*k).rounded())),max(1,Int((Double(frame.h)*k).rounded())))
                }
            }
            job?.rawInfo = ["temperature":temp,"tint":tint,"developedTemperature":filter.neutralTemperature,
                "supportsNoiseReduction":filter.isLuminanceNoiseReductionSupported,
                "supportsLensCorrection":filter.isLensCorrectionSupported,"lensCorrection":filter.isLensCorrectionEnabled,"supportsHighlightRecovery":filter.isHighlightRecoverySupported,
                "supportsColorNoiseReduction":filter.isColorNoiseReductionSupported,
                "supportsMoireReduction":filter.isMoireReductionSupported,"boost":filter.boostAmount]
            if let noise {
                let report = try noise.run(frame)
                job?.rawInfo["aiDenoise"] = report
                if noise.mosaic == nil {
                    job?.warnings.append("AI denoising processed linear RGB after Apple RAW demosaicing.")
                }
            }
            return frame
        }
        guard raw == nil else { throw Problem("RAW controls need a RAW file") }
        guard let source = CGImageSourceCreateWithURL(url as CFURL,nil),
              let props = CGImageSourceCopyPropertiesAtIndex(source,0,nil) as? [CFString:Any],
              let w = props[kCGImagePropertyPixelWidth] as? Int, let h = props[kCGImagePropertyPixelHeight] as? Int else {
            throw Problem("Photo mode accepts RAW or a raster file")
        }
        try surface(w,h)
        if url.pathExtension.lowercased()=="exr" {
            let frame = try PhotoBuffer(w,h)
            let state = frame.withFrame { cp_open_exr($0,url.path) }
            guard state>=0 else { throw Problem("Truncated or invalid photo EXR") }
            if state==1 {
                if let limit, max(w,h)>limit {
                    let k = Double(limit)/Double(max(w,h))
                    return try frame.checked().resized(max(1,Int(Double(w)*k)),max(1,Int(Double(h)*k)))
                }
                return frame
            }
        }
        guard let image = CGImageSourceCreateImageAtIndex(source,0,[kCGImageSourceShouldAllowFloat:true] as CFDictionary) else {
            throw ExportError.render
        }
        let orientation = props[kCGImagePropertyOrientation] as? Int32 ?? 1
        if orientation != 1 { return try decode(CIImage(cgImage:image).oriented(forExifOrientation:orientation)) }
        if let limit, max(w,h)>limit {
            let k = Double(limit)/Double(max(w,h))
            let small = try PhotoBuffer(max(1,Int(Double(w)*k)),max(1,Int(Double(h)*k)))
            small.bitmap.interpolationQuality = .high
            small.bitmap.draw(image,in:small.rect)
            return small
        }
        return try PhotoBuffer(image)
    }

    func resized(_ width:Int,_ height:Int) throws -> PhotoBuffer {
        let out = try PhotoBuffer(width,height)
        out.bitmap.interpolationQuality = .high
        out.bitmap.draw(try image(),in:out.rect)
        return out
    }

    func region(_ r:[Int]) throws -> CGImage {
        guard r.count == 4, r.allSatisfy({ (0...30000).contains($0) }), r[2]>0, r[3]>0,
              r[0]+r[2]<=w, r[1]+r[3]<=h,
              let crop = try image().cropping(to:CGRect(x:r[0],y:r[1],width:r[2],height:r[3])) else {
            throw Problem("Region outside final photo")
        }
        return crop
    }

    func checked() throws -> PhotoBuffer {
        guard withFrame({ cp_finite($0) != 0 }) else { throw Problem("Non-finite or excessive RGB or invalid alpha") }
        return self
    }
}
