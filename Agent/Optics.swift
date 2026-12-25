import Foundation
import CoreGraphics
import ImageIO

struct LensDB:Decodable {
    struct Lens:Decodable {
        let crop:Double
        let distortion,tca,vignetting:[[Double]]
    }
    let lenses:[String:Lens]

    static func key(_ name:String) -> String {
        name.lowercased().filter { $0.isLetter || $0.isNumber || $0=="." }
    }
    static func load(_ path:URL?) throws -> LensDB {
        guard let url = path ?? Bundle.main.url(forResource:"NikonZ",withExtension:"json"),
              let bytes = try url.resourceValues(forKeys:[.fileSizeKey]).fileSize, bytes<8_000_000 else {
            throw Problem("Lens profile database unavailable")
        }
        return try JSONDecoder().decode(Self.self,from:Data(contentsOf:url))
    }

    // Nested interpolation: interpolate aperture/distance at each focal length
    // before interpolating focal length, so irregular calibration grids work.
    static func coefficients(_ rows:[[Double]], _ coordinates:[Double], _ count:Int) throws -> [Float] {
        guard !rows.isEmpty, rows.allSatisfy({ row in
            row.count == coordinates.count+count && row.prefix(coordinates.count).allSatisfy { $0>0 } &&
            row.suffix(count).allSatisfy { abs($0)<=50 }
        }) else { throw Problem("Missing or malformed lens calibration rows") }
        func sample(_ rows:[[Double]],_ axis:Int) -> [Double] {
            if axis==coordinates.count { return Array(rows[0].suffix(count)) }
            let target = coordinates[axis]
            let x = Set(rows.map { $0[axis] }).sorted()
            let low = x.last(where:{ $0<=target }) ?? x[0]
            let high = x.first(where:{ $0>=target }) ?? x[x.count-1]
            let a = sample(rows.filter { $0[axis]==low },axis+1)
            if low==high { return a }
            let b = sample(rows.filter { $0[axis]==high },axis+1)
            let t = axis==2 ? (1/target-1/low)/(1/high-1/low) : (target-low)/(high-low)
            return zip(a,b).map { $0+($1-$0)*t }
        }
        return sample(rows,0).map { Float($0) }
    }
}

extension PhotoJob {
    func lens(_ f:Fields, _ image:PhotoBuffer) throws -> (PhotoBuffer,Object) {
        var exif = [CFString:Any]()
        if let url=sourceURL, let src=CGImageSourceCreateWithURL(url as CFURL,nil),
           let props=CGImageSourceCopyPropertiesAtIndex(src,0,nil) as? [CFString:Any] {
            exif = props[kCGImagePropertyExifDictionary] as? [CFString:Any] ?? [:]
        }
        let database = f.has("database") ? try f.child("database") : nil
        let path = try database.map { URL(fileURLWithPath:try $0.take("path")) }
        try database?.finish()
        let db = try LensDB.load(path)
        let name = try f.take("lens",exif[kCGImagePropertyExifLensModel] as? String ?? "")
        let matches = db.lenses.filter { LensDB.key($0.key)==LensDB.key(name) }
        guard matches.count==1,let (id,lens) = matches.first, (0.2...10).contains(lens.crop) else {
            throw Problem("Missing or ambiguous lens. Specify its exact name from NikonZ.json or database.")
        }
        let focal = try f.number("focal",exif[kCGImagePropertyExifFocalLength] as? Double,1...4000)
        let tca = try f.take("tca",!lens.tca.isEmpty)
        let vignette = try f.take("vignetting",!lens.vignetting.isEmpty)
        let distortion = try f.take("distortion",true)
        let crop = try f.number("cropFactor",lens.crop,0.2...10)
        let zoom = try f.number("zoom",1,0.5...2)
        var report:Object = ["lens":id,"focal":focal,"distortion":distortion,"tca":tca,"vignetting":vignette,
                             "cropFactor":crop,"calibratedCrop":lens.crop]
        var v:[Float] = [0,0,0]
        if vignette {
            let aperture = try f.number("aperture",exif[kCGImagePropertyExifFNumber] as? Double,0.5...128)
            let distance = try f.number("distance",1000,0.05...1e6)
            v = try LensDB.coefficients(lens.vignetting,[focal,aperture,distance],3)
            report["aperture"] = aperture
            report["distance"] = distance
        }
        let d:[Float] = distortion ? try LensDB.coefficients(lens.distortion,[focal],3) : [0,0,0]
        let c:[Float] = tca ? try LensDB.coefficients(lens.tca,[focal],6) : [0,0,1,0,0,1]
        let q = d+c+v
        report["coefficients"] = q
        if !job.rawInfo.isEmpty && job.rawInfo["lensCorrection"] as? Bool == true {
            job.warnings.append("Apple lens correction is also active. Set raw.lensCorrection=false to avoid double correction.")
        }
        let out = try PhotoBuffer(image.w,image.h)
        image.withFrame { src in out.withFrame { cp_lens(src,$0,q,Float(lens.crop/crop),Float(zoom)) } }
        return (out,report)
    }

