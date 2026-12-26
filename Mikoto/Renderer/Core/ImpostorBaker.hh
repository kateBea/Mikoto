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

#ifndef MIKOTO_RENDERER_CORE_IMPOSTOR_BAKER_HH
#define MIKOTO_RENDERER_CORE_IMPOSTOR_BAKER_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetModel.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/Impostor.hh>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    class ThumbnailPasses;

    /**
     * Photographs models from all around and saves the pictures beside them ( asset::Impostor ).
     * One model at a time; Update moves it along between frames.
     */
    class ImpostorBaker final {
    public:
        explicit ImpostorBaker( rhi::IGpuDevice &device );

        /** Queues a model that came from a file; one that waits already is not queued again. */
        auto Bake( asset::ModelHandle model, const asset::ImpostorDescription &description = {} ) -> void;

        /** Once a frame. @returns The models whose pictures were saved since the last call. */
        MKT_NODISCARD auto Update() -> eastl::vector<filesystem::Path>;

        MKT_NODISCARD auto IsBaking( const filesystem::Path &model ) const -> bool;
        /** What went wrong with the last model; empty if nothing did. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

        auto Shutdown() -> void;

        ~ImpostorBaker();

    private:
        // [Internal types]

        /** The picture's way from the graphics card to the file, on a worker. */
        struct Cooking;

        struct Job {
            asset::ModelHandle mModel{};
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
}

#endif// MIKOTO_RENDERER_CORE_IMPOSTOR_BAKER_HH
