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
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/heap.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/span.h>

#include <Core/String.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphBarriers.hh>

namespace mikoto::renderer {

    auto FGNodeControl::Clear() -> void {
        MKT_BEGIN_PROFILER();

        mResources.clear();
        mNodes.clear();
        mPassOrder.clear();
        mOutputs.clear();
        mFrameImports.clear();
        mUsedFrameImports.clear();
        mTextureStorage.clear();
    }

    FGNodeBuilder::FGNodeBuilder( FrameGraphPass &node, FGNodeControl &control,
        FGResourceManager *resources, bool frameResources )
        : mGraphNode{ MKT_ADDRESSOF( node ) },
          mNodeControl{ MKT_ADDRESSOF( control ) },
          mResources{ resources },
          mFrameResources{ frameResources } {
    }

    auto FGNodeBuilder::UseResource( FGTextureHandle handle, FGPipelineStage stage, FGResourceAccess access ) -> void {
        UseResource( handle.mHandle, stage, access, FGResourceType::eTexture );
    }

    auto FGNodeBuilder::UseResource( FGDenoiserHandle handle, FGPipelineStage stage, FGResourceAccess access ) -> void {
        UseResource( handle.mHandle, stage, access, FGResourceType::eDenoiser );
    }

    auto FGNodeBuilder::UseResource( FGAccelerationStructureHandle handle, FGPipelineStage stage, FGResourceAccess access ) -> void {
        UseResource( handle.mHandle, stage, access, FGResourceType::eAccelerationStructure );
    }

    auto FGNodeBuilder::UseResource( FGBufferHandle handle, FGPipelineStage stage, FGResourceAccess access ) -> void {
        UseResource( handle.mHandle, stage, access, FGResourceType::eBuffer );
    }

    auto FGNodeBuilder::UseResource( FGResourceHandle handle, FGPipelineStage stage, FGResourceAccess access, FGResourceType type ) -> void {
        MKT_BEGIN_PROFILER();

        if ( access == FGResourceAccess::eNone || stage == FGPipelineStage::eUnknown ) {
            MKT_THROW_RUNTIME_ERROR( "A graph resource use needs a pipeline stage and access." );
        }

        // A stage the pass's commands never reach would place barriers for work it cannot record.
        if ( !IsStageAllowed( mGraphNode->mType, stage ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Frame graph pass '{}' ( {} ) declares a {} use; that stage belongs to another kind of pass.",
                mGraphNode->mName.c_str(), GetPassTypeName( mGraphNode->mType ), GetPipelineStageName( stage ) ).c_str() );
        }

        if ( type == FGResourceType::eTexture ) {
            if ( mFrameResources && mNodeControl->mFrameImports.contains( handle ) ) {
                mNodeControl->mUsedFrameImports.insert( handle );
            }
            if ( const auto storage{ mNodeControl->mTextureStorage.find( handle ) }; storage != mNodeControl->mTextureStorage.end() ) {
                handle = storage->second;
            }
        }

        if ( mFrameResources && mNodeControl->mFrameImports.contains( handle ) ) {
            mNodeControl->mUsedFrameImports.insert( handle );
        }

        const auto resource{ mNodeControl->mResources.find( handle ) };
        if ( handle == 0 || resource == mNodeControl->mResources.end() || resource->second.mVersions.empty() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Frame graph pass '{}' uses an unregistered resource (handle {}).", mGraphNode->mName.c_str(), handle ).c_str() );
        }

        // Only shader storage writes may overlap without a barrier: attachments, copies and
        // resolves are fixed-function writes that the API orders only through barriers.
        const bool isShaderStage{ stage >= FGPipelineStage::eVertexShader && stage <= FGPipelineStage::eRayTracingShader };

        if ( access == FGResourceAccess::eWriteConcurrent && !isShaderStage ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Frame graph pass '{}' declares a concurrent write outside a shader stage.", mGraphNode->mName.c_str() ).c_str() );
        }

