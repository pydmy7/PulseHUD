#pragma once

// Optional Objective-C++ integration for a Metal renderer that you build.
// Launch via PulseHUD --native -- ./Game. Call pulseTrackDrawable(drawable)
// once per drawable, before scheduling its presentation.
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include "FrameSender.h"

inline void pulseTrackDrawable(id<CAMetalDrawable> drawable) {
    if (!drawable) return;
    // A layer is stable across frames, while the individual drawables rotate.
    const auto chain = reinterpret_cast<uintptr_t>((__bridge const void*)drawable.layer);
    [drawable addPresentedHandler:^(id<MTLDrawable> frame) {
      if (frame.presentedTime > 0.0) pulseSendFrame(chain);
    }];
}
