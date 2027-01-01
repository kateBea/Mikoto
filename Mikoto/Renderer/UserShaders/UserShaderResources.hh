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


// What a project's own shaders work with: buffers and textures that live as long as a script keeps them, and
// the values of a shader's parameters by name.

#ifndef MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_RESOURCES_HH
#define MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_RESOURCES_HH

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/variant.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

#include <Shaders/ShaderReflection.hh>

namespace mikoto::renderer {

    /** What a resource parameter holds without a resource ( kMktNoTexture ). */
    inline constexpr core::u32 kNoUserResource{ ~core::u32{} };

    /** What every call can ask about the frame; MktFrame in Mikoto.slang. */
    struct UserShaderFrame {
        core::u64 mCamera{};
        core::f32 mTime{};
        core::f32 mDeltaTime{};
        core::u32 mFrameIndex{};
        core::u32 mDepth{ kNoUserResource };
        core::u32 mNormals{ kNoUserResource };
        core::u32 mMotion{ kNoUserResource };
        core::uint2 mViewSize{};
        core::u32 mLinearWrap{};
        core::u32 mLinearClamp{};
        core::u32 mPointWrap{};
        core::u32 mPointClamp{};
    };

    /** What one call gets; MktCall in Mikoto.slang. */
    struct UserShaderCall {
        core::u64 mParameters{};
        core::u64 mFrame{};
        core::u64 mVertices{};
        core::u64 mIndices{};
        core::float4x4 mTransform{ 1.0f };
        core::u32 mColor{ kNoUserResource };
        core::f32 mWeight{ 1.0f };
    };

    MKT_STATIC_ASSERT( sizeof( UserShaderFrame ) == 56, "Must match MktFrame." );
    MKT_STATIC_ASSERT( sizeof( UserShaderCall ) == 104, "Must match MktCall." );
    MKT_STATIC_ASSERT( sizeof( UserShaderCall ) <= rhi::kMaxPushConstantSize, "Calls travel as push constants." );

    /** One corner of a mesh; MeshVertex in Mikoto.slang. */
    struct UserMeshVertex {
        core::float3 mPosition{};
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
        core::float2 mUv{};
    };

    /** Memory on the GPU Device that shaders read and write. Starts as zeros. */
    struct UserBuffer {
        eastl::string mName{};
        core::u32 mCount{};
        core::u32 mStride{};
        eastl::shared_ptr<FGSharedBufferStorage> mStorage{};

        /** Instead of the storage where shaders can't write: every view brings these along ( UserSlots.hh ). */
        eastl::vector<core::ubyte> mBytes{};

        MKT_NODISCARD auto GetSizeBytes() const -> core::usize { return core::usize{ mCount } * mStride; }
    };

    /** A picture that shaders read and write, and draws can go into. Starts black and transparent. */
    struct UserTexture {
        eastl::string mName{};
        core::uint2 mSize{};
        rhi::Format mFormat{ rhi::Format::eRGBA16_FLOAT };
        eastl::shared_ptr<FGSharedTextureStorage> mStorage{};
    };

    /** A mesh as one corner after another, for DrawMesh. */
    struct UserMesh {
        core::u32 mIndexCount{};
        core::float3 mCenter{};
        core::f32 mRadius{};
        eastl::shared_ptr<UserBuffer> mVertices{};
        eastl::shared_ptr<UserBuffer> mIndices{};
    };

    /** Whether shaders find resources by number ( Vulkan, Direct3D 12 ). Elsewhere they get them through a few slots, can't write, and only draw. */
    MKT_NODISCARD auto HasUserTables() -> bool;

    /** Throws when the device refuses. Indirect arguments can come out of every buffer. */
    MKT_NODISCARD auto CreateUserBuffer( core::u32 count, core::u32 stride, eastl::string_view name, eastl::span<const core::ubyte> contents = {} ) -> eastl::shared_ptr<UserBuffer>;
    MKT_NODISCARD auto CreateUserTexture( core::uint2 size, rhi::Format format, eastl::string_view name ) -> eastl::shared_ptr<UserTexture>;

    /** Something a pass of a view names before it exists ( UserPass ). */
    struct UserPassResource {
        enum class Kind : core::u8 {
            eColor,   /**< the view's picture so far */
            eDepth,   /**< the depth buffer */
            eNormals, /**< the directions surfaces face */
            eMotion,  /**< how far surfaces moved; only with temporal anti-aliasing */
            eScene,   /**< what rays meet */
            eTexture, /**< one the pass declared */
            eBuffer,  /**< one the pass declared */
        };

        Kind mKind{ Kind::eColor };
        core::u32 mIndex{};

        MKT_NODISCARD auto operator==( const UserPassResource & ) const -> bool = default;
    };

    /** A resource that a call's parameters name. */
    struct UserResourceUse {
        eastl::shared_ptr<UserBuffer> mBuffer{};
        eastl::shared_ptr<UserTexture> mTexture{};

        /** An image of the project, where it gets a slot when the view draws. */
        rhi::TextureHandle mImage{};

        // Known only while the pass records: the number goes into the parameters then.
        eastl::optional<UserPassResource> mPassResource{};
        core::u32 mOffset{}; /**< of the number, from the first byte of the call's parameters */

        bool mWrites{};
    };

    /**
     * The values of a shader's parameters, by name. They stay when the shader is compiled again, and a name
     * that the shader no longer has is simply not used.
     */
    class UserShaderParameters final {
    public:
        auto Clear() -> void;

        /** One to four numbers. They become whole numbers where the shader wants them. */
        auto SetNumbers( eastl::string_view name, eastl::span<const core::f64> values ) -> void;
        auto SetMatrix( eastl::string_view name, const core::float4x4 &value ) -> void;
        auto SetBuffer( eastl::string_view name, eastl::shared_ptr<UserBuffer> value ) -> void;
        auto SetTexture( eastl::string_view name, eastl::shared_ptr<UserTexture> value ) -> void;

        /** A texture of the project; it is only read. */
        auto SetTexture( eastl::string_view name, rhi::TextureHandle value ) -> void;
        auto SetPassResource( eastl::string_view name, UserPassResource value ) -> void;

        /**
         * Adds the bytes the shader reads to @p bytes, aligned, and the resources to @p uses. Numbers nobody
         * set have the value the shader gives them.
         *
         * @returns What is wrong, for the person who wrote the script; empty when all is well. Nothing was added then.
         */
        MKT_NODISCARD auto Pack( const shaders::ShaderParameterLayout &layout, eastl::vector<core::ubyte> &bytes, eastl::vector<UserResourceUse> &uses ) const
            -> eastl::string;

        /** Bytes between the parameters of two calls. */
        static constexpr core::usize kAlignment{ 16 };

    private:
        // [Internal types]
        struct Numbers {
            eastl::array<core::f64, 4> mValues{};
            core::u32 mCount{};
        };

        using Value = eastl::variant<Numbers, core::float4x4, eastl::shared_ptr<UserBuffer>, eastl::shared_ptr<UserTexture>, rhi::TextureHandle, UserPassResource>;

    private:
        // [Internal usage]
        auto Set( eastl::string_view name, Value value ) -> void;

    private:
        eastl::hash_map<eastl::string, Value> mValues{};
    };

    /** Why a value doesn't fit the parameter it was set for, or empty. */
    MKT_NODISCARD auto DescribeParameters( const shaders::ShaderParameterLayout &layout ) -> eastl::string;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_USER_SHADERS_USER_SHADER_RESOURCES_HH
