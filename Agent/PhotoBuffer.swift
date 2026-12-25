import Foundation
import CoreGraphics

/// All native photo filters share this layout. Never expose an unowned bitmap pointer to Swift callers.
final class PhotoBuffer {
    static let space = CGColorSpace(name: CGColorSpace.extendedLinearDisplayP3)!
    let bitmap: CGContext
    var w: Int { bitmap.width }
    var h: Int { bitmap.height }
    var count: Int { w*h }
    var rect: CGRect { CGRect(x: 0, y: 0, width: w, height: h) }

    init(_ width: Int, _ height: Int) throws {
        try surface(width,height)
        let info = CGImageAlphaInfo.premultipliedLast.rawValue | CGBitmapInfo.byteOrder32Little.rawValue |
                   CGBitmapInfo.floatComponents.rawValue
        guard let context = CGContext(data:nil, width:width, height:height, bitsPerComponent:32,
                bytesPerRow:width*16, space:Self.space, bitmapInfo:info), context.data != nil else {
            throw ExportError.render
        }
        bitmap = context
    }
    convenience init(_ image: CGImage) throws {
        try self.init(image.width,image.height)
        bitmap.setBlendMode(.copy)
        bitmap.draw(image,in:rect)
    }
    func image() throws -> CGImage {
        guard let result = bitmap.makeImage() else { throw ExportError.render }
        return result
    }
    func withFrame<T>(_ body:(CPImage) throws -> T) rethrows -> T {
        try withExtendedLifetime(self) {
            try body(CPImage(data:bitmap.data!.assumingMemoryBound(to:Float.self), w:Int32(w), h:Int32(h)))
        }
    }
}

extension Fields {
    func option(_ key:String, _ fallback:String, _ allowed:[String]) throws -> Int32 {
        let value = try take(key,fallback)
        guard let i = allowed.firstIndex(of:value) else { throw Problem("Invalid \(key), use \(allowed.joined(separator:", "))") }
        return Int32(i)
    }
    func vector(_ key:String, _ count:Int, _ range:ClosedRange<Double>, _ fallback:[Double]? = nil) throws -> [Float] {
        let a = try take(key,fallback)
        guard a.count == count, a.allSatisfy(range.contains) else { throw Problem("Expected \(count) values in \(range) for \(key)") }
        return a.map { Float($0) }
    }
    func objects(_ key:String, _ range:ClosedRange<Int>) throws -> [Object] {
        guard let values = rest.removeValue(forKey:key) as? [Object], range.contains(values.count) else {
            throw Problem("Expected \(range) objects in \(key)")
        }
        return values
    }
}
