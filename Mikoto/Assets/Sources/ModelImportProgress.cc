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


#include <Assets/ModelImportProgress.hh>

namespace mikoto::asset {

    ModelImportProgress::ModelImportProgress( const filesystem::Path &model )
        : mModel{ model } {
    }

    auto ModelImportProgress::SetStage( const ModelImportStage stage ) -> void {
        mStageStart = Clock::now();
        mStage = stage;
    }

    auto ModelImportProgress::SetTriangles( const core::u64 triangles ) -> void {
        mTriangles = triangles;
    }

    auto ModelImportProgress::SetMemory( const core::u64 bytes ) -> void {
        mMemory = bytes;
    }

    auto ModelImportProgress::Advance( const core::u64 triangles, const core::u64 diskBytes ) -> void {
        mDone += triangles;
        mDisk += diskBytes;
    }

    auto ModelImportProgress::Cancel() -> void {
        mIsCancelled = true;
    }

    auto ModelImportProgress::IsCancelled() const -> bool {
        return mIsCancelled;
    }

    auto ModelImportProgress::GetStatus() const -> ModelImportStatus {
        const auto now{ Clock::now() };

        return ModelImportStatus{
            .mModel = mModel,
            .mStage = mStage,
            .mSeconds = std::chrono::duration<core::f64>{ now - mStart }.count(),
            .mStageSeconds = std::chrono::duration<core::f64>{ now - mStageStart.load() }.count(),
            .mTriangles = mTriangles,
            .mDone = mDone,
            .mMemory = mMemory,
            .mDisk = mDisk,
            .mIsCancelled = mIsCancelled,
        };
    }
}// namespace mikoto::asset
