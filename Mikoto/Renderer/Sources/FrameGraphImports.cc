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
#include <EASTL/heap.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>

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
            if ( access == FGResourceAccess::eWrite ) {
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

        // Make this pass as the last writer for this resource
        if ( resourceLatestVersion.HasWriter() ) {
            mNodeControl->mResources[handle].mVersions.push_back( {} );
            mNodeControl->mResources[handle].mVersions.back().mWriterPass = mGraphNode->mName;
        }
        else {
            resourceLatestVersion.mWriterPass = mGraphNode->mName;
        }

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
                    if ( !users.mWriter.empty() && users.mWriter != name ) {
                        required.insert( users.mWriter );
                    }
                    if ( usage.mAccess == FGResourceAccess::eWrite ) {
                        for ( const auto &reader: users.mReaders ) {
                            if ( reader != name ) {
                                required.insert( reader );
                            }
                        }
                        users.mReaders.clear();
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
     * As early as possible makes transients live long: the pass writing one moves up while a
     * reader may have to stay late, and the memory stays taken in between. A backward walk
     * then moves every pass that writes a transient to the latest level its successors allow,
     * next to the first reader ( Daxa moves passes with slack the same way ). Walking backwards,
     * the successors are already final, and a chain of transient passes closes up behind its end.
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
     * Passes of one level keep the order they had.
     */
    auto FrameGraph::OrderPassesByLevel() -> void {
        MKT_BEGIN_PROFILER();

        static constexpr core::i32 kNoPass{ -1 };
        static constexpr core::i32 kNoCeiling{ eastl::numeric_limits<core::i32>::max() };

        struct Users {
            core::i32 mWriter{ kNoPass };
            eastl::vector<core::u32> mReaders{};
        };

        const auto passCount{ core::as<core::u32>( mFramePassOrder.size() ) };
        const bool keepAsyncPlaces{ IsAsyncComputeActive() };

        ankerl::unordered_dense::map<const FGBarrierHistory *, Users> resources{};
        ankerl::unordered_dense::map<eastl::string, core::u32> indices{};

        eastl::vector<core::i32> levels( passCount );
        eastl::vector<eastl::vector<core::u32>> successors( passCount );
        eastl::vector<bool> keepsPlace( passCount );
        eastl::vector<bool> writesTransient( passCount );

        const auto isTransient{ [this]( FGResourceHandle handle ) {
            if ( const auto storage{ mNodeControl->mTextureStorage.find( handle ) }; storage != mNodeControl->mTextureStorage.end() ) {
                handle = storage->second;
            }

            return mTransients->IsTransient( handle );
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
            } };

            for ( const auto &dependency: pass.mDependsOn ) {
                if ( const auto found{ indices.find( dependency ) }; found != indices.end() ) {
                    follow( found->second );
                }
            }

            const auto forEachUse{ [&]( const auto &visit ) {
                ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                    visit( resources[GetAccessHistory( handle )], usage.mAccess == FGResourceAccess::eWrite, handle );
                } );

                for ( const auto handle: pass.mUndeclaredUses ) {
                    visit( resources[GetAccessHistory( handle )], false, handle );
                }
            } };

            forEachUse( [&]( const Users &users, bool isWrite, FGResourceHandle handle ) {
                if ( users.mWriter != kNoPass ) {
                    follow( core::as<core::u32>( users.mWriter ) );
                }

                if ( isWrite ) {
                    for ( const auto reader: users.mReaders ) {
                        if ( reader != index ) {
                            follow( reader );
                        }
                    }

                    writesTransient[index] = writesTransient[index] || isTransient( handle );
                }

                writes |= isWrite;
            } );

            // The same queue preference GetPlanPasses starts from; the planner still decides.
            const bool mayRunAsync{ pass.mQueue == rhi::QueueType::eCompute &&
                                    ( pass.mType == FGPassType::eCompute || pass.mType == FGPassType::eTransfer ) };

            if ( pass.mType == FGPassType::eGeneric || !writes || ( keepAsyncPlaces && mayRunAsync ) ) {
                level = eastl::max( level, highest + 1 );
                lowest = level + 1;
                keepsPlace[index] = true;
            }

            forEachUse( [index]( Users &users, bool isWrite, FGResourceHandle ) {
                if ( isWrite ) {
                    users.mWriter = core::as<core::i32>( index );
                    users.mReaders.clear();
                }
                else if ( users.mReaders.empty() || users.mReaders.back() != index ) {
                    users.mReaders.push_back( index );
                }
            } );

            highest = eastl::max( highest, level );
            levels[index] = level;
            indices.emplace( pass.mName, index );
        }

        // Backwards: transient writers move down to just before their earliest successor. A pass
        // that keeps its place bounds every earlier pass, which must stay before it.
        core::i32 ceiling{ kNoCeiling };

        for ( auto index{ passCount }; index-- > 0; ) {
            if ( keepsPlace[index] ) {
                ceiling = levels[index];
                continue;
            }

            if ( !writesTransient[index] ) {
                continue;
            }

            core::i32 latest{ ceiling };

            for ( const auto successor: successors[index] ) {
                latest = eastl::min( latest, levels[successor] );
            }

            // Nothing after it to move towards.
            if ( latest == kNoCeiling ) {
                continue;
            }

            levels[index] = eastl::max( levels[index], latest - 1 );
        }

        // ( level, place in the current order ): sorting it gives the new order.
        eastl::vector<eastl::pair<core::i32, core::u32>> order{};
        order.reserve( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            order.emplace_back( levels[index], index );
        }

        eastl::sort( order.begin(), order.end() );

        eastl::vector<eastl::string> ordered{};
        ordered.reserve( passCount );

        for ( const auto &[level, index]: order ) {
            ordered.push_back( eastl::move( mFramePassOrder[index] ) );
        }

        mFramePassOrder = eastl::move( ordered );

        MKT_CORE_LOGGER_INFO( "Frame graph ordered {} passes into {} levels.", mFramePassOrder.size(), highest + 1 );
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

                    if ( usage.mAccess == FGResourceAccess::eWrite ) {
                        writes[index].push_back( handle );
                    }
                }
            } };

            collect( pass.mResourceUsages );
            collect( pass.mFrameResourceUsages );

            for ( const auto handle: pass.mUndeclaredUses ) {
                uses[index].push_back( resolve( handle ) );
            }

            const bool specialPass{ pass.mType == FGPassType::eVideo || pass.mType == FGPassType::eGeneric };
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
            // Command lists retain their native resources. Descriptor entries are
            // released by the existing fence retirement after all earlier readers.
            // Retired imports must not accumulate as culling inputs.
            for ( auto &[name, pass]: mNodeControl->mNodes ) {
                pass.mUndeclaredUses.erase( handle );
            }
            ( void )mResourceManager->Free( handle );
            mNodeControl->mResources.erase( handle );
            mNodeControl->mTextureStorage.erase( handle );
            entry = mNodeControl->mFrameImports.erase( entry );
        }
    }

}// namespace mikoto::renderer
