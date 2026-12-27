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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_FAR_GROVE_WORLD_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_FAR_GROVE_WORLD_HH

#include <atomic>
#include <chrono>

#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Asset.hh>
#include <Assets/AssetModel.hh>
#include <Assets/Impostor.hh>

#include <Renderer/Core/WorldRenderExtension.hh>

#include <Scene/FarGroves.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

    class WorldRenderState;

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

        /** A grove's picture on its way from the disk to the graphics card. */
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
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_FAR_GROVE_WORLD_HH
