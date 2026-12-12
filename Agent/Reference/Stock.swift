import Foundation
import AppKit
import ImageIO

// Built only with the upstream checkout. Decode both exports before comparing RGBA samples.
@main struct Stock {
    static func main() async throws {
        let args = CommandLine.arguments
        let path = URL(fileURLWithPath:args[1])
        let exporter = ImageExporter.shared
        let a: CGImage
        if args.count == 3 {
            let doc = try await ProjectStore.shared.load(from:path)
            a = try await exporter.render(doc).image
        } else {
            let image = try await ImageImporter.shared.decode(path).image
            let layer = ImageLayer(asset:ImportedImage(image:image,thumbnail:image,name:"test"),origin:.zero)
            let size = CGSize(width:image.width,height:image.height)
            var settings = BrushSettings(diameter:26,hardness:0.55,opacity:0.85)
            let points = [CGPoint(x:45,y:38), CGPoint(x:72,y:57)]
            switch args[3] {
            case "camera":
                var c = CameraRawSettings()
                c.highlights = -22; c.shadows = 10; c.clarity = 7
                a = try c.apply(image)
            case "liquify","smudge":
                let stroke = try WarpStroke(layer:layer,image:image,transform:layer.transform,canvas:size,
                    mode:args[3]=="smudge" ? .smudge : .liquify, settings:settings,useGPU:false)
                points.forEach { stroke.append($0) }
                a = stroke.image!
            case "clone","brush":
                settings.red = 1
                let stroke = try BrushStroke(layer:layer,mask:false,settings:settings,canvas:size,useGPU:false)
                if args[3]=="clone" { stroke.clone = (image,CGRect(origin:CGPoint(x:25,y:18),size:size),false) }
                for point in points { try stroke.append(point) }
                try stroke.flush()
                a = try stroke.paintSnapshot().asset.image
            case "distort":
                a = try DistortWarp.warp(image,transform:layer.transform,
                    corners:[CGPoint(x:0,y:0),CGPoint(x:210,y:10),CGPoint(x:240,y:160),CGPoint(x:5,y:150)],isMask:false).image
            default:
                let kind = FilterKind(rawValue:args[3])!
                var s = FilterSettings()
                if kind == .lensCorrection { s.distortion = 14 }
                if kind == .progressiveBlur {
                    s.progressiveStart = .zero
                    s.progressiveEnd = CGPoint(x:240,y:160)
                }
                a = try PixelFilter.run(FilterJob(kind:kind,image:image,settings:s,scale:1,selection:nil,mapping:.identity))
            }
        }
        let data = try await exporter.pngData(ExportRaster(image:a))
        func decode(_ data:Data) throws -> CGImage {
            guard let src = CGImageSourceCreateWithData(data as CFData,nil),
                  let image = CGImageSourceCreateImageAtIndex(src,0,nil) else { throw ExportError.encode }
            return image
        }
        let ref = try decode(data)
        let other = try decode(Data(contentsOf:URL(fileURLWithPath:args[2])))
        guard ref.width == other.width, ref.height == other.height else { throw ExportError.render }
        let lhs = try BrushRaster.copy(ref), rhs = try BrushRaster.copy(other)
        let p = lhs.data!.assumingMemoryBound(to:UInt8.self), q = rhs.data!.assumingMemoryBound(to:UInt8.self)
        var maxDiff = 0, different = 0
        for i in 0..<(ref.width*ref.height) {
            var d = 0
            for c in 0..<4 { d = max(d,abs(Int(p[4*i+c])-Int(q[4*i+c]))) }
            if d > 0 { different += 1; maxDiff = max(maxDiff,d) }
        }
        print("{\"pixels\":\(ref.width*ref.height),\"different\":\(different),\"maxChannelDelta\":\(maxDiff)}")
    }
}
