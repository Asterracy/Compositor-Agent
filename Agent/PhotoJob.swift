import Foundation
import CoreGraphics
import CoreImage
import ImageIO

/// An opt-in renderer. Version 14 is a snapshot exchange format. The recipe owns the smart filters.
final class PhotoJob {
    let job:DocumentJob
    let directory:URL?
    let side:Int
    let masks:[String]
    let lutSize:Int?
    let output:PhotoSpace
    let proof:PhotoSpace?
    var review:PhotoReview
    var nodes = [Object]()
    var selections = [Object]()
    var info:Object = [:]
    var sourceURL:URL?
    let cache:PhotoCache
    let graph:PhotoGraph

    init(job:DocumentJob,options:Fields,review:PhotoReview,dir:URL?,side:Int,masks:[String],
         source:Fields,steps:[Object]) throws {
        lutSize = options.has("lutSize") ? try options.take("lutSize") : nil
        if let lutSize, !(2...65).contains(lutSize) { throw Problem("Use lutSize 2...65") }
        graph = try PhotoGraph(steps,options,source)
        cache = try PhotoCache(options,dir,graph)
        self.job=job; self.directory=dir; self.side=side; self.review=review; self.masks=masks
        guard Set(masks).count == masks.count else { throw Problem("Duplicate photo mask request") }
        output = options.has("outputICC") ? try PhotoSpace(icc:options.child("outputICC")) :
                                           try PhotoSpace(options.take("output","sRGB"))
        if options.has("proofICC") { proof = try PhotoSpace(icc:options.child("proofICC")) }
        else if options.has("proof") { proof = try PhotoSpace(options.take("proof")) }
        else { proof = nil }
        if let matrix = output.matrix { self.review.target = output.name; self.review.matrix = matrix }
        else { job.warnings.append("Custom ICC conversion uses ColorSync. Scope gamut and channel checks use sRGB.") }
        try options.finish()
    }

    func open(_ f:Fields) throws -> PhotoBuffer {
        if f.has("input") {
            let url = URL(fileURLWithPath:try f.take("input"))
            sourceURL = url
            if job.proxyLimit != nil && !RawImporter.matches(url) { throw Problem("Proxy needs a RAW file") }
            let raw = f.has("raw") ? try f.child("raw") : nil
            let frame = try PhotoBuffer.load(url,raw:raw,limit:job.proxyLimit,job:job)
            if let source = CGImageSourceCreateWithURL(url as CFURL,nil),
               let props = CGImageSourceCopyPropertiesAtIndex(source,0,nil) as? [CFString:Any] {
                info["inputProfile"] = props[kCGImagePropertyProfileName] as? String ?? "unreported"
                info["inputBits"] = props[kCGImagePropertyDepth] as? Int
            }
            return try frame.checked()
        }
        let size = try f.child("canvas")
        let frame = try PhotoBuffer(size.dimension("width"),size.dimension("height"))
        let color = try size.vector("rgba",4,-64...64,[0,0,0,0])
        guard (0...1).contains(color[3]) else { throw Problem("Alpha outside 0...1") }
        try size.finish()
        frame.withFrame { a in
            for i in 0..<frame.count {
                for j in 0..<3 { a.data[4*i+j] = color[j]*color[3] }
                a.data[4*i+3] = color[3]
            }
        }
        return frame
    }

    var assessMasks = false
    var maskChecks = [Object]()

    func saveMask(_ levels:[Float],_ name:String,_ image:PhotoBuffer,check:Fields? = nil) async throws {
        let index = masks.firstIndex(of:name)
        if !assessMasks && index==nil && check==nil { return }
        var limit:[Float]?
        var maxOutside = 0.01
        if let check {
            limit = try await mask(check.child("within"),image)
            maxOutside = try check.number("maxOutside",0.01,0...1)
            try check.finish()
        }
        var stats = PhotoReview.maskQuality(levels,width:image.w,height:image.h,limit:limit,maxOutside:maxOutside)
        stats["name"] = name
        maskChecks.append(stats)
        guard let i=index else { return }
        guard !selections.contains(where:{ $0["layer"] as? String == name }) else { throw Problem("Ambiguous mask \(name)") }
        let file = "selection-\(i).png"
        selections.append(["layer":name,"file":file,"coverage":stats["coverage"]!,
            "width":image.w,"height":image.h,"edgeCheck":stats])
        if let directory {
            let mask = try GuidedMatte.image(levels,width:image.w,height:image.h)
            try await png(mask,directory.appendingPathComponent(file))
        }
    }

