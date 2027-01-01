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

#ifndef MIKOTO_ASSETS_IMPORTER_HH
#define MIKOTO_ASSETS_IMPORTER_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/string_view.h>

#include <Memory/BufferSpan.hh>

#include <Animation/SkinningPalette.hh>
#include <Animation/SkinnedAnimation.hh>

#include <Renderer/Core/Light.hh>
#include <Renderer/Core/MorphTargets.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::asset {

    struct ModelLoadDescription;
    struct ImportedModel;

    /** Aligned to make it easy to use in shaders */
    struct alignas( 16 ) VertexDescription_Std430Alignment {
        core::float3 mPosition{};
        /**
         * meshoptimizer compares complete vertex bytes while reindexing, so
         * the explicit std430 padding must always have a deterministic value.
         */
        core::f32 mPad0{};

        core::float3 mNormals{};
        core::f32 mPad1{};

        core::float4 mColors{ 1.0f, 1.0f, 1.0f, 1.0f };

        core::float2 mUv0{};
        core::float2 mUv1{};

        /**
         * Keep palette indices integer from import through the raw GPU stream.
         * An unused influence has zero weight; it needs no negative joint sentinel.
         */
        core::uint4 mJoints0{};
        core::float4 mWeights0{};

        core::uint4 mJoints1{};
        core::float4 mWeights1{};
    };

    /** A vertex as importers write it, before it is packed for the GPU Device. */
    struct VertexDescription {
        core::float3 mPosition{};

        core::float3 mNormals{};

        core::float4 mColors{ 1.0f, 1.0f, 1.0f, 1.0f };

        core::float2 mUv0{};
        core::float2 mUv1{};

        /**
         * Keep palette indices integer from import through the raw GPU stream.
         * An unused influence has zero weight; it needs no negative joint sentinel.
         */
        core::uint4 mJoints0{};
        core::float4 mWeights0{};

        core::uint4 mJoints1{};
        core::float4 mWeights1{};
    };

    /** Which normals a mesh gets that comes without any. */
    enum class NormalMode : core::u8 {
        eSmooth,  /**< over all edges */
        eByAngle, /**< but for edges sharper than an angle */
        eHard,    /**< every triangle is flat */
        eCount,
    };

    struct MissingNormals {
        NormalMode mMode{ NormalMode::eSmooth };
        core::f32 mAngle{ 45.0f }; /**< in degrees, for eByAngle */

        MKT_NODISCARD auto operator==( const MissingNormals & ) const -> bool = default;
    };

    /** Imported lens data, independent of scene components. Node transforms supply the pose. */
    struct ModelCameraDescription {
        /** Vertical perspective field of view, in radians. */
        core::f32 mVerticalFieldOfView{ glm::radians( 45.0f ) };
        core::f32 mNearPlane{ 0.1f };
        /** Omission preserves glTF's unbounded far distance. */
        eastl::optional<core::f32> mFarPlane{};
        /** Omission uses the consuming viewport's aspect ratio. */
        eastl::optional<core::f32> mAspectRatio{};
        /** Full vertical extent in world units, twice glTF's ymag. */
        core::f32 mOrthographicHeight{ 2.0f };
        bool mOrthographic{};
    };

    /** A node of a model file as an importer found it. */
    struct MeshNodeDescription {
        eastl::string mName{};
        core::i32 mSourceNodeIndex{ -1 };
        /** Aliases keep their own transform/skin; only this canonical entry owns vertex/index data. */
        core::i32 mGeometrySourceIndex{ -1 };
        /** The node this one is a coarser version of: a level of detail, not a thing of its own. */
        core::i32 mLevelOf{ -1 };
        animation::MeshSkinBinding mSkinBinding{};

        core::float4x4 mTransform{ 1.0f }; /**< Identity by default */

        eastl::vector<core::u32> mIndices{};
        eastl::vector<VertexDescription_Std430Alignment> mVertices{};
        /** Other shapes of the mesh, such as closed eyes. */
        eastl::vector<renderer::MorphTarget> mMorphTargets{};

        /** Unsigned because it needs at least one material */
        core::u32 MaterialIndex{};

        /**
         * Geometry and light presence are independent. A light-only node has
         * no vertex/index payload and must bypass mesh allocation.
         */
        bool mHasGeometry{ true };

        eastl::optional<ModelCameraDescription> mCamera{};

        /** KHR_lights_punctual */
        bool mIsPunctualLight{ false };

        core::f32 mLightIntensity{ 1.0f };
        core::float3 mLightColor{ 1.0f, 1.0f, 1.0f };
        renderer::LightType mLightType{ renderer::LightType::eDirectional };

        /** Zero preserves an omitted (unbounded) glTF range; authored ranges are metres. */
        core::f32 mLightRange{};

        /** glTF stores cone half-angles in radians. Convert only at scene creation. */
        core::f32 mInnerConeAngle{};
        core::f32 mOuterConeAngle{ glm::radians( 45.0f ) };
    };

    /** Reads one kind of model file. */
    class ModelImporter {
    public:
        explicit ModelImporter( renderer::rhi::IGpuDevice* device );

        virtual auto Import( const ModelLoadDescription& description, ImportedModel& out ) -> void = 0;

        virtual ~ModelImporter() = default;

    protected:
        renderer::rhi::IGpuDevice* mDevice{ nullptr };
    };

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_IMPORTER_HH
