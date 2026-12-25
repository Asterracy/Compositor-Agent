import Foundation
import CryptoKit
import CoreGraphics

/// Topological order is the recipe order. Forward references are errors,
/// so cycles and dangling edges are rejected before opening any image.
struct PhotoGraph {
    struct Node {
        let id:String
        let input:String
        let other:String?
        let enabled:Bool
        let item:Object
    }

    var nodes = [Node]()
    var remaining = [String:Int]()
    var output:String
    var version:Int
    let revisions:Int

    static func patch(_ base:Object, _ changes:Object) -> Object {
        var result = base
        for (key,value) in changes {
            if value is NSNull { result[key] = nil }
            else if let nested=value as? Object, let current=base[key] as? Object {
                result[key] = patch(current,nested)
            } else { result[key] = value }
        }
        return result
    }

    init(_ steps:[Object], _ options:Fields, _ source:Fields) throws {
        var items = steps
        var ids = [String:Int]()
        for (index,item) in steps.enumerated() {
            let id = try Fields(item).take("id","node-\(index+1)")
            guard id != "source", !id.isEmpty, id.utf8.count<=128, ids[id]==nil else {
                throw Problem("Invalid or duplicate node id: \(id)")
            }
            ids[id] = index
        }
        let history = options.has("history") ? try options.objects("history",0...256) : []
        revisions = history.count
        version = try options.take("version",history.count)
        guard (0...revisions).contains(version) else { throw Problem("Photo version outside history") }
        for (i,item) in history.enumerated() {
            let rev = Fields(item)
            let node:String = try rev.take("node")
            let change = try rev.child("changes").rest
            try rev.finish()
            if node == "source" {
                guard Set(change.keys)==["raw"], change["raw"] is Object || change["raw"] is NSNull else {
                    throw Problem("Source revisions change raw settings only")
                }
                if i<version { source.rest = Self.patch(source.rest,change) }
            } else {
                guard let index = ids[node], change["id"] == nil, change["op"] == nil, !change.isEmpty else {
                    throw Problem("Revision must reference a node and keep its id and op")
                }
                if i<version { items[index] = Self.patch(items[index],change) }
            }
        }
        var last = "source"
        for (i,item) in items.enumerated() {
            let f = Fields(item)
            let id = try f.take("id","node-\(i+1)")
            let input = try f.take("inputNode",last)
            let other:String?
            if item["op"] as? String == "mix" { other = try f.take("with") }
            else if item["op"] as? String == "repair",f.has("sampleNode") { other = try f.take("sampleNode") }
            else { other = nil }
            let enabled = try f.take("enabled",true)
            guard let op = item["op"] as? String, !op.isEmpty else { throw Problem("Missing photo op") }
            for ref in [input, other].compactMap({ $0 }) {
                guard ref == "source" || (ids[ref] ?? i)<i else { throw Problem("Missing or forward input \(ref) at \(id)") }
                remaining[ref,default:0] += 1
            }
            f.rest["name"] = f.rest["name"] ?? id
            nodes.append(Node(id:id,input:input,other:other,enabled:enabled,item:f.rest))
            last = id
        }
        output = try options.take("outputNode",last)
        guard output=="source" || ids[output] != nil else { throw Problem("Unknown output node") }
        remaining[output,default:0] += 1
    }
}

/// A local cache is explicit input/output, never shared between installations.
/// One file contains independently checksummed float rasters. No paths in the file are followed.
final class PhotoCache {
    private var input:Data?
    private var writer:FileHandle?
    private var slots:[Data:Range<Int>] = [:]
    private var budget:Int
    private var written=0
    private var hits = [String]()
    private var fingerprints:[String:Data] = [:]
    private var stored = [String]()
    private let chosen:Set<String>?
    private let magic = Data("CAPHOTO2".utf8)
    func includes(_ id:String) -> Bool { chosen?.contains(id) ?? (id != "source") }
    var active:Bool { input != nil || writer != nil }
    var summary:Object { ["hits":hits,"stored":stored,"bytes":written,"limit":budget] }

