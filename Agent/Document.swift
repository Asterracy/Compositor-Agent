import AppKit
import CoreImage
import Foundation

func surface(_ width: Int, _ height: Int) throws {
    guard (1...DocumentLimits.maxSide).contains(width), (1...DocumentLimits.maxSide).contains(height),
          width * height <= DocumentLimits.maxSurfacePixels else { throw ProjectError.tooLarge }
}

func asset(_ image: CGImage, _ name: String) throws -> ImportedImage {
    if DeepLayer.isHDR(image) { return try DeepLayer.wideAsset(image, name: name) }
    if image.bitsPerComponent == 16 { return try DeepLayer.asset(image, name: name) }
    return ImportedImage(image: image, thumbnail: try PixelAdjust.thumbnail(of: image), name: name)
}

final class DocumentJob {
    var snapshot: ProjectSnapshot
    var warnings: [String] = []
    var rawInfo: Object = [:]
    var detections:[Object] = []
    var proxyLimit: Int?
    var originalSize: CGSize?
    var width: Int { snapshot.manifest.width }
    var height: Int { snapshot.manifest.height }
    var canvas: CGSize { CGSize(width: width, height: height) }
    init() {
        snapshot = ProjectSnapshot(manifest: ProjectManifest(documentID: UUID(), width: 1, height: 1,
                                                           activeLayerID: nil, layers: []), images: [:])
    }
    func loadImage(_ path: String, raw: Fields? = nil, limit: Int? = nil) async throws -> ImportedImage {
        let url = URL(fileURLWithPath: path)
        if url.pathExtension.lowercased() == "svg", raw == nil {
            return try await ImageImporter.shared.decodeSVG(url,fitting:nil)
        }
        if RawImporter.matches(url) {
            guard var settings = RawImporter.asShot(url) else { throw Problem("RAW decoder unavailable for this file") }
            rawInfo = ["temperature": settings.temperature, "tint": settings.tint,
                       "supportsNoiseReduction": settings.supportsNoiseReduction,
                       "supportsLensCorrection": settings.supportsLensCorrection,
                       "supportsHighlightRecovery": settings.supportsHighlightRecovery]
            if let raw {
                settings.exposure = Float(try raw.number("exposure", 0, -5...5))
                settings.temperature = Float(try raw.number("temperature", Double(settings.temperature), 1000...50000))
                settings.tint = Float(try raw.number("tint", Double(settings.tint), -200...200))
                settings.boost = Float(try raw.number("boost", 1, 0...1))
                if settings.supportsNoiseReduction { settings.noiseReduction = Float(try raw.number("noiseReduction",Double(settings.noiseReduction),0...1)) }
                if settings.supportsLensCorrection { settings.lensCorrection = try raw.take("lensCorrection",settings.lensCorrection) }
                if settings.supportsHighlightRecovery { settings.highlightRecovery = try raw.take("highlightRecovery",settings.highlightRecovery) }
                try raw.finish()
            }
            // Some valid DNGs have no ImageIO thumbnail or image properties.
            // Ask the same decoder that will develop the source for its native grid.
            var dimensions = RawImporter.pixelSize(url)
            if (dimensions == nil || (limit != nil && url.pathExtension.lowercased() == "dng")),
               let native = CIRAWFilter(imageURL: url)?.nativeSize,
               let w = Int(exactly: native.width), let h = Int(exactly: native.height), w > 0, h > 0 {
                dimensions = (w, h)
            }
            if let size = dimensions { try surface(size.width,size.height) }
            if let limit {
                guard let size = dimensions else { throw Problem("Cannot read RAW dimensions") }
                let draft = try RawImporter.develop(url,settings:settings,limit:CGFloat(limit))
                let tall = draft.height > draft.width
                let major = max(size.width,size.height), minor = min(size.width,size.height)
                originalSize = CGSize(width:tall ? minor : major,height:tall ? major : minor)
                let ratio = min(1,Double(limit)/Double(max(draft.width,draft.height)))
                let scaled = try await ImageExporter.shared.resized(ExportRaster(image:draft),
                    width:max(1,Int((Double(draft.width)*ratio).rounded())),height:max(1,Int((Double(draft.height)*ratio).rounded())))
                return try asset(scaled.image,url.lastPathComponent)
            }
            let image = try RawImporter.develop(url, settings: settings, sixteenBit: true)
            return try asset(image, url.lastPathComponent)
        }
        guard raw == nil else { throw Problem("raw controls require a camera RAW input") }
        return try await ImageImporter.shared.decode(url)
    }
    func open(_ f: Fields) async throws {
        if f.has("input") {
            let input: String = try f.take("input")
            let url = URL(fileURLWithPath: input)
            if proxyLimit != nil && !RawImporter.matches(url) { throw Problem("proxy requires RAW input") }
            switch url.pathExtension.lowercased() {
            case "comp": snapshot = try await ProjectStore.shared.load(from: url)
            case "psd","psb":
                let psd = try await ImageImporter.shared.loadPhotoshop(url)
                if psd.layers.isEmpty {
                    let image = try await ImageImporter.shared.decode(url,flattenedPhotoshop:true)
                    blank(image.image.width,image.image.height)
                    add(image,name:"Base")
                    warnings.append("No PSD layer records. Loaded the flattened composite.")
                    break
                }
                let doc = try PSDDocumentBuilder.makeImport(psd)
                warnings += doc.conversions.map { "\($0.layerName): \($0.message)" }
                snapshot = ProjectSnapshot(manifest: ProjectManifest(resolution: doc.resolution, documentID: UUID(),
                    width: doc.width, height: doc.height, activeLayerID: doc.layers.last?.id, layers: []), images: [:])
                for layer in doc.layers {
                    snapshot.images[layer.id] = layer.asset
                    snapshot.masks[layer.id] = layer.mask?.asset
                    snapshot.manifest.layers.append(ProjectLayerRecord(id: layer.id, name: layer.name, isVisible: layer.isVisible,
                        transform: layer.transform, imageFile: layer.asset?.file(for: layer.id), parentID: layer.parentID,
                        isGroup: layer.isGroup, opacity: layer.opacity, blendMode: layer.blendMode,
                        maskFile: layer.mask == nil ? nil : "\(layer.id.uuidString).mask.png", maskEnabled: layer.mask?.isEnabled,
                        maskSourceID: layer.maskSourceID, adjustment: layer.adjustment, maskPlacement: layer.mask?.placement,
                        maskLinked: layer.mask?.isLinked, shape: layer.liveShape?.style, effects: layer.effects, text: layer.liveText?.style))
                }
            default:
                let image = try await loadImage(input, raw: f.has("raw") ? f.child("raw") : nil,limit:proxyLimit)
                blank(image.image.width, image.image.height)
                add(image, name: "Base")
            }
        } else {
            let size = try f.child("canvas")
            blank(try size.dimension("width"), try size.dimension("height"))
            try size.finish()
        }
        try surface(width,height)
        snapshot.manifest.version = ProjectManifest.current
        try await ProjectStore.shared.validate(snapshot.manifest)
    }
    func blank(_ w: Int, _ h: Int) {
        snapshot = ProjectSnapshot(manifest: ProjectManifest(documentID: UUID(), width: w, height: h,
            activeLayerID: nil, layers: []), images: [:])
    }
    func add(_ image: ImportedImage?, name: String, adjustment: LayerAdjustment? = nil,
             text: LayerTextStyle? = nil, shape: LayerShapeStyle? = nil, group: Bool = false) {
        let id = UUID()
        let size = image.map { CGSize(width: $0.image.width, height: $0.image.height) } ?? canvas
        snapshot.manifest.layers.append(ProjectLayerRecord(id: id, name: name, isVisible: true,
            transform: LayerTransform(origin: .zero, size: size), imageFile: image?.file(for: id),
            isGroup: group, adjustment: adjustment, shape: shape, text: text))
        snapshot.images[id] = image
        snapshot.manifest.activeLayerID = id
    }
    func index(_ selector: String?) throws -> Int {
        let matches = snapshot.manifest.layers.indices.filter { i in
            let layer = snapshot.manifest.layers[i]
            guard let selector else { return layer.id == snapshot.manifest.activeLayerID }
            return layer.id == UUID(uuidString: selector) || layer.name == selector
        }
        guard matches.count == 1 else { throw Problem("Expected one layer for '\(selector ?? "active")', found \(matches.count). Inspect names and UUIDs") }
        return matches[0]
    }
    func mask(_ f: Fields, _ layer: ProjectLayerRecord, on supplied:CGImage? = nil) async throws -> CGImage {
        let image = supplied ?? snapshot.images[layer.id]?.image
        let w = image?.width ?? width, h = image?.height ?? height
        let result: CGImage
        let kind = try f.take("kind","ellipse")
        if PhotoRange.kinds.contains(kind) {
            let base:CGImage
            if let image { base = image }
            else if layer.adjustment != nil {
                var under = snapshot
                let i = try index(layer.id.uuidString)
                for j in i..<under.manifest.layers.count { under.manifest.layers[j].isVisible = false }
                base = try await ImageExporter.shared.render(under,sixteenBit:true).image
            } else { throw Problem("Range masks require pixels or an adjustment") }
            f.rest["kind"] = kind
            let levels = try await PhotoRange.make(f,on:PhotoBuffer(base)) { child in
                try await self.mask(child,layer,on:base)
            }
            return try GuidedMatte.image(levels,width:w,height:h)
        }
        switch kind {
        case "colorRange","subject","face","skin","sky","person","wand","object","portrait":
            let source: CGImage
            if let image { source = image }
            else if layer.adjustment != nil {
                var base = snapshot
                guard let i = base.manifest.layers.firstIndex(where:{ $0.id == layer.id }) else { throw ProjectError.invalid }
                base.manifest.layers[i].isVisible = false
                source = try await ImageExporter.shared.render(base).image
            } else { throw Problem("subject mask requires a pixel or adjustment layer") }
            if kind == "portrait" {
                result = try await Portrait.make(source,fields:f,job:self)
            } else if kind == "colorRange" {
                result = try colorMask(source,f)
            } else if kind == "subject" {
                var settings = FilterSettings()
                if try f.take("advanced",false) {
                    settings.backgroundQuality = .advanced
                    settings.refineEdges = try f.number("refine",12,0...40)
                    settings.shiftEdge = try f.number("shift",0,-10...10)
                    settings.matteContrast = try f.number("contrast",25,0...100)
                }
                result = try SubjectRemoval.subjectMask(source,under:nil,settings:settings)
            } else if kind == "wand" || kind == "object" {
                let point = try f.point("at")
                guard CGRect(x:0,y:0,width:w,height:h).contains(point) else { throw Problem("Point outside layer") }
                let path: CGPath?
                if kind == "wand" {
                    var opts = WandSettings()
                    opts.tolerance = try f.take("tolerance",32)
                    guard (0...255).contains(opts.tolerance) else { throw Problem("Invalid tolerance") }
                    opts.contiguous = try f.take("contiguous",true)
                    path = try MagicWand.select(in:source,at:point,settings:opts)
                } else {
                    path = try ObjectSelection.select(in:source,at:point,edgeOffset:0,smoothEdges:true)
                }
                guard let path else { throw Problem("No selection at point") }
                result = try DocumentSelection(path:path,feather:f.number("feather",0,0...1000)).coverage(width:w,height:h)
            } else {
                if kind == "sky" { warnings.append("Sky uses top-connected blue or neutral areas. Check horizon and bright objects.") }
                if kind == "skin" { warnings.append("Skin is estimated from detected face landmarks and cheek color. Check mask edges.") }
                result = try await LocalMasks.make(kind,image:source,fields:f,job:self)
            }
        case "file":
            let input = try await loadImage(f.take("path")).image
            let ctx = try BrushRaster.context(width: w,height: h,mask: true)
            let rect = CGRect(x: 0,y: 0,width: w,height: h)
            ctx.setFillColor(gray: 0, alpha: 1)
            ctx.fill(rect)
            BrushRaster.draw(input, in: rect, mask: false, context: ctx)
            guard let out = ctx.makeImage() else { throw ExportError.render }
            result = out
        default:
            f.rest["kind"] = kind
            result = try f.region(w,h).coverage(width: w,height: h)
        }
        let invert = try f.take("invert",false)
        try f.finish()
        if invert { return try PixelInvert.run(.init(image: result,isMask: true,pixelToDocument: .identity,selection: nil)) }
        return result
    }
    func process(_ op: String, _ f: Fields) async throws {
        switch op {
        case "turn","flip","duplicate","wrap","ungroup","merge","copyMask","toggleMaskLink":
            try sessionEdit(op,f)
            return
        case "trim":
            try await trim(f)
            return
        case "autoLevels":
            let mode = try f.choice("mode",LevelsAuto.contrast)
            let image = try await ImageExporter.shared.render(snapshot).image
            let hist = try LevelsFilter.histogram(LevelsJob(image:image,settings:LevelsSettings(),selection:nil,mapping:.identity))
            var a = LayerAdjustment(kind:.levels)
            a.levels = mode.settings(histogram:hist)
            add(nil,name:try f.take("name","Auto Levels"),adjustment:a)
        case "brush","erase","clone","spot","blurBrush","liquify","smudge","gradientFill","distort",
             "vignette","bloom","tonalContrast","progressiveBlur","lens","dither","scanlines":
            try await retouch(op,f)
        case "crop","resize":
            let w = try f.dimension("width"), h = try f.dimension("height")
            try surface(w,h)
            if op == "crop" {
                let x = try f.number("x",0), y = try f.number("y",0)
                snapshot = try await CanvasResizer.shared.resize(snapshot, to: CanvasSizeOptions(width: w,height: h,
                    contentOffset: CGPoint(x: -x,y: -y)))
            } else {
                warnings.append("Resize resamples layer pixels and rasterizes live text and shapes.")
                snapshot = try await ImageResizer.shared.resize(snapshot, to: ImageSizeOptions(width: w, height: h,
                    resolution: snapshot.manifest.resolution ?? 72))
            }
            return
        case "move":
            let target: String = try f.take("target")
            let i = try index(target)
            let above = f.has("above")
            let anchor: String = try f.take(above ? "above" : "below")
            let j = try index(anchor)
            let layers = snapshot.manifest.layers
            guard i != j, layers[i].parentID == layers[j].parentID else { throw Problem("move requires two different siblings") }
            let moved = snapshot.manifest.layers.remove(at: i)
            snapshot.manifest.layers.insert(moved, at: j - (i < j ? 1 : 0) + (above ? 1 : 0))
            snapshot.manifest.activeLayerID = moved.id
            return
        case "set","remove","select","replace":
            let target: String = try f.take("target")
            let i = try index(target)
            let id = snapshot.manifest.layers[i].id
            if op == "remove" {
                guard !snapshot.manifest.layers.contains(where: { $0.parentID == id || $0.maskSourceID == id }) else {
                    throw Problem("Layer still has children or clipping dependents")
                }
                snapshot.manifest.layers.remove(at: i)
                snapshot.images[id] = nil
                snapshot.masks[id] = nil
                snapshot.manifest.activeLayerID = snapshot.manifest.layers.last?.id
                return
            }
            snapshot.manifest.activeLayerID = id
            if op == "select" { return }
            if op == "replace" {
                guard snapshot.manifest.layers[i].adjustment != nil else { throw Problem("replace requires an adjustment layer") }
                snapshot.manifest.layers[i].adjustment = try f.adjustment(f.take("kind"))
            }
        case "group": add(nil,name: try f.take("name"), group: true)
        case "place":
            let image = try await loadImage(f.take("path"))
            add(image, name: try f.take("name",image.name))
        case "shape":
            let w = try f.dimension("width", width), h = try f.dimension("height", height)
            try surface(w,h)
            let kind: ShapeKind = try f.take("kind",ShapeKind.rectangle)
            let line: CGFloat? = kind == .line ? try f.number("lineWidth",1,1...2000) : nil
            let smoothing = try f.take("smoothing",false)
            let c = try f.color("color","#ffffff"), radius = try f.number("radius",0,0...30000)
            let style = LayerShapeStyle(kind: kind,red: c.red,green: c.green,blue: c.blue,cornerRadius: radius,smoothing:smoothing,lineWidth:line)
            let image = try EditorSession.shapeImage(kind,size: CGSize(width: w,height: h),color: c,cornerRadius: radius,smoothing:smoothing,lineWidth:line ?? 0)
            add(try asset(image,"Shape"),name: try f.take("name",kind.rawValue),shape: style)
        case "text":
            let color = try f.color("color","#ffffff")
            var t = LayerTextStyle(content: try f.take("content"),fontName: try f.take("font","Helvetica"),
                fontSize: try f.number("size",48,1...2000),red: color.red,green: color.green,blue: color.blue,
                alignment: try f.take("align", TextAlignment.left),tracking: try f.number("tracking",0),leading: try f.number("leading",0))
            if f.has("width") { t.boxSize = CGSize(width: try f.dimension("width"),height: try f.dimension("height")) }
            guard NSFont(name: t.fontName, size: t.fontSize) != nil else { throw Problem("Unknown font '\(t.fontName)'") }
            add(try asset(EditorSession.textImage(t),"Text"),name: try f.take("name","Text"),text: t)
        case let kind where PhotoBuffer.grades.contains(kind):
            let raster = try await ImageExporter.shared.render(snapshot,sixteenBit:true)
            let work = try PhotoBuffer(raster.image)
            try work.grade(op,f)
            let result = try DeepLayer.image(work.image())
            add(try asset(result,op),name:try f.take("name",op))
        case "camera","heal","stamp":
            if op == "camera", try f.take("autoBalance",false) {
                let input = try await ImageExporter.shared.render(snapshot).image
                guard !f.has("temperature"), !f.has("tint"), let pair = CameraRawSettings.autoBalance(of:input)
                    else { throw Problem("Auto balance needs opaque content and no manual temperature/tint") }
                f.rest["temperature"] = pair.temperature
                f.rest["tint"] = pair.tint
            }
            if op == "camera", try f.take("deep",false) {
                let settings = try f.camera()
                let base = try await ImageExporter.shared.render(snapshot,sixteenBit:true).image
                let result = try DeepLayer.run(base,mixesChannels:true) { try settings.apply($0) }
                add(try asset(result,op),name: try f.take("name",op))
                warnings.append("Camera uses Compositor’s interpolated 16-bit SDR composite. Earlier layers are retained.")
                break
            }
            let source = try await ImageExporter.shared.render(snapshot).image
            let image: CGImage
            if op == "camera" {
                image = try f.camera().apply(source)
            } else if op == "heal" {
                let region = try f.child("region")
                let clip = try region.region(width,height).clip(canvas: canvas)
                try region.finish()
                image = try ContentFill.run(FilterJob(kind: .contentAwareFill,image: source,settings: FilterSettings(),
                    scale: 1,selection: clip,mapping: .identity,seed: try f.take("seed",UInt32(0))))
            } else { image = source }
            warnings.append("\(op) creates an 8-bit composite layer. Earlier edits are retained underneath.")
            add(try asset(image,op),name: try f.take("name",op))
        default:
            let adjustment = try f.adjustment(op)
            add(nil,name: try f.take("name",adjustment.kind.rawValue),adjustment: adjustment)
        }
        let i = try index(nil)
        var layer = snapshot.manifest.layers[i]
        if f.has("name") { layer.name = try f.take("name") }
        if f.has("opacity") { layer.opacity = try f.number("opacity",nil,0...1) }
        if f.has("visible") { layer.isVisible = try f.take("visible") }
        if f.has("blend") {
            guard layer.adjustment == nil && layer.isGroup != true else { throw Problem("blend requires an image layer") }
            layer.blendMode = try f.take("blend",LayerBlendMode.normal)
        }
        if f.has("effects") {
            guard layer.imageFile != nil else { throw Problem("Effects require a pixel, shape or text layer") }
            layer.effects = try f.child("effects").effects()
        }
        if f.has("clipTo") {
            let name: String = try f.take("clipTo")
            layer.maskSourceID = name.isEmpty ? nil : try snapshot.manifest.layers[index(name)].id
        }
        if f.has("parent") {
            let parent: String = try f.take("parent")
            layer.parentID = parent.isEmpty ? nil : try snapshot.manifest.layers[index(parent)].id
        }
        if layer.imageFile != nil {
            let old = layer.transform
            layer.transform.origin.x = try f.number("x",old.origin.x)
            layer.transform.origin.y = try f.number("y",old.origin.y)
            layer.transform.size.width = try f.number("w",old.size.width,1...300000)
            layer.transform.size.height = try f.number("h",old.size.height,1...300000)
            layer.transform.rotation = try f.number("rotation",old.rotation)
            layer.transform.flipX = try f.take("flipX",old.flipX)
            layer.transform.flipY = try f.take("flipY",old.flipY)
            if old != layer.transform, let mask = snapshot.mask(for: layer) {
                layer.maskPlacement = mask.placement(movingLayer: old, to: layer.transform)
            }
        }
        if f.has("mask") {
            let spec = try f.child("mask")
            if spec.rest["kind"] as? String == "clear" {
                _ = try spec.take("kind","clear")
                try spec.finish()
                snapshot.masks[layer.id] = nil
                layer.maskFile = nil
                layer.maskEnabled = nil
            } else {
                let combine = try spec.take("combine","replace")
                var next = try await mask(spec,layer)
                if combine != "replace" {
                    guard let old = snapshot.masks[layer.id]?.image, layer.maskPlacement == nil,
                          old.width == next.width, old.height == next.height else { throw Problem("Mask combination needs an existing matching grid") }
                    let ctx = try PixelAdjust.bitmap(width:next.width,height:next.height,mask:true)
                    let rect = CGRect(x:0,y:0,width:next.width,height:next.height)
                    ctx.draw(old,in:rect)
                    switch combine {
                    case "union": ctx.setBlendMode(.lighten)
                    case "intersect": ctx.setBlendMode(.multiply)
                    case "subtract":
                        next = try PixelInvert.run(.init(image:next,isMask:true,pixelToDocument:.identity,selection:nil))
                        ctx.setBlendMode(.multiply)
                    default: throw Problem("Unknown mask combine mode")
                    }
                    ctx.draw(next,in:rect)
                    guard let merged = ctx.makeImage() else { throw ExportError.render }
                    next = merged
                }
                snapshot.masks[layer.id] = try LayerMask.asset(from:next)
                layer.maskFile = "\(layer.id.uuidString).mask.png"
                layer.maskEnabled = true
            }
            layer.maskPlacement = nil
            layer.maskLinked = nil
        }
        if f.has("blendIf") {
            let gate = try await blendMask(f.child("blendIf"),layer,at:i)
            var result = gate
            if let mask = snapshot.masks[layer.id]?.image {
                guard layer.maskPlacement == nil, layer.maskEnabled != false,
                      mask.width == gate.width, mask.height == gate.height else {
                    throw Problem("Blend If needs an enabled mask on the same grid")
                }
                var a = try GuidedMatte.levels(of:gate,width:gate.width,height:gate.height)
                let b = try GuidedMatte.levels(of:mask,width:mask.width,height:mask.height)
                cp_combine(&a,b,b.count,1)
                result = try GuidedMatte.image(a,width:gate.width,height:gate.height)
            }
            snapshot.masks[layer.id] = try LayerMask.asset(from:result)
            layer.maskFile = "\(layer.id.uuidString).mask.png"
            layer.maskEnabled = true
        }
        if f.has("maskEnabled") { layer.maskEnabled = try f.take("maskEnabled",true) }
        snapshot.manifest.layers[i] = layer
    }
}
