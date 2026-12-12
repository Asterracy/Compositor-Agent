import AppKit

extension DocumentJob {
    func sessionEdit(_ op:String, _ f:Fields) throws {
        let editor = EditorSession()
        editor.document = CanvasDocument(id:snapshot.manifest.documentID,width:width,height:height,
            layers:snapshot.documentLayers,resolution:snapshot.manifest.resolution ?? 72,guides:snapshot.manifest.guides ?? [])
        if op == "turn" {
            editor.rotateCanvas(clockwise:try f.take("clockwise",true))
        } else if op == "flip" {
            editor.flipCanvas(horizontally:try f.take("horizontal",true))
        } else {
            let names: [String] = try f.has("targets") ? f.take("targets") : [f.take("target")]
            guard !names.isEmpty,Set(names).count == names.count else { throw Problem("Expected distinct targets") }
            let ids = try names.map { snapshot.manifest.layers[try index($0)].id }
            guard Set(ids).count == names.count else { throw Problem("Duplicate layer") }
            editor.selectLayers(Set(ids),primary:ids.last)
            switch op {
            case "duplicate": editor.duplicateActiveLayer()
            case "merge":
                guard editor.canMergeLayers else { throw Problem("Layers cannot be merged") }
                editor.mergeLayers()
            case "wrap": editor.groupSelectedLayers()
            case "ungroup":
                guard ids.count == 1, editor.activeLayer?.isGroup == true else { throw Problem("Expected one folder") }
                editor.ungroupLayers()
            case "copyMask":
                let source:String = try f.take("from")
                let id = snapshot.manifest.layers[try index(source)].id
                guard ids.count == 1, editor.canCopyMask(from:id,to:ids[0]) else { throw Problem("Cannot copy this mask") }
                editor.copyMask(from:id,to:ids[0])
            case "toggleMaskLink":
                guard ids.count == 1,editor.activeLayer?.mask != nil else { throw Problem("Expected one masked layer") }
                editor.toggleMaskLink(ids[0])
            default: throw Problem("Unknown command")
            }
            if ["duplicate","merge","wrap"].contains(op), f.has("name"), let id = editor.activeLayerID {
                editor.renameLayer(id,to:try f.take("name"))
            }
        }
        guard let result = editor.projectSnapshot() else { throw ProjectError.invalid }
        if ["duplicate","merge","wrap","ungroup"].contains(op),
           result.manifest.layers.map(\.id) == snapshot.manifest.layers.map(\.id) {
            throw Problem("Editor could not complete \(op)")
        }
        snapshot = result
    }

    func trim(_ f:Fields) async throws {
        let options = try TrimOptions(basedOn:f.choice("basedOn",TrimBasedOn.transparentPixels),
            top:f.take("top",true),bottom:f.take("bottom",true),left:f.take("left",true),right:f.take("right",true),
            tolerance:f.take("tolerance",UInt8(0)))
        guard let box = try await ImageTrim.calculateTrimRect(in:ImageExporter.shared.render(snapshot).image,options:options)
        else { throw TrimError.noContentToTrim }
        snapshot = try await CanvasResizer.shared.resize(snapshot,to:CanvasSizeOptions(width:Int(box.width),height:Int(box.height),
            contentOffset:CGPoint(x:-box.minX,y:-box.minY)))
    }

    func colorMask(_ source:CGImage, _ f:Fields) throws -> CGImage {
        let fuzz: Int32 = try f.take("fuzziness",Int32(40))
        let include: [[UInt8]] = try f.take("include")
        let exclude: [[UInt8]] = try f.take("exclude",[])
        guard (0...200).contains(fuzz), !include.isEmpty,include.count+exclude.count <= 64,
              (include+exclude).allSatisfy({ $0.count == 3 }) else { throw Problem("Use RGB triples and fuzziness 0..200") }
        let data = try EditorSession.colorRangeMask(ColorRangeJob(image:source,include:include.flatMap{$0},
            exclude:exclude.flatMap{$0},fuzziness:fuzz,invert:false))
        let ctx = try PixelAdjust.bitmap(width:source.width,height:source.height,mask:true)
        guard let dst = ctx.data else { throw ExportError.render }
        data.withUnsafeBytes { dst.copyMemory(from:$0.baseAddress!,byteCount:data.count) }
        guard let image = ctx.makeImage() else { throw ExportError.render }
        return try LocalMasks.soften(image,by:f.number("feather",0,0...1000))
    }
}
