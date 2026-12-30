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

#include <exception>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/ResidencySystem.hh>
#include <Assets/TextureCook.hh>
#include <Assets/TextureUploader.hh>

namespace mikoto::asset {
    using namespace mikoto::core;

    static constexpr std::chrono::milliseconds kPlanInterval{ 100 };

    // A request is forgotten after one to two of these.
    static constexpr std::chrono::seconds kAgingInterval{ 2 };

    // Workers read files and fill staging memory; more at once only makes the frame wait for both.
    static constexpr u32 kMaximumLoads{ 6 };

    // A file that was being replaced is there again by then.
    static constexpr std::chrono::seconds kRetryDelay{ 5 };

    // While more keep coming, textures that arrived wait this long for others.
    static constexpr std::chrono::milliseconds kApplyInterval{ 500 };

    // Loads come in waves; between them only this many keep their command list and staging memory.
    static constexpr usize kIdleUploaders{ 2 };

    // Sizes grow again only when they would leave a tenth of the budget, or they would go back and forth.
    static constexpr f64 kGrowthShare{ 0.9 };

    ResidencySystem::ResidencySystem( renderer::rhi::IGpuDevice &device, renderer::MemoryShares &shares )
        : mDevice{ MKT_ADDRESSOF( device ) },
          mShares{ MKT_ADDRESSOF( shares ) } {
        mStatistics.mLargestSize = Texture::kWholeSize;
    }

    auto ResidencySystem::Shutdown() -> void {
        std::unique_lock lock{ mMutex };
        mIdle.wait( lock, [this] { return mActive == 0; } );
        mArrivals.clear();
        mReady.clear();
        mLoading.clear();
        mIdleUploaders.clear();
    }

    auto ResidencySystem::SetSettings( const ResidencySettings &settings ) -> void {
        mSettings = settings;
        mStatistics.mLargestSize = Texture::kWholeSize;
    }

    auto ResidencySystem::GetSettings() const -> const ResidencySettings & {
        return mSettings;
    }

    auto ResidencySystem::GetStatistics() const -> const ResidencyStatistics & {
        return mStatistics;
    }

    // The other APIs have no descriptor heap to put a new texture in while the old one is drawn.
    auto ResidencySystem::CanStream() const -> bool {
        return mSettings.mStreamTextures && mDevice->GetDescriptorHeap();
    }

    auto ResidencySystem::Update( const AssetLoadRegistry<Texture> &textures ) -> void {
        MKT_BEGIN_PROFILER();
        const bool hasArrivals{ TakeArrivals() };
        const auto now{ Clock::now() };

        ApplyArrivals();
        mShares->Report( renderer::MemoryUser::eTextures, GetHeldBytes(),
            mSettings.mTextureLimitBytes > 0 ? eastl::min( mSettings.mTextureLimitBytes, mStatistics.mWantedBytes ) : mStatistics.mWantedBytes );

        if ( !hasArrivals && now - mLastPlan < kPlanInterval ) {
            return;
        }

        mLastPlan = now;

        const auto streamed{ textures.GetLoaded( []( const Texture &texture ) { return texture.IsStreamed(); } ) };

        LimitSizes( streamed );
        Plan( streamed );

        if ( now - mLastAging >= kAgingInterval ) {
            mLastAging = now;

            for ( auto texture: streamed ) {
                texture->AgeRequests();
            }
        }
    }

    auto ResidencySystem::TakeArrivals() -> bool {
        eastl::vector<Arrival> waiting{};
        bool hasNew{};

        const std::lock_guard lock{ mMutex };

        for ( auto &arrival: mArrivals ) {
            if ( arrival.mUploader && !arrival.mUploader->IsFinished() ) {
                waiting.push_back( eastl::move( arrival ) );
                continue;
            }

            if ( auto uploader{ eastl::move( arrival.mUploader ) }; uploader && mIdleUploaders.size() < kIdleUploaders ) {
                mIdleUploaders.push_back( eastl::move( uploader ) );
            }

            mReady.push_back( eastl::move( arrival ) );
            hasNew = true;
        }

        mArrivals.swap( waiting );
        return hasNew;
    }

    auto ResidencySystem::TakeUploader() -> eastl::unique_ptr<TextureUploader> {
        {
            const std::lock_guard lock{ mMutex };

            if ( !mIdleUploaders.empty() ) {
                auto uploader{ eastl::move( mIdleUploaders.back() ) };
                mIdleUploaders.pop_back();
                return uploader;
            }
        }

        return eastl::make_unique<TextureUploader>( *mDevice );
    }

