import CoreGraphics
import CoreImage
import Foundation

extension PhotoBuffer {
    func develop(_ op:String,_ f:Fields) throws {
        var d = CPDevelop()
        d.ev = Float(try f.number("exposure",0,-20...20))
        d.offset = Float(try f.number("offset",0,-0.5...0.5))
        d.gamma = Float(try f.number("gamma",1,0.01...9.99))
        if op == "camera" {
            func slider(_ key:String) throws -> Float { Float(try f.number(key,0,-100...100)) }
            d.temperature = try slider("temperature")
            d.tint = try slider("tint")
            d.contrast = try slider("contrast")
            d.highlights = try slider("highlights")
            d.shadows = try slider("shadows")
            d.whites = try slider("whites")
            d.blacks = try slider("blacks")
            d.saturation = try slider("saturation")
            d.vibrance = try slider("vibrance")
        }
        withFrame { cp_develop($0,d) }
    }

    func apply(_ op:String, _ f:Fields) throws -> PhotoBuffer {
        switch op {
        case let grade where Self.grades.contains(grade):
            try self.grade(op,f)
        case "exposure","camera": try develop(op,f)
        case "film": try film(f)
        case "lumaMap": try toneMatch(f)
        case "localContrast": try contrast(f)
        case "frequency": try frequency(f)
        case "dodgeBurn": try dodge(f)
        case "stamp": break
        case "superResolution":
            let amount = Float(try f.number("strength",0.6,0...1))
            let enlarged = try PhotoBuffer(w*2,h*2)
            withFrame { a in enlarged.withFrame { cp_super(a,$0,amount) } }
            return enlarged
        case "curves":
            let channel = try f.option("channel","RGB",["RGB","Red","Green","Blue"])
            let table = try f.table("points",hue:false,range:0...255,xMax:255).map { $0/255 }
            withFrame { cp_tone($0,table,channel) }
        case "invert","bw":
            let coefficients:[Float] = op == "invert" ? [-1,0,0,0,-1,0,0,0,-1,1,1,1] :
                [0.228975,0.691739,0.079286,0.228975,0.691739,0.079286,0.228975,0.691739,0.079286,0,0,0]
            withFrame { cp_matrix($0,coefficients,0) }
        case "toneMap":
            let knee = Float(try f.number("knee",0.7,0...0.99))
            withFrame { cp_shoulder($0,knee) }
        case "blur":
            let radius = try f.number("radius",nil,0.1...250)
            let ci = CIImage(cgImage:try image())
            return try Self.decode(ci.clampedToExtent().applyingGaussianBlur(sigma:radius).cropped(to:ci.extent))
        case "liquify":
            let path = try f.points("points",min:2)
            let radius = Float(try f.number("diameter",40,2...2000)/2)
            let strength = Float(try f.number("strength",1,0.01...1))
            let scratch = try copy()
            for (from,to) in zip(path,path.dropFirst()) {
                let dx = Float(to.x-from.x), dy = Float(to.y-from.y)
                let steps = max(1,Int(ceil(hypot(dx,dy)/radius*2)))
                guard steps<=4096 else { throw Problem("Use a shorter warp stroke") }
                for j in 0..<steps {
                    let x = Float(from.x)+Float(j)*dx/Float(steps), y = Float(from.y)+Float(j)*dy/Float(steps)
                    let x0=max(0,Int(floor(x-radius))), x1=min(w,Int(ceil(x+radius)))
                    let y0=max(0,Int(floor(y-radius))), y1=min(h,Int(ceil(y+radius)))
                    if x0>=x1 || y0>=y1 { continue }
                    withFrame { a in scratch.withFrame { b in
                        cp_warp(a,b,x,y,dx/Float(steps),dy/Float(steps),radius,strength)
                        for row in y0..<y1 {
                            let p = (row*w+x0)*4
                            a.data.advanced(by:p).update(from:b.data.advanced(by:p),count:(x1-x0)*4)
                        }
                    } }
                }
            }
        case "crop":
            let pos = try [f.take("x",0),f.take("y",0),f.dimension("width"),f.dimension("height")]
            return try PhotoBuffer(region(pos))
        case "resize": return try resized(f.dimension("width"),f.dimension("height"))
        case "place":
            let url = URL(fileURLWithPath:try f.take("path"))
            let overlay = try Self.load(url).checked()
            let x=try f.number("x",0), y=try f.number("y",0)
            let width=try f.number("w",Double(overlay.w),1...300000)
            let height=try f.number("h",Double(overlay.h),1...300000)
            let result = try PhotoBuffer(w,h)
            result.bitmap.draw(try overlay.image(),in:CGRect(x:x,y:Double(h)-y-height,width:width,height:height))
            return result
        default: throw Problem("Unsupported float photo filter '\(op)'. Check capabilities.photo.")
        }
        return self
    }
}

extension PhotoJob {
    func mask(_ f:Fields,_ image:PhotoBuffer) async throws -> [Float] {
        let layer = ProjectLayerRecord(id:UUID(),name:"Selection",isVisible:true,
            transform:LayerTransform(origin:.zero,size:image.rect.size),imageFile:nil)
        return try await PhotoRange.make(f,on:image) { leaf in
            try await self.job.mask(leaf,layer,on:image.image())
        }
    }

