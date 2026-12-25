import CoreGraphics
import CoreImage
import Foundation

extension PhotoBuffer {
    func frequency(_ f:Fields) throws {
        let radius = try f.number("radius",6,0.1...250)
        let mode = try f.option("mode","retouch",["low","high","retouch"])
        let detail = mode==2 ? Float(try f.number("detail",1,0...3)) : 1
        let soften = mode==2 ? Float(try f.number("soften",0.4,0...1)) : 0
        let ci = CIImage(cgImage:try image())
        func blur(_ r:Double) throws -> PhotoBuffer {
            try Self.decode(ci.clampedToExtent().applyingGaussianBlur(sigma:r).cropped(to:ci.extent))
        }
        let low = try blur(radius)
        let broad = soften>0 ? try blur(radius*3) : low
        withFrame { dst in low.withFrame { l in broad.withFrame { cp_frequency(dst,l,$0,mode,detail,soften) } } }
    }

    func dodge(_ f:Fields) throws {
        let exposure = Float(try f.number("exposure",0,-5...5))
        let map = try f.take("mapOnly",false)
        if f.has("strokes") {
            var paint = [Float](repeating:0,count:count)
            var total = 0
            for stroke in try f.objects("strokes",1...256) {
                let s = Fields(stroke)
                let ev = Float(try s.number("exposure",nil,-5...5))
                let radius = Float(try s.number("diameter",40,2...2000)/2)
                let hard = Float(try s.number("hardness",0,0...1))
                let points = try s.points("points")
                total += points.count
                guard total<=16384 else { throw Problem("Too many dodge and burn points") }
                let data = points.flatMap { [Float($0.x),Float($0.y)] }
                try s.finish()
                cp_stroke(&paint,Int32(w),Int32(h),data,Int32(points.count),radius,hard,ev)
            }
            withFrame { cp_dodge($0,paint,exposure,map ? 1 : 0) }
        } else {
            withFrame { cp_dodge($0,nil,exposure,map ? 1 : 0) }
        }
    }
}

extension PhotoJob {
    func repair(_ input:PhotoBuffer, from other:PhotoBuffer?, _ f:Fields, _ name:String, check:Fields?) async throws -> PhotoBuffer {
        let source = other ?? input
        guard source.w==input.w, source.h==input.h else { throw Problem("Repair requires matching sampling grids") }
        let mask = try await self.mask(f.child("region"),input)
        try await saveMask(mask,name,input,check:check)
        var q = CPRepair()
        q.sampled = other == nil ? 0 : 1
        let mode = try f.option("method","heal",["heal","patch","clone"])
        q.heal = mode == 0 ? 1 : 0
        if mode==2 {
            let offset = try f.point("offset")
            q.clone=1; q.dx=Int32(offset.x.rounded()); q.dy=Int32(offset.y.rounded())
        } else {
            q.seed = try f.take("seed",UInt32(191))
            q.radius = Int32(try f.number("radius",3,1...16))
            q.search = Int32(try f.number("search",192,2...30000))
            q.passes = try f.take("passes",Int32(3))
            guard (1...6).contains(q.passes) else { throw Problem("Use 1...6 repair passes") }
        }
        q.layer = try f.take("layerOnly",false) ? 1 : 0
        let out = try input.copy()
        let result = input.withFrame { target in source.withFrame { src in
            out.withFrame { cp_repair(target,src,$0,mask,q) }
        } }
        guard result==1 else { throw Problem("Use a nonempty repair up to 4 MP with valid nearby source pixels") }
        return out
    }
}
