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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphSnapshot.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    auto FrameGraphList::Add( const FrameGraph &graph ) -> void {
        const std::scoped_lock lock{ mMutex };
        mGraphs.push_back( MKT_ADDRESSOF( graph ) );
    }

    auto FrameGraphList::Remove( const FrameGraph &graph ) -> void {
        const std::scoped_lock lock{ mMutex };
        mGraphs.erase( eastl::remove( mGraphs.begin(), mGraphs.end(), MKT_ADDRESSOF( graph ) ), mGraphs.end() );
    }

    auto FrameGraphList::ForEach( const eastl::function<void( const FrameGraph & )> &visit ) const -> void {
        const std::scoped_lock lock{ mMutex };

        for ( const auto *graph: mGraphs ) {
            if ( graph->HasRun() ) {
                visit( *graph );
            }
        }
    }

    auto FrameGraphList::Observe( const FrameGraph *graph, IFrameGraphObserver *observer ) -> void {
        const std::scoped_lock lock{ mMutex };
        mObserved = graph;
        mObserver = observer;
    }

    auto FrameGraphList::GetObserver( const FrameGraph &graph ) const -> IFrameGraphObserver * {
        const std::scoped_lock lock{ mMutex };
        return mObserved == MKT_ADDRESSOF( graph ) ? mObserver : nullptr;
    }

    auto FrameGraph::HasRun() const -> bool {
        // A pass that was added since then moved the others in memory.
        return mHasPlan && !mFrameOrderDirty;
    }

    auto FrameGraph::GetLastFrame() const -> u64 {
        return mLastFrame;
    }

    auto FrameGraph::GetRevision() const -> u64 {
        // Each only counts up, so their sum changes whenever one of them does.
        return mPlanVersion + mFrameOrderVersion + mTransients->GetStatistics().mPlacementCount;
    }

    static auto GetState( const FrameGraphPass &pass ) -> FGPassState {
        return !pass.mIsAlive ? FGPassState::eDisabled : pass.mIsCulled ? FGPassState::eUnused : FGPassState::eIdle;
    }

    static auto AddOnce( eastl::vector<u32> &indices, const u32 index ) -> void {
        if ( eastl::find( indices.begin(), indices.end(), index ) == indices.end() ) {
            indices.push_back( index );
        }
    }

    /** What is known about a resource apart from its uses. */
    static auto DescribeStorage( const FGResource &resource, FGSnapshotResource &result ) -> void {
        result.mType = resource.mType;

        if ( !resource.mResource ) {
            return;
        }

        if ( resource.mType == FGResourceType::eTexture ) {
            const auto &texture{ *core::checked_cast<const rhi::ITexture *>( resource.mResource.GetPtr() ) };
            result.mSize = { texture.GetWidth(), texture.GetHeight(), texture.GetDepth() };
            result.mMipCount = texture.GetMipLevelCount();
            result.mFormat = texture.GetFormat();
            result.mBytes = texture.GetStorageSizeBytes();
        }
        else if ( resource.mType == FGResourceType::eBuffer ) {
            result.mBytes = core::checked_cast<const rhi::IBuffer *>( resource.mResource.GetPtr() )->GetSizeBytes();
        }
    }

    auto FrameGraph::ListShaders( const FrameGraphPass &pass ) const -> eastl::vector<FGSnapshotShader> {
        eastl::vector<FGSnapshotShader> shaders{};

        for ( const auto handle: pass.mPipelines ) {
            const auto pipeline{ mNodeControl->mResources.find( handle ) };

            if ( !mShaderLibrary || pipeline == mNodeControl->mResources.end() ) {
                continue;
            }

            const auto &description{ eastl::any_cast<const FGPipelineDescription &>( pipeline->second.mDescription ) };

            for ( const auto &[stage, uri]: description.mShaders ) {
                const auto entryPoint{ description.mEntryPoints.find( stage ) };
                FGSnapshotShader shader{
                    .mPath = mShaderLibrary->Resolve( uri.GetPath() ),
                    .mStage = stage,
                    .mEntryPoint = entryPoint == description.mEntryPoints.end() ? eastl::string{ "main" } : entryPoint->second,
                };

                const bool isListed{ eastl::any_of( shaders.begin(), shaders.end(), [&]( const FGSnapshotShader &other ) {
                    return other.mPath == shader.mPath && other.mEntryPoint == shader.mEntryPoint;
                } ) };

                if ( !isListed ) {
                    shaders.push_back( eastl::move( shader ) );
                }
            }
        }

        // The map has no order of its own.
        eastl::stable_sort( shaders.begin(), shaders.end(), []( const FGSnapshotShader &one, const FGSnapshotShader &other ) {
            return one.mStage < other.mStage;
        } );
        return shaders;
    }

    auto FrameGraph::MakeSnapshot( const ankerl::unordered_dense::set<eastl::string> &recentPasses ) const -> FrameGraphSnapshot {
        MKT_BEGIN_PROFILER();

        FrameGraphSnapshot snapshot{};
        ankerl::unordered_dense::map<FGResourceHandle, u32> latest{}; // by storage: its newest place in the snapshot
        const auto kNone{ FGSnapshotResource::kNone };

        const auto resolve{ [this]( const FGResourceHandle handle ) {
            const auto storage{ mNodeControl->mTextureStorage.find( handle ) };
            return storage == mNodeControl->mTextureStorage.end() ? handle : storage->second;
        } };

        const auto add{ [&]( const FGResourceHandle handle, const u32 writer ) {
            const auto index{ static_cast<u32>( snapshot.mResources.size() ) };
            const auto previous{ latest.find( handle ) };
            const auto node{ mNodeControl->mResources.find( handle ) };
            const auto placement{ mTransients->GetPlacement( handle ) };
            FGSnapshotResource resource{ .mHandle = handle };
            DescribeStorage( mResourceManager->Get( handle ), resource );

            if ( node != mNodeControl->mResources.end() ) {
                resource.mName = node->second.mName;
                resource.mIsImported = node->second.mIsImported;
            }

            if ( placement ) {
                resource.mIsTransient = true;
                resource.mBlock = placement->mBlock;
                resource.mOffset = placement->mOffset;
                resource.mBytes = placement->mSize;
                resource.mFirstPass = placement->mLifetime.mFirst;
                resource.mLastPass = placement->mLifetime.mLast;
            }

            resource.mWriter = writer;
            resource.mPrevious = previous == latest.end() ? kNone : previous->second;
            snapshot.mResources.push_back( eastl::move( resource ) );
            latest[handle] = index;
            return index;
        } };

        for ( u32 index{}; index < mFramePasses.size(); ++index ) {
            const auto &pass{ *mFramePasses[index] };
            const bool hasRun{ IsPassExecutable( pass ) || ( GetState( pass ) == FGPassState::eIdle && recentPasses.contains( pass.mName ) ) };
            FGSnapshotPass result{
                .mName = pass.mName,
                .mGroup = pass.mGroup,
                .mType = pass.mType,
                .mState = hasRun ? FGPassState::eRan : GetState( pass ),
                .mPolicy = pass.mExecutionPolicy,
                .mOutputSize = GetOutputSize( pass ),
                .mFile = pass.mSourceLocation.file_name(),
                .mLine = pass.mSourceLocation.line(),
                .mShaders = ListShaders( pass ),
            };

            if ( index < mSchedule.mBatchOfPass.size() && mSchedule.mBatchOfPass[index] >= 0 ) {
                result.mQueue = mSchedule.mBatches[mSchedule.mBatchOfPass[index]].mQueue;
            }

            // Views of one texture count as one use of it.
            eastl::vector<u32> reads{};
            eastl::vector<u32> writes{};
            ankerl::unordered_dense::map<FGResourceHandle, u32> stages{};

            for ( const auto *usages: { &pass.mResourceUsages, &pass.mFrameResourceUsages } ) {
                for ( const auto &[handle, usage]: *usages ) {
                    AddOnce( IsWriteAccess( usage.mAccess ) ? writes : reads, resolve( handle ) );

                    for ( const auto stage: usage.mStages ) {
                        stages[resolve( handle )] |= 1u << static_cast<u32>( stage );
                    }
                }
            }

            for ( const auto handle: pass.mReadResources ) {
                AddOnce( reads, resolve( handle ) );
            }

            for ( const auto handle: pass.mWriteResources ) {
                AddOnce( writes, resolve( handle ) );
            }

            for ( const auto handle: pass.mUndeclaredUses ) {
                AddOnce( reads, resolve( handle ) );
            }

            // The maps have no order of their own.
            eastl::sort( reads.begin(), reads.end() );
            eastl::sort( writes.begin(), writes.end() );

            for ( const auto handle: reads ) {
                const auto found{ latest.find( handle ) };
                const auto read{ found == latest.end() ? add( handle, kNone ) : found->second };
                result.mReads.push_back( read );
                result.mReadStages.push_back( stages[handle] );

                if ( hasRun ) {
                    snapshot.mResources[read].mReaders.push_back( index );
                }
            }

            // What didn't run wrote nothing.
            for ( const auto handle: hasRun ? writes : eastl::vector<u32>{} ) {
                result.mWrites.push_back( add( handle, index ) );
                result.mWriteStages.push_back( stages[handle] );
            }

            snapshot.mPasses.push_back( eastl::move( result ) );
        }

        for ( const auto &[handle, index]: latest ) {
            auto &resource{ snapshot.mResources[index] };
            resource.mIsOutput = mNodeControl->mOutputs.contains( handle );
            snapshot.mKeptBytes += resource.mIsTransient || resource.mIsImported ? 0 : resource.mBytes;
        }

        const auto &transients{ mTransients->GetStatistics() };
        snapshot.mRequestedBytes = transients.mRequestedBytes;
        snapshot.mCommittedBytes = transients.mCommittedBytes;
        snapshot.mBlockSizes = mTransients->GetBlockSizes();
        return snapshot;
    }
}// namespace mikoto::renderer
