// ARMSX2VideoShader.mm — a RetroArch preset over a video's pictures
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2VideoShader.h"

// PS2 Mode's only.
#ifdef ARMSX2_PS2_MODE
#ifdef ARMSX2_HAS_LIBRASHADER
#define LIBRA_RUNTIME_METAL
#include "librashader.h"

static bool Succeeded(const char* what, libra_error_t error)
{
    if (!error)
        return true;
    char* message = nullptr;
    if (libra_error_write(error, &message) == 0 && message)
    {
        NSLog(@"[PS2Mode] video shader %s failed: %s", what, message);
        libra_error_free_string(&message);
    }
    libra_error_free(&error);
    return false;
}
#endif

@implementation ARMSX2VideoShader
{
#ifdef ARMSX2_HAS_LIBRASHADER
    libra_mtl_filter_chain_t _chain;
    size_t _frame;
#endif
}

- (nullable instancetype)initWithPreset:(NSString *)path parameters:(NSDictionary<NSString *, NSNumber *> *)parameters
                                  queue:(id<MTLCommandQueue>)queue
{
    self = [super init];
#ifdef ARMSX2_HAS_LIBRASHADER
    libra_shader_preset_t preset = nullptr;
    if (!self || !Succeeded("preset", libra_preset_create(path.UTF8String, &preset)))
        return nil;
    // create() takes the preset whether it works or not.
    if (!Succeeded("chain", libra_mtl_filter_chain_create(&preset, queue, nullptr, &_chain)))
        return nil;
    for (NSString* name in parameters)
        Succeeded("parameter", libra_mtl_filter_chain_set_param(&_chain, name.UTF8String, parameters[name].floatValue));
    return self;
#else
    return nil;
#endif
}

- (void)dealloc
{
#ifdef ARMSX2_HAS_LIBRASHADER
    if (_chain)
        libra_mtl_filter_chain_free(&_chain);
#endif
}

- (BOOL)encodeInto:(id<MTLCommandBuffer>)commands source:(id<MTLTexture>)source target:(id<MTLTexture>)target
{
#ifdef ARMSX2_HAS_LIBRASHADER
    const libra_viewport_t viewport = {0.0f, 0.0f, static_cast<uint32_t>(target.width), static_cast<uint32_t>(target.height)};
    return Succeeded("frame", libra_mtl_filter_chain_frame(&_chain, commands, _frame++, source, target, &viewport, nullptr, nullptr));
#else
    return NO;
#endif
}

@end
#endif
