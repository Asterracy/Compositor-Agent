import AppKit
import CoreImage
import Vision

enum LocalMasks {
    static func soften(_ mask: CGImage, by radius: Double) throws -> CGImage {
        if radius == 0 { return mask }
        let ci = CIImage(cgImage:mask)
        let soft = ci.clampedToExtent().applyingGaussianBlur(sigma:radius/2).cropped(to:ci.extent)
        return try PixelAdjust.render(soft,width:mask.width,height:mask.height,isMask:true)
    }

    // Work on a bounded sample, using a top-left pixel grid throughout.
    static func make(_ kind: String, image: CGImage, fields f: Fields, job:DocumentJob) async throws -> CGImage {
        let width = image.width, height = image.height
        let scale = min(1,1600.0 / Double(max(width,height)))
        let w = max(1,Int((Double(width)*scale).rounded())), h = max(1,Int((Double(height)*scale).rounded()))
        let small = try await ImageExporter.shared.resized(ExportRaster(image:image),width:w,height:h).image
        var mask: CGImage
        switch kind {
        case "face","skin":
            let found = try detect(small)
            let expected = try f.take("expected",found.count)
            guard found.count == expected else { throw Problem("Expected \(expected) faces, detected \(found.count). Check frame and masks.") }
            let index = try f.take("index",-1)
            job.detections.append(["kind":kind,"count":found.count,"index":index])
            mask = try faces(small,skin:kind == "skin",index:index,found:found)
        case "person":
            let request = VNGeneratePersonSegmentationRequest()
            request.qualityLevel = .accurate
            request.outputPixelFormat = kCVPixelFormatType_OneComponent8
            try VNImageRequestHandler(cgImage:small,orientation:.up).perform([request])
            guard let buffer = request.results?.first?.pixelBuffer else { throw Problem("No person detected") }
            let ci = CIImage(cvPixelBuffer:buffer)
            mask = try PixelAdjust.render(ci.transformed(by:CGAffineTransform(scaleX:CGFloat(w)/ci.extent.width,
                    y:CGFloat(h)/ci.extent.height)),width:w,height:h,isMask:true)
        case "sky":
            mask = try sky(small,limit:f.number("horizon",0.85,0.01...1),tolerance:f.number("tolerance",30,1...150))
        default: throw Problem("Unknown selection")
        }
        let feather = try f.number("feather",kind == "sky" ? 2 : 5,0...1000)
        let refine = try f.number("refine",kind == "face" ? 0 : 3,0...80)
        if refine > 0 {
            mask = try GuidedMatte.refine(mask:mask,guide:small,radius:max(1,refine*scale),limit:1600)
        }
        mask = try soften(mask,by:feather*scale)
        let sample = try GuidedMatte.levels(of:mask,width:min(384,w),height:min(384,h))
        guard sample.contains(where:{ $0 > 0.06 }) else { throw Problem("No confident \(kind) region. Use a manual mask.") }
        if width == w && height == h { return mask }
        let ctx = try PixelAdjust.bitmap(width:width,height:height,mask:true)
        ctx.interpolationQuality = .high
        ctx.draw(mask,in:CGRect(x:0,y:0,width:width,height:height))
        guard let result = ctx.makeImage() else { throw ExportError.render }
        return result
    }

