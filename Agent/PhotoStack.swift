import Foundation
import CoreGraphics

/// A bracket or stack is consumed once. A panorama first registers neighboring
/// shots to learn the final bounds, then streams the originals onto that grid.
struct PhotoStack {
    struct Shot {
        let path:URL
        let raw:Object?
        let manual:CPHomography?
        let ev:Double?
        init(_ item:Object,hdr:Bool) throws {
            let f = Fields(item)
            path = URL(fileURLWithPath:try f.take("path"))
            raw = f.has("raw") ? try f.child("raw").rest : nil
            if f.has("offset") {
                let offset = try f.point("offset")
                manual = PhotoStack.translation(offset.x,offset.y)
            } else if f.has("transform") {
                let a:[Double] = try f.take("transform")
                guard a.count==8, a.allSatisfy({ abs($0)<=100000 }) else { throw Problem("Expected an eight-value transform") }
                manual = CPHomography(a:a[0],b:a[1],c:a[2],d:a[3],e:a[4],f:a[5],g:a[6],h:a[7])
            } else { manual = nil }
            ev = hdr && f.has("ev") ? try f.number("ev",nil,-12...12) : nil
            try f.finish()
        }
    }
    struct Pose {
        let map:CPHomography
        let gain:Float
        let w:Int, h:Int
        let bounds:[Double]
        let report:Object
        init(_ frame:PhotoBuffer,_ map:CPHomography,_ gain:Float,_ how:String,_ metrics:CPAlignment) throws {
            var box = [Double](repeating:0,count:4)
            guard frame.withFrame({ cp_bounds($0,map,&box) }) == 1 else { throw Problem("Unstable or singular registration") }
            self.map = map; self.gain = gain; self.w = frame.w; self.h = frame.h
            bounds = box
            var info:Object = ["method":how,"gain":gain,"size":[frame.w,frame.h],
                               "transform":[map.a,map.b,map.c,map.d,map.e,map.f,map.g,map.h]]
            if metrics.confidence>0 {
                info["confidence"] = metrics.confidence
                if metrics.inliers>0 {
                    info["matches"] = metrics.matches
                    info["inliers"] = metrics.inliers
                    info["fitErrorPx"] = metrics.error
                }
            }
            report = info
        }
    }
    struct Accumulator {
        let output:PhotoBuffer
        var weights:[Float]
        init(_ w:Int,_ h:Int) throws {
            output = try PhotoBuffer(w,h)
            memset(output.bitmap.data!,0,w*h*16)
            weights = [Float](repeating:0,count:w*h)
        }
        mutating func add(_ frame:PhotoBuffer,_ base:PhotoBuffer,_ pose:Pose,_ config:CPStack,
                          first:Bool,origin:CPHomography) throws {
            var settings = config
            settings.first = first ? 1 : 0
            settings.gain = pose.gain
            let transform = try PhotoStack.compose(origin,pose.map)
            let ok = base.withFrame { a in frame.withFrame { b in output.withFrame {
                cp_stack(a,b,$0,&weights,transform,settings)
            } } }
            guard ok==1 else { throw Problem("Frame does not intersect output or has invalid geometry") }
        }
        func normalized() throws -> PhotoBuffer {
            guard output.withFrame({ cp_normalize($0,weights) })==1 else { throw Problem("Nothing visible in stack") }
            return output
        }
    }

    let shots:[Shot]
    let settings:CPStack
    let model:Int32
    let focal:Float?
    let matchExposure:Bool
    let panorama:Bool

    init(_ op:String,_ f:Fields) throws {
        var q = CPStack()
        let wide = op=="panorama"
        panorama = wide
        model = try f.option("alignment",wide ? "projective" : "similarity",
                             ["translation","similarity","projective","none"])
        q.mode = op=="hdrMerge" ? 0 : wide ? 2 : 1
        q.white = 1
        if wide {
            q.feather = Float(try f.number("feather",96,0...10000))
            let projection = try f.option("projection","planar",["planar","cylindrical"])
            focal = projection==1 ? Float(try f.number("focalPixels",nil,1...1000000)) : nil
            matchExposure = try f.take("matchExposure",true)
        } else {
            focal = nil
            matchExposure = false
            if q.mode==0 {
                q.white = Float(try f.number("white",1,0.01...256))
                q.deghost = Float(try f.number("deghost",0.85,0...1))
            } else {
                q.radius = try f.take("radius",Int32(5))
                guard (1...64).contains(q.radius) else { throw Problem("Use focus radius 1...64") }
                q.sharpness = Float(try f.number("sharpness",3,1...8))
            }
        }
        settings = q
        shots = try f.objects("frames",1...32).map { try Shot($0,hdr:q.mode==0) }
    }

