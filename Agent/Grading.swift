import Foundation

extension PhotoBuffer {
    static let grades = ["colorCurves","channelMixer","colorWarper","logWheels","selectiveColor","lut3D"]

    func grade(_ op:String, _ f:Fields) throws {
        switch op {
        case "colorCurves":
            let keys = ["hueVsHue","hueVsSat","hueVsLuma","lumaVsSat","satVsSat","satVsLuma"]
            guard keys.contains(where:f.has) else { throw Problem("Supply at least one color curve") }
            var tables = [Float]()
            for (i,key) in keys.enumerated() {
                let sat = [1,3,4].contains(i)
                let limits: ClosedRange<Double> = sat ? 0...4 : i == 0 ? -180...180 : -5...5
                if f.has(key) { tables += try f.table(key,hue:i<3,range:limits) }
                else { tables += [Float](repeating:sat ? 1 : 0,count:4097) }
            }
            withFrame { cp_curves($0,tables) }
        case "channelMixer":
            let matrix = try f.matrix("matrix") + f.vector("bias",3,-2...2,[0,0,0])
            let keep = try f.take("preserveLuma",false)
            withFrame { cp_matrix($0,matrix,keep ? 1 : 0) }
        case "colorWarper":
            let handles = try f.objects("handles",1...32)
            var values = [Float]()
            for item in handles {
                let q = Fields(item)
                let a = try [q.number("hue",nil,0...360)/360,q.number("saturation",nil,0...1),
                    q.number("hueRadius",45,1...180)/360,q.number("satRadius",0.5,0.01...1),
                    q.number("hueShift",0,-180...180),q.number("satGain",1,0...4)-1]
                try q.finish()
                values += a.map { Float($0) }
            }
            withFrame { cp_grade($0,0,values,Int32(handles.count)) }
        case "logWheels":
            var v = [Float]()
            let keys = ["shadows","midtones","highlights"]
            guard keys.contains(where:f.has) else { throw Problem("Specify RGB exposure offsets for a wheel") }
            for key in keys { v += try f.vector(key,3,-5...5,[0,0,0]) }
            let split = try f.vector("split",2,-12...12,[-2,2])
            guard split[0] < split[1] else { throw Problem("Reversed log wheel split") }
            v += split
            withFrame { cp_grade($0,1,v,0) }
        case "selectiveColor":
            let keys = ["reds","yellows","greens","cyans","blues","magentas","whites","neutrals","blacks"]
            guard keys.contains(where:f.has) else { throw Problem("Supply CMYK offsets for one or more colors") }
            var v = [Float]()
            for key in keys { v += try f.vector(key,4,-1...1,[0,0,0,0]) }
            withFrame { cp_grade($0,2,v,0) }
        case "lut3D":
            let cube = try PhotoCube(f.take("path"))
            let amount = Float(try f.number("strength",1,0...1))
            withFrame { cp_cube($0,cube.data,Int32(cube.n),cube.domain,amount) }
        default: throw Problem("Invalid grade")
        }
    }
}

extension Fields {
    func matrix(_ key:String) throws -> [Float] {
        let rows:[[Double]] = try take(key)
        guard rows.count == 3, rows.allSatisfy({ $0.count == 3 && $0.allSatisfy { abs($0) <= 16 } }) else {
            throw Problem("Use a 3x3 matrix in -16...16")
        }
        return rows.flatMap { $0.map { Float($0) } }
    }

    func table(_ key:String, hue:Bool, range:ClosedRange<Double>, xMax:Double = 1) throws -> [Float] {
        let rows:[[Double]] = try take(key)
        let end = hue ? 360.0 : xMax
        var xy = [Float]()
        guard (2...64).contains(rows.count) else { throw Problem("Use 2...64 stops for \(key)") }
        for pair in rows {
            guard pair.count == 2, (0...end).contains(pair[0]), range.contains(pair[1]),
                  xy.isEmpty || Float(pair[0]/end) > xy[xy.count-2] else { throw Problem("Invalid or unordered stops in \(key)") }
            xy += [Float(pair[0]/end), Float(pair[1])]
        }
        if hue && xy[0] == 0 && xy[xy.count-2] == 1 {
            guard xy[1] == xy.last else { throw Problem("0 and 360 degrees must agree") }
            xy.removeLast(2)
        }
        var table = [Float](repeating:0,count:4097)
        cp_curve(&table,xy,Int32(xy.count/2),hue ? 1 : 0)
        return table
    }
}

