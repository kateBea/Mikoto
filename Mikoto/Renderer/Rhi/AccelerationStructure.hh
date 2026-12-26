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

#ifndef MIKOTO_RENDERER_RHI_ACCELERATION_STRUCTURE_HH
#define MIKOTO_RENDERER_RHI_ACCELERATION_STRUCTURE_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/ShaderResource.hh>

namespace mikoto::renderer::rhi {

    /** A mesh, or a scene of them. */
    enum class AccelStructureType {
        eBottomLevel,
        eTopLevel
    };

    /** How a bottom level follows a mesh whose vertices change. */
    enum class AccelStructureUpdate {
        eNever, /**< Built for good; Compact makes it smaller. */
        eRefit, /**< Its boxes can be moved to the new vertices, which is much cheaper than another build. */
    };

    /** What rays are traced against: a mesh ( bottom level ) or a scene of meshes ( top level ). */
    class IAccelerationStructure : public ShaderResource {
    public:
        using ShaderResource::Initialize;

        /**
         * Where instances and shaders find it. It has to be built before anything traces it
         * ( ICommandList::Build ), on the graphics queue; the same submission may do both.
         */
        virtual auto GetAddress() const -> DeviceAddress = 0;

        virtual auto GetType() const -> AccelStructureType = 0;

        ~IAccelerationStructure() override = default;
    };

    using AccelStructureHandle = core::Ref<IAccelerationStructure>;

    /**
     * Opacity micromaps ( VK_EXT_opacity_micromap, DXR 1.2 ): each triangle of a geometry is
     * split into 4^level micro-triangles, ordered along the "bird curve", each carrying an opacity
     * state, so traversal drops transparent parts of alpha-tested triangles without running any
     * shader. Values match VkOpacityMicromapFormatEXT and D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT.
     */
    enum class OpacityMicromapFormat : core::u16 {
        eTwoState = 1, /**< one bit per micro-triangle: transparent or opaque */
        eFourState = 2, /**< two bits: transparent, opaque, unknown-transparent, unknown-opaque */
    };

    /**
     * A triangle's index into the array, or one of these, as both APIs define them: the whole
     * triangle takes that state and needs no micromap.
     */
    inline constexpr core::i32 kOpacityMicromapFullyTransparent{ -1 };
    inline constexpr core::i32 kOpacityMicromapFullyOpaque{ -2 };

    /**
     * One micromap in the array: where its packed states start in the state bytes, and its shape.
     * The layout of VkMicromapTriangleEXT and D3D12_RAYTRACING_OPACITY_MICROMAP_DESC.
     */
    struct OpacityMicromapTriangle {
        core::u32 mByteOffset{};
        core::u16 mSubdivisionLevel{};
        OpacityMicromapFormat mFormat{ OpacityMicromapFormat::eTwoState };
    };

    /** Which parts of the triangles are opaque, clear or in between. */
    struct OpacityMicromapCreateDescription {
        eastl::string mName{};
        /** States packed from the least significant bit of each byte, per micromap. */
        eastl::vector<core::ubyte> mStates{};
        eastl::vector<OpacityMicromapTriangle> mMicromaps{};
        /** Per geometry triangle: a micromap index, or a kOpacityMicromapFully* value. */
        eastl::vector<core::i32> mIndices{};
    };

    /** Lets rays pass clear parts of alpha-tested triangles without running a shader. */
    class IOpacityMicromap : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        ~IOpacityMicromap() override = default;
    };

    using OpacityMicromapHandle = core::Ref<IOpacityMicromap>;

    /** A bottom level placed in a scene. */
    struct RayTracingInstance {
        AccelStructureHandle mBottomLevel{};
        /** Row-major 3x4 object-to-world transform, identical on both APIs. */
        eastl::array<float, 12> mTransform{ 1, 0, 0, 0,
            0, 1, 0, 0, 0, 0, 1, 0 };
        core::u32 mInstanceID{};
        core::u8 mMask{ 0xFF };

        /** Rays that skip back faces still hit this instance's. */
        bool mIsDoubleSided{ true };
        /** Off: a ray asks the shader about each hit ( cut-outs, blended surfaces ) where one can answer. */
        bool mIsOpaque{ true };
    };

    /** The triangles of a bottom level, or the instances of a top level. */
    struct AccelStructureCreateDescription {
        AccelStructureType mType{ AccelStructureType::eBottomLevel };
        // One opaque triangle geometry. Positions are float3, the first one at mVertexOffset;
        // indices are uint32. Input buffers must declare AccelStructureBuildInput usage.
        BufferHandle mVertices{};
        BufferHandle mIndices{};

        core::u32 mVertexCount{};
        core::u32 mVertexStride{ 12 };
        core::u32 mIndexCount{};

        core::usize mVertexOffset{}; /**< Byte offset of this mesh's first position in the vertex buffer. */
        core::usize mIndexOffset{}; // Byte offset of this mesh in the index buffer.
        /**
         * Optional: per-triangle opacity, baked for this geometry's triangles ( one index each ).
         * The micromap decides opacity where it is set, in place of the opaque flag.
         */
        OpacityMicromapHandle mOpacityMicromap{};
        eastl::vector<RayTracingInstance> mInstances{};

        AccelStructureUpdate mUpdate{ AccelStructureUpdate::eNever };
        /** Nonzero: room for a compacted copy of another bottom level, which Compact fills. It has no geometry of its own. */
        core::usize mCompactedSize{};
    };

    /** One structure to build. */
    struct AccelStructureBuild {
        IAccelerationStructure *mStructure{};
        /** Keeps the structure and moves its boxes; it has to be built already, with AccelStructureUpdate::eRefit. */
        bool mIsRefit{};
    };
}

#endif// MIKOTO_RENDERER_RHI_ACCELERATION_STRUCTURE_HH

