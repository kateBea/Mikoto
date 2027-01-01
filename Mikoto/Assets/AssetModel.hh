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

#ifndef MIKOTO_ASSETS_ASSET_MODEL_HH
#define MIKOTO_ASSETS_ASSET_MODEL_HH

#include <vector>

#include <EASTL/optional.h>
#include <EASTL/utility.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Math/PointBoundsTree.hh>

#include <Filesystem/File.hh>

#include <Assets/Asset.hh>
#include <Assets/Utility.hh>
#include <Assets/Importer.hh>
#include <Assets/Impostor.hh>

#include <Material/SurfaceMaterial.hh>

#include <Animation/SkinningBounds.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/SkinnedAnimation.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/MeshRenderData.hh>

namespace mikoto::asset {

    using AnimationList = ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<animation::SkinnedAnimation>>;

    /** Immutable imported rig data. Instances keep their poses in Animator. */
    struct ModelRig {
        eastl::string mName{};
        eastl::unique_ptr<animation::Skeleton> mSkeleton{};
        AnimationList mAnimations{};
    };

    /** Everything a model file holds, before it becomes an asset. */
    struct ModelDataDescription {
        eastl::string mName{};

        eastl::vector<MeshNodeDescription> mMeshNodes{};
        eastl::vector<material::SurfaceMaterialDescription> mMaterials{};

        eastl::vector<ModelRig> mRigs{};
        AnimationList mAnimations{};
        eastl::unique_ptr<animation::Skeleton> mSkeleton{};

        /** Texture URI the same way is stored in the materials */
        ankerl::unordered_dense::map<filesystem::Path, renderer::rhi::TextureHandle> mTextures{};
    };

    // These 2 are vec4 because they need to match the bone influence
    // which is maximum bones influence a vertex ( from what we support now )
    inline constexpr core::u32 kMaxBoneInfluence{ 4 };

    /** The parts of a vertex. */
    enum class VertexAttribute {
        ePositions,
        eNormals,
        eTangents,
        eBitangents,
        eUV0,
        eUV1,
        eColors,
        eJoints,
        eWeights,
    };

    /** Whether a model is replaced by pictures of itself far away, and where. */
    struct ImpostorSettings {
        bool mIsEnabled{ true }; /**< where it has any */
        bool mBakesOnImport{};   /**< for plants: the editor takes them when they're missing or older than the model */
        core::f32 mScreenHeight{ 0.06f }; /**< of the view's height: 64 of 1080 lines */

        MKT_NODISCARD auto operator==( const ImpostorSettings & ) const -> bool = default;
    };

    /** What of a mesh stays in memory beside its clusters, for picking, physics, rays and all that doesn't draw clusters. */
    struct StandInSettings {
        bool mIsUsed{}; /**< else it is the full mesh */
        core::u32 mTriangles{ 2'048 }; /**< for each mesh, at most */

        MKT_NODISCARD auto operator==( const StandInSettings & ) const -> bool = default;
    };

    /** What to take from a model file and how, saved beside the model. */
    struct ImportConfiguration {
        // Mesh options
        bool mImportMesh{ true };
        bool mImportCameras{ true };

        /** One mesh per material instead of one per node; skinned and animated meshes stay apart. */
        bool mCombineMeshes{ false };

        /** Dense meshes also as clusters of triangles, drawn at about one triangle a pixel ( renderer::VirtualMesh ). */
        bool mVirtualGeometry{ false };

        /**
         * One mesh per material as well, but what repeats in it is stored once: the branches of a tree, each a node that
         * draws the same mesh ( renderer::VirtualPart ). Only with virtual geometry.
         */
        bool mBuildingBlocks{ false };

        /** For meshes without normals of their own. */
        MissingNormals mMissingNormals{};

        /** For models too large to keep whole. Only with virtual geometry. */
        StandInSettings mStandIn{};

        // Animations options
        bool mImportSkeletons{ true };
        bool mImportAnimations{ true };

        // Transform options
        bool mImportTranslation{ true };
        bool mImportRotation{ true };
        bool mImportScale{ true };

