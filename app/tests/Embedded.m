#import <AppKit/AppKit.h>
#import <dlfcn.h>
#import "DeviceOptions.h"

static void pump(double seconds) {
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}
static void snapshot(NSView *view, NSString *name) {
    pump(0.4);
    [view layoutSubtreeIfNeeded];
    NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    assert(rep);
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
    NSBitmapImageRep *opaque = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
        pixelsWide:rep.pixelsWide pixelsHigh:rep.pixelsHigh bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES
        isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithBitmapImageRep:opaque];
    NSString *appearance = [view.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameDarkAqua, NSAppearanceNameAqua]];
    BOOL dark = [appearance isEqual:NSAppearanceNameDarkAqua];
    assert(dark == [view.window.appearance.name isEqual:NSAppearanceNameDarkAqua]);
    [[NSColor colorWithWhite:dark ? 0.13 : 1 alpha:1] setFill];
    NSRect rect = NSMakeRect(0,0,rep.pixelsWide,rep.pixelsHigh);
    NSRectFill(rect);
    [rep drawInRect:rect fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:NO hints:nil];
    [NSGraphicsContext restoreGraphicsState];
    NSData *png = [opaque representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    assert([png writeToFile:name atomically:YES]);
}
static int errors;
static void receive(void *ctx, const char *event) {
    assert(ctx == &errors);
    NSDictionary *e = [NSJSONSerialization JSONObjectWithData:[@(event) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:NULL];
    assert([e[@"op"] isEqual:@"error"] && [e[@"uid"] isEqual:@"Koe_UID"] && [e[@"message"] length]);
    ++errors;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        assert(argc == 2);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
        assert(lib);
#define LOAD(name) __typeof__(&audio_device_ui_##name##_v1) name = dlsym(lib, "audio_device_ui_" #name "_v1"); assert(name)
        LOAD(create); LOAD(frame); LOAD(update); LOAD(destroy);
        assert(!dlsym(lib, "koe_ui_create_v1"));
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,660,465)
            styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        NSView *parent = window.contentView;
        void *ptr = (__bridge void *)parent;
        assert(!create(ptr, "other", receive, &errors));
        void *h = create(ptr, "Koe_UID", receive, &errors);
        assert(h && parent.subviews.count == 1);
        NSView *view = parent.subviews.firstObject;
        frame(h,0,0,320,198);
        assert(!view.hidden && view.frame.origin.y == 267);
#define BIND(id) "{\"uid\":\"Koe_UID\",\"provider_id\":\"dev.amas.koe\",\"device\":{\"uid\":\"Koe_UID\"},\"processor_id\":" id "}"
        update(h,BIND("null"));
        snapshot(view,@"manager-unbound-320.png");
        window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
        snapshot(view,@"manager-unbound-320-light.png");
        window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        update(h,BIND("\"voice\""));
        snapshot(view,@"manager-managed-320.png");
        frame(h,0,0,378,198);
        snapshot(view,@"manager-managed-378.png");
        frame(h,0,0,457,198);
        snapshot(view,@"manager-managed-457.png");
        window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
        snapshot(view,@"manager-managed-457-light.png");
        window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        frame(h,0,0,640,198);
        snapshot(view,@"manager-managed-640.png");
        update(h,BIND("\"voice\""));
        update(h,BIND("\"paused\""));
        frame(h,0,0,320,198);
        snapshot(view,@"manager-paused-320.png");
        update(h,BIND("\"offline\""));
        snapshot(view,@"manager-offline.png");
        assert(errors == 1);
        assert([[NSFileManager defaultManager] createFileAtPath:[@(getenv("HOME")) stringByAppendingPathComponent:@"recover"] contents:nil attributes:nil]);
        snapshot(view,@"manager-recovered.png");
        assert(errors == 1 && view.frame.size.height == 198);
        update(h,BIND("null"));
        pump(0.4);
        update(h,"{}");
        update(h,"{}");
        assert(errors == 1); // Missing rows are reported by the host.
        frame(h,0,0,0,0);
        assert(view.hidden);
        destroy(h);
        assert(parent.subviews.count == 0);
        pump(0.3);
    }
}
