import Foundation
import CoreGraphics
import CoreImage

/// Measurements are deliberately small enough to reuse across a batch.
struct StyleProfile {
    private static let groups = [
        ("luminance",7), ("neutral",3), ("toneCast",9), ("toneSaturation",3),
        ("hueMass",12), ("hueOffset",12), ("skinCast",3), ("skinFraction",1),
        ("contrast",1), ("saturation",3), ("neutralFraction",1), ("visible",1)
    ]
    private let v:[Double]
    var report:Object {
        var d:Object = [:], i = 0
        for (key,n) in Self.groups {
            d[key] = Array(v[i..<(i+n)])
            i += n
        }
        return d
    }

    init(_ frame:PhotoBuffer) throws {
        let k = min(1,512/Double(max(frame.w,frame.h)))
        let small = k==1 ? frame : try frame.resized(max(1,Int(Double(frame.w)*k)),max(1,Int(Double(frame.h)*k)))
        var data = [Float](repeating:0,count:56)
        guard small.withFrame({ cp_style($0,&data) }) == 1 else { throw Problem("Cannot match an empty reference or input") }
        v = data.map { Double($0) }
    }

    init(_ anchor:Fields) throws {
        var values = [Double]()
        for (key,n) in Self.groups {
            let a:[Double] = try anchor.take(key)
            let range:ClosedRange<Double>
            switch key {
            case "luminance": range = 0...64
            case "neutral","skinCast","toneCast": range = -2...2
            case "hueOffset": range = -15.001...15.001
            default: range = 0...1
            }
            guard a.count==n, a.allSatisfy(range.contains) else { throw Problem("Invalid anchor \(key)") }
            values += a
        }
        try anchor.finish()
        guard Array(values.prefix(7)).sorted() == Array(values.prefix(7)) else { throw Problem("Unordered reference luminance") }
        v = values
    }

    init(references:[Object]) throws {
        let profiles = try references.map { item -> StyleProfile in
            let f = Fields(item)
            let file = URL(fileURLWithPath:try f.take("path"))
            let raw = f.has("raw") ? try f.child("raw") : nil
            try f.finish()
            return try autoreleasepool { try StyleProfile(PhotoBuffer.load(file,raw:raw,limit:512).checked()) }
        }
        v = (0..<56).map { i -> Double in
            let values = profiles.map { $0.v[i] }.sorted()
            let mid = values.count/2
            return (values[mid]+values[(values.count-1)/2])/2
        }
    }

    func plan(to target:StyleProfile, settings f:Fields) throws -> (Object,Object) {
        let t = target.v
        let tone = try f.number("tone",0.85,0...1), color = try f.number("color",0.8,0...1)
        let texture = try f.number("texture",0.5,0...1)
        let skin = try f.option("skin","protect",["protect","match","off"])
        func limit(_ n:Double,_ a:Double,_ b:Double) -> Double { min(b,max(a,n)) }
        let ev = log2((t[3]+0.0001)/(v[3]+0.0001))
        let actual = tone*limit(ev,-3,3)
        let gain = exp2(actual)
        var steps:[Object] = [["op":"exposure","name":"Exposure","exposure":actual]]
        var points = [[Double]]()
        var prevX = 0.0, prevY = 0.0
        for j in 0..<7 {
            let x = v[j]*gain
            if x<prevX+0.00001 || x>512 { continue }
            let y = x*exp2(tone*limit(log2(max(t[j],1e-6)/v[j])-limit(ev,-3,3),-1.3,1.3))
            prevY = min(2048,max(prevY+0.01*(x-prevX),y))
            points.append([x,prevY])
            prevX=x
        }
        if points.count>=2 { steps.append(["op":"lumaMap","points":points,"name":"Black, midtone and shoulder"]) }
        let confidence = min(1,min(v[54],t[54])/0.12)
        let wb = (0..<3).map { (t[7+$0]-v[7+$0])*confidence }
        let diagonal = wb.map { exp2(limit($0,-0.65,0.65)*color) }
        let matrix:[[Double]] = [[diagonal[0],0,0],[0,diagonal[1],0],[0,0,diagonal[2]]]
        steps.append(["op":"channelMixer","matrix":matrix,"preserveLuma":true,"name":"White balance"])
        var wheels:Object = ["op":"logWheels","name":"Tonal color"]
        var sat = [[Double]]()
        for j in 0..<3 {
            let i = 10+j*3
            let offset = (0..<3).map { k -> Double in
                let d = t[i+k]-v[i+k]-wb[k]
                return limit(d,-0.38,0.38)*color*0.65
            }
            wheels[["shadows","midtones","highlights"][j]] = offset
            let ratio = (t[19+j]+0.05)/(v[19+j]+0.05)
            sat.append([[0.12,0.5,0.86][j],1+color*limit(ratio-1,-0.55,0.55)])
        }
        steps.append(wheels)
        var hue = [[Double]](), hueSat = [[Double]]()
        for j in 0..<12 {
            let amount = min(1,min(t[22+j],v[22+j])*100)
            let delta = limit(t[34+j]-v[34+j],-10,10)
            hue.append([Double(30*j),delta*amount*color])
            let weight = sqrt((t[22+j]+0.01)/(v[22+j]+0.01))
            hueSat.append([Double(30*j),1+limit(weight-1,-0.22,0.22)*color])
        }
        steps.append(["op":"colorCurves","hueVsHue":hue,"hueVsSat":hueSat,"lumaVsSat":sat,"name":"Palette"])
        let detail = limit((t[50]-v[50])/(v[50]+0.01),-0.45,0.45)*texture
        steps.append(["op":"localContrast","name":"Detail","amount":detail])
        var skinGains = [1.0,1.0,1.0]
        var flags = [String]()
        if skin==1 {
            if min(t[49],v[49])<0.002 { flags.append("insufficient_skin_color_samples") }
            else {
                for i in 0..<3 { skinGains[i] = exp2(color*limit(t[46+i]-v[46+i],-0.45,0.45)) }
            }
        }
        if abs(ev)>1.5 { flags.append("large_exposure_change") }
        let cast = wb.map { abs($0) }.max() ?? 0
        if cast>0.45 { flags.append("large_white_balance_change") }
        if abs(v[52]-t[52])>0.27 { flags.append("different_saturation") }
        if abs(v[6]-v[0])<0.01 { flags.append("limited_tonal_range") }
        let plan:Object = ["steps":steps,"skinGains":skinGains,"skinStrength":skin==2 ? 0.0 : 1.0]
        let score = max(abs(ev)/1.5,cast/0.45,abs(v[52]-t[52])/0.27)
        let report:Object = ["source":self.report,"anchor":target.report,"exposureDelta":ev,
                            "reviewScore":score,"flags":flags,"plan":plan]
        return (plan,report)
    }
}

