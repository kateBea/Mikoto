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


#ifndef MIKOTO_ASSETS_MODEL_IMPORT_PROGRESS_HH
#define MIKOTO_ASSETS_MODEL_IMPORT_PROGRESS_HH

#include <atomic>
#include <chrono>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::asset {

    /** What an import does, in this order. */
    enum class ModelImportStage : core::u8 {
        eReading,   /**< the file, or what an earlier import made of it */
        eClusters,  /**< the only one that counts its triangles */
        eSaving,
        eUploading, /**< to the graphics card */
    };

    /** How far an import is. */
    struct ModelImportStatus {
        filesystem::Path mModel{};
        ModelImportStage mStage{};
        core::f64 mSeconds{};      /**< since it began */
        core::f64 mStageSeconds{}; /**< since its stage began */
        core::u64 mTriangles{}; /**< of all meshes */
        core::u64 mDone{};
        core::u64 mMemory{}; /**< bytes the meshes take that are worked on right now */
        core::u64 mDisk{};   /**< bytes of clusters written so far */
        bool mIsCancelled{};
    };

    /** What a running import reports. Its workers write it, anyone may read it. */
    class ModelImportProgress final {
    public:
        explicit ModelImportProgress( const filesystem::Path &model );

        auto SetStage( ModelImportStage stage ) -> void;
        auto SetTriangles( core::u64 triangles ) -> void;
        auto SetMemory( core::u64 bytes ) -> void;
        auto Advance( core::u64 triangles, core::u64 diskBytes ) -> void;

        /** The import stops before its next mesh. From eSaving on it is too late. */
        auto Cancel() -> void;

        MKT_NODISCARD auto IsCancelled() const -> bool;
        MKT_NODISCARD auto GetStatus() const -> ModelImportStatus;

    private:
        using Clock = std::chrono::steady_clock;

        const filesystem::Path mModel{};
        const Clock::time_point mStart{ Clock::now() };
        std::atomic<Clock::time_point> mStageStart{ mStart };
        std::atomic<ModelImportStage> mStage{};
        std::atomic<core::u64> mTriangles{};
        std::atomic<core::u64> mDone{};
        std::atomic<core::u64> mMemory{};
        std::atomic<core::u64> mDisk{};
        std::atomic<bool> mIsCancelled{};
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_MODEL_IMPORT_PROGRESS_HH
