import Foundation

extension PhotoBuffer {
    func film(_ f:Fields) throws {
        func value(_ key:String,_ fallback:Double,_ range:ClosedRange<Double> = 0...1) throws -> Float {
            Float(try f.number(key,fallback,range))
        }
        var q = CPFilm()
        q.ev = try value("exposure",0,-8...8)
        q.contrast = try value("contrast",1.08,0.4...2)
        q.toe = try value("toe",0.2)
        q.shoulder = try value("shoulder",0.55)
        q.base = try value("base",0.003,0...0.2)
        q.dye = try value("dye",0.04,0...0.5)
        q.halo = try value("halation",0.12)
        q.bloom = try value("bloom",0.04)
        q.threshold = try value("threshold",0.65,0...64)
        q.haloRadius = try value("halationRadius",4,1...256)
        q.bloomRadius = try value("bloomRadius",16,1...256)
        q.grain = try value("grain",0.12)
        q.grainSize = try value("grainSize",1.5,1...12)
        q.chroma = try value("grainChroma",0.12)
        q.seed = try f.take("seed",UInt32(23))
        var response = try f.vector("shadowRGB",3,-2...2,[-0.03,0,0.035])
        response += try f.vector("highlightRGB",3,-2...2,[0.05,0,-0.04])
        response += try f.vector("grainCurve",3,0...3,[0.7,1,0.35])
        withFrame { cp_film($0,q,response) }
    }
}
