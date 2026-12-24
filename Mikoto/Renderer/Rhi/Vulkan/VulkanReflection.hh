//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_REFLECTION_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_REFLECTION_HH

#include <EASTL/span.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Reflection.hh>

namespace mikoto::renderer::vulkan {

    /** Reads what an entry point expects out of its SPIR-V. @p sourceName is for errors. */
    MKT_NODISCARD auto ReflectSpirv( eastl::span<const core::u32> code, const eastl::string &entryPoint, const eastl::string &sourceName ) -> rhi::ShaderInterface;
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_REFLECTION_HH