        // Materials options
        bool mImportTextures{ true };
        bool mImportMaterials{ true };
        bool mAnimeMaterials{}; /**< the model's surfaces get the drawn look ( SurfaceMaterial::MakeAnime ); not part of the cooked model */

        /** Not part of the cooked model: they only choose among its levels. */
        renderer::MeshLodSettings mLods{};
        ImpostorSettings mImpostor{};

        /** Persists settings for future streaming and reloads.
         * @param model Source model path whose adjacent .mktimport file is written.
         */
        auto Save( const filesystem::Path& model ) const -> void;

        /** Reads optional import settings beside the model; missing files use defaults.
         * @param model Source model path. Settings use the adjacent .mktimport file.
         * @return Saved settings, or the default import configuration.
         */
        MKT_NODISCARD static auto Load( const filesystem::Path& model ) -> ImportConfiguration;
        MKT_NODISCARD auto operator==( const ImportConfiguration& ) const -> bool = default;

        auto SetImportCameras( bool enable ) noexcept -> ImportConfiguration&;

        MKT_NODISCARD constexpr auto SetImportMesh( bool enable ) noexcept -> ImportConfiguration& { mImportMesh = enable; return *this; }
        MKT_NODISCARD constexpr auto SetCombineMeshes( bool enable ) noexcept -> ImportConfiguration& { mCombineMeshes = enable; return *this; }
        MKT_NODISCARD constexpr auto SetImportSkeletons( bool enable ) noexcept -> ImportConfiguration& { mImportSkeletons = enable; return *this; }
        MKT_NODISCARD constexpr auto SetImportAnimations( bool enable ) noexcept -> ImportConfiguration& { mImportAnimations = enable; return *this; }
        MKT_NODISCARD constexpr auto SetImportTranslation( bool enable ) noexcept -> ImportConfiguration& { mImportTranslation = enable; return *this; }
        MKT_NODISCARD constexpr auto SetImportRotation( bool enable ) noexcept -> ImportConfiguration& { mImportRotation = enable; return *this; }
        MKT_NODISCARD constexpr auto SetImportScale( bool enable ) noexcept -> ImportConfiguration& { mImportScale = enable; return *this; }
        MKT_NODISCARD constexpr auto SetImportTextures( bool enable ) noexcept -> ImportConfiguration& { mImportTextures = enable; return *this; }
        MKT_NODISCARD constexpr auto SetImportMaterials( bool enable ) noexcept -> ImportConfiguration& { mImportMaterials = enable; return *this; }
    };

    /** Which model to load, and how to import it. */
    struct ModelLoadDescription {
        filesystem::FileHandle mFile{};
        renderer::rhi::GraphicsAPI mApi{ renderer::rhi::GraphicsAPI::eInvalid };
        bool mExtractTextures{ true };

        /** Keep imported texture references but leave their residency to materials. */
        bool mDeferTextures{ true };

        ImportConfiguration mImportConfig{};
        filesystem::Path mPath{};
        LoadPriority mPriority{ LoadPriority::eNormal };

        auto LoadTextures( bool value ) -> ModelLoadDescription&;
        auto WithFilePath( filesystem::FileHandle file ) -> ModelLoadDescription&;
    };

    /** Retained authoring data, independent of geometry buffers or scene components. */
    struct PunctualLightDescription {
        core::f32 mLightIntensity{ 1.0f };
        core::float3 mLightColor{ 1.0f };
        renderer::LightType mLightType{ renderer::LightType::eDirectional };
        core::f32 mLightRange{};
        core::f32 mInnerConeAngle{};
        core::f32 mOuterConeAngle{ glm::radians( 45.0f ) };
    };

    /** A mesh's vertices and what goes with them. */
    struct MeshCreateDescription {
        renderer::MeshRenderDataHandle mRenderData{};

        core::float4x4 mTransform{};
        eastl::string_view mName{};
        material::SurfaceMaterialDescription mProperties{};
        core::u32 mMaterialSourceIndex{ ~core::u32{} };
        /** Where the vertices rest once the skeleton has placed them; empty when that is where they are. */
        eastl::vector<core::float3> mRestPositions{};

        // Skin.
        std::vector<animation::SkinningVertex> mSkinningVertices{};
        animation::MeshSkinBinding mSkinBinding{};

