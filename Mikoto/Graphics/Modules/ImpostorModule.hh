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

#ifndef MIKOTO_GRAPHICS_IMPOSTOR_MODULE_HH
#define MIKOTO_GRAPHICS_IMPOSTOR_MODULE_HH

#include <atomic>
#include <chrono>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Assets/Asset.hh>
#include <Assets/AssetModel.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/Impostor.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/WorldRenderGraph.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/FarGroves.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class GeometryModule;
    class ThumbnailPasses;
    struct ViewFrame;
    class WorldRenderState;

    // =================================================
    // Taking the pictures
    // =================================================

    /** What is photographed: a model from a file, or several meshes put together as one. */
    struct ImpostorSubject {
        asset::ModelHandle mModel{};
        /** For each mesh by its index; empty takes the model's own. */
        eastl::vector<core::Ref<material::SurfaceMaterial>> mMaterials{};
        /** The pictures are saved beside it ( asset::Impostor::GetPath ). */
        filesystem::Path mPath{};
    };

    /**
     * Photographs models from all around and saves the pictures beside them ( asset::Impostor ).
     * One model at a time; Update moves it along between frames.
     */
    class ImpostorBaker final {
    public:
        explicit ImpostorBaker( rhi::IGpuDevice &device );

        /** Queues a model that came from a file; one that waits already is not queued again. */
        auto Bake( asset::ModelHandle model, const asset::ImpostorDescription &description = {} ) -> void;
        auto Bake( ImpostorSubject subject, const asset::ImpostorDescription &description ) -> void;

        /** Forgets what waits under the folder @p directory. */
        auto Cancel( const filesystem::Path &directory ) -> void;

        /** Once a frame. @returns The paths of what was saved since the last call. */
        MKT_NODISCARD auto Update() -> eastl::vector<filesystem::Path>;

        MKT_NODISCARD auto IsBaking( const filesystem::Path &path ) const -> bool;
        MKT_NODISCARD auto IsIdle() const -> bool;
        /** What went wrong with the last model; empty if nothing did. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

        auto Shutdown() -> void;

        ~ImpostorBaker();

    private:
        // [Internal types]

        /** The picture's way from the GPU Device to the file, on a worker. */
        struct Cooking;

        struct Job {
            ImpostorSubject mSubject{};
            asset::ImpostorDescription mDescription{};
            eastl::vector<asset::AssetHandle<asset::Texture>> mTextures{};

            eastl::unique_ptr<ThumbnailPasses> mPasses{};
            eastl::unique_ptr<FrameGraph> mGraph{};
            bool mIsDrawn{};
            bool mIsRead{};

            eastl::shared_ptr<Cooking> mCooking{};
        };

    private:
        // [Internal usage]
        auto RequestTextures( Job &job ) const -> void;
        auto Draw( Job &job ) const -> void;
        /** @returns Whether the job is over. */
        auto Advance( Job &job, eastl::vector<filesystem::Path> &finished ) -> bool;

    private:
        rhi::IGpuDevice &mDevice;
        eastl::vector<eastl::unique_ptr<Job>> mJobs{};
        eastl::string mError{};
    };

    // =================================================
    // Cards
    // =================================================

    // =================================================
    // Groves far away
    // =================================================

    /** A card outside of the scene's geometry; mirrors FarCard in base/ImpostorCard_Helpers.slang. */
    struct FarCardRecord {
        core::float3 mCenter{};/**< from its grove's origin */
        core::f32 mRadius{};
        core::float4 mRotation{};/**< x, y, z, w */
        core::u32 mPicture{};
        core::u32 mGrove{};
        core::u32 mPadding[2]{};
    };

    /** What one view draws of the cells that aren't loaded. */
    struct FarGroveView {
        eastl::vector<core::u32> mEntries{};/**< as GeometryImpostorList: the card, and how much of it shows */
        eastl::vector<core::float4> mOrigins{};/**< of each grove, where the view has its zero */
    };

    /**
     * The plants of a partitioned world's cells that aren't loaded ( scene::FarGroves ), as cards: those of each
     * plant, and past the distance where that looks the same, one picture of a whole grove.
     */
    class FarGroveWorld final : public IWorldRenderExtension {
    public:
        static constexpr char kExtensionKey{};

        explicit FarGroveWorld( WorldRenderState &state );

        /** Follows the partition and takes in what has loaded. Once a frame for each view. */
        auto Update( const scene::World &world ) -> void;

        /** Chooses what a view shows, near ones first, and asks for the groves' pictures it could use. */
        auto Choose( const scene::World &world, const scene::Camera &camera, core::f32 lines, FarGroveView &view ) -> void;

        MKT_NODISCARD auto IsEmpty() const -> bool;
        MKT_NODISCARD auto GetCards() const -> const eastl::vector<FarCardRecord> &;
        /** By FarCardRecord::mPicture; null where one has gone. */
        MKT_NODISCARD auto GetPictures() const -> const eastl::vector<asset::ImpostorHandle> &;
        /** Counts up with every change of the cards. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        ~FarGroveWorld() override = default;

    private:
        // [Internal types]
        using Clock = std::chrono::steady_clock;

        /** A grove's picture on its way from the disk to the GPU Device. */
        struct PictureLoad {
            std::atomic<bool> mIsDone{};
            asset::ImpostorHandle mPicture{};
        };

        struct Grove {
            core::u32 mFirstCard{};
            core::u32 mCardCount{};
            core::f32 mReach{};/**< of its cards, from the origin */

            // Its cell came or went.
            bool mIsLoaded{};
            Clock::time_point mLoadedSince{};

            // The picture of all of it. Its card has the grove's own number.
            eastl::shared_ptr<PictureLoad> mLoad{};
            bool mHasPicture{};
            bool mIsMissing{};/**< there is no such file */
            core::u64 mLastWanted{};
        };

        /** A grove whose picture a view could use now. */
        struct Wish {
            core::f32 mDistance{};
            core::u32 mGrove{};
        };

    private:
        // [Internal usage]
        auto Reset( const scene::World &world ) -> void;
        auto BuildCards( const scene::FarGroves &groves ) -> void;
        auto TakePictures() -> void;
        auto RequestPictures( const scene::World &world, eastl::vector<Wish> &wishes ) -> void;
        auto DropPicture( core::u32 grove ) -> void;

    private:
        core::u64 mGrovesRevision{};
        core::u64 mRevision{};
        core::u64 mFrame{};

        eastl::vector<asset::AssetHandle<asset::Model>> mModels{};
        core::usize mReadyModels{};
        eastl::vector<Grove> mGroves{};
        eastl::vector<FarCardRecord> mCards{};/**< one for each grove's picture, then the plants' */

        eastl::vector<asset::ImpostorHandle> mPictures{};
        core::usize mPictureBytes{};/**< of the groves' own */
        core::u32 mLoadsUnderway{};
    };

    // =================================================
    // Cards
    // =================================================

    /** Matches ImpostorDrawParameters in base/ImpostorCard_Helpers.slang. */
    struct ImpostorDrawParameters {
        core::u64 mScene{};
        core::u64 mEntries{};
        core::u64 mRecords{};
        core::u64 mCamera{};
        core::u32 mSampler{};

        // What lights them in the Forward path.
        core::u32 mShadowCount{};
        core::u64 mShadows{};
        core::u32 mIrradiance{ ~core::u32{} };
        core::u32 mIrradianceSampler{};
        core::f32 mAmbient{};

        // Where their layers go in the deferred one.
        core::u32 mLayerCapacity{};
        core::u64 mLayers{};
        core::u64 mLayerCount{};

        // Cards of far cells instead of the scene's.
        core::u64 mFarCards{};
        core::u64 mFarOrigins{};
        core::u32 mFarFirstPicture{};
        core::u32 mPadding{};
    };

    /**
     * Draws models that are small on the screen as cards with pictures of them ( asset::Impostor ).
     * The geometry culling chooses which ( GeometryViewInfo::mImpostors ); what stands in cells of the world that
     * aren't loaded comes from FarGroveWorld. They write their real depth, so that they cut into hills and each other.
     */
    class ImpostorModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Impostors" };

        explicit ImpostorModule( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void;

        auto SetGeometryManager( const GeometryModule &geometry ) -> void;

        /** Into the packed surface of the deferred path, after the ground's. */
        auto RegisterSurface( FrameGraph &graph ) -> void;

        /** Lit while they are drawn: after the terrain's color, before fog and the sky's haze. */
        auto RegisterPasses( FrameGraph &graph ) -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasSceneCards() const -> bool;
        MKT_NODISCARD auto HasCards() const -> bool;
        auto RegisterResources( FrameGraph &graph ) -> void;
        auto DeclareCardReads( FrameGraph &graph, FGTask &task ) const -> void;
        auto Upload( TransferContext &context ) -> void;
        auto UploadFarCards( TransferContext &context ) -> void;

        /** The scene's cards, then those of far cells. @p parameters has all but whose they are. */
        auto DrawCards( RasterContext &context, const core::Blackboard &blackboard, ImpostorDrawParameters parameters ) const -> void;

    private:
        rhi::RenderResolution mResolution{};
        const scene::World *mScene{};
        const GeometryModule *mGeometry{};

        // The world's cells that aren't loaded.
        FarGroveWorld *mFarGroves{};
        FarGroveView mFarView{};
        core::u64 mUploadedFarCards{};

        FGBufferHandle mRecords{};
        FGBufferHandle mRows{};
        FGBufferHandle mFarCards{};
        FGBufferHandle mFarOrigins{};
        FGBufferHandle mFarEntries{};
        FGSamplerHandle mSampler{};

        /** Which pictures the rows belong to, as they were uploaded. */
        eastl::vector<const void *> mUploadedRows{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_IMPOSTOR_MODULE_HH
