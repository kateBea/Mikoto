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


#ifndef MIKOTO_RENDERER_SMOKE_SMOKE_WORLD_HH
#define MIKOTO_RENDERER_SMOKE_SMOKE_WORLD_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/Obstacles.hh>
#include <Renderer/Core/WorldRenderExtension.hh>
#include <Renderer/Smoke/SmokeVolume.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {
    class WorldRenderState;

    /** More of them than this in a world wait until others are gone. */
    inline constexpr core::usize kMaxSmokeVolumes{ 16 };

    /** A world's smoke: moved once a frame for all views, which read it from one buffer. */
    class SmokeWorld final : public IWorldRenderExtension {
    public:
        static constexpr char kExtensionKey{};

        /** One that can be seen. */
        struct Visible {
            core::u64 mActor{};
            const SmokeVolume *mVolume{};
        };

        explicit SmokeWorld( WorldRenderState &state );

        /** The first view of a frame moves the smoke on, the others find it done. */
        auto Prepare( const scene::World &world, core::u64 frame ) -> void;
        auto Execute( core::u64 frame ) -> void;

        auto Invalidate() -> void override;

        /** The buffer of all voxels, for the views' graphs. */
        MKT_NODISCARD auto GetVoxels() const -> const eastl::shared_ptr<FGSharedBufferStorage> &;
        MKT_NODISCARD auto GetVisible() const -> const eastl::vector<Visible> &;

        /** Null while the actor has no smoke on the graphics card. */
        MKT_NODISCARD auto Find( core::u64 actor ) const -> const SmokeVolume *;

        ~SmokeWorld() override = default;

    private:
        struct Slot {
            core::u64 mActor{}; /**< 0: free */
            eastl::unique_ptr<SmokeVolume> mVolume{};
            core::u32 mOffset{};
            core::u32 mBytes{}; /**< 0: not in the buffer */
            bool mIsUsed{};
        };

        auto Update( const scene::World &world ) -> void;
        auto Arrange() -> void;

        MKT_NODISCARD auto FindSlot( core::u64 actor ) -> Slot *;
        /** Where so many bytes are free, or the end of all. */
        MKT_NODISCARD auto FindGap( core::u32 bytes ) const -> core::u32;

    private:
        eastl::shared_ptr<FGSharedBufferStorage> mVoxels{};
        eastl::array<Slot, kMaxSmokeVolumes> mSlots{};
        eastl::vector<Visible> mVisible{};
        core::usize mCapacity{};

        ObstacleTracker mObstacles{};

        core::u64 mFrame{ ~core::u64{} };
        core::u64 mWorldFrame{ ~core::u64{} };
        bool mHasTooMany{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_SMOKE_SMOKE_WORLD_HH