    func profile(_ f:Fields,_ image:PhotoBuffer) throws -> Object {
        var coefficients = [Float](repeating:0,count:12)
        var report:Object = [:]
        if f.has("matrix") {
            let first = try f.matrix("matrix")
            if f.has("matrix2") {
                let second = try f.matrix("matrix2")
                let temperatures = try f.vector("illuminants",2,1000...50000,[2856,6504])
                let t = try temperature(f)
                let a = 1/temperatures[0],b = 1/temperatures[1]
                guard a != b else { throw Problem("Two distinct illuminants required") }
                let k = min(1,max(0,(1/t-a)/(b-a)))
                for i in 0..<9 { coefficients[i] = first[i]+(second[i]-first[i])*k }
                report["kelvin"] = t
            } else { coefficients.replaceSubrange(0..<9,with:first) }
        } else {
            let t = try temperature(f)
            let only = try f.take("matrixOnly",false)
            let url = URL(fileURLWithPath:try f.take("path"))
            let base:[Float]
            if f.has("baseMatrix") { base = try f.matrix("baseMatrix") }
            else if f.has("baseProfile") {
                let reference = try f.child("baseProfile")
                base = try Self.dcp(URL(fileURLWithPath:reference.take("path")),t,true)
                try reference.finish()
            } else if let source = sourceURL, source.pathExtension.lowercased()=="dng" {
                base = try Self.dcp(source,t,true)
            } else { throw Problem("Supply a baseMatrix or baseProfile for a non-DNG source") }
            guard let n=try url.resourceValues(forKeys:[.fileSizeKey]).fileSize, n<=64*1024*1024 else {
                throw Problem("Expected a DCP up to 64 MiB")
            }
            let data = try Data(contentsOf:url)
            var details = CPProfile()
            let ok = data.withUnsafeBytes { bytes in image.withFrame { frame in
                cp_dcp(bytes.bindMemory(to:UInt8.self).baseAddress,bytes.count,t,only ? 1 : 0,
                       base,frame,&coefficients,&details)
            } }
            if ok<0 { throw Problem("Unsupported DCP gain map or RGB table. Use matrixOnly:true for ColorMatrix alone.") }
            guard ok==1 else { throw Problem("Invalid or unsupported DCP. Use a single or dual illuminant and nonsingular RGB matrices.") }
            report["kelvin"] = t
            report["mode"] = details.forward==1 ? "relative ForwardMatrix" : "relative ColorMatrix"
            report["matrixOnly"] = only
            report["illuminants"] = details.lights
            report["hueSatMap"] = details.hueMap==1
            report["lookTable"] = details.lookTable==1
            report["tonePoints"] = details.points
            report["exposureOffset"] = details.offset
            report["hdr"] = details.hdr==1
            report["matrix"] = Self.rows(coefficients)
            return report
        }
        image.withFrame { cp_matrix($0,coefficients,0) }
        report["matrix"] = Self.rows(coefficients)
        return report
    }

    func temperature(_ f:Fields) throws -> Float {
        let t = job.rawInfo["developedTemperature"] as? Float
        return Float(try f.number("kelvin",Double(t ?? 6504),1000...50000))
    }

    static func dcp(_ url:URL,_ kelvin:Float,_ matrixOnly:Bool) throws -> [Float] {
        guard let n=try url.resourceValues(forKeys:[.fileSizeKey]).fileSize, n<=512*1024*1024 else {
            throw Problem("Camera profile exceeds 512 MiB")
        }
        let data = try Data(contentsOf:url,options:.mappedIfSafe)
        var matrix = [Float](repeating:0,count:9)
        let result = data.withUnsafeBytes { bytes in
            cp_profile(bytes.bindMemory(to:UInt8.self).baseAddress,bytes.count,kelvin,matrixOnly ? 1 : 0,&matrix)
        }
        if result<0 { throw Problem("DCP includes extra transforms. Use matrixOnly:true to request ColorMatrix tags alone.") }
        guard result>0 else { throw Problem("Expected valid DNG/DCP ColorMatrix tags and supported illuminants") }
        return matrix
    }

