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

#ifndef MIKOTO_RENDERER_RAY_TRACING_RAY_TRACING_HH
#define MIKOTO_RENDERER_RAY_TRACING_RAY_TRACING_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/MeshMaterialInfo.hh>
#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {

    // Transport options shared by the hybrid renderer and full path tracer.
    struct RayTracingConfiguration {
        static constexpr core::u32 kMaxPathSamplesPerFrame{ 1024 };
        static constexpr core::u32 kMaxShadowSamplesPerFrame{ 16 };

        bool mPathTracingEnabled{};

        bool mShadowsEnabled{};
        bool mReflectionsEnabled{};
        bool mGlobalIlluminationEnabled{};
        bool mAmbientOcclusionEnabled{};

        bool mUseCosineWeightedAoSampling{ true };
        core::u32 mAoSamplesPerFrame{ 2 };
        core::f32 mAoMaxDistance{};// Zero selects PBRT's unlimited-distance default.

        core::u32 mShadowSamplesPerFrame{ 1 };
        core::u32 mReflectionMaxBounces{ 4 };

        // Shared indirect sampling budget for hybrid reflections and diffuse GI.
        core::u32 mRayGiSamplesPerFrame{ 1 };
        core::u32 mRayGiMaxBounces{ 2 };

        core::u32 mPathSamplesPerFrame{ 2 };
        core::u32 mPathMaxBounces{ 8 };
        core::u32 mPathMaxSamples{ 4096 };

        auto Sanitize() -> void;
    };

    inline constexpr core::u64 kRevisionHashSeed{ 1469598103934665603ull };
    inline constexpr core::u64 kRevisionHashPrime{ 1099511628211ull };

    inline constexpr core::u32 kTriangleIndexCount{ 3 };
    inline constexpr core::usize kPositionStreamStride{ 3 * sizeof( core::f32 ) };// Packed by MeshRenderData.
    inline constexpr core::u32 kInstanceTransformRows{ 3 };
    inline constexpr core::u32 kInstanceTransformColumns{ 4 };
    inline constexpr core::i32 kInvalidTextureIndex{ -1 };
    inline constexpr core::u32 kRayHitPayloadBytes{ 56 };// Hit in PathTracing_Common.slang.
    inline constexpr core::u32 kOcclusionHistoryLimit{ 4096 };
    inline constexpr core::u32 kHybridHistoryLimit{ 256 };

    // Shape streams in MeshStream order (position, normal, colour, UV0, UV1), stored as
    // float3, float3, float4, float2 and float2 per vertex like the raster arena.
    inline constexpr core::u32 kRayStreamCount{ 5 };
    inline constexpr eastl::array<core::u32, kRayStreamCount> kRayStreamStrides{ 12, 12, 16, 8, 8 };

    // InstanceRecord::mFlags; mirror PathTracing_Common.slang. Without the arena bit the
    // shape lives in the ray-traced buffers packed on the CPU. With the deformed bit its
    // positions and normals come from the GPU-deformed buffer ( float4 each ) instead;
    // indices, colours and UVs still come from the arena.
    inline constexpr core::u32 kRayInstanceArenaBit{ 1u << 0 };
    inline constexpr core::u32 kRayInstanceDeformedBit{ 1u << 1 };

    // Bottom-level build sources, selected by FGAccelerationGeometry::mSource.
    inline constexpr core::u32 kRayPackedSource{ 0 };
    inline constexpr core::u32 kRayArenaSource{ 1 };
    inline constexpr core::u32 kRayDeformedSource{ 2 };// deformed positions, arena indices
    inline constexpr core::u32 kRayDeformedStride{ 16 };// float4 per deformed position or normal

    // FrameConstants::mOptions.z; mirror PathTracing_Common.slang without
    // changing the frame-buffer layout shared by every ray-generation variant.
    inline constexpr core::u32 kHybridReflectionsOption{ 1u << 0 };
    inline constexpr core::u32 kHybridGiOption{ 1u << 1 };
    inline constexpr core::u32 kHybridShadowHistoryOption{ 1u << 2 };

    // Path tracing reads the material record every renderer shares. Its texture
    // indices address this scene's texture list until the frame resolves them.
    using Material = MeshMaterialInfo;

    struct Light {
        core::float4 mPositionType{};
        core::float4 mDirectionRadius{};
        core::float4 mColorIntensity{};
        core::float4 mSpot{};// Cone cosines (xy), emitting sphere radius / solar half-angle in radians (z).
    };

    struct RectangleEmitter {
        eastl::array<core::float3, 4> mCorners{};
        core::float3 mNormal{};
        core::float3 mRadiance{};
        bool mTwoSided{};
    };

    // CPU snapshot used to detect scene changes and pack the GPU scene records.
    struct MeshInstance {
        Material mMaterial{};
        core::u64 mShapeRevision{};
        MeshRenderDataHandle mMesh{};
        core::float4x4 mTransform{ 1.0f };
        eastl::vector<core::float4x4> mPalette{};
        core::float4 mFoliageMotion{};
        core::float4 mFoliageShape{};
        core::float4 mFoliageWind{};
        const material::SurfaceMaterial *mMaterialSource{};

        core::u32 mSlot{ ~0u };// raster instance slot, for GPU deformation

        bool mMeshEmitter{};
        bool mDeformed{};   // skinned, wind-blown or displaced
        bool mGpuDeformed{};// deformed on the GPU from the raster scene; otherwise the CPU packs its posed shape
        bool mFoliage{};    // wind moves it every frame
    };

    struct SceneInputs {
        eastl::vector<const material::MaterialGraphProgram*> mGraphPrograms{};
        ankerl::unordered_dense::map<const material::SurfaceMaterial*, core::u32> mGraphIndices{};
        eastl::vector<Light> mLights{};
        eastl::vector<MeshInstance> mMeshes{};
        eastl::vector<rhi::TextureHandle> mTextures{};
        eastl::vector<RectangleEmitter> mRectangleEmitters{};

        ankerl::unordered_dense::map<const rhi::ITexture *, core::i32> mTextureIndices{};

        core::i32 mEnvironmentIndex{ kInvalidTextureIndex };
        core::u32 mEnvironmentFaceBase{};
        core::u64 mHash{ kRevisionHashSeed };
        core::u64 mTopologyHash{ kRevisionHashSeed };
        core::u64 mLightingHash{ kRevisionHashSeed };

        bool mCubeEnvironment{};

        // Material references use these local indices until the frame resolves descriptors.
        MKT_NODISCARD auto AddTexture( const rhi::TextureHandle &texture ) -> core::i32 {
            if ( !texture || texture->GetDimension() != rhi::TextureDimension::eTexture2D ) {
                return kInvalidTextureIndex;
            }

            const auto [slot, added]{ mTextureIndices.try_emplace( texture.GetPtr(), core::as<core::i32>( mTextures.size() ) ) };

            if ( added ) {
                mTextures.push_back( texture );
            }

            return slot->second;
        }
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_RAY_TRACING_RAY_TRACING_HH
