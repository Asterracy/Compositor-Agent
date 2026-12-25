import AppKit
import Foundation
import ImageIO

extension DocumentJob {
    func describe() -> Object {
        let layers: [Object] = snapshot.manifest.layers.map { l in
            var item: Object = ["id": l.id.uuidString, "name": l.name, "visible": l.isVisible,
                                "opacity": l.opacity ?? 1, "blend": (l.blendMode ?? .normal).rawValue,
                                "mask": l.maskFile == nil ? "none" : l.maskEnabled == false ? "disabled" : "enabled",
                                "kind": l.adjustment?.kind.rawValue ?? (l.isGroup == true ? "group" :
                                    l.text != nil ? "text" : l.shape != nil ? "shape" : "pixels")]
            let t = l.transform
            item["bounds"] = [t.origin.x, t.origin.y, t.size.width, t.size.height]
            item["rotation"] = t.rotation
            item["flipX"] = t.flipX
            item["flipY"] = t.flipY
            item["parent"] = l.parentID?.uuidString
            item["clipTo"] = l.maskSourceID?.uuidString
            if let a = snapshot.images[l.id] {
                item["bits"] = a.deep?.bitsPerComponent ?? a.image.bitsPerComponent
                item["pixels"] = [a.image.width,a.image.height]
            }
            return item
        }
        var info: Object = ["width":width,"height":height,"layers":layers,"warnings":warnings,
                            "resolution":snapshot.manifest.resolution ?? 72]
        info["active"] = snapshot.manifest.activeLayerID?.uuidString
        if !detections.isEmpty { info["faceChecks"] = detections }
        if !rawInfo.isEmpty { info["asShot"] = rawInfo }
        return info
    }

    func stats(_ image: CGImage) throws -> Object {
        let context = try BrushRaster.copy(image)
        guard let data = context.data else { throw ExportError.render }
        let p = data.assumingMemoryBound(to: UInt8.self)
        var luma = [UInt8](repeating:0,count:image.width*image.height)
        var edge = 0.0, samples = 0
        var hist = [Int](repeating: 0,count: 256), sum = [0,0,0], n = 0, clipped = 0, dark = 0
        for y in 0..<image.height {
            for x in 0..<image.width {
                let i = y * context.bytesPerRow + 4*x, alpha = Int(p[i+3])
                if alpha == 0 { continue }
                let r = min(255,Int(p[i])*255/alpha), g = min(255,Int(p[i+1])*255/alpha), b = min(255,Int(p[i+2])*255/alpha)
                sum[0] += r
                sum[1] += g
                sum[2] += b
                n += 1
                if max(r,g,b) == 255 { clipped += 1 }
                if max(r,g,b) <= 2 { dark += 1 }
                let value = (54*r+183*g+19*b+128)/256
                hist[value] += 1
                let j = y*image.width+x
                luma[j] = UInt8(value)
                if x>0 && y>0 && p[i-1]>0 && p[i-context.bytesPerRow+3]>0 {
                    edge += Double(abs(value-Int(luma[j-1]))+abs(value-Int(luma[j-image.width])))
                    samples += 2
                }
            }
        }
        func percentile(_ pct: Int) -> Int {
            var accum = 0
            for i in hist.indices {
                accum += hist[i]
                if accum*100 >= pct*n { return i }
            }
            return 255
        }
        let count = Double(max(1,n))
        return ["meanEdge":edge/Double(max(1,samples)),"sampleSize":[image.width,image.height],"visiblePixels":n,
                "meanRGB":sum.map { Double($0)/count },"lumaP01P50P99":[1,50,99].map(percentile),
                "anyChannel255Fraction":Double(clipped)/count,"nearBlackFraction":Double(dark)/count,
                "luma16":(0..<16).map { hist[($0*16)..<($0*16+16)].reduce(0,+) }]
    }

    func preview(_ raster: ExportRaster, _ side: Int, _ url: URL?) async throws -> Object {
        let scale = min(1, Double(side)/Double(max(width,height)))
        let small = try await ImageExporter.shared.resized(raster,width:max(1,Int((Double(width)*scale).rounded())),
            height:max(1,Int((Double(height)*scale).rounded())))
        if let url { try await ImageExporter.shared.pngData(small).write(to:url, options:.withoutOverwriting) }
        return try stats(small.image)
    }
}

@main struct AgentMain {
    static var step: Int?
    static func emit(_ object: Object) {
        if let data = try? JSONSerialization.data(withJSONObject: object, options: [.sortedKeys,.withoutEscapingSlashes]) {
            FileHandle.standardOutput.write(data)
            print("")
        }
    }

