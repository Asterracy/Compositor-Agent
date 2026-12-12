import AppKit

extension Fields {
    func points(_ key: String, min count: Int = 1) throws -> [CGPoint] {
        let rows: [[Double]] = try take(key)
        guard (count...4096).contains(rows.count), rows.allSatisfy({ $0.count == 2 && $0.allSatisfy { abs($0) <= 60000 } }) else {
            throw Problem("Invalid \(key). Use at least \(count) [x,y] points.")
        }
        return rows.map { CGPoint(x:$0[0],y:$0[1]) }
    }
    func point(_ key: String) throws -> CGPoint {
        let pair: [Double] = try take(key)
        guard pair.count == 2, pair.allSatisfy({ abs($0) <= 60000 }) else { throw Problem("Expected [x,y] for \(key)") }
        return CGPoint(x:pair[0],y:pair[1])
    }
    func choice<T: RawRepresentable>(_ key: String, _ fallback: T) throws -> T where T.RawValue == String {
        let value = try take(key,fallback.rawValue)
        guard let choice = T(rawValue:value) else { throw Problem("Unsupported \(key) value '\(value)'") }
        return choice
    }
    func sliders<T>(_ settings: inout T, _ keys: [String:WritableKeyPath<T,Double>]) throws {
        for (key,path) in keys where has(key) { settings[keyPath:path] = try number(key) }
    }
    func effect<T: Codable>(_ key: String, _ base: T) throws -> T? {
        guard has(key) else { return nil }
        let args = try child(key)
        if args.has("color") {
            let c = try args.color("color","#000000")
            args.rest["red"] = c.red
            args.rest["green"] = c.green
            args.rest["blue"] = c.blue
        }
        let result = try args.settings(base)
        try args.finish()
        return result
    }
    func effects() throws -> LayerEffects? {
        let e = try LayerEffects(stroke:effect("stroke",StrokeEffect()), shadow:effect("shadow",ShadowEffect()),
            colorOverlay:effect("overlay",ColorOverlayEffect()),innerShadow:effect("innerShadow",InnerShadowEffect()),
            outerGlow:effect("outerGlow",OuterGlowEffect()),innerGlow:effect("innerGlow",InnerGlowEffect()))
        try finish()
        guard e.isValid else { throw Problem("Layer effect values outside the native range") }
        return e.isEmpty ? nil : e
    }
    func filter(_ op: String, source: CGImage) throws -> CGImage {
        var s = FilterSettings()
        let kind: FilterKind
        switch op {
        case "bloom":
            kind = .bloomGlow
            s.bloomRadius = try number("radius",24,1...150)
            s.bloomAmount = try number("amount",40,0...100)
        case "tonalContrast":
            kind = .tonalContrast
            try sliders(&s,["radius":\.tonalRadius,"amount":\.tonalAmount,"shadows":\.tonalShadows,
                            "midtones":\.tonalMidtones,"highlights":\.tonalHighlights])
        case "progressiveBlur":
            kind = .progressiveBlur
            s.progressiveStart = try point("start")
            s.progressiveEnd = try point("end")
            guard s.progressiveStart != s.progressiveEnd else { throw Problem("Specify two different points") }
            s.progressiveFrom = try number("from",0,0...250)
            s.progressiveTo = try number("to",20,0...250)
            s.progressiveRadial = try take("radial",false)
            s.progressiveInverted = try take("invert",false)
        case "lens":
            kind = .lensCorrection
            s.distortion = try number("distortion",nil,-100...100)
        case "vignette":
            kind = .vignette
            try sliders(&s,["amount":\.vignetteAmount,"midpoint":\.vignetteMidpoint,"roundness":\.vignetteRoundness,
                "feather":\.vignetteFeather,"highlights":\.vignetteHighlights])
            let c = try color("color","#000000")
            s.vignetteColor = AdjustmentColor(red:c.red,green:c.green,blue:c.blue)
        case "dither","scanlines":
            let colors = try choice("colors",DitherColors.blackWhite)
            let a = try color("dark","#000000"), b = try color("light","#ffffff")
            let lo = AdjustmentColor(red:a.red,green:a.green,blue:a.blue)
            let hi = AdjustmentColor(red:b.red,green:b.green,blue:b.blue)
            if op == "dither" {
                kind = .dither
                s.dither.style = try choice("style",DitherStyle.atkinson)
                s.dither.pixelShape = try choice("pixelShape",DitherPixelShape.square)
                s.dither.characters = try take("characters",DitherSettings.defaultCharacters)
                guard !s.dither.characters.isEmpty else { throw Problem("Empty character set") }
                s.dither.lightOnDark = try take("lightOnDark",true)
                s.dither.colors = colors; s.dither.dark = lo; s.dither.light = hi
                try sliders(&s.dither,["pixelSize":\.pixelSize,"cellSize":\.cellSize,"textSize":\.textSize,
                     "angle":\.angle,"levels":\.levels,"diffusion":\.diffusion,"density":\.density,"contrast":\.contrast])
            } else {
                kind = .scanlines
                s.scanlines.colors = colors; s.scanlines.dark = lo; s.scanlines.light = hi
                try sliders(&s.scanlines,["lineSpacing":\.lineSpacing,"thickness":\.thickness,"glow":\.glow,
                    "dots":\.dots,"wobble":\.wobble,"displace":\.displace,"smoothness":\.smoothness,
                    "threshold":\.threshold,"split":\.split,"density":\.density,"contrast":\.contrast,"blackLevel":\.blackLevel])
            }
        default: throw Problem("Unknown filter")
        }
        guard s == s.normalized else { throw Problem("Invalid or nonintegral \(op) slider value") }
        return try PixelFilter.run(FilterJob(kind:kind,image:source,settings:s,scale:1,selection:nil,mapping:.identity))
    }
    func advanced(_ c: inout CameraRawSettings) throws {
        c.glowStyle = try choice("glowStyle",c.glowStyle)
        c.vignetteStyle = try choice("vignetteStyle",c.vignetteStyle)
        try sliders(&c,["vignetteRoundness":\.vignetteRoundness,"vignetteHighlights":\.vignetteHighlights,
            "grainSize":\.grainSize,"grainRoughness":\.grainRoughness,"sharpenDetail":\.detail.sharpenDetail,
            "noiseLuminanceDetail":\.detail.noiseLuminanceDetail,"noiseLuminanceContrast":\.detail.noiseLuminanceContrast,
            "noiseColorDetail":\.detail.noiseColorDetail,"noiseColorSmoothness":\.detail.noiseColorSmoothness])
        if has("geometry") {
            let f = try child("geometry")
            try f.sliders(&c.geometry,["vertical":\.vertical,"horizontal":\.horizontal,"rotate":\.rotate,"aspect":\.aspect,
                "scale":\.scale,"offsetX":\.offsetX,"offsetY":\.offsetY])
            c.geometry.projection = try f.choice("projection",c.geometry.projection)
            if f.has("guides") {
                let guides: [[Double]] = try f.take("guides")
                guard (1...4).contains(guides.count), guides.allSatisfy({ $0.count == 4 && $0.allSatisfy { (0...1).contains($0) } }) else {
                    throw Problem("Expected up to four [x1,y1,x2,y2] guides in normalized lower-left coordinates")
                }
                c.geometry.guides = guides.map { CameraRawGeometryGuide(startX:$0[0],startY:$0[1],endX:$0[2],endY:$0[3]) }
                c.geometry.upright = .guided
            }
            try f.finish()
        }
        if has("optics") {
            let f = try child("optics")
            c.optics.enableLensProfile = try f.take("enableLensProfile",false)
            c.optics.removeChromaticAberration = try f.take("removeChromaticAberration",false)
            try f.sliders(&c.optics,["profileDistortion":\.profileDistortion,"profileVignetting":\.profileVignetting,
                "distortion":\.distortion,"purpleAmount":\.purpleAmount,"purpleHueLow":\.purpleHueLow,"purpleHueHigh":\.purpleHueHigh,
                "greenAmount":\.greenAmount,"greenHueLow":\.greenHueLow,"greenHueHigh":\.greenHueHigh,
                "vignetteAmount":\.vignetteAmount,"vignetteMidpoint":\.vignetteMidpoint])
            try f.finish()
        }
        if has("calibration") {
            let f = try child("calibration")
            c.calibration.process = try f.choice("process",c.calibration.process)
            try f.sliders(&c.calibration,["shadowTint":\.shadowTint,"redHue":\.redHue,"redSaturation":\.redSaturation,
                "greenHue":\.greenHue,"greenSaturation":\.greenSaturation,"blueHue":\.blueHue,"blueSaturation":\.blueSaturation])
            try f.finish()
        }
        if has("pointColors") {
            guard let rows = rest.removeValue(forKey:"pointColors") as? [Object],rows.count <= 8 else {
                throw Problem("Expected up to eight point colors")
            }
            c.mixer.points = try rows.map { row in
                let f = Fields(row)
                var color = CameraRawPointColor()
                try f.sliders(&color,["hue":\.hue,"saturation":\.saturation,"luminance":\.luminance,"hueShift":\.hueShift,
                    "saturationShift":\.saturationShift,"luminanceShift":\.luminanceShift,"hueRange":\.hueRange,
                    "saturationRange":\.saturationRange,"luminanceRange":\.luminanceRange])
                try f.finish()
                guard color == color.normalized else { throw Problem("Invalid point color") }
                return color
            }
        }
        if has("curve") {
            let f = try child("curve")
            try f.sliders(&c.curve,["shadows":\.shadows,"darks":\.darks,"lights":\.lights,"highlights":\.highlights,
                "shadowSplit":\.shadowSplit,"darkSplit":\.darkSplit,"lightSplit":\.lightSplit,"refineSaturation":\.refineSaturation])
            let paths:[String:WritableKeyPath<CameraRawCurveSettings,[CurvePoint]>] = ["rgb":\.rgb,"red":\.red,"green":\.green,"blue":\.blue]
            for (key,path) in paths where f.has(key) {
                let points = try f.points(key,min:2)
                guard points.count <= 32 else { throw Problem("Too many curve points") }
                c.curve[keyPath:path] = points.map { CurvePoint(x:$0.x,y:$0.y) }
            }
            try f.finish()
        }
        guard c.geometry == c.geometry.normalized, c.calibration == c.calibration.normalized,
              c.optics == c.optics.normalized, c.curve == c.curve.normalized else { throw Problem("Invalid advanced camera parameters") }
    }
}

