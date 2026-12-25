import Foundation

extension DocumentJob {
    // Only allow operations whose coordinates can be mapped back to the original.
    func scaled(_ item:Object) throws -> Object {
        guard let full = originalSize else { return item }
        let x = Double(width)/full.width, y = Double(height)/full.height, scale = sqrt(x*y)
        var row = item
        func scaleField(_ key:String,_ multiplier:Double,_ minValue:Double?,in d:inout Object) throws {
            guard let value = d[key] else { return }
            let number = try Fields([key:value]).number(key)
            if let minValue,number < minValue { throw Problem("Invalid "+key) }
            d[key] = max(minValue ?? -1e6,number*multiplier)
        }
        func coords(_ key:String,in d:inout Object) throws {
            guard d[key] != nil else { return }
            let point = try Fields(d).point(key)
            d[key] = [point.x*x,point.y*y]
        }
        func region(_ input:Object) throws -> Object {
            var r = input
            for key in ["x","width"] { try scaleField(key,x,key=="width" ? 1 : nil,in:&r) }
            for key in ["y","height"] { try scaleField(key,y,key=="height" ? 1 : nil,in:&r) }
            for key in ["feather","refine","shift"] {
                try scaleField(key,scale,key=="refine" && r["kind"] as? String == "matte" ? 1 : nil,in:&r)
            }
            if r["kind"] as? String == "blemishes" { try scaleField("radius",scale,1,in:&r) }
            if r["points"] != nil {
                r["points"] = try Fields(r).points("points").map { [$0.x*x,$0.y*y] }
            }
            for key in ["at","start","end","center","radii"] { try coords(key,in:&r) }
            if let child = r["mask"] as? Object { r["mask"] = try region(child) }
            if let masks = r["masks"] as? [Object] { r["masks"] = try masks.map(region) }
            return r
        }
        guard let op = row["op"] as? String else { throw Problem("Missing op") }
        switch op {
        case "brush","spot","clone","blurBrush","smudge","liquify","gradientFill":
            row["points"] = try Fields(row).points("points").map { [$0.x*x,$0.y*y] }
            if op != "gradientFill" { row["diameter"] = row["diameter"] ?? 40 }
            try scaleField("diameter",scale,2,in:&row)
            try coords("from",in:&row)
            try scaleField("radius",scale,0.1,in:&row)
        case let kind where PhotoBuffer.grades.contains(kind): break
        case "match":
            if var plan = row["plan"] as? Object, let children = plan["steps"] as? [Object] {
                plan["steps"] = try children.map(scaled)
                row["plan"] = plan
            }
        case "lumaMap": break
        case "localContrast": try scaleField("radius",scale,0.1,in:&row)
        case "dodgeBurn":
            if let strokes = row["strokes"] as? [Object] {
                row["strokes"] = try strokes.map { stroke in
                    var s = stroke
                    s["points"] = try Fields(stroke).points("points").map { [$0.x*x,$0.y*y] }
                    s["diameter"] = s["diameter"] ?? 40
                    try scaleField("diameter",scale,2,in:&s)
                    return s
                }
            }
        case "repair":
            try coords("offset",in:&row)
            if row["method"] as? String != "clone" {
                row["search"] = row["search"] ?? 192
                row["radius"] = row["radius"] ?? 3
            }
            try scaleField("search",scale,2,in:&row)
            try scaleField("radius",scale,1,in:&row)
        case "film":
            for (key,r) in [("halationRadius",4.0),("bloomRadius",16.0),("grainSize",1.5)] {
                row[key] = row[key] ?? r
                try scaleField(key,scale,1,in:&row)
            }
        case "frequency":
            row["radius"] = row["radius"] ?? 6
            try scaleField("radius",scale,0.1,in:&row)
        case "extract":
            try scaleField("radius",scale,1,in:&row)
        case "smartObject":
            guard row["path"] == nil, let steps = row["steps"] as? [Object] else { throw Problem("Use preview for placed objects") }
            row["steps"] = try steps.map(scaled)
        case "calibrate":
            if row["corners"] != nil {
                row["corners"] = try Fields(row).points("corners",min:4).map { [$0.x*x,$0.y*y] }
            }
            if let samples = row["samples"] as? [Object] {
                row["samples"] = try samples.map { data in
                    var patch = data
                    try coords("at",in:&patch)
                    return patch
                }
            }
            try scaleField("radius",scale,0,in:&row)
        case "autoLevels","lensProfile","cameraProfile","aiDenoise","mix","toneMap","camera","levels","curves","exposure","hsl","bw","balance","invert","noise","grain",
             "gradient","lens","vignette","heal","select","remove","move","group","stamp": break
        case "set":
            let keys = ["x","y","w","h","rotation","flipX","flipY","effects"]
            guard !keys.contains(where:{row[$0] != nil}) else { throw Problem("Use preview for layout changes") }
        case "blur","bloom","tonalContrast": try scaleField("radius",scale,op=="blur" ? 0.1 : 1,in:&row)
        case "motion": try scaleField("distance",scale,1,in:&row)
        default: throw Problem("Use preview for \(op). Proxy mode supports photo grading on a fixed grid.")
        }
        if row["effects"] != nil { throw Problem("Use preview for layer effects") }
        if var check = row["maskCheck"] as? Object, let within = check["within"] as? Object {
            check["within"] = try region(within)
            row["maskCheck"] = check
        }
        for key in ["mask","region","skinMask"] {
            if let data = row[key] as? Object { row[key] = try region(data) }
        }
        return row
    }

    func assessment(_ before:Object,_ after:Object) -> Object {
        func delta(_ k:String) -> Double {
            ((after[k] as? Double) ?? 0) - ((before[k] as? Double) ?? 0)
        }
        let comparable = before["sampleSize"] as? [Int] == after["sampleSize"] as? [Int]
        var flags = [String]()
        if !comparable { flags.append("geometry_changed") }
        if (after["visiblePixels"] as? Int ?? 0)==0 { flags.append("empty_output") }
        if delta("anyChannel255Fraction") > 0.01 { flags.append("review_highlight_clipping") }
        if delta("nearBlackFraction") > 0.01 { flags.append("review_shadow_loss") }
        if comparable, let base = before["meanEdge"] as? Double, base>1 {
            if delta("meanEdge") < -0.25*base { flags.append("review_softening") }
            if delta("meanEdge") > 0.50*base { flags.append("review_sharpening_or_noise") }
        }
        return ["flags":flags,"sameSampleSize":comparable,
                "deltaChannel255PercentagePoints":100*delta("anyChannel255Fraction"),
                "deltaNearBlackPercentagePoints":100*delta("nearBlackFraction"),
                "deltaMeanEdge":delta("meanEdge"),"basis":"Preview sRGB before steps vs after. Verify detail at full size."]
    }
}
