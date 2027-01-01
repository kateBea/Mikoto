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

// How a project's shaders get their data on GPU Devices without descriptor tables and addresses ( Direct3D 11, OpenGL ):
// UserShaderSlots.slang.

#ifndef MIKOTO_RENDERER_USER_SHADERS_USER_SLOTS_HH
#define MIKOTO_RENDERER_USER_SHADERS_USER_SLOTS_HH

#include <EASTL/span.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Descriptor.hh>

namespace mikoto::renderer {

    /** What one draw or effect gets; MktSlotCall in the shader. */
    struct UserSlotCall {
        core::float4x4 mTransform{ 1.0f };

        // The camera.
        core::float4x4 mView{ 1.0f };
        core::float4x4 mProjection{ 1.0f };
        core::float4x4 mInverseProjection{ 1.0f };
        core::float4x4 mInverseViewProjection{ 1.0f };
        core::float4 mViewPosition{};

        core::f32 mTime{};
        core::f32 mDeltaTime{};
        core::u32 mFrameIndex{};
        core::f32 mWeight{ 1.0f };
        core::uint2 mViewSize{};
        core::u32 mHasDepth{};

        // Where things begin among the words, in steps of four words.
        core::u32 mParameters{};
        core::u32 mVertices{};
        core::u32 mIndices{};

        core::f32 mExposure{ 1.0f };
        core::u32 mPadding{};
    };

    MKT_STATIC_ASSERT( sizeof( UserSlotCall ) == 384, "Must match MktSlotCall." );

    inline constexpr core::u32 kUserCallSlot{};
    inline constexpr core::u32 kUserSamplerSlot{ 1 };
    inline constexpr core::u32 kUserFirstTextureSlot{ 2 };
    inline constexpr core::u32 kUserTextureSlots{ 8 };
    inline constexpr core::u32 kUserWordSlot{ 10 }; /**< every buffer and all parameters of a frame, as a texture of whole numbers */

    // Of the textures: what an effect works on. A draw may use these, too.
    inline constexpr core::u32 kUserPictureTexture{};
    inline constexpr core::u32 kUserDepthTexture{ 1 };
    inline constexpr core::u32 kUserFirstOwnTexture{ 2 };

    /** Texels in a row of the words' texture, four words each. */
    inline constexpr core::u32 kUserWordColumns{ 1024 };

    MKT_NODISCARD auto GetUserSlotBindings() -> eastl::span<const rhi::BindingLayoutItem>;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_USER_SHADERS_USER_SLOTS_HH
