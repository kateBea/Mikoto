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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_REFLECTION_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_REFLECTION_HH

#include <EASTL/span.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>

#include <Renderer/Rhi/Reflection.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

namespace mikoto::renderer::d3d12 {

    /** Reads what a shader expects out of its DXIL. @p sourceName is for errors. Ray-tracing libraries hold
     * several shaders and aren't read: their layouts are made by hand. */
    MKT_NODISCARD auto ReflectDxil( eastl::span<const core::u8> code, const eastl::string& sourceName ) -> rhi::ShaderInterface;
}// namespace mikoto::renderer::d3d12

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_REFLECTION_HH
