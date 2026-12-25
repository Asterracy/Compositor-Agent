import CoreGraphics
import Foundation

enum PhotoRange {
    static let kinds = ["luminanceRange","saturationRange","lights","darks","midtones","linearGradient","radialGradient","combine","matte","blemishes"]
    static let channels = ["luma","red","green","blue","saturation"]

    static func select(_ q:CPRange, _ image:PhotoBuffer) -> [Float] {
        var mask = [Float](repeating:0,count:image.count)
        image.withFrame { cp_select($0,q,&mask) }
        return mask
    }

    static func blend(_ f:Fields, base:PhotoBuffer?, source:PhotoBuffer?) throws -> [Float] {
        var q = CPRange()
        q.channel = try f.option("channel","luma",channels)
        var mask:[Float]?
        for (name,image) in [("underlying",base),("source",source)] where f.has(name) {
            guard let image else { throw Problem("Blend If requires a matching, untransformed full canvas for \(name)") }
            let v = try f.vector(name,4,0...1)
            guard v == v.sorted() else { throw Problem("Blend If expects four ordered endpoints") }
            q.a=v[0]; q.b=v[1]; q.c=v[2]; q.d=v[3]
            var next = select(q,image)
            if let prior = mask {
                guard prior.count == next.count else { throw Problem("Blend If grid mismatch") }
                cp_combine(&next,prior,image.count,1)
            }
            mask = next
        }
        try f.finish()
        guard let mask else { throw Problem("Specify source or underlying in blendIf") }
        return mask
    }

    // Existing geometry and Vision masks are leaves in the same expression tree.
    static func make(_ f:Fields, on image:PhotoBuffer, depth:Int = 0,
                     leaf:(Fields) async throws -> CGImage) async throws -> [Float] {
        guard depth < 8 else { throw Problem("At most eight nested mask levels") }
        let w=image.w, h=image.h
        guard let kind = f.rest["kind"] as? String, kinds.contains(kind) else {
            return try GuidedMatte.levels(of:await leaf(f),width:w,height:h)
        }
        _ = f.rest.removeValue(forKey:"kind")
        var q = CPRange()
        var result:[Float]
        switch kind {
        case "blemishes":
            let radius = Int32(try f.number("radius",5,1...100))
            let type = try f.option("type","both",["both","dark","light"])
            let threshold = Float(try f.number("threshold",0.06,0.001...1))
            result = [Float](repeating:0,count:image.count)
            image.withFrame { cp_spots($0,&result,radius,threshold,type) }
        case "matte":
            let radius = Int(try f.number("refine",16,1...128))
            guard radius<=128 else { throw Problem("Matting radius exceeds 128") }
            let amount = Float(try f.number("strength",1,0...1))
            result = try await make(f.child("mask"),on:image,depth:depth+1,leaf:leaf)
            image.withFrame { cp_matte($0,&result,Int32(radius),amount) }
        case "combine":
            let mode = try f.option("mode","intersect",["union","intersect","subtract"])
            let masks = try f.objects("masks",2...32)
            result = try await make(Fields(masks[0]),on:image,depth:depth+1,leaf:leaf)
            for item in masks.dropFirst() {
                let other = try await make(Fields(item),on:image,depth:depth+1,leaf:leaf)
                cp_combine(&result,other,image.count,mode)
            }
        case "linearGradient":
            let a = try f.point("start"), b = try f.point("end")
            guard hypot(b.x-a.x,b.y-a.y) > 0.001 else { throw Problem("Gradient endpoints coincide") }
            q.kind=4; q.a=Float(a.x); q.b=Float(a.y); q.c=Float(b.x); q.d=Float(b.y)
            result = select(q,image)
        case "radialGradient":
            let center = try f.point("center"), radii = try f.vector("radii",2,0.001...60000)
            q.kind=5; q.a=Float(center.x); q.b=Float(center.y); q.c=radii[0]; q.d=radii[1]
            q.angle = Float(try f.number("rotation",0,-360...360) * .pi/180)
            q.inner = Float(try f.number("inner",0,0...1))
            result = select(q,image)
        case "lights","darks","midtones":
            q.kind = kind == "lights" ? 1 : kind == "darks" ? 2 : 3
            q.level = try f.take("level",Int32(1))
            guard (1...5).contains(q.level) else { throw Problem("Use a level from 1 to 5") }
            result = select(q,image)
        default:
            let v = try f.vector("range",2,0...1)
            guard v[0] <= v[1] else { throw Problem("Reversed range") }
            let soft = Float(try f.number("smoothness",0.1,0...1))
            q.channel = kind == "saturationRange" ? 4 : 0
            q.a=max(0,v[0]-soft); q.b=v[0]; q.c=v[1]; q.d=min(1,v[1]+soft)
            result = select(q,image)
        }
        if try f.take("invert",false) { cp_combine(&result,nil,image.count,3) }
        try f.finish()
        return result
    }
}

extension DocumentJob {
    // Format 14 stores a grayscale snapshot. Replay re-evaluates the gates against the edited input.
    func blendMask(_ f:Fields, _ layer:ProjectLayerRecord, at index:Int) async throws -> CGImage {
        guard layer.isGroup != true else { throw Problem("Blend If needs pixels or an adjustment") }
        var under = snapshot
        for i in index..<under.manifest.layers.count { under.manifest.layers[i].isVisible = false }
        let pixels = snapshot.images[layer.id]
        var base:PhotoBuffer?, source:PhotoBuffer?
        if f.has("underlying") {
            if let pixels {
                guard pixels.image.width == width, pixels.image.height == height,
                      layer.transform == LayerTransform(origin:.zero,size:canvas) else {
                    throw Problem("Underlying Blend If needs an untransformed full canvas")
                }
            }
            base = try await PhotoBuffer(ImageExporter.shared.render(under,sixteenBit:true).image)
        }
        if f.has("source") {
            if let pixels { source = try PhotoBuffer(DeepLayer.flattened(pixels) ?? pixels.image) }
            else {
                under.manifest.layers[index] = layer
                under.manifest.layers[index].isVisible = true
                under.manifest.layers[index].opacity = 1
                under.manifest.layers[index].maskEnabled = false
                source = try await PhotoBuffer(ImageExporter.shared.render(under,sixteenBit:true).image)
            }
        }
        let mask = try PhotoRange.blend(f,base:base,source:source)
        return try GuidedMatte.image(mask,width:pixels?.image.width ?? width,height:pixels?.image.height ?? height)
    }
}