    auto ResidencySystem::ApplyArrivals() -> void {
        const auto now{ Clock::now() };
        eastl::erase_if( mFailures, [&]( const Failure &failure ) { return failure.mUntil <= now; } );

        const bool isMoreComing{ mStatistics.mWaiting > mReady.size() };

        if ( mReady.empty() || ( isMoreComing && now - mLastApplied < kApplyInterval ) ) {
            return;
        }

        mLastApplied = now;

        for ( auto &arrival: mReady ) {
            eastl::erase_if( mLoading, [&]( const Pending &pending ) { return pending.mTexture == arrival.mTexture.GetPtr(); } );

            if ( arrival.mResource ) {
                arrival.mTexture->SetResident( eastl::move( arrival.mResource ), arrival.mFirstLevel );
            }
            else {
                mFailures.push_back( { arrival.mTexture.GetPtr(), now + kRetryDelay } );
            }
        }

        mReady.clear();
    }

    auto ResidencySystem::HasFailed( const Texture &texture ) const -> bool {
        return eastl::any_of( mFailures.begin(), mFailures.end(), [&]( const Failure &failure ) { return failure.mTexture == MKT_ADDRESSOF( texture ); } );
    }

    auto ResidencySystem::IsLoading( const Texture &texture ) const -> bool {
        return eastl::any_of( mLoading.begin(), mLoading.end(), [&]( const Pending &pending ) { return pending.mTexture == MKT_ADDRESSOF( texture ); } );
    }

    auto ResidencySystem::GetHeldBytes() const -> usize {
        usize bytes{ mStatistics.mTextureBytes };

        for ( const auto &arrival: mReady ) {
            bytes += arrival.mResource ? arrival.mTexture->GetStreamLevels()[arrival.mFirstLevel].mBytes : 0;
        }

        return bytes;
    }

    auto ResidencySystem::GetComingBytes() const -> usize {
        usize bytes{ mStatistics.mTextureBytes };

        for ( const auto &pending: mLoading ) {
            const auto &levels{ pending.mTexture->GetStreamLevels() };
            bytes += levels[pending.mFirstLevel].mBytes;
            bytes -= levels[pending.mTexture->GetFirstLevel()].mBytes;
        }

        return bytes;
    }

    auto ResidencySystem::IsSettled( const Texture &texture, const u32 size ) const -> bool {
        return !texture.IsStreamed() || HasFailed( texture ) ||
               texture.GetFirstLevel() <= texture.FindLevel( eastl::clamp( size, kFirstSize, mStatistics.mLargestSize ) );
    }

    auto ResidencySystem::IsWithinBudget( const usize bytes ) const -> bool {
        return !mSettings.mStreamTextures || bytes <= mStatistics.mTextureBudgetBytes;
    }

    auto ResidencySystem::GetWantedLevel( const Texture &texture, const u32 largestSize ) const -> u32 {
        const auto size{ mSettings.mStreamTextures ? texture.GetRequestedSize() : Texture::kWholeSize };
        return texture.FindLevel( eastl::clamp( size, kFirstSize, largestSize ) );
    }

    auto ResidencySystem::GetWantedBytes( const eastl::vector<Ref<Texture>> &textures, const u32 largestSize ) const -> usize {
        usize bytes{};

        for ( const auto &texture: textures ) {
            bytes += texture->GetStreamLevels()[GetWantedLevel( *texture, largestSize )].mBytes;
        }

        return bytes;
    }

    auto ResidencySystem::LimitSizes( const eastl::vector<Ref<Texture>> &textures ) -> void {
        mStatistics.mTextures = static_cast<u32>( textures.size() );
        mStatistics.mTextureBytes = 0;

        for ( const auto &texture: textures ) {
            mStatistics.mTextureBytes += texture->GetStreamLevels()[texture->GetFirstLevel()].mBytes;
        }

        const auto automatic{ mShares->GetLimit( renderer::MemoryUser::eTextures ) };
        mStatistics.mTextureBudgetBytes = mSettings.mTextureLimitBytes > 0 ? eastl::min( mSettings.mTextureLimitBytes, automatic ) : automatic;
        mStatistics.mWantedBytes = GetWantedBytes( textures, Texture::kWholeSize );

        auto &largest{ mStatistics.mLargestSize };

        if ( !mSettings.mStreamTextures ) {
            largest = Texture::kWholeSize;
            return;
        }

        const auto budget{ mStatistics.mTextureBudgetBytes };
        const auto comfortable{ static_cast<usize>( static_cast<f64>( budget ) * kGrowthShare ) };

        while ( largest > kFirstSize && GetWantedBytes( textures, largest ) > budget ) {
            largest /= 2;
        }

        while ( largest < Texture::kWholeSize && GetWantedBytes( textures, largest * 2 ) <= comfortable ) {
            largest *= 2;
        }
    }