    func filter(_ item:Object, _ input:PhotoBuffer, _ index:Int, other:PhotoBuffer? = nil,
                depth:Int = 0) async throws -> PhotoBuffer {
        guard depth<6 else { throw Problem("Too many nested smart filters") }
        let f = Fields(item)
        let op:String = try f.take("op")
        let name = try f.take("name","\(index)-\(op)")
        let check = f.has("maskCheck") ? try f.child("maskCheck") : nil
        if check != nil && !f.has("mask") && !f.has("blendIf") && op != "repair" {
            throw Problem("maskCheck requires a mask, Blend If or repair region")
        }
        if op=="extract" {
            let matte = try await mask(f.child("mask"),input)
            let radius = Int32(try f.number("radius",16,1...128))
            let amount = Float(try f.number("decontaminate",0,0...1))
            try f.finish()
            try await saveMask(matte,name,input,check:check)
            input.withFrame { cp_extract($0,matte,radius,amount) }
            nodes.append(["name":name,"op":op,"bits":32,"width":input.w,"height":input.h])
            return try input.checked()
        }
        let opacity = Float(try f.number("opacity",1,0...1))
        let placing = op == "place" || (op == "smartObject" && f.has("path"))
        let blend = try f.option("blend",placing ? "Normal" : "Filter",
                                ["Filter","Normal","Multiply","Screen","Add","Luminosity","Color","LinearLight","DodgeBurn"])
        let spec = f.has("mask") ? try f.child("mask") : nil
        let gate = f.has("blendIf") ? try f.child("blendIf") : nil
        let needsBase = op == "mix" || opacity<1 || blend != 0 || spec != nil || gate != nil
        let result:PhotoBuffer
        var diagnostics:Object?
        if ["hdrMerge","focusStack","panorama"].contains(op) {
            let combined = try PhotoStack(op,f).render(input)
            result = combined.0
            diagnostics = combined.1
        } else if op=="match" {
            let matched = try await match(f,input,depth)
            result = matched.0
            diagnostics = matched.1
        } else if op=="repair" {
            result = try await repair(input,from:other,f,name,check:check)
        } else if op=="lensProfile" {
            let corrected = try lens(f,input)
            result = corrected.0
            diagnostics = corrected.1
        } else if op=="cameraProfile" || op=="calibrate" {
            result = needsBase ? try input.copy() : input
            diagnostics = op=="calibrate" ? try Self.calibrate(f,result) : try profile(f,result)
        } else if op=="aiDenoise" {
            let pass = try NoisePass(f,raw:false)
            result = needsBase ? try input.copy() : input
            diagnostics = try pass.run(result)
        } else if op=="mix" {
            guard let other, other.w==input.w, other.h==input.h else { throw Problem("Mix requires two matching inputs") }
            result = other
        } else if op=="smartObject" {
            var nested:PhotoBuffer
            // Camera and lens filters must use the linked file's calibration.
            let parentURL = sourceURL, parentRaw = job.rawInfo
            defer {
                sourceURL = parentURL
                job.rawInfo = parentRaw
            }
            if placing {
                let url = URL(fileURLWithPath:try f.take("path"))
                let raw = f.has("raw") ? try f.child("raw") : nil
                job.rawInfo = [:]
                sourceURL = url
                nested = try PhotoBuffer.load(url,raw:raw,job:job).checked()
            } else { nested = needsBase ? try input.copy() : input }
            let children = try f.objects("steps",0...128)
            for (i,child) in children.enumerated() {
                let entry = Fields(child)
                if try !entry.take("enabled",true) { continue }
                nested = try await filter(entry.rest,nested,i,depth:depth+1)
            }
            if placing {
                let x = try f.number("x",0), y = try f.number("y",0)
                let w = try f.number("w",Double(nested.w),1...300000)
                let h = try f.number("h",Double(nested.h),1...300000)
                result = try PhotoBuffer(input.w,input.h)
                result.bitmap.draw(try nested.image(),in:CGRect(x:x,y:Double(input.h)-y-h,width:w,height:h))
            } else { result = nested }
        } else {
            let work = needsBase && !placing ? try input.copy() : input
            result = try work.apply(op,f)
        }
        try f.finish()
        if needsBase {
            guard result.w==input.w,result.h==input.h else { throw Problem("Cannot blend across different grids") }
            var levels:[Float]?
            if let spec { levels = try await mask(spec,input) }
            if let gate {
                var selection = try PhotoRange.blend(gate,base:input,source:result)
                if let mask = levels { cp_combine(&selection,mask,input.count,1) }
                levels = selection
            }
            if let levels, op != "repair" { try await saveMask(levels,name,input,check:check) }
            input.withFrame { base in result.withFrame { top in
                if let levels { cp_composite(base,top,levels,opacity,blend) }
                else { cp_composite(base,top,nil,opacity,blend) }
            } }
        }
        let output = try (needsBase ? input : result).checked()
        nodes.append(["name":name,"op":op,"opacity":opacity,"bits":32,"width":output.w,"height":output.h])
        if let diagnostics {
            let key:String
            switch op {
            case "aiDenoise": key = "denoise"
            case "match": key = "match"
            case "hdrMerge","focusStack","panorama": key = "stack"
            default: key = "profile"
            }
            nodes[nodes.count-1][key] = diagnostics
        }
        return output
    }
}