    // Prefer full-frame boxes. A second overlapping pass recovers small faces in groups.
    static func detect(_ image:CGImage) throws -> [VNFaceObservation] {
        let w = CGFloat(image.width), h = CGFloat(image.height)
        let bounds = CGRect(x:0,y:0,width:w,height:h)
        var boxes = [VNFaceObservation]()
        func collect(_ tile:CGImage,_ area:CGRect) throws {
            let r = VNDetectFaceRectanglesRequest()
            try VNImageRequestHandler(cgImage:tile,orientation:.up).perform([r])
            for observation in r.results ?? [] {
                let b = observation.boundingBox
                let mapped = CGRect(x:(area.minX+b.minX*area.width)/w,y:(h-area.maxY+b.minY*area.height)/h,
                    width:b.width*area.width/w,height:b.height*area.height/h)
                if area != bounds {
                    guard observation.confidence >= 0.6, b.minX>0.01,b.maxX<0.99,b.minY>0.01,b.maxY<0.99 else { continue }
                    if boxes.contains(where:{ item in
                        let other = item.boundingBox, hit = mapped.intersection(other)
                        return !hit.isNull && hit.width*hit.height > 0.32*min(mapped.width*mapped.height,other.width*other.height)
                    }) { continue }
                    boxes.append(VNFaceObservation(boundingBox:mapped))
                } else { boxes.append(observation) }
            }
        }
        try collect(image,bounds)
        if max(w,h) >= 700 {
            for x in [0.0,0.30] {
                for y in [0.0,0.22] {
                    let box = CGRect(x:x*w,y:y*h,width:w*0.70,height:h*0.78).integral.intersection(bounds)
                    if let tile = image.cropping(to:box) { try collect(tile,box) }
                }
            }
        }
        guard !boxes.isEmpty else { return [] }
        let request = VNDetectFaceLandmarksRequest()
        request.inputFaceObservations = boxes
        try VNImageRequestHandler(cgImage:image,orientation:.up).perform([request])
        let detected = request.results ?? []
        return boxes.map { box in
            let b = box.boundingBox
            return detected.first(where:{ abs($0.boundingBox.midX-b.midX) < 0.1*b.width &&
                abs($0.boundingBox.midY-b.midY) < 0.1*b.height }) ?? box
        }.sorted { $0.boundingBox.midX < $1.boundingBox.midX }
    }

    static func faces(_ image: CGImage, skin: Bool,index: Int,found:[VNFaceObservation]) throws -> CGImage {
        let w = image.width,h = image.height
        guard !found.isEmpty, index >= -1, index < found.count else { throw Problem("Detected \(found.count) faces. Use -1 or a valid left-to-right index.") }
        let bitmap = try BrushRaster.copy(image)
        guard let pixels = bitmap.data?.assumingMemoryBound(to:UInt8.self) else { throw ExportError.render }
        var levels = [Float](repeating:0,count:w*h)
        for (i,face) in found.enumerated() where index == -1 || i == index {
            let b = face.boundingBox
            let r = CGRect(x:b.minX*CGFloat(w),y:(1-b.maxY)*CGFloat(h),width:b.width*CGFloat(w),height:b.height*CGFloat(h))
            let box = r.insetBy(dx:0,dy:-0.08*r.height).offsetBy(dx:0,dy:-0.07*r.height)
            let ctx = try BrushRaster.context(width:w,height:h,mask:true)
            ctx.setFillColor(gray:1,alpha:1)
            ctx.fillEllipse(in:box)
            if skin, face.landmarks == nil { throw Problem("Facial landmarks unavailable. Inspect face mask first.") }
            if skin, let landmarks = face.landmarks {
                ctx.setFillColor(gray:0,alpha:1)
                for region in [landmarks.leftEye,landmarks.rightEye,landmarks.leftEyebrow,landmarks.rightEyebrow,landmarks.outerLips] {
                    guard let region, region.pointCount > 0 else { continue }
                    let pts = region.normalizedPoints.map { CGPoint(x:r.minX+$0.x*r.width,y:r.maxY-$0.y*r.height) }
                    let rect = pts.reduce(CGRect.null) { $0.union(CGRect(origin:$1,size:CGSize(width:1,height:1))) }
                    ctx.fillEllipse(in:rect.insetBy(dx:-r.width*0.03,dy:-r.height*0.025))
                }
            }
            guard let coverage = ctx.data?.assumingMemoryBound(to:UInt8.self) else { throw ExportError.render }
            // Estimate chroma from this face's cheeks. No fixed skin tone or brightness assumption.
            var cb = [Double](), cr = [Double]()
            func chroma(_ n:Int) -> (Double,Double) {
                let r = Double(pixels[4*n]),g = Double(pixels[4*n+1]),b = Double(pixels[4*n+2])
                let denom = max(30,r+g+b)
                return ((r-g)/denom,(b-g)/denom)
            }
            let x0 = max(0,Int(box.minX)),x1 = min(w,Int(ceil(box.maxX)))
            let y0 = max(0,Int(box.minY)),y1 = min(h,Int(ceil(box.maxY)))
            guard x0 < x1, y0 < y1 else { continue }
            if skin {
                for y in y0..<y1 where abs((Double(y)-r.minY)/r.height-0.56)<0.1 {
                    for x in x0..<x1 where coverage[y*w+x]>128 {
                        let pair = chroma(y*w+x)
                        cb.append(pair.0); cr.append(pair.1)
                    }
                }
                cb.sort(); cr.sort()
                guard !cb.isEmpty else { continue }
            }
            for y in y0..<y1 {
                for x in x0..<x1 where coverage[y*w+x]>0 {
                    let n = y*w+x
                    var value = Double(coverage[n])/255
                    if skin {
                        let pair = chroma(n)
                        let distance = hypot(pair.0-cb[cb.count/2],pair.1-cr[cr.count/2])
                        value *= max(0,min(1,(0.14-distance)/0.09))
                    }
                    levels[n] = max(levels[n],Float(value))
                }
            }
        }
        return try GuidedMatte.image(levels,width:w,height:h)
    }

