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

#include <mutex>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <thread>

#include <EASTL/algorithm.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <taskflow/taskflow.hpp>

#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Assets/Utility.hh>
#include <Threading/ThreadPriority.hh>

namespace mikoto::asset {

    using namespace mikoto::core;
    using namespace mikoto::filesystem;

    static auto AvailableWorkers() -> core::u32 {
        // Avoid system load
        const auto count{ std::thread::hardware_concurrency() };
        return count > 3 ? count - 3 : 1;
    }

    struct ImportWorkers {
        std::mutex mMutex{};
        core::u32 mCount{ AvailableWorkers() };
        eastl::unique_ptr<tf::Executor> mExecutor{};
    };

    static auto Workers() -> ImportWorkers& {
        static ImportWorkers workers;
        return workers;
    }

    static thread_local bool gInsideImportJob{};

    SerialImportScope::SerialImportScope()
        : mWasInside{ gInsideImportJob } {
        gInsideImportJob = true;
    }

    SerialImportScope::~SerialImportScope() {
        gInsideImportJob = mWasInside;
    }

    auto SetImportWorkerCount( core::u32 count ) -> void {
        auto& workers{ Workers() };
        const std::lock_guard lock{ workers.mMutex };
        const auto resolved{ count ? eastl::min( count, AvailableWorkers() ) : AvailableWorkers() };

        if ( workers.mExecutor && workers.mCount != resolved ) {
            MKT_THROW_RUNTIME_ERROR( "Import worker count must be configured before imports start." );
        }

        workers.mCount = resolved;
    }

    auto GetImportWorkerCount() -> core::u32 {
        auto& workers{ Workers() };
        const std::lock_guard lock{ workers.mMutex };
        return workers.mCount;
    }

    /** Jobs handed out one by one to whoever asks. */
    class ImportJobs final {
    public:
        ImportJobs( core::usize count, const eastl::function<void( core::usize )>& job );

        /** Does jobs until none is left to begin. */
        auto Work() -> void;

        /** Waits for the jobs that others have begun, and passes on the first exception of any. */
        auto Finish() -> void;

    private:
        auto Complete( core::usize jobs, std::exception_ptr error ) -> void;

    private:
        const core::usize mCount{};
        const eastl::function<void( core::usize )>& mJob; /**< only called while Finish() has not returned */

        std::atomic<core::usize> mNext{};

        std::mutex mMutex{};
        std::condition_variable mCompleted{};
        core::usize mDone{};
        std::exception_ptr mError{};
    };

    ImportJobs::ImportJobs( const core::usize count, const eastl::function<void( core::usize )>& job )
        : mCount{ count },
          mJob{ job } {
    }

    auto ImportJobs::Work() -> void {
        const SerialImportScope scope{};

        for ( auto index{ mNext.fetch_add( 1 ) }; index < mCount; index = mNext.fetch_add( 1 ) ) {
            try {
                mJob( index );
                Complete( 1, {} );
            }
            catch ( ... ) {
                // Nobody begins the rest any more.
                const auto left{ mNext.exchange( mCount ) };
                Complete( 1 + ( left < mCount ? mCount - left : 0 ), std::current_exception() );
            }
        }
    }

    auto ImportJobs::Complete( const core::usize jobs, std::exception_ptr error ) -> void {
        const std::lock_guard lock{ mMutex };
        mDone += jobs;
        mError = mError ? mError : error;

        if ( mDone == mCount ) {
            mCompleted.notify_all();
        }
    }

    auto ImportJobs::Finish() -> void {
        std::unique_lock lock{ mMutex };
        mCompleted.wait( lock, [this] { return mDone == mCount; } );

        if ( mError ) {
            std::rethrow_exception( mError );
        }
    }

    static auto RunInside( const core::usize count, const eastl::function<void( core::usize )>& job ) -> void {
        for ( core::usize index{}; index < count; ++index ) {
            job( index );
        }
    }

