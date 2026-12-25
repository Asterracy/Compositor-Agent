import Foundation
import Vision
import CoreGraphics
import CoreImage

enum Portrait {
    static let semantic = ["background","hair","bodySkin","faceSkin","clothing","others"]
    static let features = ["eyes","iris","pupils","sclera","lips","teeth","brows","nose","bridge","forehead","eyeSockets"]

    static func classify(_ image:CGImage,model:Fields,part:Int) throws -> CGImage {
        let url = URL(fileURLWithPath:try model.take("path"))
        try model.finish()
        guard try url.resourceValues(forKeys:[.fileSizeKey]).fileSize == 16_371_837 else {
            throw Problem("Use MediaPipe Selfie Multiclass float32 v1")
        }
        let data = try Data(contentsOf:url)
        let side = 256, n = side*side
        // BrushRaster.draw deliberately uses nearest-neighbor sampling for
        // painting. Downsample once with a reconstruction filter for inference.
        let flags = CGImageAlphaInfo.premultipliedLast.rawValue | CGBitmapInfo.byteOrder32Big.rawValue
        guard let ctx = CGContext(data:nil,width:side,height:side,bitsPerComponent:8,bytesPerRow:side*4,
                                  space:CGColorSpace(name:CGColorSpace.sRGB)!,bitmapInfo:flags) else {
            throw ExportError.render
        }
        ctx.interpolationQuality = .high
        ctx.draw(image,in:CGRect(x:0,y:0,width:side,height:side))
        var rgb = [Float](repeating:0,count:n*3)
        try withExtendedLifetime(ctx) {
            guard let p = ctx.data?.assumingMemoryBound(to:UInt8.self) else { throw ExportError.render }
            for i in 0..<n {
                for k in 0..<3 { rgb[3*i+k] = Float(p[4*i+k])/127.5-1 }
            }
        }
        var logits = [Float](repeating:0,count:n*6)
        let ok = data.withUnsafeBytes { bytes in
            cp_verified_portrait_v1(bytes.bindMemory(to:UInt8.self).baseAddress,data.count,rgb,&logits)
        }
        guard ok==1 else { throw Problem("Invalid portrait model checksum or failed inference") }
        var m = [Float](repeating:0,count:n)
        for i in 0..<n {
            let row = logits[(i*6)..<(i*6+6)]
            let peak = row.max()!
            let sum = row.reduce(Float(0)) { $0+exp($1-peak) }
            m[i] = exp(logits[i*6+part]-peak)/sum
        }
        return try GuidedMatte.image(m,width:side,height:side)
    }

    static func person(_ image:CGImage,face:VNFaceObservation?) throws -> CGImage {
        let handler = VNImageRequestHandler(cgImage:image,orientation:.up)
        let request = VNGeneratePersonInstanceMaskRequest()
        try handler.perform([request])
        guard let found = request.results?.first, !found.allInstances.isEmpty else { throw Problem("No person detected") }
        var best:CGImage?, bestScore = 0.0
        let instances = face == nil ? [found.allInstances] : found.allInstances.map { IndexSet(integer:$0) }
        for subset in instances {
            let pixels = try found.generateScaledMaskForImage(forInstances:subset,from:handler)
            let m = try PixelAdjust.render(CIImage(cvPixelBuffer:pixels),width:image.width,height:image.height,isMask:true)
            guard let box=face?.boundingBox else { return m }
            let crop = CGRect(x:box.minX*CGFloat(image.width),y:(1-box.maxY)*CGFloat(image.height),
                              width:box.width*CGFloat(image.width),height:box.height*CGFloat(image.height))
            guard let patch=m.cropping(to:crop) else { continue }
            let score = try GuidedMatte.levels(of:patch,width:12,height:12).reduce(0.0) { $0+Double($1) }/144
            if score>bestScore { best=m; bestScore=score }
        }
        guard let best,bestScore>0.15 else { throw Problem("No reliable person instance at the requested face") }
        return best
    }

