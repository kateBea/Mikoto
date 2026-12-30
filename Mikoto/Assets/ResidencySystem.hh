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

#ifndef MIKOTO_ASSETS_RESIDENCY_SYSTEM_HH
#define MIKOTO_ASSETS_RESIDENCY_SYSTEM_HH

#include <chrono>
#include <condition_variable>
#include <mutex>

#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/ReferenceCounted.hh>

#include <Assets/AssetTexture.hh>
#include <Assets/AssetLoadRegistry.hh>
#include <Assets/TextureUploader.hh>

#include <Renderer/Core/MemoryShares.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::asset {

    /** What the user decides about graphics memory. */
    struct ResidencySettings {
        /** Off keeps every texture whole, whatever the memory says. */
        bool mStreamTextures{ true };

        /** Zero leaves it to the memory the GPU Device has free. */
        core::usize mTextureLimitBytes{};

        auto operator==( const ResidencySettings &other ) const -> bool = default;
    };

    /** Where the streamed textures stand. */
    struct ResidencyStatistics {
        core::usize mTextureBytes{};
        core::usize mTextureBudgetBytes{};
        core::usize mWantedBytes{}; /**< what the picture asks for, with nothing held back */

        core::u32 mTextures{};
        core::u32 mWaiting{};       /**< smaller than the picture needs them */
        core::u32 mLargestSize{};   /**< the longest side a texture may have now */
    };

    /**
     * Decides what is in graphics memory. Streamed textures start small, grow when a view asks for
     * more ( Texture::Request ) and stay large until the memory is needed.
     *
     * The budget is what the MemoryShares give. When the picture asks for more, the largest textures
     * give up their first level, then the next largest, until it fits.
     */
    class ResidencySystem final {
    public:
        /** The size a streamed texture is loaded with, along its longer side. */
        static constexpr core::u32 kFirstSize{ 256 };

    public:
        ResidencySystem( renderer::rhi::IGpuDevice &device, renderer::MemoryShares &shares );

        /** Waits for the loads that already run. */
        auto Shutdown() -> void;

        /** Takes what has arrived and asks for what is missing. Engine thread, once per frame. */
        auto Update( const AssetLoadRegistry<Texture> &textures ) -> void;

        auto SetSettings( const ResidencySettings &settings ) -> void;
        MKT_NODISCARD auto GetSettings() const -> const ResidencySettings &;

        MKT_NODISCARD auto GetStatistics() const -> const ResidencyStatistics &;

        /** Whether a texture is as large as it may get for a size, or can't be read any larger. */
        MKT_NODISCARD auto IsSettled( const Texture &texture, core::u32 size ) const -> bool;

        /** Whether textures can be streamed on this device at all. */
        MKT_NODISCARD auto CanStream() const -> bool;

        DISABLE_COPY_AND_MOVE_FOR( ResidencySystem );

        ~ResidencySystem() = default;

    private:
        // [Internal types]
        using Clock = std::chrono::steady_clock;

        /** A texture that starts at another level, made on a worker. Empty when that failed. */
        struct Arrival {
            core::Ref<Texture> mTexture{};
            renderer::rhi::TextureHandle mResource{};
            core::u32 mFirstLevel{};
            eastl::unique_ptr<TextureUploader> mUploader{}; /**< until the GPU Device has the texels */
        };

        /** A texture that will start at another level. Its load keeps it alive. */
        struct Pending {
            const Texture *mTexture{};
            core::u32 mFirstLevel{};
        };

        /** A texture whose load failed, left alone for a while. */
        struct Failure {
            const Texture *mTexture{};
            Clock::time_point mUntil{};
        };

        /** A texture that should start at another level. */
        struct Change {
            core::Ref<Texture> mTexture{};
            core::u32 mFirstLevel{};
            core::usize mSavedBytes{};
        };

    private:
        // [Internal usage]
        /** Takes over what the workers have made and the GPU Device has got. @return Whether there was something, so that there is room for the next one. */
        auto TakeArrivals() -> bool;

        /** Many at once: every material that has a new texture is packed again, and path tracing starts over. */
        auto ApplyArrivals() -> void;
        auto LimitSizes( const eastl::vector<core::Ref<Texture>> &textures ) -> void;
        auto Plan( const eastl::vector<core::Ref<Texture>> &textures ) -> void;
        auto Load( const Change &change ) -> void;

        /** An idle one, or a new one. Workers. */
        MKT_NODISCARD auto TakeUploader() -> eastl::unique_ptr<TextureUploader>;

        MKT_NODISCARD auto HasFailed( const Texture &texture ) const -> bool;
        MKT_NODISCARD auto IsLoading( const Texture &texture ) const -> bool;

        /** What the textures take, those that are about to be replaced among them. */
        MKT_NODISCARD auto GetHeldBytes() const -> core::usize;

        /** What the textures will take once all loads are applied. */
        MKT_NODISCARD auto GetComingBytes() const -> core::usize;
        MKT_NODISCARD auto IsWithinBudget( core::usize bytes ) const -> bool;
        MKT_NODISCARD auto GetWantedLevel( const Texture &texture, core::u32 largestSize ) const -> core::u32;
        MKT_NODISCARD auto GetWantedBytes( const eastl::vector<core::Ref<Texture>> &textures, core::u32 largestSize ) const -> core::usize;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        renderer::MemoryShares *mShares{};
        ResidencySettings mSettings{};
        ResidencyStatistics mStatistics{};

        Clock::time_point mLastApplied{};
        Clock::time_point mLastPlan{};
        Clock::time_point mLastAging{};

        eastl::vector<Pending> mLoading{}; /**< until they are applied */
        eastl::vector<Failure> mFailures{}; /**< only compared with textures that exist */
        eastl::vector<Arrival> mReady{}; /**< to be applied */

        // What workers hand back.
        std::mutex mMutex{};
        std::condition_variable mIdle{};
        eastl::vector<Arrival> mArrivals{};
        eastl::vector<eastl::unique_ptr<TextureUploader>> mIdleUploaders{};
        core::u32 mActive{};
    };
}

#endif// MIKOTO_ASSETS_RESIDENCY_SYSTEM_HH
