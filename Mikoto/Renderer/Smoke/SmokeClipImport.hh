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


#ifndef MIKOTO_RENDERER_SMOKE_SMOKE_CLIP_IMPORT_HH
#define MIKOTO_RENDERER_SMOKE_SMOKE_CLIP_IMPORT_HH

#include <atomic>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::renderer {

    /** How a numbered row of `.vdb` files becomes a clip. */
    struct SmokeClipImportSettings {
        filesystem::Path mSource{}; /**< any file of the row; one without a number is a clip of one frame */
        core::f32 mFramesPerSecond{ 24.0f };
        core::u32 mMaxSide{ 128 }; /**< voxels along the longest side, up to asset::kMaxSmokeSide */
        core::f32 mScale{ 1.0f }; /**< metres per unit of the files */
        bool mIsZUp{};            /**< as Blender writes them */
    };

    /** Turns `.vdb` files into a `.mktsmoke` clip next to them, on a worker. */
    class SmokeClipImport final {
    public:
        enum class State : core::u8 {
            eRunning,
            eDone,
            eFailed,
        };

        explicit SmokeClipImport( const SmokeClipImportSettings &settings );

        MKT_NODISCARD auto GetState() const -> State;
        /** From 0 to 1. */
        MKT_NODISCARD auto GetProgress() const -> core::f32;
        /** What went wrong, once it failed. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;
        MKT_NODISCARD auto GetTarget() const -> const filesystem::Path &;

        /** The files of a row in their order. */
        MKT_NODISCARD static auto FindFiles( const filesystem::Path &source ) -> eastl::vector<filesystem::Path>;

        /** Stops a running import. */
        ~SmokeClipImport();

    private:
        /** Outlives the import while its worker runs. */
        struct Progress {
            std::atomic<State> mState{ State::eRunning };
            std::atomic<core::f32> mDone{};
            std::atomic<bool> mIsCancelled{};
            eastl::string mError{};
        };

        static auto Run( const SmokeClipImportSettings &settings, const filesystem::Path &target, Progress &progress ) -> void;

    private:
        eastl::shared_ptr<Progress> mProgress{ eastl::make_shared<Progress>() };
        filesystem::Path mTarget{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_SMOKE_SMOKE_CLIP_IMPORT_HH