extension PhotoBuffer {
    func toneMatch(_ f:Fields) throws {
        let pairs:[[Double]] = try f.take("points")
        var xy = [Float]()
        guard (2...64).contains(pairs.count) else { throw Problem("Use 2...64 lumaMap points") }
        for pair in pairs {
            guard pair.count==2, (1e-6...512).contains(pair[0]), (0...2048).contains(pair[1]),
                  xy.isEmpty || (Float(pair[0])>xy[xy.count-2] && Float(pair[1])>=xy.last!) else {
                throw Problem("Use increasing linear luminance coordinates")
            }
            xy += pair.map { Float($0) }
        }
        withFrame { cp_luma_map($0,xy,Int32(pairs.count)) }
    }

    func contrast(_ f:Fields) throws {
        let amount = Float(try f.number("amount",0.2,-1...1))
        let radius = try f.number("radius",max(0.1,Double(max(w,h))/140),0.1...250)
        if amount==0 { return }
        let ci = CIImage(cgImage:try image())
        let low = try Self.decode(ci.clampedToExtent().applyingGaussianBlur(sigma:radius).cropped(to:ci.extent))
        withFrame { a in low.withFrame { cp_local_contrast(a,$0,amount) } }
    }
}

extension PhotoJob {
    func match(_ f:Fields,_ input:PhotoBuffer,_ depth:Int) async throws -> (PhotoBuffer,Object) {
        let plan:Fields
        var report:Object
        if f.has("plan") {
            plan = try f.child("plan")
            report = ["fixed":true]
        } else {
            let source = try StyleProfile(input)
            let target = f.has("anchor") ? try StyleProfile(f.child("anchor")) :
                try StyleProfile(references:f.objects("references",1...16))
            let result = try source.plan(to:target,settings:f)
            plan = Fields(result.0)
            report = result.1
        }
        let steps = try plan.objects("steps",1...32)
        let gains = try plan.vector("skinGains",3,0.25...4,[1,1,1])
        let strength = Float(try plan.number("skinStrength",1,0...1))
        try plan.finish()
        var selected:[Float]?
        if f.has("skinMask") { selected = try await mask(f.child("skinMask"),input) }
        var out = try input.copy()
        let start = nodes.count
        for (i,item) in steps.enumerated() {
            let entry = Fields(item)
            let allowed = PhotoBuffer.grades+["camera","exposure","lumaMap","localContrast","curves","toneMap"]
            guard let op = item["op"] as? String, allowed.contains(op) else { throw Problem("Expected a color step in match plan") }
            if try entry.take("enabled",true) { out = try await filter(entry.rest,out,i,depth:depth+1) }
        }
        report["nodes"] = Array(nodes[start...])
        nodes.removeSubrange(start...)
        if strength>0 {
            input.withFrame { original in out.withFrame { dst in
                if let selected { cp_skin_balance(dst,original,selected,gains,strength) }
                else { cp_skin_balance(dst,original,nil,gains,strength) }
            } }
        }
        return (out,report)
    }
}
