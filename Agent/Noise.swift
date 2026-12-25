import Foundation
import CoreImage

struct NoisePass {
    var settings = CPNoise()
    var domain:String
    var mosaic:CPNoiseStats?

    init(_ f:Fields,raw:Bool) throws {
        domain = raw ? try f.take("domain","auto") : "linear"
        guard ["linear","bayer","auto"].contains(domain) else { throw Problem("Unknown denoise domain") }
        settings.amount = Float(try f.number("amount",0.75,0...1))
        settings.color = Float(try f.number("color",0.6,0...1))
        settings.moire = Float(try f.number("moire",0,0...1))
        settings.texture = Float(try f.number("texture",0.8,0...1))
        settings.banding = Float(try f.number("banding",0,0...1))
        settings.sigma = Float(try f.number("sigma",0,0...0.25))
        settings.sharpen = Float(try f.number("sharpen",0,0...1))
        settings.iterations = try f.take("iterations",Int32(2))
        guard (1...6).contains(settings.iterations) else { throw Problem("Use 1...6 sharpening iterations") }
        if raw { try f.finish() }
    }

    mutating func decoder(_ url:URL) throws -> CIRAWFilter? {
        if domain != "linear", url.pathExtension.lowercased() == "dng",
           let bytes = try url.resourceValues(forKeys:[.fileSizeKey]).fileSize, bytes <= 512*1024*1024 {
            var copy = try Data(contentsOf:url)
            var stats = CPNoiseStats()
            let ok = copy.withUnsafeMutableBytes { data in
                cp_bayer(data.bindMemory(to:UInt8.self).baseAddress,data.count,settings,&stats)
            }
            if ok==1 {
                mosaic = stats
                guard let decoder = CIRAWFilter(imageData:copy,identifierHint:nil) else {
                    throw Problem("Apple RAW could not develop the filtered Bayer DNG")
                }
                return decoder
            }
        }
        guard domain != "bayer" else { throw Problem("Bayer denoising needs a supported uncompressed 16-bit strip DNG") }
        return CIRAWFilter(imageURL:url)
    }

    func run(_ photo:PhotoBuffer) throws -> Object {
        guard photo.w>=12, photo.h>=12 else { throw Problem("Denoising needs at least 12x12 pixels") }
        var q = settings
        if mosaic != nil { q.amount=0; q.banding=0; q.sigma=0 }
        let color = photo.withFrame { cp_denoise($0,q) }
        let stats = mosaic ?? color
        return ["domain":mosaic == nil ? "linearRGB" : "bayer", "sigma":stats.sigma,
                "trainingGrid":stats.samples,"validationMSE":stats.loss,"meanPredictorMSE":stats.baseline,
                "neuralCheckpoint":stats.samples>=128 && stats.loss<stats.baseline]
    }
}