    static func translation(_ x:Double = 0,_ y:Double = 0) -> CPHomography {
        CPHomography(a:1,b:0,c:x,d:0,e:1,f:y,g:0,h:0)
    }
    static func compose(_ p:CPHomography,_ q:CPHomography) throws -> CPHomography {
        var result = CPHomography()
        guard cp_compose(p,q,&result)==1 else { throw Problem("Unstable camera transform") }
        return result
    }
    func project(_ frame:PhotoBuffer) throws -> PhotoBuffer {
        guard let focal else { return frame }
        guard focal>=Float(frame.w)/6 else { throw Problem("Cylindrical focal length too short") }
        let out = try PhotoBuffer(frame.w,frame.h)
        frame.withFrame { src in out.withFrame { cp_cylindrical(src,$0,focal) } }
        return out
    }
    func load(_ shot:Shot) throws -> PhotoBuffer {
        try autoreleasepool {
            try project(PhotoBuffer.load(shot.path,raw:shot.raw.map(Fields.init)).checked())
        }
    }
    func register(_ shot:Shot,_ frame:PhotoBuffer,previous:PhotoBuffer,from pose:Pose) throws -> Pose {
        var metrics = CPAlignment()
        var pair = Self.translation()
        let absolute:CPHomography
        var method = "none"
        if let manual = shot.manual {
            absolute = manual
            var inv = CPHomography()
            guard cp_inverse(pose.map,&inv)==1 else { throw Problem("Bad previous transform") }
            pair = try Self.compose(inv,manual)
            method = "manual"
        } else {
            if model != 3 {
                let ok = previous.withFrame { a in frame.withFrame { cp_align(a,$0,model,&pair,&metrics) } }
                guard ok>0 else { throw Problem("Insufficient registration detail. Check overlap or give a frame offset or transform.") }
                method = ok==1 ? "features" : "correlation"
            } else if previous.w != frame.w || previous.h != frame.h {
                throw Problem("Use matching frame grids with alignment none, or specify manual transforms")
            }
            absolute = try Self.compose(pose.map,pair)
        }
        var gain:Float = 1
        if let ev = shot.ev { gain = Float(exp2(-ev)) }
        else if settings.mode==0 || matchExposure {
            let ratio = previous.withFrame { a in frame.withFrame { cp_overlap_gain(a,$0,pair,settings.white) } }
            guard ratio>0 else { throw Problem("Insufficient exposure overlap. Specify relative ev or disable panorama matchExposure.") }
            gain = min(4096,max(1/4096,ratio*pose.gain))
        }
        return try Pose(frame,absolute,gain,method,metrics)
    }
    func render(_ source:PhotoBuffer) throws -> (PhotoBuffer,Object) {
        let first = try project(source)
        let id = Self.translation()
        let base = try Pose(first,id,1,"base",CPAlignment())
        var poses = [base]
        var previous = first
        var accumulator:Accumulator?
        if !panorama {
            accumulator = try Accumulator(first.w,first.h)
            try accumulator?.add(first,first,base,settings,first:true,origin:id)
        }
        for shot in shots {
            let frame = try load(shot)
            let pose = try register(shot,frame,previous:previous,from:panorama ? poses.last! : base)
            poses.append(pose)
            if panorama { previous=frame }
            else { try accumulator?.add(frame,first,pose,settings,first:false,origin:id) }
        }
        previous=first
        var origin = id
        if panorama {
            let left = floor(poses.map { $0.bounds[0] }.min()!)
            let top = floor(poses.map { $0.bounds[1] }.min()!)
            let right = ceil(poses.map { $0.bounds[2] }.max()!)
            let bottom = ceil(poses.map { $0.bounds[3] }.max()!)
            origin = Self.translation(-left,-top)
            accumulator = try Accumulator(Int(right-left),Int(bottom-top))
            try accumulator?.add(first,first,base,settings,first:true,origin:origin)
            for (shot,pose) in zip(shots,poses.dropFirst()) {
                let frame = try load(shot)
                guard frame.w==pose.w,frame.h==pose.h else { throw Problem("Frame size changed during stitching") }
                try accumulator?.add(frame,first,pose,settings,first:false,origin:origin)
            }
        }
        guard let accumulator else { throw Problem("Missing stack") }
        return (try accumulator.normalized(),["frames":poses.map(\.report),"origin":[origin.c,origin.f]])
    }
}
