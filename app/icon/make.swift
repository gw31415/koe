import AppKit

let dir = "app/build/Koe.iconset"
try FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
for size in [16, 32, 128, 256, 512] {
    for scale in [1, 2] {
        let px = size * scale
        let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: px, pixelsHigh: px, bitsPerSample: 8,
            samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: bitmap)
        NSGraphicsContext.current!.cgContext.scaleBy(x: CGFloat(px)/1024, y: CGFloat(px)/1024)
        let shape = NSBezierPath(roundedRect: NSRect(x: 96,y: 96,width: 832,height: 832), xRadius: 190,yRadius: 190)
        NSGradient(starting: NSColor(srgbRed: 0.18, green: 0.57, blue: 1, alpha: 1),
                   ending: NSColor(srgbRed: 0.41, green: 0.21, blue: 0.91, alpha: 1))!.draw(in: shape, angle: -60)
        NSColor.white.setFill()
        for (i,h) in [138,326,502,238,384,190,96].enumerated() {
            NSBezierPath(roundedRect: NSRect(x: 213+i*89,y: 512-h/2,width: 64,height: h), xRadius: 32,yRadius: 32).fill()
        }
        let suffix = scale == 1 ? "" : "@2x"
        try bitmap.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: "\(dir)/icon_\(size)x\(size)\(suffix).png"))
    }
}