        auto &usages{ mFrameResources ? mGraphNode->mFrameResourceUsages : mGraphNode->mResourceUsages };
        if ( const auto existing{ usages.find( handle ) }; existing != usages.end() ) {
            auto &usage{ existing->second };
            // A pass-boundary barrier cannot represent conflicting layouts or
            // order a read followed by a write inside the pass. Reject that case
            // instead of silently replacing an earlier declaration.
            if ( usage.mAccess != access ||
                 ( type == FGResourceType::eTexture &&
                     GetTextureLayout( usage.mStages.front(), access ) != GetTextureLayout( stage, access ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Conflicting resource uses in one graph pass; split the operations into separate passes." );
            }

            if ( eastl::find( usage.mStages.begin(), usage.mStages.end(), stage ) == usage.mStages.end() ) {
                usage.mStages.push_back( stage );
            }
            // Dependencies belong to resource accesses, not to shader stages.
            // Registering a repeated write again would create a self-dependency.
            return;
        }

        if ( !mFrameResources ) {
            if ( access == FGResourceAccess::eWriteConcurrent ) {
                TrackConcurrentWrite( handle );
            }
            else if ( access == FGResourceAccess::eWrite ) {
                TrackWrite( handle );
            }
            else {
                TrackRead( handle );
            }
        }

        usages.emplace( handle,
            FGResourceTrack{
                .mStages = { stage },
                .mAccess = access 
            } );
    }

    auto FGNodeBuilder::TrackRead( FGResourceHandle handle ) -> void {
        MKT_ASSERT( handle != 0, "Invalid resource handle" );
        auto &resourceLatestVersion{ mNodeControl->mResources[handle].mVersions.back() };

        // Let writer finish first before we start reading to it (READ-AFTER-WRITE)
        if ( resourceLatestVersion.HasWriter() ) {
            mGraphNode->mDependsOn.emplace( resourceLatestVersion.mWriterPass );
        }

        // A read after a run of concurrent writes waits for every writer of the run.
        for ( const auto &writer: resourceLatestVersion.mConcurrentWriters ) {
            mGraphNode->mDependsOn.emplace( writer );
        }

        // Register myself as reader for this resource
        resourceLatestVersion.mReaderPasses.push_back( mGraphNode->mName );

        // record for barrier insertion
        mGraphNode->mReadResources.push_back( handle );
    }

    auto FGNodeBuilder::TrackWrite( FGResourceHandle handle ) -> void {
        MKT_BEGIN_PROFILER();
        MKT_ASSERT( handle != 0, "Invalid resource handle" );
        auto &resourceLatestVersion{ mNodeControl->mResources[handle].mVersions.back() };

        // We depend on previous writer, let
        // it finish first (WRITE-AFTER-WRITE)
        if ( resourceLatestVersion.HasWriter() ) {
            mGraphNode->mDependsOn.emplace( resourceLatestVersion.mWriterPass );
        }

        // Readers must finish before this pass writes to the resource (WRITE-AFTER-READ)
        for ( const auto &reader: resourceLatestVersion.mReaderPasses ) {
            mGraphNode->mDependsOn.emplace( reader );
        }

        for ( const auto &writer: resourceLatestVersion.mConcurrentWriters ) {
            mGraphNode->mDependsOn.emplace( writer );
        }

        // Make this pass as the last writer for this resource
        if ( resourceLatestVersion.HasWriter() || !resourceLatestVersion.mConcurrentWriters.empty() ) {
            mNodeControl->mResources[handle].mVersions.push_back( {} );
            mNodeControl->mResources[handle].mVersions.back().mWriterPass = mGraphNode->mName;
        }
        else {
            resourceLatestVersion.mWriterPass = mGraphNode->mName;
        }

        // record for barrier insertion
        mGraphNode->mWriteResources.push_back( handle );
    }

    /**
     * A concurrent write joins the open run when nothing has read the resource since the run
     * started: it depends on the run's predecessors only, never on the other writers of the run.
     * Otherwise it starts a run after everything before it ( the writer or the previous run, and
     * the readers ), as a plain write would.
     */
    auto FGNodeBuilder::TrackConcurrentWrite( FGResourceHandle handle ) -> void {
        MKT_ASSERT( handle != 0, "Invalid resource handle" );
        auto &versions{ mNodeControl->mResources[handle].mVersions };
        auto &latest{ versions.back() };
        const bool joinsRun{ !latest.mConcurrentWriters.empty() && latest.mReaderPasses.empty() };

        if ( !joinsRun ) {
            ResourceVersion run{};

            if ( latest.HasWriter() ) {
                run.mRunPredecessors.push_back( latest.mWriterPass );
            }

            run.mRunPredecessors.insert( run.mRunPredecessors.end(), latest.mConcurrentWriters.begin(), latest.mConcurrentWriters.end() );
            run.mRunPredecessors.insert( run.mRunPredecessors.end(), latest.mReaderPasses.begin(), latest.mReaderPasses.end() );
            versions.push_back( eastl::move( run ) );
        }

        auto &current{ versions.back() };

        for ( const auto &predecessor: current.mRunPredecessors ) {
            if ( predecessor != mGraphNode->mName ) {
                mGraphNode->mDependsOn.emplace( predecessor );
            }
        }

        current.mConcurrentWriters.push_back( mGraphNode->mName );

        // record for barrier insertion
        mGraphNode->mWriteResources.push_back( handle );
    }

    auto FGNodeBuilder::ImportTexture( rhi::TextureHandle texture, const rhi::ResourceUsage &initialUsage ) -> FGTextureHandle {
        if ( !texture || !mResources ) {
            MKT_THROW_INVALID_ARGUMENT( "Texture imports require an image and a resource setup context." );
        }

        auto &resource{ mResources->Allocate( FGResourceType::eTexture, texture.GetPtr() ) };
        resource.mResource = texture;
        const auto [entry, added]{ mNodeControl->mResources.try_emplace( resource.mResourceID, FGNodeResource{
            .mName = string::Format( "FG Imported Texture {}", texture->GetDebugName() ),
            .mVersions = { ResourceVersion{} },
            .mIsImported = true,
        } ) };

        if ( added && mFrameResources ) {
            mNodeControl->mFrameImports.insert( resource.mResourceID );
        }
        else if ( !mFrameResources ) {
            mNodeControl->mFrameImports.erase( resource.mResourceID );
        }
        if ( mNodeControl->mFrameImports.contains( resource.mResourceID ) ) {
            mNodeControl->mUsedFrameImports.insert( resource.mResourceID );
        }
        if ( !resource.GetBarrierHistory().mIsValid && initialUsage.mLayout != rhi::TextureLayoutBits::Unknown ) {
            // External producers supply their established layout on first import.
            // A later consumer must never overwrite this graph's newer history.
            resource.GetBarrierHistory() = {
                .mStages = initialUsage.mStages,
                .mAccess = initialUsage.mAccess,
                .mLayout = initialUsage.mLayout,
                .mIsValid = true,
            };
        }
        return { resource.mResourceID };
    }

    auto FGNodeBuilder::ImportTexture( rhi::TextureHandle view, FGTextureHandle storage ) -> FGTextureHandle {
        if ( !storage.mHandle || !mNodeControl->mResources.contains( storage.mHandle ) ||
             mResources->Get( storage.mHandle ).mType != FGResourceType::eTexture ) {
            MKT_THROW_INVALID_ARGUMENT( "A texture view requires an imported storage image." );
        }
        if ( const auto parent{ mNodeControl->mTextureStorage.find( storage.mHandle ) }; parent != mNodeControl->mTextureStorage.end() ) {
            storage.mHandle = parent->second;
        }
        const auto handle{ ImportTexture( eastl::move( view ) ) };
        if ( handle.mHandle != storage.mHandle ) {
            const auto [entry, added]{ mNodeControl->mTextureStorage.try_emplace( handle.mHandle, storage.mHandle ) };
            if ( !added && entry->second != storage.mHandle ) {
                MKT_THROW_INVALID_ARGUMENT( "The same texture view cannot name different storage images." );
            }
        }
        if ( mNodeControl->mFrameImports.contains( storage.mHandle ) ) {
            mNodeControl->mUsedFrameImports.insert( storage.mHandle );
        }
        return handle;
    }

    auto FGNodeBuilder::ImportBuffer( rhi::BufferHandle buffer ) -> FGBufferHandle {
        if ( !buffer || !mResources ) {
            MKT_THROW_INVALID_ARGUMENT( "Buffer imports require a buffer and a resource setup context." );
        }
        auto &resource{ mResources->Allocate( FGResourceType::eBuffer, buffer.GetPtr() ) };
        resource.mResource = buffer;
        const auto [entry, added]{ mNodeControl->mResources.try_emplace( resource.mResourceID, FGNodeResource{
            .mName = string::Format( "FG Imported Buffer {}", buffer->GetDebugName() ),
            .mVersions = { ResourceVersion{} },
            .mIsImported = true,
        } ) };

        if ( added && mFrameResources ) {
            mNodeControl->mFrameImports.insert( resource.mResourceID );
        }
        else if ( !mFrameResources ) {
            mNodeControl->mFrameImports.erase( resource.mResourceID );
        }
        if ( mNodeControl->mFrameImports.contains( resource.mResourceID ) ) {
            mNodeControl->mUsedFrameImports.insert( resource.mResourceID );
        }
        return { resource.mResourceID };
    }

    auto FGNodeBuilder::ImportBuffer( const eastl::shared_ptr<FGSharedBufferStorage> &storage ) -> FGBufferHandle {
        if ( !storage ) {
            MKT_THROW_INVALID_ARGUMENT( "A shared buffer import requires its storage." );
        }

        const auto handle{ ImportBuffer( storage->mBuffer ) };
        mResources->Get( handle.mHandle ).mSharedBuffer = storage;

        return handle;
    }

    auto FGNodeBuilder::ImportTexture( const eastl::shared_ptr<FGSharedTextureStorage> &storage ) -> FGTextureHandle {
        if ( !storage ) {
            MKT_THROW_INVALID_ARGUMENT( "A shared texture import requires its storage." );
        }

        const auto handle{ ImportTexture( storage->mTexture ) };
        mResources->Get( handle.mHandle ).mSharedTexture = storage;

        return handle;
    }

    auto FrameGraph::SetFrameResourceSetup( eastl::string_view passName, FGFrameResourceSetup setup ) -> void {
        const auto pass{ mNodeControl->mNodes.find( eastl::string{ passName } ) };
        if ( pass == mNodeControl->mNodes.end() || !pass->second.mFrameResourceSetups.empty() ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format(
                "Cannot set frame resource setup for pass '{}': the pass must exist and have no setup. Use AddFrameResourceSetup to extend an existing setup.",
                passName ).c_str() );
        }
        AddFrameResourceSetup( passName, eastl::move( setup ) );
    }