        bool mHasGeometry{ true };
        bool mIsLevel{};

        /** Lights and cameras a node carries instead of geometry. */
        eastl::optional<PunctualLightDescription> mPunctualLight{};
        eastl::optional<ModelCameraDescription> mCamera{};

        auto SetName( eastl::string_view name ) -> MeshCreateDescription&;
        auto SetTransform( const core::float4x4& t ) -> MeshCreateDescription&;
        auto SetMaterial( const material::SurfaceMaterialDescription& mat ) -> MeshCreateDescription&;
    };

    /** One mesh, light or camera of a model, with its place in the model. */
    class MeshNode final : public core::INonCopyable {
    public:
        MeshNode(core::u32 index, const MeshCreateDescription& desc);
        MeshNode(asset::MeshNode&& other) noexcept = default;

        MKT_NODISCARD auto HasGeometry() const -> bool;
        MKT_NODISCARD auto IsLight() const -> bool;
        MKT_NODISCARD auto IsCamera() const -> bool;
        /** A level of detail of another node, whose mesh it shares: scenes made before levels name it. */
        MKT_NODISCARD auto IsLevel() const -> bool;
        /** Borrowed imported lens data, or no value for a non-camera node. */
        MKT_NODISCARD auto GetCameraDescription() const -> const eastl::optional<ModelCameraDescription>&;
        MKT_NODISCARD auto GetPunctualLight() const -> const eastl::optional<PunctualLightDescription>&;

        MKT_NODISCARD auto GetRenderData() const -> const renderer::MeshRenderDataHandle&;
        MKT_NODISCARD auto GetSkinnedBounds( eastl::span<const core::float4x4> palette,
                                             const core::float4x4& transform ) const -> math::Bounds;

        MKT_NODISCARD auto GetName() -> const eastl::string&;

        MKT_NODISCARD auto GetMeshIndex() const -> core::usize;
        MKT_NODISCARD auto GetTransform() const -> const core::float4x4&;
        MKT_NODISCARD auto GetMaterialSourceIndex() const -> core::u32;
        MKT_NODISCARD auto GetSkinBinding() const -> const animation::MeshSkinBinding&;
        /** The mesh at rest on the processor, for collision, picking and baking. Lives as long as the node. */
        MKT_NODISCARD auto GetCollisionIndices() const -> eastl::span<const core::u32>;
        MKT_NODISCARD auto GetCollisionVertices() const -> eastl::span<const core::float3>;
        MKT_NODISCARD auto GetProperties() const -> const material::SurfaceMaterialDescription&;
        MKT_NODISCARD auto GetSkinningVertices() const -> const std::vector<animation::SkinningVertex>&;
        MKT_NODISCARD auto GetTransformedBounds( const core::float4x4& transform ) const -> math::Bounds;

    private:
        eastl::string mName{};
        core::usize mMeshIndex{};

        renderer::MeshRenderDataHandle mRenderData{};

        material::SurfaceMaterialDescription mProperties{};
        core::u32 mMaterialSourceIndex{ ~core::u32{} };

        core::float4x4 mTransform{ 1.0f }; // Identity by default

        // Only where the skeleton moves the vertices ( MeshCreateDescription::mRestPositions ).
        eastl::vector<core::float3> mRestPositions{};
        math::PointBoundsTree mBoundsTree;

        // Skin.
        std::vector<animation::SkinningVertex> mSkinningVertices{};
        animation::MeshSkinBinding mSkinBinding{};
        animation::SkinningBounds mSkinningBounds{};

        bool mHasGeometry{ true };
        bool mIsLevel{};

        // Lights and cameras a node carries instead of geometry.
        eastl::optional<PunctualLightDescription> mPunctualLight{};
        eastl::optional<ModelCameraDescription> mCamera{};
    };

    /** The parts of a model made in code. */
    struct ModelCreateDescription {
        filesystem::Path mPath{};
        eastl::string mName{};

        AnimationList mAnimations{};
        eastl::unique_ptr<animation::Skeleton> mSkeleton{};
        eastl::vector<ModelRig> mRigs{};
        ankerl::unordered_dense::map<core::u32, MeshNode> mMeshes{};

