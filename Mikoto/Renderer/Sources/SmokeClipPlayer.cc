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


#include <cmath>

#include <EASTL/algorithm.h>

#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <Renderer/Smoke/SmokeClipPlayer.hh>

namespace mikoto::renderer {

    using namespace core;

    SmokeClipPlayer::SmokeClipPlayer( const filesystem::Path &path )
        : mPath{ path } {
        mReading->mIsBusy = true;

        threading::TaskService::Get()->ExecuteWorkerTask( [reading = mReading, path]() {
            reading->mClip = asset::SmokeClip::Open( path );
            reading->mIsOpen = reading->mClip.has_value();

            if ( !reading->mClip ) {
                MKT_CORE_LOGGER_ERROR( "The smoke clip '{}' can't be read.", path.GetC_Str() );
                reading->mHasFailed = true;
            }

            reading->mIsBusy = false;
        } );
    }

    auto SmokeClipPlayer::Read( const u32 frame ) -> void {
        mReading->mIsBusy = true;

        threading::TaskService::Get()->ExecuteWorkerTask( [reading = mReading, path = mPath, frame, isRewinding = mIsRewinding]() {
            try {
                if ( isRewinding ) {
                    reading->mClip->Rewind();
                }

                reading->mFrame = eastl::make_unique<asset::SmokeClipFrame>( reading->mClip->Decode( frame ) );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "The smoke clip '{}' stopped: {}", path.GetC_Str(), error.what() );
                reading->mHasFailed = true;
            }

            reading->mIsBusy = false;
        } );

        mIsRewinding = false;
    }

    auto SmokeClipPlayer::Advance( const f64 seconds, const bool isLooping ) -> eastl::unique_ptr<asset::SmokeClipFrame> {
        const auto *header{ GetHeader() };

        if ( !header || mReading->mIsBusy ) {
            return nullptr;
        }

        const u64 count{ header->mFrameCount };
        const auto passed{ static_cast<u64>( std::floor( glm::max( seconds, 0.0 ) * header->mFramesPerSecond ) ) };
        const auto due{ static_cast<u32>( isLooping ? passed % count : eastl::min( passed, count - 1 ) ) };
        const auto next{ static_cast<u32>( isLooping ? ( due + 1 ) % count : eastl::min<u64>( due + 1, count - 1 ) ) };

        // After Rewind the frame that waits is worth nothing: it only tells what changed.
        if ( mIsRewinding ) {
            mReading->mFrame.reset();
            mShown.reset();
        }

        eastl::unique_ptr<asset::SmokeClipFrame> result{};

        // The next one waits for its time; any other was asked for before somebody jumped, and shows until the right one is there.
        if ( mReading->mFrame && ( mReading->mFrame->mFrame != next || next == due ) ) {
            result = eastl::move( mReading->mFrame );
            mShown = result->mFrame;
        }

        if ( !mReading->mFrame ) {
            const auto wanted{ mShown == due ? next : due };

            if ( mShown != wanted ) {
                Read( wanted );
            }
        }

        return result;
    }

    auto SmokeClipPlayer::Rewind() -> void {
        mIsRewinding = true;
    }

    auto SmokeClipPlayer::GetHeader() const -> const asset::SmokeClipHeader * {
        if ( mReading->mHasFailed || !mReading->mIsOpen ) {
            return nullptr;
        }

        return &mReading->mClip->GetHeader();
    }

    auto SmokeClipPlayer::HasFailed() const -> bool {
        return mReading->mHasFailed;
    }
}// namespace mikoto::renderer