extension DocumentJob {
    func retouch(_ op: String,_ f: Fields) async throws {
        let index: Int?
        let source: CGImage
        if f.has("target") {
            let name: String = try f.take("target")
            let i = try self.index(name)
            let l = snapshot.manifest.layers[i]
            guard let a = snapshot.images[l.id], a.deep == nil, l.text == nil, l.shape == nil,
                  l.transform == LayerTransform(origin:.zero,size:canvas), a.image.width == width, a.image.height == height else {
                throw Problem("Direct editing needs an untransformed full-canvas 8-bit pixel layer. Use stamp first.")
            }
            index = i
            source = a.image
        } else {
            if op == "erase" { throw Problem("erase requires a target") }
            index = nil
            source = try await ImageExporter.shared.render(snapshot).image
        }
        let result: CGImage
        var placement = LayerTransform(origin:.zero,size:canvas)
        switch op {
        case "distort":
            let corners = try f.points("corners",min:4)
            guard corners.count == 4, DistortWarp.isUsable(corners) else { throw Problem("Need four nondegenerate corners") }
            if let index, snapshot.manifest.layers[index].maskFile != nil { throw Problem("Distort a stamp or an unmasked layer") }
            let warped = try DistortWarp.warp(source,transform:placement,corners:corners,isMask:false)
            result = warped.image
            placement = warped.transform
        case "brush","erase","clone","spot","blurBrush","smudge","liquify","gradientFill":
            let layer = ImageLayer(asset:try asset(source,op),origin:.zero)
            let points = try f.points("points",min:["liquify","smudge","gradientFill"].contains(op) ? 2 : 1)
            guard points.allSatisfy({ $0.x >= 0 && $0.x <= canvas.width && $0.y >= 0 && $0.y <= canvas.height }) else {
                throw Problem("Stroke path must be on the canvas")
            }
            let c = try f.color("color","#000000")
            var settings = BrushSettings(diameter:try f.number("diameter",40,2...2000),hardness:try f.number("hardness",0.5,0...1),
                red:c.red,green:c.green,blue:c.blue,opacity:try f.number("strength",1,0.01...1))
            if op == "smudge" || op == "liquify" {
                let warp = try WarpStroke(layer:layer,image:source,transform:placement,canvas:canvas,
                    mode:op == "smudge" ? .smudge : .liquify,settings:settings,useGPU:false)
                for p in points { warp.append(p) }
                guard !warp.points.isEmpty, let moved = warp.image else { throw Problem("Warp stroke is too short") }
                result = moved
            } else {
                settings.erasing = op == "erase"
                settings.healing = op == "spot"
                if op == "spot" { settings.healingMode = try f.choice("method",SpotHealingMode.contentAware) }
                let stroke = try BrushStroke(layer:layer,mask:false,settings:settings,canvas:canvas,useGPU:false)
                if op == "clone" {
                    let from = try f.point("from")
                    guard CGRect(origin:.zero,size:canvas).contains(from) else { throw Problem("Clone source outside canvas") }
                    let origin = CGPoint(x:(points[0].x-from.x).rounded(),y:(points[0].y-from.y).rounded())
                    stroke.clone = (source,CGRect(origin:origin,size:canvas),false)
                } else if op == "blurBrush" {
                    var s = FilterSettings()
                    s.radius = try f.number("radius",5,0.1...250)
                    s.preserveTransparency = true
                    let blurred = try PixelFilter.run(FilterJob(kind:.gaussianBlur,image:source,settings:s,scale:1,selection:nil,mapping:.identity))
                    stroke.clone = (blurred,CGRect(origin:.zero,size:canvas),false)
                }
                if op == "gradientFill" {
                    guard points.count == 2,points[0] != points[1] else { throw Problem("Gradient needs two different points") }
                    let end = try f.color("endColor","#ffffff")
                    try stroke.fillGradient(f.choice("shape",GradientShape.linear),from:points[0],to:points[1],
                                            colors:[c.nsColor.cgColor,end.nsColor.cgColor],opacity:settings.opacity)
                } else {
                    for p in points { try stroke.append(p) }
                    try stroke.flush()
                    if op == "spot" { try stroke.heal() }
                }
                result = try stroke.paintSnapshot().asset.image
            }
        default: result = try f.filter(op,source:source)
        }
        if let index {
            let id = snapshot.manifest.layers[index].id
            snapshot.images[id] = try asset(result,snapshot.manifest.layers[index].name)
            snapshot.manifest.layers[index].transform = placement
            snapshot.manifest.activeLayerID = id
        } else {
            add(try asset(result,op),name:try f.take("name",op))
            snapshot.manifest.layers[snapshot.manifest.layers.count-1].transform = placement
            warnings.append("\(op) created an 8-bit layer from the visible canvas.")
        }
    }
}