    auto RunImportJobs( core::usize count, const eastl::function<void( core::usize )>& job ) -> void {
        if ( gInsideImportJob || count == 1 ) {
            const SerialImportScope scope{};
            RunInside( count, job );
            return;
        }

        if ( count == 0 ) {
            return;
        }

        auto& workers{ Workers() };
        tf::Executor* executor{};
        {
            // Spawn workers if they do not exist yet
            const std::lock_guard lock{ workers.mMutex };

            if ( !workers.mExecutor ) {
                workers.mExecutor = eastl::make_unique<tf::Executor>( workers.mCount );
            }

            executor = workers.mExecutor.get();
        }

        // Shared with the workers: one that only gets to it after everything is done finds nothing to begin.
        const auto jobs{ eastl::make_shared<ImportJobs>( count, job ) };

        for ( core::usize worker{}; worker < eastl::min( count - 1, executor->num_workers() ); ++worker ) {
            executor->silent_async( [jobs] { jobs->Work(); } );
        }

        jobs->Work();
        jobs->Finish();
    }

    auto RunLongImportJobs( const core::usize count, const eastl::function<void( core::usize )>& job ) -> void {
        if ( gInsideImportJob ) {
            RunInside( count, job );
            return;
        }

        if ( count == 0 ) {
            return;
        }

        ImportJobs jobs{ count, job };
        {
            eastl::vector<std::jthread> threads{};

            for ( core::usize thread{}; thread < eastl::min<core::usize>( count, GetImportWorkerCount() ); ++thread ) {
                threads.emplace_back( [&jobs] {
                    threading::RunInBackground();
                    jobs.Work();
                } );
            }
        }

        jobs.Finish();
    }

    auto IsFileImage( const filesystem::Path& path ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto& ext{ path.GetNormalizedExtension() };

        return ext == "png" ||
               ext == "jpg" ||
               ext == "jpeg" ||
               ext == "tga" ||
               ext == "bmp" ||
               ext == "hdr" ||
               ext == "ktx2";
    }

    auto IsFileImage( filesystem::FileType type ) -> bool {
        MKT_BEGIN_PROFILER();
        return type == filesystem::FileType::ePng ||
               type == filesystem::FileType::eJpg ||
               type == filesystem::FileType::eJpeg ||
               type == filesystem::FileType::eBmp ||
               type == filesystem::FileType::eTarga ||
               type == filesystem::FileType::eHdr ||
               type == filesystem::FileType::eKtx2;
    }

    auto IsFileModel( const filesystem::Path& path ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto& ext{ path.GetNormalizedExtension() };

        return ext == "obj" ||
               ext == "fbx" ||
               ext == "gltf" ||
               ext == "glb";
    }

    auto IsFileModel( filesystem::FileType type ) -> bool {
        MKT_BEGIN_PROFILER();
        return type == filesystem::FileType::eObj ||
               type == filesystem::FileType::eFbx ||
               type == filesystem::FileType::eGltf ||
               type == filesystem::FileType::eGlb;
    }

    auto IsFileScene( const filesystem::Path& path ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto& ext{ path.GetNormalizedExtension() };

        return ext == filesystem::kMikotoSceneExtension;
    }

    auto IsFileAudio( const filesystem::Path& path ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto& ext{ path.GetNormalizedExtension() };

        return ext == "wav" ||
               ext == "mp3" ||
               ext == "ogg" ||
               ext == "flac";
    }

    auto IsFileVideo( const filesystem::Path& path ) -> bool {
        return filesystem::InferFileTypeFromPath( path ) == filesystem::FileType::eMp4;
    }

    auto IsFileFont( const filesystem::Path& path ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto& ext{ path.GetNormalizedExtension() };

        return ext == "ttf" ||
               ext == "otf" ||
               ext == "mktfont";
    }

    auto IsFileMaterial( const filesystem::Path& path ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto& ext{ path.GetNormalizedExtension() };

        return ext == "mat" ||
               ext == "material" ||
               ext == "json";
    }

}// namespace mikoto::asset