    // Top-connected sky candidate. Reject sharp transitions and skip transparent pixels.
    static func sky(_ image:CGImage,limit:Double,tolerance:Double) throws -> CGImage {
        let w = image.width,h = image.height
        let bitmap = try BrushRaster.copy(image)
        guard let p = bitmap.data?.assumingMemoryBound(to:UInt8.self) else { throw ExportError.render }
        var levels = [Float](repeating:0,count:w*h)
        var stack = [Int]()
        let end = w*max(1,Int(limit*Double(h)))
        func candidate(_ i:Int) -> Bool {
            let r = Int(p[4*i]),g = Int(p[4*i+1]),b = Int(p[4*i+2])
            return p[4*i+3]>230 && ((b>r+9 && b>=g && b>28 && g>=r-6) ||
                (min(r,g,b)>138 && max(r,g,b)-min(r,g,b)<44))
        }
        func add(_ n:Int,from i:Int) {
            guard n>=0,n<end,levels[n]==0,candidate(n) else { return }
            for c in 0..<3 where abs(Int(p[4*i+c])-Int(p[4*n+c]))>Int(tolerance) { return }
            stack.append(n); levels[n] = 1
        }
        // Sample the upper strip to bridge isolated dark vignettes and thin obstacles.
        for y in 0..<max(1,min(end/w,h/12)) {
            for x in 0..<w { add(y*w+x,from:y*w+x) }
        }
        while let n = stack.popLast() {
            if n%w>0 { add(n-1,from:n) }
            if n%w<w-1 { add(n+1,from:n) }
            add(n-w,from:n); add(n+w,from:n)
        }
        // Narrow foreground structures can divide one sky into disconnected patches.
        // Recover only sky-colored holes matching an established sky sample on the same row.
        for y in 0..<(end/w) {
            var last = -1
            for x in 0..<w {
                let n = y*w+x
                if levels[n]>0 { last = n; continue }
                guard last >= 0, n-last < max(2,w/9), candidate(n) else { continue }
                if (0..<3).allSatisfy({ abs(Int(p[4*last+$0])-Int(p[4*n+$0])) < Int(tolerance*0.6) }) {
                    levels[n] = 1
                }
            }
        }
        return try GuidedMatte.image(levels,width:w,height:h)
    }
}