    func png(_ image:CGImage,_ url:URL) async throws {
        try await ImageExporter.shared.pngData(ExportRaster(image:image)).write(to:url,options:.withoutOverwriting)
    }

    func preview(_ input:PhotoBuffer,_ name:String?) async throws -> Object {
        let k = min(1,Double(side)/Double(max(input.w,input.h)))
        let small = k==1 ? input : try input.resized(max(1,Int((Double(input.w)*k).rounded())),
                                                      max(1,Int((Double(input.h)*k).rounded())))
        let image = try small.sRGBPreview()
        if let name, let directory { try await png(image,directory.appendingPathComponent(name)) }
        return try job.stats(image)
    }

    func run(_ f:Fields,formats:[String],quality:Double,regions:[[Int]],sources:[String],
             compare:Bool,assess:Bool) async throws -> Object {
        guard sources.isEmpty else { throw Problem("Use photo masks or named graph outputs instead of source layers") }
        guard !formats.contains("pdf") else { throw Problem("Use the document renderer for PDF") }
        var fingerprint:Object = ["source":f.rest, "os":ProcessInfo.processInfo.operatingSystemVersionString,
                                  "proxy":job.proxyLimit ?? 0,"renderer":["path":CommandLine.arguments[0]]]
        if let path=f.rest["input"] as? String { fingerprint["path"] = path }
        if cache.active, let db = Bundle.main.url(forResource:"NikonZ",withExtension:"json") {
            fingerprint["calibration"] = ["path":db.path]
        }
        let sourceKey = try cache.key(fingerprint,[])
        var current:PhotoBuffer
        let warningCount = job.warnings.count
        if let (frame,notes) = try cache.get(sourceKey,id:"source") {
            guard let initial=notes["info"] as? Object, let raw=notes["raw"] as? Object,
                  let warnings=notes["warnings"] as? [String] else { throw Problem("Invalid cached source") }
            current = frame
            info = initial
            job.rawInfo = raw
            job.warnings += warnings
            if let path = f.rest["input"] as? String { sourceURL = URL(fileURLWithPath:path) }
            if let size=notes["original"] as? [Int], size.count==2 {
                try surface(size[0],size[1])
                job.originalSize=CGSize(width:size[0],height:size[1])
            }
        } else {
            current = try open(f)
            try f.finish()
        }
        if cache.active && cache.includes("source") {
            var notes:Object = ["info":info,"raw":job.rawInfo,"warnings":Array(job.warnings[warningCount...])]
            if let original = job.originalSize { notes["original"] = [Int(original.width),Int(original.height)] }
            try cache.put(current,key:sourceKey,id:"source",notes:notes)
        }
        job.blank(current.w,current.h)
        if let original = job.originalSize {
            info["proxy"] = ["original":[Int(original.width),Int(original.height)],"draft":[current.w,current.h]]
            job.warnings.append("RAW draft. Replay recipe.json for the full frame.")
        }
        var baseline:Object?
        var baselineImage:PhotoBuffer?
        assessMasks = assess || !review.requested.isEmpty
        if compare || assess {
            info["before"] = try await preview(current,compare ? "before.png" : nil)
            if assess {
                let sample = try PhotoReview.sample(current.image(),side:side)
                baselineImage = sample
                baseline = try await review.measure(sample)
            }
        }
        current = try await evaluate(current,sourceKey)
        if let lutSize { info["lut"] = try await exportCube(lutSize) }
        if cache.active { info["cache"] = cache.summary }
        try cache.finish()
        info["graph"] = ["output":graph.output,"version":graph.version,"revisions":graph.revisions]
        AgentMain.step = nil
        guard selections.count == masks.count else { throw Problem("Missing named photo mask") }
        for r in regions { _ = try current.region(r) }
        info["ok"] = true
        info["agentVersion"] = "2.0"
        info["engine"] = "Compositor Photo"
        info["projectFormat"] = ProjectManifest.current
        info["photo"] = ["working":"extendedLinearDisplayP3","bits":32,"float":true,"output":output.name]
        info["nodes"] = nodes
        info["width"] = current.w
        info["height"] = current.h
        if !selections.isEmpty { info["selections"] = selections }
        if !job.detections.isEmpty { info["faceChecks"] = job.detections }
        if !job.rawInfo.isEmpty { info["asShot"] = job.rawInfo }
        if let directory {
            let stats = try await preview(current,"preview.png")
            info["stats"] = stats
            let sample = try PhotoReview.sample(current.image(),side:side)
            if assessMasks || !maskChecks.isEmpty {
                let analysis = try await review.measure(sample,writing:directory,reference:baselineImage)
                let basic = (info["before"] as? Object).map { job.assessment($0,stats) }
                var report = review.assess(baseline,analysis,basic)
                PhotoReview.addMaskChecks(maskChecks,to:&report)
                info["quality"] = report
            }
            if let proof {
                let simulated = try PhotoBuffer(proof.convert(sample,bits:16))
                try await png(simulated.sRGBPreview(),directory.appendingPathComponent("proof.png"))
                info["proof"] = proof.name
            }
            for (i,r) in regions.enumerated() {
                try await png(PhotoBuffer(current.region(r)).sRGBPreview(),directory.appendingPathComponent("region-\(i).png"))
            }
            let checks = try await export(current,formats,quality,directory)
            info["outputChecks"] = checks
            let flags = PhotoReview.outputFlags(checks)
            if !flags.isEmpty {
                job.warnings.append(contentsOf:flags)
                if var quality = info["quality"] as? Object {
                    quality["flags"] = (quality["flags"] as? [String] ?? [])+flags
                    info["quality"] = quality
                }
            }
        }
        info["warnings"] = job.warnings
        return info
    }