    auto FrameGraph::AddFrameResourceSetup( eastl::string_view passName, FGFrameResourceSetup setup ) -> void {
        const auto pass{ mNodeControl->mNodes.find( eastl::string{ passName } ) };
        if ( pass == mNodeControl->mNodes.end() || !setup ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format(
                "Frame resource setup for pass '{}' requires an existing pass and a nonempty callback.", passName ).c_str() );
        }
        pass->second.mFrameResourceSetups.push_back( eastl::move( setup ) );
        mHasFrameResourceSetup = true;
        mFrameOrderDirty = true;
    }

    MKT_NODISCARD static auto HaveMatchingResourceUses(
        const ankerl::unordered_dense::map<FGResourceHandle, FGResourceTrack> &previous,
        const ankerl::unordered_dense::map<FGResourceHandle, FGResourceTrack> &current ) -> bool {
        if ( previous.size() != current.size() ) {
            return false;
        }
        for ( const auto &[handle, usage]: current ) {
            const auto old{ previous.find( handle ) };
            if ( old == previous.end() || old->second.mAccess != usage.mAccess || old->second.mStages != usage.mStages ) {
                return false;
            }
        }
        return true;
    }

    auto FrameGraph::PrepareFrameResources() -> void {
        if ( mHasFrameResourceSetup ) {
            // Island rebuilds its video/image declarations for each update:
            // https://github.com/tgfrerer/island/blob/72ec1b1750456cdbafa093077658d14e1fa0514f/apps/examples/video_player_example/video_player_example_app/video_player_example_app.cpp#L515-L540
            // Mikoto instead preserves pass/pipeline objects and refreshes only imports
            // and resource uses before recording any commands from the frame snapshot.
            mNodeControl->mUsedFrameImports.clear();
            for ( const auto &name: mNodeControl->mPassOrder ) {
                auto &pass{ mNodeControl->mNodes.at( name ) };
                if ( pass.mFrameResourceSetups.empty() ) {
                    continue;
                }
                pass.mPreviousFrameResourceUsages.swap( pass.mFrameResourceUsages );
                pass.mFrameResourceUsages.clear();
                if ( pass.mIsAlive ) {
                    FGNodeBuilder builder{ pass, *mNodeControl, mResourceManager.get(), true };
                    for ( const auto &setup: pass.mFrameResourceSetups ) {
                        setup( builder, mBlackboard );
                    }
                }
                mFrameOrderDirty |= !HaveMatchingResourceUses( pass.mPreviousFrameResourceUsages, pass.mFrameResourceUsages );
            }
        }

        if ( !mFrameOrderDirty ) {
            return;
        }

        // Only CPU dependencies change. Pipeline/session compilation and persistent
        // allocation stay in Compile(); unchanged bindings reuse the previous order.
        if ( mHasFrameResourceSetup ) {
            BuildFramePassOrder();
        }
        else {
            mFramePassOrder = mExecutionPlan->mSortedPasses;
        }

        if ( mPassReorderingEnabled ) {
            OrderPassesByLevel();
        }

        // Liveness depends on the same per-frame declarations as the order.
        CullUnusedPasses();
        mFrameOrderDirty = false;
        ++mFrameOrderVersion;

        RefreshFramePasses();
    }

    auto FrameGraph::RefreshFramePasses() -> void {
        const auto passCount{ core::as<core::u32>( mFramePassOrder.size() ) };
        ankerl::unordered_dense::map<eastl::string, core::u32> indices{};

        mFramePasses.resize( passCount );
        mFrameDependencies.resize( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            mFramePasses[index] = &mNodeControl->mNodes.at( mFramePassOrder[index] );
            indices.emplace( mFramePassOrder[index], index );
        }

        // Only earlier passes: the order already satisfies every dependency.
        for ( core::u32 index{}; index < passCount; ++index ) {
            auto &dependencies{ mFrameDependencies[index] };
            dependencies.clear();

            for ( const auto &dependency: mFramePasses[index]->mDependsOn ) {
                if ( const auto found{ indices.find( dependency ) }; found != indices.end() && found->second < index ) {
                    dependencies.push_back( found->second );
                }
            }
        }
    }

    auto FrameGraph::BuildFramePassOrder() -> void {
        struct ResourceUsers {
            eastl::string mWriter{};
            eastl::vector<eastl::string> mReaders{};

            // The open run of concurrent writers and what the run started after
            // ( see FGNodeBuilder::TrackConcurrentWrite ).
            eastl::vector<eastl::string> mConcurrent{};
            eastl::vector<eastl::string> mRunPredecessors{};
        };
        ankerl::unordered_dense::map<FGResourceHandle, ResourceUsers> resources{};
        ankerl::unordered_dense::map<eastl::string, ankerl::unordered_dense::set<eastl::string>> dependencies{};
        for ( const auto &name: mNodeControl->mPassOrder ) {
            const auto &pass{ mNodeControl->mNodes.at( name ) };
            auto &required{ dependencies[name] };
            required.insert( pass.mDependsOn.begin(), pass.mDependsOn.end() );
            const auto track{ [&]( const auto &usages ) {
                for ( const auto &[handle, usage]: usages ) {
                    auto &users{ resources[handle] };
                    const auto requireAll{ [&]( const eastl::vector<eastl::string> &passes ) {
                        for ( const auto &pass: passes ) {
                            if ( pass != name ) {
                                required.insert( pass );
                            }
                        }
                    } };

                    if ( usage.mAccess == FGResourceAccess::eWriteConcurrent ) {
                        if ( users.mConcurrent.empty() || !users.mReaders.empty() ) {
                            // Start a run after everything before it.
                            users.mRunPredecessors = users.mReaders;
                            users.mRunPredecessors.insert( users.mRunPredecessors.end(), users.mConcurrent.begin(), users.mConcurrent.end() );

                            if ( !users.mWriter.empty() ) {
                                users.mRunPredecessors.push_back( users.mWriter );
                            }

                            users.mConcurrent.clear();
                            users.mReaders.clear();
                            users.mWriter.clear();
                        }

                        requireAll( users.mRunPredecessors );

                        if ( eastl::find( users.mConcurrent.begin(), users.mConcurrent.end(), name ) == users.mConcurrent.end() ) {
                            users.mConcurrent.push_back( name );
                        }

                        continue;
                    }

                    if ( !users.mWriter.empty() && users.mWriter != name ) {
                        required.insert( users.mWriter );
                    }

                    requireAll( users.mConcurrent );

                    if ( usage.mAccess == FGResourceAccess::eWrite ) {
                        requireAll( users.mReaders );
                        users.mReaders.clear();
                        users.mConcurrent.clear();
                        users.mRunPredecessors.clear();
                        users.mWriter = name;
                    }
                    else if ( eastl::find( users.mReaders.begin(), users.mReaders.end(), name ) == users.mReaders.end() ) {
                        users.mReaders.push_back( name );
                    }
                }
            } };
            track( pass.mResourceUsages );
            track( pass.mFrameResourceUsages );
        }

        ankerl::unordered_dense::map<eastl::string, core::usize> inDegrees{};
        ankerl::unordered_dense::map<eastl::string, core::usize> registration{};
        ankerl::unordered_dense::map<eastl::string, eastl::vector<eastl::string>> successors{};

        // Ready passes are kept as a min-heap of registration indices. Always
        // running the earliest-registered ready pass keeps each module's chain
        // together (HiZ levels, outline steps, bloom mips) instead of the
        // breadth-first interleaving a FIFO produces, which split render-target
        // and cache locality and added barriers between unrelated passes.
        eastl::vector<core::usize> ready{};
        const auto readyOrder{ []( core::usize left, core::usize right ) {
            return left > right;
        } };

        for ( core::usize index{}; index < mNodeControl->mPassOrder.size(); ++index ) {
            registration[mNodeControl->mPassOrder[index]] = index;
        }

        for ( const auto &name: mNodeControl->mPassOrder ) {
            const auto &required{ dependencies.at( name ) };
            inDegrees[name] = required.size();
            for ( const auto &producer: required ) {
                if ( !mNodeControl->mNodes.contains( producer ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Frame resource setup references a missing producer." );
                }
                successors[producer].push_back( name );
            }
            if ( required.empty() ) {
                ready.push_back( registration.at( name ) );
                eastl::push_heap( ready.begin(), ready.end(), readyOrder );
            }
        }

        mFramePassOrder.clear();

        while ( !ready.empty() ) {
            eastl::pop_heap( ready.begin(), ready.end(), readyOrder );
            const auto &name{ mNodeControl->mPassOrder[ready.back()] };
            ready.pop_back();

            mFramePassOrder.push_back( name );

            for ( const auto &consumer: successors[name] ) {
                if ( --inDegrees.at( consumer ) == 0 ) {
                    ready.push_back( registration.at( consumer ) );
                    eastl::push_heap( ready.begin(), ready.end(), readyOrder );
                }
            }
        }
        if ( mFramePassOrder.size() != mNodeControl->mNodes.size() ) {
            MKT_THROW_RUNTIME_ERROR( "Per-frame resource bindings introduce a dependency cycle." );
        }
    }

    /** The kind of queue work a pass records: changing it on one queue is a subchannel switch. */
    static auto GetPassWorkload( FGPassType type ) -> FGWorkload {
        switch ( type ) {
            case FGPassType::eGraphics:
                return FGWorkload::eGraphics;
            // Ray dispatches and structure builds run on the compute pipe, like dispatches.
            case FGPassType::eCompute:
            case FGPassType::eRayTracing:
                return FGWorkload::eCompute;
            case FGPassType::eTransfer:
                return FGWorkload::eCopy;
            default:
                return FGWorkload::eNone;
        }
    }

    using LevelEntry = eastl::pair<core::i32, core::u32>;

    /**
     * The final order of ( level, pass ) entries sorted by level. With grouping, each level's
     * passes are grouped by workload, starting with the workload the previous level ended on,
     * then the others in a fixed order; within a group they keep their order.
     */
    static auto SequenceLevels( eastl::span<const LevelEntry> order, eastl::span<const FGWorkload> workloads, bool group ) -> eastl::vector<LevelEntry> {
        static constexpr eastl::array kWorkloads{ FGWorkload::eGraphics, FGWorkload::eCompute, FGWorkload::eCopy, FGWorkload::eNone };

        eastl::vector<LevelEntry> sequenced{};
        sequenced.reserve( order.size() );

        if ( !group ) {
            sequenced.assign( order.begin(), order.end() );
            return sequenced;
        }

        FGWorkload previous{ FGWorkload::eNone };

        for ( core::usize begin{}; begin < order.size(); ) {
            auto end{ begin };

            while ( end < order.size() && order[end].first == order[begin].first ) {
                ++end;
            }

            eastl::fixed_vector<FGWorkload, kWorkloads.size()> sequence{ previous };

            for ( const auto workload: kWorkloads ) {
                if ( workload != previous ) {
                    sequence.push_back( workload );
                }
            }

            for ( const auto workload: sequence ) {
                for ( auto position{ begin }; position < end; ++position ) {
                    if ( workloads[order[position].second] == workload ) {
                        sequenced.push_back( order[position] );
                        previous = workload == FGWorkload::eNone ? previous : workload;
                    }
                }
            }

            begin = end;
        }

        return sequenced;
    }

    /** Workload changes along the grouped order the levels give ( generic passes change nothing ). */
    static auto CountWorkloadSwitches( eastl::span<const core::i32> levels, eastl::span<const FGWorkload> workloads ) -> core::u32 {
        eastl::vector<LevelEntry> order{};
        order.reserve( levels.size() );

        for ( core::u32 index{}; index < levels.size(); ++index ) {
            order.emplace_back( levels[index], index );
        }

        eastl::sort( order.begin(), order.end() );

        core::u32 switches{};
        FGWorkload previous{ FGWorkload::eNone };

        for ( const auto &entry: SequenceLevels( order, workloads, true ) ) {
            const auto workload{ workloads[entry.second] };

            if ( workload == FGWorkload::eNone ) {
                continue;
            }

            switches += previous != FGWorkload::eNone && workload != previous ? 1u : 0u;
            previous = workload;
        }

        return switches;
    }

    /** The levels between the passes registered around each pass that keep their place. */
    struct LevelBounds {
        eastl::vector<core::i32> mLowest{};
        eastl::vector<core::i32> mHighest{};
    };

    static auto GetLevelBounds( eastl::span<const core::i32> levels, const eastl::vector<bool> &keepsPlace ) -> LevelBounds {
        const auto passCount{ core::as<core::u32>( levels.size() ) };
        LevelBounds bounds{};
        bounds.mLowest.resize( passCount );
        bounds.mHighest.resize( passCount );

        core::i32 bound{};

        for ( core::u32 index{}; index < passCount; ++index ) {
            bounds.mLowest[index] = bound;
            bound = keepsPlace[index] ? levels[index] + 1 : bound;
        }

        bound = *eastl::max_element( levels.begin(), levels.end() );

        for ( auto index{ passCount }; index-- > 0; ) {
            bounds.mHighest[index] = bound;
            bound = keepsPlace[index] ? levels[index] - 1 : bound;
        }

        return bounds;
    }

    /** First and last level a pass may take: after its producers and before its consumers. */
    static auto GetSlack( core::u32 index, eastl::span<const core::i32> levels, const LevelBounds &bounds,
        eastl::span<const eastl::vector<core::u32>> predecessors, eastl::span<const eastl::vector<core::u32>> successors ) -> eastl::pair<core::i32, core::i32> {
        auto lowest{ bounds.mLowest[index] };
        auto latest{ bounds.mHighest[index] };

        for ( const auto producer: predecessors[index] ) {
            lowest = eastl::max( lowest, levels[producer] + 1 );
        }

        for ( const auto consumer: successors[index] ) {
            latest = eastl::min( latest, levels[consumer] - 1 );
        }

        return { lowest, latest };
    }

    /** A transient texture, and the passes that use it. */
    struct TransientUse {
        core::usize mSize{};
        eastl::vector<core::u32> mPasses{};
    };

    /** Memory times the levels it is taken for, summed over the transients. */
    static auto GetTransientArea( eastl::span<const core::i32> levels, eastl::span<const TransientUse> transients ) -> core::usize {
        core::usize area{};

        for ( const auto &transient: transients ) {
            auto first{ levels[transient.mPasses.front()] };
            auto last{ first };

            for ( const auto pass: transient.mPasses ) {
                first = eastl::min( first, levels[pass] );
                last = eastl::max( last, levels[pass] );
            }

            area += transient.mSize * core::as<core::usize>( last - first + 1 );
        }

        return area;
    }

    /**
     * Transient memory.
     *
     * As early as possible makes transients live long: the pass writing one moves up while a
     * reader may have to stay late, and the memory stays taken in between. Transients can only
     * share memory when they do not live at once, so a pass that uses some moves, within its
     * slack, to the level where they take the least memory for the fewest levels. Walking
     * backwards, a pass's consumers are already final, and a chain of transient passes closes up
     * behind its end. Moves stay inside the existing levels, so the level count never grows.
     * https://ipotrick.github.io/site/blogs/practical-efficient-rendergraphs/
     */
    static auto MoveForTransientArea(
        eastl::span<core::i32> levels,
        eastl::span<const TransientUse> transients,
        eastl::span<const eastl::vector<core::u32>> predecessors,
        eastl::span<const eastl::vector<core::u32>> successors,
        const eastl::vector<bool> &keepsPlace ) -> void {
        const auto passCount{ core::as<core::u32>( levels.size() ) };

        if ( passCount == 0 || transients.empty() ) {
            return;
        }

        const auto bounds{ GetLevelBounds( levels, keepsPlace ) };
        eastl::vector<eastl::vector<core::u32>> transientsOf( passCount );

        for ( core::u32 index{}; index < transients.size(); ++index ) {
            for ( const auto pass: transients[index].mPasses ) {
                transientsOf[pass].push_back( index );
            }
        }

        // A transient's levels without the pass being moved.
        struct Extent {
            core::usize mSize{};
            core::i32 mFirst{ eastl::numeric_limits<core::i32>::max() };
            core::i32 mLast{ eastl::numeric_limits<core::i32>::min() };
        };

        for ( auto index{ passCount }; index-- > 0; ) {
            if ( keepsPlace[index] || transientsOf[index].empty() ) {
                continue;
            }

            eastl::fixed_vector<Extent, 16> extents{};

            for ( const auto transient: transientsOf[index] ) {
                auto &extent{ extents.emplace_back( Extent{ .mSize = transients[transient].mSize } ) };

                for ( const auto pass: transients[transient].mPasses ) {
                    if ( pass != index ) {
                        extent.mFirst = eastl::min( extent.mFirst, levels[pass] );
                        extent.mLast = eastl::max( extent.mLast, levels[pass] );
                    }
                }
            }

            const auto areaAt{ [&extents]( core::i32 level ) {
                core::usize area{};

                for ( const auto &extent: extents ) {
                    area += extent.mSize * core::as<core::usize>( eastl::max( extent.mLast, level ) - eastl::min( extent.mFirst, level ) + 1 );
                }

                return area;
            } };

            const auto [lowest, latest]{ GetSlack( index, levels, bounds, predecessors, successors ) };
            auto best{ levels[index] };
            auto smallest{ areaAt( best ) };

            for ( auto level{ latest }; level >= lowest; --level ) {
                if ( const auto area{ areaAt( level ) }; area < smallest ) {
                    smallest = area;
                    best = level;
                }
            }

            levels[index] = best;
        }
    }

    /**
     * Homogeneous levels.
     *
     * Grouping by workload inside a level still leaves a switch wherever a level holds a lone
     * pass of another kind, say one copy among draws. Such a pass often has slack: any level
     * after its last producer and before its first consumer is as valid as its own. It moves to
     * a level in that range that already holds its kind, when that lowers the switch count of
     * the whole order. Moves stay inside the existing levels, so the level count never grows.
     *
     * Passes that keep their place, generic passes and passes touching transients stay: moving
     * the last would stretch a transient's lifetime and undo the aliasing placement above. The
     * barrier count is not modelled here; the frame graph statistics compare it with the
     * "Group workloads" setting on and off.
     */
    static auto MoveForHomogeneousLevels(
        eastl::span<core::i32> levels,
        eastl::span<const FGWorkload> workloads,
        eastl::span<const eastl::vector<core::u32>> predecessors,
        eastl::span<const eastl::vector<core::u32>> successors,
        const eastl::vector<bool> &keepsPlace,
        const eastl::vector<bool> &usesTransient ) -> void {
        static constexpr core::u32 kMaxRounds{ 4 };
        static constexpr auto kWorkloadCount{ static_cast<core::usize>( FGWorkload::eCount ) };

        const auto passCount{ core::as<core::u32>( levels.size() ) };

        if ( passCount == 0 ) {
            return;
        }

        const auto highest{ *eastl::max_element( levels.begin(), levels.end() ) };

        const auto bounds{ GetLevelBounds( levels, keepsPlace ) };

        // How many passes of each workload every level holds.
        eastl::vector<eastl::array<core::u32, kWorkloadCount>> kinds( core::as<core::usize>( highest ) + 1 );

        for ( core::u32 index{}; index < passCount; ++index ) {
            ++kinds[levels[index]][static_cast<core::usize>( workloads[index] )];
        }

        auto switches{ CountWorkloadSwitches( levels, workloads ) };

        for ( core::u32 round{}; round < kMaxRounds; ++round ) {
            bool moved{};

            for ( core::u32 index{}; index < passCount; ++index ) {
                const auto workload{ static_cast<core::usize>( workloads[index] ) };
                const auto current{ levels[index] };

                // Only a lone pass of its kind removes a group from its level by leaving.
                if ( keepsPlace[index] || usesTransient[index] || workloads[index] == FGWorkload::eNone || kinds[current][workload] != 1 ) {
                    continue;
                }

                const auto [lowest, latest]{ GetSlack( index, levels, bounds, predecessors, successors ) };

                core::i32 best{ current };

                for ( auto level{ lowest }; level <= latest; ++level ) {
                    if ( level == current || kinds[level][workload] == 0 ) {
                        continue;
                    }

                    levels[index] = level;

                    if ( const auto candidate{ CountWorkloadSwitches( levels, workloads ) }; candidate < switches ) {
                        switches = candidate;
                        best = level;
                    }

                    levels[index] = current;
                }

                if ( best != current ) {
                    --kinds[current][workload];
                    ++kinds[best][workload];
                    levels[index] = best;
                    moved = true;
                }
            }

            if ( !moved ) {
                break;
            }
        }
    }

    /**
     * Pass reordering.
     *
     * The dependency order keeps each module's chain of passes together, so neighbours
     * nearly always depend on each other and a barrier group rarely grows past one pass.
     * Here every pass moves to a level: level 0 needs nothing, a pass on level N needs a pass
     * on a lower level. Passes of one level do not depend on each other, so they end up side
     * by side and share barrier groups.
     *
     * A forward walk of the frame order puts every pass on the earliest level it may take.
     * It tracks, for every resource, its last writer and the readers since, the same edges
     * the order was built from: a read follows the last writer, a write also follows the
     * readers since. Explicit dependencies are edges too.
     *
     * Passes that use transients then move to where those take the least memory
     * ( MoveForTransientArea ).
     *
     * Two kinds of pass act outside the declared uses and are handled with care. A pass that
     * binds a resource without declaring it counts as a reader, so it stays behind the writer
     * it followed. A generic pass, or one that declares no write, has effects the graph cannot
     * see: it keeps its place on a level of its own, after every earlier pass and before every
     * later one.
     *
     * With async compute running, the passes that may leave for the compute queue keep their
     * place too. The batch planner forms a compute window from neighbouring compute passes; moved
     * to their levels, consecutive ones always had graphics passes between them, each became a
     * window of its own, and every window boundary hands its resources between the queues. Kept
     * in place they form the same windows as without reordering, and the graphics passes between
     * them still move to their levels.
     *
     * Within a level, passes are grouped by workload ( SequenceLevels ), and lone passes of
     * another kind move to a level that already holds their kind ( MoveForHomogeneousLevels ).
     */
    auto FrameGraph::OrderPassesByLevel() -> void {
        MKT_BEGIN_PROFILER();

        static constexpr core::i32 kNoPass{ -1 };

        struct Users {
            core::i32 mWriter{ kNoPass };
            eastl::vector<core::u32> mReaders{};

            // The open run of concurrent writers and what the run started after.
            eastl::vector<core::u32> mConcurrent{};
            eastl::vector<core::u32> mRunPredecessors{};

            // A concurrent writer joins the run while nothing has read since it started.
            MKT_NODISCARD auto JoinsRun() const -> bool {
                return !mConcurrent.empty() && mReaders.empty();
            }
        };

        const auto passCount{ core::as<core::u32>( mFramePassOrder.size() ) };
        const bool keepAsyncPlaces{ IsAsyncComputeActive() };

        ankerl::unordered_dense::map<const FGBarrierHistory *, Users> resources{};
        ankerl::unordered_dense::map<eastl::string, core::u32> indices{};

        eastl::vector<core::i32> levels( passCount );
        eastl::vector<eastl::vector<core::u32>> successors( passCount );
        eastl::vector<bool> keepsPlace( passCount );
        eastl::vector<bool> usesTransient( passCount );
        eastl::vector<eastl::vector<core::u32>> predecessors( passCount );

        // The transients in use, by storage: views of one texture share it.
        eastl::vector<TransientUse> transients{};
        ankerl::unordered_dense::map<FGResourceHandle, core::usize> transientIndices{};

        const auto useTransient{ [&]( FGResourceHandle handle, core::u32 pass ) {
            if ( const auto storage{ mNodeControl->mTextureStorage.find( handle ) }; storage != mNodeControl->mTextureStorage.end() ) {
                handle = storage->second;
            }

            if ( !mTransients->IsTransient( handle ) ) {
                return false;
            }

            const auto [entry, isNew]{ transientIndices.try_emplace( handle, transients.size() ) };

            if ( isNew ) {
                transients.push_back( TransientUse{ .mSize = mTransients->GetSize( handle ) } );
            }

            auto &passes{ transients[entry->second].mPasses };

            if ( passes.empty() || passes.back() != pass ) {
                passes.push_back( pass );
            }

            return true;
        } };

        // Lowest level a pass may take, set by the last pass that keeps its place.
        core::i32 lowest{};
        core::i32 highest{};

        for ( core::u32 index{}; index < passCount; ++index ) {
            const auto &pass{ mNodeControl->mNodes.at( mFramePassOrder[index] ) };
            core::i32 level{ lowest };
            bool writes{};

            const auto follow{ [&]( core::u32 producer ) {
                level = eastl::max( level, levels[producer] + 1 );
                successors[producer].push_back( index );
                predecessors[index].push_back( producer );
            } };

            for ( const auto &dependency: pass.mDependsOn ) {
                if ( const auto found{ indices.find( dependency ) }; found != indices.end() ) {
                    follow( found->second );
                }
            }

            const auto forEachUse{ [&]( const auto &visit ) {
                ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                    visit( resources[GetAccessHistory( handle )], usage.mAccess, handle );
                } );

                for ( const auto handle: pass.mUndeclaredUses ) {
                    visit( resources[GetAccessHistory( handle )], FGResourceAccess::eRead, handle );
                }
            } };

            const auto followAll{ [&]( const eastl::vector<core::u32> &producers ) {
                for ( const auto producer: producers ) {
                    if ( producer != index ) {
                        follow( producer );
                    }
                }
            } };

            forEachUse( [&]( const Users &users, FGResourceAccess access, FGResourceHandle handle ) {
                const bool isWrite{ IsWriteAccess( access ) };

                if ( access == FGResourceAccess::eWriteConcurrent && users.JoinsRun() ) {
                    // Only what the run started after; never the other writers of the run.
                    followAll( users.mRunPredecessors );
                }
                else {
                    if ( users.mWriter != kNoPass ) {
                        follow( core::as<core::u32>( users.mWriter ) );
                    }

                    followAll( users.mConcurrent );

                    if ( isWrite ) {
                        followAll( users.mReaders );
                    }
                }

                const bool transient{ useTransient( handle, index ) };

                usesTransient[index] = usesTransient[index] || transient;
                writes |= isWrite;
            } );

            // The same queue preference GetPlanPasses starts from; the planner still decides.
            const bool mayRunAsync{ pass.mQueue == rhi::QueueType::eCompute && IsComputeQueuePass( pass.mType ) };

            if ( pass.mType == FGPassType::eGeneric || !writes || ( keepAsyncPlaces && mayRunAsync ) ) {
                level = eastl::max( level, highest + 1 );
                lowest = level + 1;
                keepsPlace[index] = true;
            }

            forEachUse( [index]( Users &users, FGResourceAccess access, FGResourceHandle ) {
                if ( access == FGResourceAccess::eWriteConcurrent ) {
                    if ( !users.JoinsRun() ) {
                        users.mRunPredecessors = users.mReaders;
                        users.mRunPredecessors.insert( users.mRunPredecessors.end(), users.mConcurrent.begin(), users.mConcurrent.end() );

                        if ( users.mWriter != kNoPass ) {
                            users.mRunPredecessors.push_back( core::as<core::u32>( users.mWriter ) );
                        }

                        users.mWriter = kNoPass;
                        users.mReaders.clear();
                        users.mConcurrent.clear();
                    }

                    if ( users.mConcurrent.empty() || users.mConcurrent.back() != index ) {
                        users.mConcurrent.push_back( index );
                    }
                }
                else if ( access == FGResourceAccess::eWrite ) {
                    users.mWriter = core::as<core::i32>( index );
                    users.mReaders.clear();
                    users.mConcurrent.clear();
                    users.mRunPredecessors.clear();
                }
                else if ( users.mReaders.empty() || users.mReaders.back() != index ) {
                    users.mReaders.push_back( index );
                }
            } );

            highest = eastl::max( highest, level );
            levels[index] = level;
            indices.emplace( pass.mName, index );
        }

        const auto earliestArea{ GetTransientArea( levels, transients ) };
        MoveForTransientArea( levels, transients, predecessors, successors, keepsPlace );

        // Read before any name moves into the new order.
        eastl::vector<FGWorkload> workloads( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            workloads[index] = GetPassWorkload( mNodeControl->mNodes.at( mFramePassOrder[index] ).mType );
        }

        if ( mWorkloadBatchingEnabled ) {
            MoveForHomogeneousLevels( levels, workloads, predecessors, successors, keepsPlace, usesTransient );
        }

        // ( level, place in the current order ): sorting it gives the levels in order.
        eastl::vector<eastl::pair<core::i32, core::u32>> order{};
        order.reserve( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            order.emplace_back( levels[index], index );
        }

        eastl::sort( order.begin(), order.end() );

        // Passes of one level depend on none of each other, so their order is free. Each change
        // between draws, dispatches and copies on one queue is a subchannel switch that drains
        // the queue, so a level's passes are grouped by workload, starting with the workload the
        // previous level ended on. Within a group they keep their order.
        eastl::vector<eastl::string> ordered{};
        ordered.reserve( passCount );

        for ( const auto &entry: SequenceLevels( order, workloads, mWorkloadBatchingEnabled ) ) {
            ordered.push_back( eastl::move( mFramePassOrder[entry.second] ) );
        }

        mFramePassOrder = eastl::move( ordered );

        // Once per compiled graph: per-frame declarations may change the order every few frames
        // ( a realtime reflection probe filters in some frames and only collects faces in others ).
        if ( mReportsFrameOrder ) {
            constexpr core::usize kMebibyte{ 1024 * 1024 };
            MKT_CORE_LOGGER_INFO( "Frame graph ordered {} passes into {} levels; transients take {} MiB x levels ({} before moving passes).",
                mFramePassOrder.size(), highest + 1, GetTransientArea( levels, transients ) / kMebibyte, earliestArea / kMebibyte );
            mReportsFrameOrder = false;
        }
    }

    auto FrameGraph::GetUndeclaredUseCount() const -> core::usize {
        core::usize count{};

        for ( const auto &[name, pass]: mNodeControl->mNodes ) {
            count += pass.mUndeclaredUses.size();
        }

        return count;
    }

    auto FrameGraph::CullUnusedPasses() -> void {
        MKT_BEGIN_PROFILER();

        const auto &order{ mNodeControl->mPassOrder };
        const core::u32 previousCulled{ mCulledPassCount };

        mUndeclaredUseCount = GetUndeclaredUseCount();
        mCulledPassCount = 0;

        // Disabled, or no output declared: execute every alive pass, as before.
        if ( !mPassCullingEnabled || mNodeControl->mOutputs.empty() ) {
            for ( auto &[name, pass]: mNodeControl->mNodes ) {
                pass.mIsCulled = false;
            }

            return;
        }

        const auto resolve{ [this]( FGResourceHandle handle ) -> FGResourceHandle {
            const auto storage{ mNodeControl->mTextureStorage.find( handle ) };
            return storage != mNodeControl->mTextureStorage.end() ? storage->second : handle;
        } };

        // A write is a root when its result leaves the graph or its kind cannot be
        // reasoned about: outputs, imports, host-visible buffers, AS, denoisers.
        const auto isRootWrite{ [this]( FGResourceHandle handle ) -> bool {
            if ( mNodeControl->mOutputs.contains( handle ) ) {
                return true;
            }

            const auto node{ mNodeControl->mResources.find( handle ) };

            if ( node == mNodeControl->mResources.end() || node->second.mIsImported ) {
                return true;
            }

            const auto &resource{ mResourceManager->Get( handle ) };

            if ( resource.mType != FGResourceType::eTexture && resource.mType != FGResourceType::eBuffer ) {
                return true;
            }

            if ( resource.mType == FGResourceType::eBuffer ) {
                const auto *buffer{ eastl::any_cast<rhi::BufferCreateDescription>( &node->second.mDescription ) };

                if ( !buffer || buffer->mHeapType != rhi::HeapType::eDeviceLocal ) {
                    return true;
                }
            }

            return false;
        } };

        const core::usize passCount{ order.size() };
        eastl::vector<FrameGraphPass *> passes{};
        eastl::vector<eastl::vector<FGResourceHandle>> writes{};
        eastl::vector<eastl::vector<FGResourceHandle>> uses{};
        eastl::vector<bool> live( passCount, false );
        eastl::vector<bool> expanded( passCount, false );

        passes.reserve( passCount );
        writes.resize( passCount );
        uses.resize( passCount );

        for ( core::usize index{}; index < passCount; ++index ) {
            auto &pass{ mNodeControl->mNodes.at( order[index] ) };
            passes.push_back( &pass );

            const auto collect{ [&]( const auto &usages ) {
                for ( const auto &[handle, usage]: usages ) {
                    uses[index].push_back( handle );

                    if ( IsWriteAccess( usage.mAccess ) ) {
                        writes[index].push_back( handle );
                    }
                }
            } };

            collect( pass.mResourceUsages );
            collect( pass.mFrameResourceUsages );

            for ( const auto handle: pass.mUndeclaredUses ) {
                uses[index].push_back( resolve( handle ) );
            }

            const bool specialPass{ IsVideoPass( pass.mType ) || pass.mType == FGPassType::eGeneric };
            const bool unknownEffects{ writes[index].empty() };
            const bool writesRoot{ eastl::any_of( writes[index].begin(), writes[index].end(), isRootWrite ) };

            live[index] = pass.mKeepAlive || specialPass || unknownEffects || writesRoot;
        }

        // Propagate liveness backwards through resources until stable. A live pass
        // needs everything it uses, including what it writes (writes can be
        // read-modify-write) and history written later in the frame order.
        ankerl::unordered_dense::set<FGResourceHandle> needed{};
        bool changed{ true };

        while ( changed ) {
            changed = false;

            for ( core::usize index{}; index < passCount; ++index ) {
                if ( !live[index] || expanded[index] ) {
                    continue;
                }

                needed.insert( uses[index].begin(), uses[index].end() );
                expanded[index] = true;
                changed = true;
            }

            for ( core::usize index{}; index < passCount; ++index ) {
                if ( live[index] ) {
                    continue;
                }

                const bool feedsLivePass{ eastl::any_of( writes[index].begin(), writes[index].end(),
                    [&needed]( FGResourceHandle handle ) {
                        return needed.contains( handle );
                    } ) };

                if ( feedsLivePass ) {
                    live[index] = true;
                    changed = true;
                }
            }
        }

        for ( core::usize index{}; index < passCount; ++index ) {
            passes[index]->mIsCulled = !live[index];

            if ( passes[index]->mIsCulled ) {
                ++mCulledPassCount;
            }
        }

        if ( mCulledPassCount != previousCulled ) {
            MKT_CORE_LOGGER_INFO( "Frame graph culled {} of {} passes.", mCulledPassCount, passCount );

            for ( const auto *pass: passes ) {
                if ( pass->mIsCulled ) {
                    MKT_CORE_LOGGER_DEBUG( "  culled: {}", pass->mName.c_str() );
                }
            }
        }
    }

    auto FrameGraph::SubmitResourceBarriers( core::u32 index, rhi::ICommandList &commands ) -> void {
        const auto group{ mBarrierGroups[index] };

        // The first pass of a barrier group records the barriers of every member in one call.
        if ( group.mFirst != index ) {
            return;
        }

        eastl::vector<FGPassBarrier> barriers{};

        for ( auto member{ index }; member < group.mEnd; ++member ) {
            // Passes of other queues and passes that do not execute sit between the members.
            if ( mBarrierGroups[member].mFirst != index ) {
                continue;
            }

            const auto &pass{ *mFramePasses[member] };

            ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                auto &resource{ mResourceManager->Get( handle ) };

                // Inactive optional imports have no native allocation to transition.
                if ( resource.mIsDeferredImport && !resource.mResource ) {
                    return;
                }

                // A read group already holds the scope of this read and of the reads after it.
                const auto grouped{ eastl::find_if( pass.mReadGroups.begin(), pass.mReadGroups.end(),
                    [handle]( const auto &read ) {
                        return read.first == handle;
                    } ) };
                const auto scope{ grouped != pass.mReadGroups.end() ? grouped->second : GetUseScope( resource.mType, usage ) };

                // Members reading the same resource share one barrier.
                const auto shared{ eastl::find_if( barriers.begin(), barriers.end(),
                    [&]( const FGPassBarrier &barrier ) {
                        return &barrier.first->GetBarrierHistory() == &resource.GetBarrierHistory() && AreSharedReads( barrier.second, scope );
                    } ) };

                if ( shared != barriers.end() ) {
                    shared->second.mStages |= scope.mStages;
                    shared->second.mAccess |= scope.mAccess;
                    return;
                }

                barriers.emplace_back( &resource, scope );
            } );
        }

        RecordPassBarriers( commands, barriers, !mFineGrainedBarriers );
    }

    auto FrameGraph::RetireFrameImports() -> void {
        for ( auto entry{ mNodeControl->mFrameImports.begin() }; entry != mNodeControl->mFrameImports.end(); ) {
            const auto handle{ *entry };
            if ( mNodeControl->mUsedFrameImports.contains( handle ) ) {
                ++entry;
                continue;
            }
            // Retired imports must not accumulate as culling inputs.
            for ( auto &[name, pass]: mNodeControl->mNodes ) {
                pass.mUndeclaredUses.erase( handle );
            }
            ( void )mResourceManager->Free( handle );
            mNodeControl->mResources.erase( handle );
            mNodeControl->mTextureStorage.erase( handle );
            entry = mNodeControl->mFrameImports.erase( entry );
        }

        mResourceManager->PruneRetiredImports();
    }

}// namespace mikoto::renderer