    static func rows(_ v:[Float]) -> [[Float]] {
        [Array(v[0..<3]),Array(v[3..<6]),Array(v[6..<9])]
    }

    static func calibrate(_ f:Fields,_ image:PhotoBuffer) throws -> Object {
        var p = [Float]()
        if f.has("samples") {
            for sample in try f.objects("samples",3...96) {
                let s = Fields(sample)
                p += try s.vector("at",2,0...30000)
                p += try s.vector("sRGB",3,0...1)
                try s.finish()
            }
        } else {
            let corners = try f.points("corners",min:4)
            guard corners.count==4 else { throw Problem("Provide four outer chart corners") }
            // Map the square grid by a homography. Bilinear locations drift
            // off the patch centers on a uniformly tilted chart.
            for i in 0...3 {
                let a=corners[i], b=corners[(i+1)%4], c=corners[(i+2)%4]
                guard (b.x-a.x)*(c.y-b.y)-(b.y-a.y)*(c.x-b.x)>0.001 else {
                    throw Problem("Use a convex target with corners in TL, TR, BR, BL order")
                }
            }
            let a=corners[0], b=corners[1], c=corners[2], d=corners[3]
            let dx=b.x-c.x, dy=b.y-c.y, ex=d.x-c.x, ey=d.y-c.y
            let px=a.x-b.x+c.x-d.x, py=a.y-b.y+c.y-d.y
            let det=dx*ey-dy*ex
            let g=(px*ey-py*ex)/det, h=(py*dx-px*dy)/det
            // Approximate sRGB values for a Classic 24-patch target, dark skin first.
            let colors = [0x735244,0xc29682,0x627a9d,0x576c43,0x8580b1,0x67bdaa,
                          0xd67e2c,0x505ba6,0xc15a63,0x5e3c6c,0x9dbc40,0xe0a32e,
                          0x383d96,0x469449,0xaf363c,0xe7c71f,0xbb5695,0x0885a1,
                          0xf3f3f2,0xc8c8c8,0xa0a0a0,0x7a7a79,0x555555,0x343434]
            for (i,c) in colors.enumerated() {
                let u = (CGFloat(i%6)+0.5)/6, v = (CGFloat(i/6)+0.5)/4
                let w0=1-u-v, w1=(1+g)*u, w3=(1+h)*v, scale=1+g*u+h*v
                guard scale>1e-6 else { throw Problem("Unstable chart perspective") }
                let x = (a.x*w0+b.x*w1+d.x*w3)/scale
                let y = (a.y*w0+b.y*w1+d.y*w3)/scale
                p += [Float(x),Float(y),Float(c>>16)/255,Float((c>>8)&255)/255,Float(c&255)/255]
            }
        }
        let radius = Float(try f.number("radius",2,0...256))
        let ridge = Float(try f.number("regularization",0.0001,0...1))
        var coeff = [Float](repeating:0,count:12)
        for i in stride(from:0,to:p.count,by:5) {
            guard p[i]>=0,p[i+1]>=0,p[i]<Float(image.w),p[i+1]<Float(image.h) else { throw Problem("Patch outside canvas") }
        }
        let n = Int32(p.count/5)
        var errors = [Float](repeating:0,count:2*Int(n))
        guard image.withFrame({ cp_calibrate($0,p,n,radius,ridge,&coeff,&errors) })==1 else {
            throw Problem("Need visible, non-degenerate color samples")
        }
        image.withFrame { cp_matrix($0,coeff,0) }
        let before = (0..<Int(n)).map { errors[2*$0] }
        let after = (0..<Int(n)).map { errors[2*$0+1] }
        let fit:Object = ["meanBefore":before.reduce(0,+)/Float(n),"meanAfter":after.reduce(0,+)/Float(n),
                          "before":before,"after":after,"whitePoint":"D50"]
        return ["matrix":rows(coeff),"samples":n,"space":"linear Display P3","fitDeltaE00":fit]
    }
}
