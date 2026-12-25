import Foundation
import CoreImage
import CoreGraphics

struct NoisePass {
    var settings = CPNoise()
    var domain:String
    var mosaic:CPNoiseStats?

    init(_ f:Fields,raw:Bool) throws {
        domain = raw ? try f.take("domain","auto") : "linear"
        guard ["linear","bayer","auto","joint"].contains(domain) else { throw Problem("Unknown denoise domain") }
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

    mutating func joint(_ url:URL,_ raw:Fields,limit:Int?,job:DocumentJob?) throws -> PhotoBuffer {
        let problem = Problem("Joint reconstruction requires a matrix-based, uncompressed strip Bayer DNG with as-shot neutral and no sensor crop")
        guard url.pathExtension.lowercased()=="dng",
              let bytes = try url.resourceValues(forKeys:[.fileSizeKey]).fileSize, bytes<=512*1024*1024 else { throw problem }
        let data = try Data(contentsOf:url,options:.mappedIfSafe)
        var info = CPSensor()
        let valid = data.withUnsafeBytes { b in
            cp_sensor(b.bindMemory(to:UInt8.self).baseAddress,b.count,&info)
        }
        guard valid==1 else { throw problem }
        let gains = try raw.vector("wbGains",3,0.01...16,[Double(info.red),Double(info.green),Double(info.blue)])
        let temperature = Float(try raw.number("profileKelvin",6504,1000...50000))
        let ev = try raw.number("exposure",0,-5...5)
        try raw.finish()
        var frame = try PhotoBuffer(Int(info.width),Int(info.height))
        var stats = CPNoiseStats()
        let ok = data.withUnsafeBytes { b in frame.withFrame {
            cp_joint(b.bindMemory(to:UInt8.self).baseAddress,b.count,$0,settings,temperature,gains,&stats)
        } }
        guard ok==1 else { throw problem }
        mosaic = stats
        let report = try run(frame)
        if ev != 0 { try frame.develop("exposure",Fields(["exposure":ev])) }
        job?.rawInfo = ["decoder":"jointBayer","aiDenoise":report,"whiteLevel":info.white,
                        "orientation":info.orientation,"developedTemperature":temperature,"wbGains":gains]
        if let limit {
            job?.originalSize = frame.rect.size
            let scale = min(1,Double(limit)/Double(max(frame.w,frame.h)))
            if scale<1 {
                frame = try frame.resized(max(1,Int((Double(frame.w)*scale).rounded())),
                                          max(1,Int((Double(frame.h)*scale).rounded())))
                job?.warnings.append("Joint reconstruction uses the full sensor grid before resizing.")
            }
        }
        return frame
    }

    func run(_ photo:PhotoBuffer) throws -> Object {
        guard photo.w>=12, photo.h>=12 else { throw Problem("Denoising needs at least 12x12 pixels") }
        var q = settings
        if mosaic != nil { q.amount=0; q.banding=0; q.sigma=0 }
        let process = mosaic == nil || q.color>0 || q.moire>0 || q.sharpen>0
        let color = process ? photo.withFrame { cp_denoise($0,q) } : CPNoiseStats()
        let stats = mosaic ?? color
        let actual = domain=="joint" ? "jointBayer" : mosaic == nil ? "linearRGB" : "bayer"
        return ["domain":actual, "sigma":stats.sigma,
                "trainingGrid":stats.samples,"validationMSE":stats.loss,"meanPredictorMSE":stats.baseline,
                "neuralCheckpoint":stats.samples>=128 && stats.loss<stats.baseline]
    }
}