    static func make(_ image:CGImage,fields f:Fields,job:DocumentJob) async throws -> CGImage {
        let part:String = try f.take("part")
        let idx = try f.take("index",-1)
        guard idx >= -1, features.contains(part) || semantic.contains(part) || part == "person" else {
            throw Problem("Invalid portrait part or index")
        }
        let k = min(1,2048.0/Double(max(image.width,image.height)))
        let w = max(1,Int(Double(image.width)*k)), h = max(1,Int(Double(image.height)*k))
        let small = try await ImageExporter.shared.resized(ExportRaster(image:image),width:w,height:h).image
        let model = f.has("model") ? try f.child("model") : nil
        let needsFaces = idx>=0 || f.has("expected") || features.contains(part) ||
                         (model == nil && !["person","background"].contains(part))
        let found = needsFaces ? try LocalMasks.detect(small) : []
        let expected = try f.take("expected",found.count)
        guard expected==found.count, idx<found.count, !needsFaces || !found.isEmpty else {
            throw Problem("Detected \(found.count) faces. Check expected count and left-to-right index.")
        }
        let face = idx>=0 ? found[idx] : nil
        let mask:CGImage
        let method:String
        if let model {
            guard let partID=semantic.firstIndex(of:part), !(part=="background" && idx>=0) else {
                throw Problem("Use model for semantic parts only. Background covers the whole frame.")
            }
            let coarse = try classify(small,model:model,part:partID)
            var values = try GuidedMatte.levels(of:coarse,width:w,height:h)
            if let face {
                let region = try GuidedMatte.levels(of:person(small,face:face),width:w,height:h)
                cp_combine(&values,region,values.count,1)
            }
            mask = try GuidedMatte.image(values,width:w,height:h)
            method = "MediaPipe Selfie Multiclass v1"
        } else if part=="person" || part=="background" {
            guard part != "background" || idx<0 else { throw Problem("Background covers all people. Invert the indexed person mask for its complement.") }
            let foreground = try person(small,face:face)
            var values = try GuidedMatte.levels(of:foreground,width:w,height:h)
            if part=="background" { cp_combine(&values,nil,w*h,3) }
            mask = try GuidedMatte.image(values,width:w,height:h)
            method = "Vision person instances"
        } else if part=="faceSkin" {
            mask = try LocalMasks.faces(small,skin:true,index:idx,found:found)
            method = "Vision landmarks and cheek chroma"
        } else if ["hair","bodySkin","clothing"].contains(part) {
            mask = try estimate(small,part,face.map { [$0] } ?? found)
            method = "Vision instances and adaptive color estimate"
            job.warnings.append("Estimated \(part). For pixel classification supply the optional portrait model.")
        } else if features.contains(part) {
            mask = try feature(small,part,face.map { [$0] } ?? found)
            method = "Vision facial landmarks and local appearance"
        } else { throw Problem("This part requires the optional portrait model") }
        job.detections.append(["kind":"portrait","part":part,"count":found.count,"index":idx,"method":method])
        let radius = try f.number("refine",part=="hair" ? 16 : 2,0...128)
        let feather = try f.number("feather",0,0...100)
        var values = try GuidedMatte.levels(of:mask,width:image.width,height:image.height)
        guard values.contains(where:{ $0>0.08 }) else { throw Problem("No confident \(part) pixels") }
        if radius>0 {
            let guide = try PhotoBuffer(image)
            guide.withFrame { cp_matte($0,&values,Int32(max(1,radius)),1) }
        }
        let matte = try GuidedMatte.image(values,width:image.width,height:image.height)
        return try LocalMasks.soften(matte,by:feather)
    }

    static func rect(_ face:VNFaceObservation,_ w:Int,_ h:Int) -> CGRect {
        let b = face.boundingBox
        return CGRect(x:b.minX*CGFloat(w),y:(1-b.maxY)*CGFloat(h),width:b.width*CGFloat(w),height:b.height*CGFloat(h))
    }

    // Fallback for plain rasters without a parsing model. Use each subject's own
    // skin sample and person instance, so the regions cannot bleed across people.
    static func estimate(_ image:CGImage,_ part:String,_ faces:[VNFaceObservation]) throws -> CGImage {
        let w=image.width,h=image.height
        var result = [Float](repeating:0,count:w*h)
        let bitmap = try BrushRaster.copy(image)
        guard let bytes=bitmap.data?.assumingMemoryBound(to:UInt8.self) else { throw ExportError.render }
        defer { withExtendedLifetime(bitmap) {} }
        func chroma(_ i:Int) -> (Float,Float) {
            let r=Float(bytes[4*i]),g=Float(bytes[4*i+1]),b=Float(bytes[4*i+2])
            let sum=max(30,r+g+b)
            return ((r-g)/sum,(b-g)/sum)
        }
        for face in faces {
            let r = rect(face,w,h)
            let matte = try GuidedMatte.levels(of:person(image,face:face),width:w,height:h)
            let skin = try GuidedMatte.levels(of:LocalMasks.faces(image,skin:true,index:0,found:[face]),width:w,height:h)
            var cb:Float=0, cr:Float=0, count:Float=0
            for i in skin.indices where skin[i]>0.9 {
                let c = chroma(i)
                cb+=c.0; cr+=c.1; count+=1
            }
            guard count>0 else { continue }
            cb/=count; cr/=count
            for i in matte.indices where matte[i]>0.001 {
                let x = (CGFloat(i%w)-r.midX)/r.width, y = (CGFloat(i/w)-r.minY)/r.height
                let c = chroma(i), dist = hypot(c.0-cb,c.1-cr)
                let similar = min(1,max(0,(0.13-dist)/0.08))
                let head = Float(min(1,max(0,(1.1-hypot(x*1.25,(y-0.12)*0.92))*6)))
                let faceCore = Float(min(1,max(0,(0.51-hypot(x,(y-0.51)*0.89))*13)))
                let hair = head*(1-faceCore)*(1-similar*0.89)*(1-skin[i])
                let body = Float(min(1,max(0,(y-0.8)*5)))*(1-faceCore)*(1-hair)
                let value = part=="hair" ? hair : body*(part=="bodySkin" ? similar : 1-similar)
                result[i] = max(result[i],matte[i]*value)
            }
        }
        return try GuidedMatte.image(result,width:w,height:h)
    }
}