struct PhotoCube {
    var n = 0
    var domain:[Float] = [0,0,0,1,1,1]
    var data = [Float]()

    init(_ path:String) throws {
        let url = URL(fileURLWithPath:path)
        guard let size = try url.resourceValues(forKeys:[.fileSizeKey]).fileSize, size <= 32*1024*1024 else {
            throw Problem("LUT file exceeds 32 MiB")
        }
        var headers = Set<String>()
        let error = Problem("Expected a .cube file with a single 2...65 point 3D LUT")
        for line in try String(contentsOf:url,encoding:.utf8).split(whereSeparator:\.isNewline) {
            let words = line.prefix { $0 != "#" }.split(whereSeparator:\.isWhitespace)
            guard let key = words.first else { continue }
            if ["TITLE","LUT_3D_SIZE","DOMAIN_MIN","DOMAIN_MAX"].contains(key) {
                guard data.isEmpty, headers.insert(String(key)).inserted else { throw error }
                if key == "TITLE" { continue }
                if key == "LUT_3D_SIZE" {
                    guard words.count == 2, let size = Int(words[1]), (2...65).contains(size) else { throw error }
                    n = size
                    data.reserveCapacity(n*n*n*3)
                    continue
                }
            }
            let header = key == "DOMAIN_MIN" || key == "DOMAIN_MAX"
            let row = words.dropFirst(header ? 1 : 0)
            let values = row.compactMap { Float($0) }
            guard row.count == 3, values.count == 3, values.allSatisfy({ abs($0) <= 64 }) else { throw error }
            if header {
                let start = key == "DOMAIN_MIN" ? 0 : 3
                domain.replaceSubrange(start..<(start+3),with:values)
            } else {
                guard data.count < n*n*n*3 else { throw error }
                data += values
            }
        }
        guard n > 0, data.count == n*n*n*3, (0..<3).allSatisfy({domain[$0+3]-domain[$0] > 1e-6}) else { throw error }
    }
}

extension PhotoJob {
    /// Re-evaluate only the current output's color dependencies on an RGB
    /// lattice. A spatial operation has no faithful 3D LUT representation.
    func exportCube(_ n:Int) async throws -> Object {
        let allowed = Set(PhotoBuffer.grades+["camera","exposure","lumaMap","curves","toneMap","invert",
                                               "bw","stamp","mix","cameraProfile","film"])
        var used = Set([graph.output])
        var steps = [Object]()
        for step in graph.nodes.reversed() where used.contains(step.id) {
            var item = step.item
            let op = item["op"] as? String ?? ""
            used.insert(step.input)
            item["id"] = step.id
            item["inputNode"] = step.input
            if !step.enabled {
                item = ["id":step.id,"inputNode":step.input,"op":"stamp"]
            } else {
                guard allowed.contains(op), item["mask"] == nil else {
                    throw Problem("LUT export needs global color steps. Cannot bake \(step.id) (\(op)).")
                }
                if op=="film" {
                    let f = Fields(item)
                    for key in ["grain","bloom","halation"] {
                        guard try f.number(key,1)==0 else { throw Problem("Set grain, bloom and halation to zero to bake film") }
                    }
                }
                if let other = step.other { item["with"]=other; used.insert(other) }
            }
            steps.append(item)
        }
        let grid = try PhotoBuffer(n*n,n)
        grid.withFrame { cp_lut_grid($0,Int32(n)) }
        let task = try PhotoJob(job:DocumentJob(),options:Fields(["outputNode":graph.output]),review:review,
                                dir:nil,side:side,masks:[],source:Fields([:]),steps:Array(steps.reversed()))
        task.sourceURL = sourceURL
        task.job.rawInfo = job.rawInfo
        let baked = try await task.evaluate(grid,Data())
        if let directory {
            let path = directory.appendingPathComponent("grade.cube").path
            guard baked.withFrame({ cp_lut_write($0,Int32(n),path) })==1 else {
                throw Problem("Cannot write LUT. Check the grade for colors outside the supported range.")
            }
        }
        return ["space":"displayP3","size":n,"order":"red-fastest","includesRaw":false]
    }
}
