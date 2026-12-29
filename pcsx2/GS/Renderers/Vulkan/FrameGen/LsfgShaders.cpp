// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Ported from Eden (eden-emu PR #4263), src/video_core/renderer_vulkan/present/lsfg_shaders.cpp.
// Logic unchanged apart from the fp16 gate — see below.
// See FrameGenTypes.h and LsfgVkCompat.h.

#include <algorithm>

#include "common/Console.h"

#include "GS/GS.h"

#include "LosslessDll.h"
#include "LsfgShaders.h"
#include "LsfgUtil.h"
#include "LsfgVkCompat.h"

namespace Vulkan {

LsfgShaders::LsfgShaders(const Device& device) {
    if (!device.IsVulkanMemoryModelSupported() || !device.HasNullDescriptor()) {
        failure = "device lacks the Vulkan memory model or nullDescriptor";
        return;
    }

    // Eden's two lines: the half-precision family when the user asks for it and the device has
    // shaderFloat16, which GSDeviceVK enables only while GSConfig.LsfgFp16 is on. Without the
    // feature a module declaring Float16 is invalid usage, whatever the GPU could do.
    const bool want_fp16 = GSConfig.LsfgFp16 && device.IsFloat16Supported();

    VideoCore::FrameGen::ShaderModules code;
    switch (VideoCore::FrameGen::LoadShaderModules(code, want_fp16)) {
    case VideoCore::FrameGen::LosslessStatus::Ok:
        break;
    case VideoCore::FrameGen::LosslessStatus::NotInstalled:
        failure = "no Lossless.dll";
        return;
    case VideoCore::FrameGen::LosslessStatus::UnreadableFile:
        failure = "Lossless.dll unreadable";
        return;
    case VideoCore::FrameGen::LosslessStatus::NotPortableExecutable:
        failure = "not a DLL";
        return;
    case VideoCore::FrameGen::LosslessStatus::MissingShaders:
        failure = "no usable shaders in this Lossless.dll";
        return;
    case VideoCore::FrameGen::LosslessStatus::TranslationFailed:
        failure = "shader translation failed";
        return;
    }

    for (const auto& [id, words] : code) {
        modules.emplace(id, CreateWrappedShaderModule(device, words));
    }
    // The loader gives fp32 when the DLL has no half-precision family that can run here, so say which
    // one actually came in.
    fp16 = std::ranges::any_of(code, [](const auto& module) {
        return VideoCore::FrameGen::DeclaresFloat16(module.second);
    });
    if (GSConfig.LsfgFp16) {
        Console.WriteLn(fp16 ? "LSFG: half-precision shaders." :
                        !device.IsFloat16Supported() ?
                               "LSFG: half precision asked for, but the device has no shaderFloat16; full precision." :
                               "LSFG: this Lossless.dll has no half-precision shaders that can run here (Lossless Scaling 3.3 and later ship none); full precision.");
    }
    valid = true;
}

bool LsfgShaders::HasLsfg4() const {
    for (u32 id = VideoCore::FrameGen::Lsfg4Shader::FIRST; id <= VideoCore::FrameGen::Lsfg4Shader::LAST; ++id) {
        if (!modules.contains(id)) {
            return false;
        }
    }
    return true;
}

VkShaderModule LsfgShaders::Get(u32 shader_id) const {
    const auto hit = modules.find(shader_id);
    return hit == modules.end() ? VK_NULL_HANDLE : *hit->second;
}

} // namespace Vulkan