    static func main() async {
        do { emit(try await execute()) }
        catch {
            var result: Object = ["ok":false, "error":error.localizedDescription]
            result["step"] = step
            emit(result)
            exit(1)
        }
    }

    static func execute() async throws -> Object {
        let request = try JSONSerialization.jsonObject(with: FileHandle.standardInput.readDataToEndOfFile())
        guard let object = request as? Object else { throw Problem("Expected JSON object") }
        let f = Fields(object)
        let job = DocumentJob()
        let mode = try f.take("_mode","inspect")
        let dir = URL(fileURLWithPath: FileManager.default.currentDirectoryPath, isDirectory:true)
        if mode == "layers" {
            let path: String = try f.take("input")
            let manifest = try await ProjectStore.shared.readManifest(URL(fileURLWithPath: path))
            job.snapshot = ProjectSnapshot(manifest:manifest, images:[:])
            return job.describe().merging(["ok":true,"projectFormat":manifest.version,"metadataOnly":true]) { _,b in b }
        }
        if mode == "run" {
            guard try FileManager.default.contentsOfDirectory(atPath:dir.path).isEmpty else { throw Problem("Use empty staging directory") }
        }
        let exporter = ImageExporter.shared
        let side = try f.dimension("preview",1200)
        guard side <= 4096 else { throw Problem("preview exceeds 4096") }
        let formats = try f.take("exports",f.has("photo") ? ["png16"] : ["comp","png"])
        let supported = ["png","png16","jpg","tiff","tiff16","pdf","comp","exr"]
        guard Set(formats).isSubset(of:supported), Set(formats).count == formats.count else { throw Problem("Unknown or duplicate export format") }
        let quality = try f.number("quality",0.94,0...1)
        let regions: [[Int]] = try f.take("regions",[])
        let compare = try f.take("before",false)
        let assess = try f.take("assess",compare)
        let review = try PhotoReview(f)
        var baseline:Object?
        var baselineImage:PhotoBuffer?
        let masks: [String] = try f.take("masks",[])
        guard masks.count <= 32 else { throw Problem("At most 32 masks") }
        if f.has("_proxy") {
            let limit = try f.dimension("_proxy")
            guard (256...4096).contains(limit),f.has("input"),formats.isEmpty else { throw Problem("Proxy needs a RAW input and no final exports") }
            job.proxyLimit = limit
        }
        let sources: [String] = try f.take("sources",[])
        guard sources.count <= 32 else { throw Problem("At most 32 source layers") }
        guard let steps = (f.rest.removeValue(forKey:"steps") ?? []) as? [Object], steps.count <= 256,
              regions.count <= 32 else { throw Problem("Expected up to 256 step objects and 32 regions") }
        if f.has("photo") {
            let photo = try PhotoJob(job:job,options:f.child("photo"),review:review,
                                     dir:mode == "run" ? dir : nil,side:side,masks:masks,source:f,steps:steps)
            return try await photo.run(f,formats:formats,quality:quality,regions:regions,
                                       sources:sources,compare:compare,assess:assess)
        }
        try await job.open(f)
        try f.finish()
        var info: Object = ["ok":true,"agentVersion":"2.0","engine":"Compositor 1.5.3","projectFormat":ProjectManifest.current]
        if let original = job.originalSize {
            info["proxy"] = ["original":[Int(original.width),Int(original.height)],"draft":[job.width,job.height]]
            job.warnings.append("Draft RAW preview only. Replay recipe.json with run for full resolution.")
        }
        if mode == "run" && (compare || assess) {
            let original = try await exporter.render(job.snapshot)
            info["before"] = try await job.preview(original,side,compare ? dir.appendingPathComponent("before.png") : nil)
            if assess {
                let sample = try PhotoReview.sample(original.image,side:side)
                baselineImage = sample
                baseline = try await review.measure(sample)
            }
        }
        for (i,item) in steps.enumerated() {
            step = i
            let args = Fields(try job.scaled(item))
            try await job.process(args.take("op"),args)
            try args.finish()
            try await ProjectStore.shared.validate(job.snapshot.manifest)
            let used = job.snapshot.images.values.reduce(0) { $0 + $1.image.width * $1.image.height }
            let masks = job.snapshot.masks.values.reduce(0) { $0 + $1.image.width * $1.image.height }
            guard max(used,masks) <= DocumentLimits.documentPixelBudget else { throw ProjectError.tooLarge }
        }
        step = nil
        info.merge(job.describe()) { _,new in new }
        for r in regions {
            guard r.count == 4, r.allSatisfy({ (0...30000).contains($0) }), r[2] > 0, r[3] > 0,
                  r[0]+r[2] <= job.width, r[1]+r[3] <= job.height else { throw Problem("Region outside final canvas") }
        }
        var maskReport = [Object]()
        for (i,name) in masks.enumerated() {
            let layer = job.snapshot.manifest.layers[try job.index(name)]
            guard let mask = job.snapshot.masks[layer.id] else { throw Problem("No mask for "+name) }
            let sample = try GuidedMatte.levels(of:mask.image,width:min(512,mask.image.width),height:min(512,mask.image.height))
            let coverage = sample.reduce(0.0){ $0+Double($1) }/Double(sample.count)
            maskReport.append(["layer":name,"file":"selection-\(i).png", "coverage":coverage,
                "edgeCheck":PhotoReview.maskQuality(sample,width:min(512,mask.image.width),height:min(512,mask.image.height)),
                "width":mask.image.width,"height":mask.image.height])
            if mode == "run" {
                try await exporter.pngData(ExportRaster(image:mask.image)).write(to:dir.appendingPathComponent("selection-\(i).png"),options:.withoutOverwriting)
            }
        }
        if !maskReport.isEmpty { info["selections"] = maskReport }
        for (i,source) in sources.enumerated() {
            let layer = job.snapshot.manifest.layers[try job.index(source)]
            guard let pixels = job.snapshot.images[layer.id] else { throw Problem("sources requires pixel layers") }
            if mode == "run" {
                let image = try DeepLayer.flattened(pixels) ?? pixels.image
                let raster = ExportRaster(image:image)
                let hdr = DeepLayer.isHDR(image)
                let data = try await (hdr ? exporter.exrData(raster) : exporter.pngData(raster))
                try data.write(to:dir.appendingPathComponent("source-\(i)." + (hdr ? "exr" : "png")),options:.withoutOverwriting)
                if let mask = job.snapshot.masks[layer.id] {
                    try await exporter.pngData(ExportRaster(image:mask.image)).write(to:dir.appendingPathComponent("mask-\(i).png"),options:.withoutOverwriting)
                }
            }
        }
        if mode == "validate" { return info }
        let raster = try await exporter.render(job.snapshot)
        info["stats"] = try await job.preview(raster,side,mode == "run" ? dir.appendingPathComponent("preview.png") : nil)
        if assess, let before = info["before"] as? Object, let after = info["stats"] as? Object {
            info["quality"] = job.assessment(before,after)
        }
        guard mode == "run" else { return info }
        if assess || !review.requested.isEmpty {
            let analysis = try await review.measure(PhotoReview.sample(raster.image,side:side),writing:dir,reference:baselineImage)
            var report = review.assess(baseline,analysis,info["quality"] as? Object)
            PhotoReview.addMaskChecks(maskReport.compactMap { $0["edgeCheck"] as? Object },to:&report)
            info["quality"] = report
        }
        var outputs:Object = [:]
        for (i,r) in regions.enumerated() {
            guard let crop = raster.image.cropping(to:CGRect(x:r[0],y:r[1],width:r[2],height:r[3])) else { throw ExportError.render }
            try await exporter.pngData(ExportRaster(image:crop)).write(to:dir.appendingPathComponent("region-\(i).png"),options:.withoutOverwriting)
        }
        for format in formats {
            let ext = format == "png16" ? "png" : format == "tiff16" ? "tiff" : format
            let url = dir.appendingPathComponent((ext == format ? "result." : "result-16.") + ext)
            if format == "comp" {
                let store = ProjectStore.shared
                try await store.save(job.snapshot,to:url,quickLook:exporter.quickLookImages(job.snapshot))
                let loaded = try await store.load(from:url)
                guard loaded.manifest.layers.map(\.id) == job.snapshot.manifest.layers.map(\.id) else { throw ProjectError.invalid }
                info["projectReloaded"] = true
                continue
            }
            let data: Data
            switch format {
            case "png": data = try await exporter.pngData(raster)
            case "jpg": data = try await exporter.jpeg(raster,options:JPEGOptions(quality:quality)).data
            case "pdf": data = try await exporter.pdfData(raster)
            case "tiff": data = try await exporter.tiffData(raster).data
            case "png16": data = try await exporter.pngData(exporter.render(job.snapshot,sixteenBit:true))
            case "tiff16": data = try await exporter.tiffData(exporter.render(job.snapshot,sixteenBit:true)).data
            case "exr": data = try await exporter.exrData(exporter.render(job.snapshot,sixteenBit:true,hdr:true))
            default: throw ExportError.encode
            }
            try data.write(to:url,options:.withoutOverwriting)
            if format != "pdf" {
                outputs[format] = try PhotoReview.inspect(data,width:job.width,height:job.height,format:format)
            }
        }
        if !outputs.isEmpty { info["outputChecks"] = outputs }
        return info
    }
}