    init(_ options:Fields,_ dir:URL?,_ graph:PhotoGraph) throws {
        if options.has("cacheNodes") {
            let ids:[String] = try options.take("cacheNodes")
            let requested = Set(ids)
            guard !ids.isEmpty, ids.count == requested.count, requested.isSubset(of:Set(graph.nodes.map(\.id)+["source"])) else {
                throw Problem("Use unique node ids in cacheNodes")
            }
            chosen = requested
        } else { chosen = nil }
        let mb = try options.take("cacheMB",0)
        guard (0...4096).contains(mb) else { throw Problem("cacheMB must be 0...4096") }
        budget = mb*1024*1024
        if options.has("cacheFrom") {
            let f = try options.child("cacheFrom")
            let file = URL(fileURLWithPath:try f.take("path"))
            try f.finish()
            let bytes = try file.resourceValues(forKeys:[.fileSizeKey]).fileSize ?? 0
            guard bytes>=8, bytes<=4096*1024*1024 else { throw Problem("Invalid cache size") }
            let data = try Data(contentsOf:file,options:.mappedIfSafe)
            guard data.starts(with:magic) else { throw Problem("Unknown photo cache format") }
            var p = 8
            while p<data.count {
                guard data.count-p>=76, slots.count<257 else { throw Problem("Truncated or oversized photo cache") }
                let key = data.subdata(in:p..<(p+32))
                let (w,h) = Self.dimensions(data,p+32)
                try surface(w,h)
                let metadata = Self.length(data,p+40)
                let end = p+76+metadata+w*h*16
                guard metadata<=4*1024*1024, end<=data.count, slots[key]==nil else { throw Problem("Invalid cache record") }
                slots[key] = (p+32)..<end
                p=end
            }
            input = data
        }
        if budget>0, let dir {
            let file = dir.appendingPathComponent("photo.cache")
            try magic.write(to:file,options:.withoutOverwriting)
            writer = try FileHandle(forWritingTo:file)
            try writer?.seekToEnd()
            written=8
        }
    }
    static func length(_ data:Data,_ p:Int) -> Int {
        data.withUnsafeBytes { (bytes:UnsafeRawBufferPointer) in
            Int(bytes.loadUnaligned(fromByteOffset:p,as:UInt32.self))
        }
    }
    static func dimensions(_ data:Data,_ p:Int) -> (Int,Int) {
        data.withUnsafeBytes { (bytes:UnsafeRawBufferPointer) in
            (Int(bytes.loadUnaligned(fromByteOffset:p,as:UInt32.self)),
             Int(bytes.loadUnaligned(fromByteOffset:p+4,as:UInt32.self)))
        }
    }
    func finish() throws { try writer?.close() }

    func key(_ fields:Object,_ parents:[Data]) throws -> Data {
        if !active { return Data() }
        var h = SHA256()
        for digest in parents { h.update(data:digest) }
        h.update(data:try JSONSerialization.data(withJSONObject:fields,options:[.sortedKeys,.withoutEscapingSlashes]))
        var paths = Set<String>()
        func collect(_ item:Any) {
            if let object = item as? Object {
                if let path = object["path"] as? String { paths.insert(path) }
                for value in object.values { collect(value) }
            } else if let items = item as? [Any] { items.forEach(collect) }
        }
        collect(fields)
        for path in paths.sorted() {
            if fingerprints[path]==nil {
                var fileHash = SHA256()
                let handle = try FileHandle(forReadingFrom:URL(fileURLWithPath:path))
                defer { try? handle.close() }
                while let chunk = try handle.read(upToCount:1024*1024), !chunk.isEmpty { fileHash.update(data:chunk) }
                fingerprints[path] = Data(fileHash.finalize())
            }
            h.update(data:fingerprints[path]!)
        }
        return Data(h.finalize())
    }

    func get(_ key:Data, id:String) throws -> (PhotoBuffer,Object)? {
        guard let data=input, includes(id), let r=slots[key] else { return nil }
        let p = r.lowerBound, (w,h) = Self.dimensions(data,p)
        let split = p+44+Self.length(data,p+8)
        let result = try PhotoBuffer(w,h)
        try data.withUnsafeBytes { (raw:UnsafeRawBufferPointer) in
            var hash = SHA256()
            hash.update(data:key)
            hash.update(data:data[p..<(p+12)])
            hash.update(bufferPointer:UnsafeRawBufferPointer(rebasing:raw[(p+44)..<r.upperBound]))
            guard Data(hash.finalize()) == data[(p+12)..<(p+44)] else { throw Problem("Damaged photo cache") }
            memcpy(result.bitmap.data!,raw.baseAddress!.advanced(by:split),w*h*16)
        }
        guard let notes = try JSONSerialization.jsonObject(with:data[(p+44)..<split]) as? Object else {
            throw Problem("Invalid photo cache metadata")
        }
        hits.append(id)
        return (try result.checked(),notes)
    }

