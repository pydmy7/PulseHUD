#import <Cocoa/Cocoa.h>

#include "Hud.h"
#include "Session.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <unistd.h>

namespace {
constexpr char metalUsage[] = "  PulseHUD --metal -- Game.app|executable [args...]\n";

// Use the system HUD inside Metal applications, including ones that don't use
// a Vulkan loader. exec replaces just this process, leaving the shell untouched.
int launchMetal(int argc, char** argv) {
    int index = 2;
    if (index < argc && (!std::strcmp(argv[index], "--help") || !std::strcmp(argv[index], "-h"))) {
        std::fputs(metalUsage, stdout);
        return 0;
    }
    if (index < argc && !std::strcmp(argv[index], "--")) ++index;
    if (index >= argc) {
        std::fputs(metalUsage, stderr);
        return 2;
    }
    std::string path = argv[index];
    if (path.ends_with(".app") || path.ends_with(".app/")) {
        NSString* directory = [NSFileManager.defaultManager stringWithFileSystemRepresentation:path.c_str()
                                                                                        length:path.size()];
        NSURL* url = [NSURL fileURLWithPath:directory isDirectory:YES];
        NSString* binary = [NSBundle bundleWithURL:url].executablePath;
        if (!binary) {
            std::fprintf(stderr, "PulseHUD: cannot resolve executable for %s\n", path.c_str());
            return 126;
        }
        path = binary.fileSystemRepresentation;
    }
    unsetenv("MTL_HUD_CONFIG_FILE");
    unsetenv("MTL_HUD_POSITION_X");
    unsetenv("MTL_HUD_POSITION_Y");
    if (setenv("MTL_HUD_ENABLED", "1", 1) || setenv("MTL_HUD_ELEMENTS", "fps", 1) ||
        setenv("MTL_HUD_ALIGNMENT", "topright", 1) || setenv("MTL_HUD_DISABLE_MENU_BAR", "1", 1)) {
        std::perror("PulseHUD: cannot configure Metal HUD");
        return 1;
    }
    argv[index] = path.data();
    execvp(path.c_str(), argv + index);
    const int error = errno;
    std::fprintf(stderr, "PulseHUD: %s: %s\n", path.c_str(), std::strerror(error));
    return error == ENOENT ? 127 : 126;
}

NSImage* makeImage(const Hud& hud, NSSize size) {
    // NSBitmapFormatAlphaFirst with little-endian words accepts the shared
    // renderer's premultiplied BGRA bytes, without a per-pixel conversion.
    const NSInteger row = hud.width() * 4;
    const auto pixels = hud.pixels();
    if (pixels.empty() || pixels.size_bytes() != static_cast<size_t>(row * hud.height())) return nil;
    NSBitmapImageRep* bitmap = [[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:nullptr
                      pixelsWide:hud.width()
                      pixelsHigh:hud.height()
                   bitsPerSample:8
                 samplesPerPixel:4
                        hasAlpha:YES
                        isPlanar:NO
                  colorSpaceName:NSDeviceRGBColorSpace
                    bitmapFormat:NSBitmapFormatAlphaFirst | NSBitmapFormatThirtyTwoBitLittleEndian
                     bytesPerRow:row
                    bitsPerPixel:32];
    if (!bitmap.bitmapData) return nil;
    std::memcpy(bitmap.bitmapData, pixels.data(), pixels.size_bytes());
    bitmap.size = size;
    NSImage* image = [[NSImage alloc] initWithSize:size];
    [image addRepresentation:bitmap];
    return image;
}

class Overlay {
    NSPanel* panel = nil;
    NSImageView* view = nil;
    Hud hud;
    int previous = -1;
    CGFloat lastScale = 0;

  public:
    ~Overlay() { [panel orderOut:nil]; }

    bool init(bool lower) {
        panel = [[NSPanel alloc]
            initWithContentRect:NSMakeRect(0, 0, 1, 1)
                      styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                        backing:NSBackingStoreBuffered
                          defer:NO];
        if (!panel) return false;
        panel.opaque = NO;
        panel.backgroundColor = NSColor.clearColor;
        panel.hasShadow = NO;
        panel.ignoresMouseEvents = YES;
        panel.hidesOnDeactivate = NO;
        panel.level = NSStatusWindowLevel;
        panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                                   NSWindowCollectionBehaviorFullScreenAuxiliary |
                                   NSWindowCollectionBehaviorIgnoresCycle;
        view = [[NSImageView alloc] initWithFrame:panel.contentView.bounds];
        if (!view) return false;
        view.imageScaling = NSImageScaleNone;
        panel.contentView = view;
        return update(0, lower);
    }

    bool update(int fps, bool lower) {
        NSScreen* screen = NSScreen.mainScreen;
        if (!screen) screen = NSScreen.screens.firstObject;
        if (!screen) {
            // A display can disappear temporarily during a monitor change.
            [panel orderOut:nil];
            return previous >= 0;
        }
        const CGFloat scale = screen.backingScaleFactor;
        if (previous != fps || lastScale != scale) {
            if (!hud.render(fps, static_cast<float>(scale))) return false;
            view.image = makeImage(hud, NSMakeSize(hud.width() / scale, hud.height() / scale));
            if (!view.image) return false;
            previous = fps;
            lastScale = scale;
        }
        const NSRect bounds = screen.visibleFrame;
        const NSSize size = view.image.size;
        const NSRect rect =
            NSMakeRect(NSMaxX(bounds) - Hud::rightMargin - size.width,
                       NSMaxY(bounds) - Hud::topMargin(lower) - size.height, size.width, size.height);
        if (!NSEqualRects(panel.frame, rect)) [panel setFrame:rect display:YES];
        if (!panel.isVisible) [panel orderFrontRegardless];
        return true;
    }
};

void processEvents() {
    [NSApp updateWindows];
    NSDate* next = [NSDate dateWithTimeIntervalSinceNow:Hud::refreshInterval.count() / 1000.0];
    while (next.timeIntervalSinceNow > 0) {
        NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                            untilDate:next
                                               inMode:NSDefaultRunLoopMode
                                              dequeue:YES];
        if (!event) break;
        [NSApp sendEvent:event];
    }
}
}  // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc > 1 && !std::strcmp(argv[1], "--metal")) return launchMetal(argc, argv);
        Session session;
        std::optional<Overlay> overlay;
        const auto prepare = [&] {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            [NSApp finishLaunching];
            overlay.emplace();
            if (!overlay->init(session.lower())) {
                std::fputs(
                    "PulseHUD: cannot initialize the macOS overlay. Check the display and Vulkan runtime.\n",
                    stderr);
                return false;
            }
            return true;
        };
        if (!session.launch(argc, argv, prepare)) {
            if (argc <= 1 || session.exitCode() == 0) std::fputs(metalUsage, stderr);
            return session.exitCode();
        }
        while (session.active()) {
            @autoreleasepool {
                const int fps = session.poll();
                if (overlay && !overlay->update(fps, session.lower())) {
                    std::fputs("PulseHUD: cannot render the overlay. Waiting for the game to exit.\n",
                               stderr);
                    // Session still owns the child and forwards signals until it exits.
                    overlay.reset();
                }
                processEvents();
            }
        }
        return overlay ? session.exitCode() : 1;
    }
}