extension Portrait {
    static func feature(_ image:CGImage,_ part:String,_ faces:[VNFaceObservation]) throws -> CGImage {
        let w=image.width,h=image.height
        let bitmap = try BrushRaster.copy(image)
        guard let bytes=bitmap.data?.assumingMemoryBound(to:UInt8.self) else { throw ExportError.render }
        defer { withExtendedLifetime(bitmap) {} }
        let ctx = try BrushRaster.context(width:w,height:h,mask:true)
        ctx.setFillColor(gray:1,alpha:1)
        ctx.setStrokeColor(gray:1,alpha:1)
        ctx.setLineCap(.round)
        for face in faces {
            let box = rect(face,w,h)
            guard let lm = face.landmarks else { throw Problem("Face landmarks unavailable") }
            func points(_ region:VNFaceLandmarkRegion2D?) -> [CGPoint] {
                (region?.normalizedPoints ?? []).map { CGPoint(x:box.minX+$0.x*box.width,y:box.maxY-$0.y*box.height) }
            }
            func path(_ region:VNFaceLandmarkRegion2D?) -> CGPath {
                let p=CGMutablePath()
                let vertices=points(region)
                if vertices.count>=2 { p.addLines(between:vertices) }
                return p
            }
            func fill(_ region:VNFaceLandmarkRegion2D?) {
                ctx.addPath(path(region)); ctx.fillPath()
            }
            switch part {
            case "brows","bridge":
                ctx.setLineWidth(max(1,box.width*(part == "bridge" ? 0.065 : 0.034)))
                let regions = part == "bridge" ? [lm.noseCrest] : [lm.leftEyebrow,lm.rightEyebrow]
                for region in regions { ctx.addPath(path(region)); ctx.strokePath() }
            case "forehead":
                let brows=points(lm.leftEyebrow)+points(lm.rightEyebrow)
                guard let bottom=brows.map(\.y).min() else { continue }
                let area=CGRect(x:box.minX+0.16*box.width,y:box.minY-0.05*box.height,
                                width:0.68*box.width,height:max(1,bottom-box.minY))
                ctx.fillEllipse(in:area)
            case "nose": fill(lm.nose)
            case "lips":
                ctx.addPath(path(lm.outerLips)); ctx.addPath(path(lm.innerLips)); ctx.fillPath(using:.evenOdd)
            case "teeth": fill(lm.innerLips)
            default:
                for (eye,pupil) in [(lm.leftEye,lm.leftPupil),(lm.rightEye,lm.rightPupil)] {
                    let contour=path(eye), area=contour.boundingBoxOfPath
                    guard !area.isNull, area.width>1, area.height>0 else { continue }
                    if part=="eyes" { fill(eye); continue }
                    if part=="eyeSockets" { ctx.fillEllipse(in:area.insetBy(dx:-area.width*0.23,dy:-area.height*0.72)); continue }
                    let center=points(pupil).first ?? CGPoint(x:area.midX,y:area.midY)
                    let radius = area.width*(part == "pupils" ? 0.078 : 0.188)
                    ctx.saveGState()
                    ctx.addPath(contour); ctx.clip()
                    if part=="sclera" { ctx.fill(area); ctx.setFillColor(gray:0,alpha:1) }
                    ctx.fillEllipse(in:CGRect(x:center.x-radius,y:center.y-radius,width:radius*2,height:radius*2))
                    ctx.restoreGState()
                }
            }
        }
        guard let drawn=ctx.makeImage() else { throw ExportError.render }
        var values=try GuidedMatte.levels(of:drawn,width:w,height:h)
        if part=="teeth" || part=="sclera" {
            for i in values.indices where values[i]>0 {
                let r=Float(bytes[4*i]),g=Float(bytes[4*i+1]),b=Float(bytes[4*i+2])
                let chroma=max(r,g,b)-min(r,g,b)
                values[i] *= min(1,max(0,(min(r,g,b)-25)/90))*min(1,max(0,(95-chroma)/55))
            }
        }
        return try GuidedMatte.image(values,width:w,height:h)
    }
}