    func put(_ frame:PhotoBuffer, key:Data, id:String, notes:Object) throws {
        guard let writer, includes(id), written+76+frame.count*16<=budget else { return }
        let meta = try JSONSerialization.data(withJSONObject:notes,options:[.sortedKeys,.withoutEscapingSlashes])
        let bytes = 76+meta.count+frame.count*16
        guard meta.count<=4*1024*1024, written+bytes<=budget else { return }
        let header = [UInt32(frame.w),UInt32(frame.h),UInt32(meta.count)].withUnsafeBytes { Data($0) }
        try withExtendedLifetime(frame) {
            let pixels = Data(bytesNoCopy:frame.bitmap.data!,count:frame.count*16,deallocator:.none)
            var h = SHA256()
            h.update(data:key); h.update(data:header); h.update(data:meta); h.update(data:pixels)
            try writer.write(contentsOf:key+header+Data(h.finalize()))
            try writer.write(contentsOf:meta)
            try writer.write(contentsOf:pixels)
            written += bytes
            stored.append(id)
        }
    }
}

extension PhotoJob {
    func evaluate(_ source:PhotoBuffer,_ sourceKey:Data) async throws -> PhotoBuffer {
        var frames = ["source":source]
        var keys = ["source":sourceKey]
        var remaining = graph.remaining
        func take(_ id:String,mutable:Bool) throws -> PhotoBuffer {
            guard let frame = frames[id] else { throw Problem("Missing graph input") }
            remaining[id,default:0] -= 1
            if remaining[id]==0 { frames[id] = nil; return frame }
            return mutable ? try frame.copy() : frame
        }
        for (i,step) in graph.nodes.enumerated() {
            AgentMain.step = i
            var parents = [keys[step.input]!]
            if let other = step.other { parents.append(keys[other]!) }
            let key = try cache.key(["node":step.id,"step":step.item,"enabled":step.enabled,"maskQC":assessMasks],parents)
            keys[step.id] = key
            let cacheable = masks.isEmpty && step.enabled && cache.active && cache.includes(step.id)
            let hit = cacheable ? try cache.get(key,id:step.id) : nil
            let input = try take(step.input,mutable:hit == nil)
            let other = try step.other.map { try take($0,mutable:false) }
            let output:PhotoBuffer
            let name = try Fields(step.item).take("name",step.id)
            let start = nodes.count, selected = maskChecks.count, detected = job.detections.count, warned = job.warnings.count
            if !step.enabled {
                output = input
                nodes.append(["name":name,"op":step.item["op"]!,"enabled":false])
            } else if let (frame,notes) = hit {
                guard let results=notes["nodes"] as? [Object], !results.isEmpty,
                      let checks=notes["masks"] as? [Object], let faces=notes["detections"] as? [Object],
                      let warnings=notes["warnings"] as? [String] else { throw Problem("Invalid cached diagnostics") }
                output = frame
                nodes += results
                nodes[nodes.count-1]["cached"] = true
                maskChecks += checks
                job.detections += faces
                job.warnings += warnings
            } else {
                job.blank(input.w,input.h)
                output = try await filter(job.scaled(step.item),input,i,other:other)
            }
            let last = nodes.count-1
            nodes[last]["id"] = step.id
            nodes[last]["inputNode"] = step.input
            nodes[last][step.item["op"] as? String == "repair" ? "sampleNode" : "with"] = step.other
            if cacheable {
                let notes:Object = ["nodes":Array(nodes[start...]),"masks":Array(maskChecks[selected...]),
                                    "detections":Array(job.detections[detected...]),"warnings":Array(job.warnings[warned...])]
                try cache.put(output,key:key,id:step.id,notes:notes)
            }
            if remaining[step.id,default:0]>0 { frames[step.id] = output }
            let held = frames.values.reduce(0) { $0+$1.count }
            guard held<=max(DocumentLimits.maxSurfacePixels,DocumentLimits.documentPixelBudget/3) else {
                throw Problem("Too many live float branches. Render fewer branches together.")
            }
        }
        guard let final = frames[graph.output] else { throw Problem("Missing graph output") }
        job.blank(final.w,final.h)
        return final
    }
}