    auto ResidencySystem::Plan( const eastl::vector<Ref<Texture>> &textures ) -> void {
        const auto hasRoom{ [this] { return mLoading.size() - mReady.size() < kMaximumLoads; } };
        eastl::vector<Change> missing{};
        eastl::vector<Change> spare{};

        // Loads under way count as done.
        usize resident{ GetComingBytes() };

        for ( const auto &texture: textures ) {
            if ( IsLoading( *texture ) ) {
                continue;
            }

            const auto wanted{ GetWantedLevel( *texture, mStatistics.mLargestSize ) };
            const auto first{ texture->GetFirstLevel() };
            const auto &levels{ texture->GetStreamLevels() };

            if ( wanted < first ) {
                missing.push_back( { .mTexture = texture, .mFirstLevel = wanted } );
            }
            else if ( wanted > first && !HasFailed( *texture ) ) {
                spare.push_back( {
                    .mTexture = texture,
                    .mFirstLevel = wanted,
                    .mSavedBytes = levels[first].mBytes - levels[wanted].mBytes,
                } );
            }
        }

        mStatistics.mWaiting = static_cast<u32>( missing.size() + mLoading.size() );

        // The blurriest first.
        eastl::sort( missing.begin(), missing.end(), []( const Change &left, const Change &right ) {
            return left.mTexture->GetFirstLevel() - left.mFirstLevel > right.mTexture->GetFirstLevel() - right.mFirstLevel;
        } );

        usize needed{ resident };

        for ( const auto &change: missing ) {
            const auto &levels{ change.mTexture->GetStreamLevels() };
            needed += levels[change.mFirstLevel].mBytes - levels[change.mTexture->GetFirstLevel()].mBytes;
        }

        // Textures that are larger than the picture needs give way only when their memory is wanted.
        if ( !IsWithinBudget( needed ) ) {
            eastl::sort( spare.begin(), spare.end(), []( const Change &left, const Change &right ) {
                return left.mSavedBytes > right.mSavedBytes;
            } );

            for ( const auto &change: spare ) {
                if ( !hasRoom() || IsWithinBudget( needed ) ) {
                    break;
                }

                Load( change );
                needed -= change.mSavedBytes;
            }
        }

        for ( const auto &change: missing ) {
            if ( !hasRoom() ) {
                break;
            }

            const auto &levels{ change.mTexture->GetStreamLevels() };
            const auto added{ levels[change.mFirstLevel].mBytes - levels[change.mTexture->GetFirstLevel()].mBytes };

            if ( HasFailed( *change.mTexture ) || !IsWithinBudget( resident + added ) ) {
                continue;
            }

            Load( change );
            resident += added;
        }
    }

    // The smaller levels are read and uploaded again with the new ones: a third more to copy, and
    // no copy between textures that other queues may still be reading.
    auto ResidencySystem::Load( const Change &change ) -> void {
        const memory::AllocationScope memoryOwner{ "Assets/Textures" };

        mLoading.push_back( { change.mTexture.GetPtr(), change.mFirstLevel } );
        {
            const std::lock_guard lock{ mMutex };
            ++mActive;
        }

        threading::TaskService::Get()->ExecuteWorkerTask( [this, target = change.mTexture, firstLevel = change.mFirstLevel]() mutable {
            Arrival arrival{
                .mTexture = target,
                .mFirstLevel = firstLevel,
            };

            try {
                const auto &path{ arrival.mTexture->GetSourcePath() };
                const auto kind{ arrival.mTexture->GetKind() };
                const auto file{ OpenTextureFile( path, kind ) };
                const auto &levels{ arrival.mTexture->GetStreamLevels() };

                // The file changed since; the texture keeps what it has until it is loaded anew.
                if ( file && file->mFile.GetLevelCount() == levels.size() && file->mFile.GetBytes( firstLevel ) == levels[firstLevel].mBytes ) {
                    auto image{ file->mFile.Read( firstLevel ) };
                    image->mKind = kind;

                    auto resource{ mDevice->CreateTexture( DescribeTexture( *image )
                        .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) ) };

                    if ( resource ) {
                        resource->SetDebugName( string::Format( "Texture: {}", path.GetC_Str() ) );

                        // Update hands the texture out when all of it is there.
                        arrival.mUploader = TakeUploader();
                        arrival.mUploader->Write( resource, *image );
                        arrival.mUploader->Submit();
                        arrival.mResource = eastl::move( resource );
                    }
                }
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "Texture '{}' stays as it is: {}", arrival.mTexture->GetSourcePath().GetC_Str(), error.what() );
            }

            const std::lock_guard lock{ mMutex };
            mArrivals.push_back( eastl::move( arrival ) );
            --mActive;
            mIdle.notify_all();
        } );
    }
}