        auto SetPath(const filesystem::Path& path) -> ModelCreateDescription&;
        auto AddMesh(core::u32 index, const MeshCreateDescription& desc) -> ModelCreateDescription&;
        auto SetName(eastl::string_view name) -> ModelCreateDescription&;
        auto SetSkeleton(eastl::unique_ptr<animation::Skeleton>&& skeleton) -> ModelCreateDescription&;
        auto SetAnimations(AnimationList&& animations) -> ModelCreateDescription&;
    };

    /** A model: its nodes, its armatures and its clips. */
    class Model final : public core::INonCopyable, public core::INonMoveable, public core::ReferenceCounted<Model> {
    public:
        using Description = ModelLoadDescription;
        static constexpr AssetType kType{ AssetType::eModel };

    public:
        explicit Model( ModelCreateDescription&& desc );

        /** Cached payload estimate for streaming budgets; does not include scene arenas. */
        MKT_NODISCARD auto GetResidentMemoryUsage() const -> AssetMemoryUsage;
        MKT_NODISCARD auto GetMeshNodeCount() const -> core::usize;

        MKT_NODISCARD auto GetMeshNode( core::usize index) -> MeshNode&;
        MKT_NODISCARD auto GetMeshNode( core::usize index) const -> const MeshNode&;

        MKT_NODISCARD auto GetName() const -> eastl::string_view;
        MKT_NODISCARD auto GetPath() const -> const filesystem::Path&;

        MKT_NODISCARD auto IsSkinned() const -> bool;
        MKT_NODISCARD auto HasArmature() const -> bool;
        MKT_NODISCARD auto HasAnimations() const -> bool;
        /** Whether any of its meshes has other shapes, such as the expressions of a face. */
        MKT_NODISCARD auto HasMorphTargets() const -> bool;

        /** Gets a rig's immutable skeleton; invalid indices return nullptr. */
        MKT_NODISCARD auto GetSkeleton( core::u32 rig = 0 ) const -> const animation::Skeleton*;

        MKT_NODISCARD auto FindAnimation( eastl::string_view name, core::u32 rig = 0 ) -> animation::SkinnedAnimation*;
        MKT_NODISCARD auto FindAnimation( eastl::string_view name, core::u32 rig = 0 ) const -> const animation::SkinnedAnimation*;

        /** Gets clips bound to one rig, or an empty list for an invalid index.
         * Imported glTF rigs expose the same clip names and source durations,
         * including rest tracks when a clip does not animate that rig.
         */
        MKT_NODISCARD auto GetAnimations( core::u32 rig = 0 ) const -> const AnimationList&;

        /** Shows the model as pictures below a share of the view's height; before anyone draws it. */
        auto SetImpostor( ImpostorHandle impostor, core::f32 screenHeight ) -> void;
        MKT_NODISCARD auto GetImpostor() const -> const ImpostorHandle&;
        MKT_NODISCARD auto GetImpostorScreenHeight() const -> core::f32;
        /** The node whose actor brings the card for all of them: the first with a mesh. */
        MKT_NODISCARD auto GetImpostorCarrier() const -> core::usize;

        /** Its import settings ask for pictures, and there are none or older ones. */
        auto SetWantsImpostor( bool value ) -> void;
        MKT_NODISCARD auto WantsImpostor() const -> bool;

        /** Stable model-local indices used by MeshSkinBinding::mRigIndex. */
        MKT_NODISCARD auto GetRigs() const -> const eastl::vector<ModelRig>&;

        ~Model() override = default;

    protected:
        AssetMemoryUsage mMemoryUsage{};
        filesystem::Path mPath{};
        eastl::string mName{};

        eastl::vector<ModelRig> mRigs{};

        // ( Mesh index, mesh node )
        ankerl::unordered_dense::map<core::u32, MeshNode> mMeshes{};

        ImpostorHandle mImpostor{};
        core::f32 mImpostorScreenHeight{};
        bool mWantsImpostor{};

    private:
        // Only the factory can construct models
        friend class MeshFactory;
    };

    using ModelHandle = core::Ref<Model>;
}

#endif// MIKOTO_ASSETS_ASSET_MODEL_HH