    func export(_ image:PhotoBuffer, _ formats:[String], _ quality:Double, _ directory:URL) async throws -> Object {
        var checks:Object = [:]
        for format in formats {
            let suffix = format.hasSuffix("16") ? "-16."+String(format.dropLast(2)) : "."+format
            let url = directory.appendingPathComponent("result"+suffix)
            if format == "comp" {
                let srgb = try PhotoSpace("sRGB").convert(image,bits:16)
                job.blank(image.w,image.h)
                job.add(try asset(srgb,"Photo"),name:"Photo")
                let store = ProjectStore.shared
                try await store.save(job.snapshot,to:url,quickLook:ImageExporter.shared.quickLookImages(job.snapshot))
                let reopened = try await store.load(from:url)
                guard reopened.manifest.layers.first?.id == job.snapshot.manifest.layers.first?.id else { throw ProjectError.invalid }
                info["projectReloaded"] = true
                job.warnings.append("The v14 .comp contains one sRGB 16-bit snapshot. Keep recipe.json and inputs for float edits.")
            } else if format == "exr" {
                let ok = image.withFrame { cp_exr($0,url.path) }
                guard ok==1, let input = CGImageSourceCreateWithURL(url as CFURL,nil),
                      let props = CGImageSourceCopyPropertiesAtIndex(input,0,nil) as? [CFString:Any],
                      props[kCGImagePropertyPixelWidth] as? Int == image.w,
                      props[kCGImagePropertyPixelHeight] as? Int == image.h else { throw ExportError.encode }
                checks[format] = ["bits":32,"float":true,"profile":"linear Display P3 chromaticities"]
            } else {
                checks[format] = try autoreleasepool {
                    let data = try output.encode(image,format,quality)
                    let report = try PhotoReview.inspect(data,width:image.w,height:image.h,format:format,expected:output)
                    try data.write(to:url,options:.withoutOverwriting)
                    return report
                }
            }
        }
        return checks
    }
}
