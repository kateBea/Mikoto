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

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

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
        if ( !mHasFrameResourceSetup ) {
            return;
        }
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

        // Only CPU dependencies change. Pipeline/session compilation and persistent
        // allocation stay in Compile(); unchanged bindings reuse the previous order.
        if ( mFrameOrderDirty ) {
            BuildFramePassOrder();
            mFrameOrderDirty = false;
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
        ankerl::unordered_dense::map<eastl::string, eastl::vector<eastl::string>> successors{};
        eastl::vector<eastl::string> ready{};
        for ( const auto &name: mNodeControl->mPassOrder ) {
            const auto &required{ dependencies.at( name ) };
            inDegrees[name] = required.size();
            for ( const auto &producer: required ) {
                if ( !mNodeControl->mNodes.contains( producer ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Frame resource setup references a missing producer." );
                }
                if ( mNodeControl->mNodes.at( name ).mType == FGPassType::eVideo &&
                     mNodeControl->mNodes.at( producer ).mType != FGPassType::eVideo ) {
                    MKT_THROW_RUNTIME_ERROR( "A decode prelude cannot depend on same-frame graphics work." );
                }
                successors[producer].push_back( name );
            }
            if ( required.empty() ) {
                ready.push_back( name );
            }
        }
        mFramePassOrder.clear();
        for ( core::usize index{}; index < ready.size(); ++index ) {
            const auto name{ ready[index] };
            mFramePassOrder.push_back( name );
            for ( const auto &consumer: successors[name] ) {
                if ( --inDegrees.at( consumer ) == 0 ) {
                    ready.push_back( consumer );
                }
            }
        }
        if ( mFramePassOrder.size() != mNodeControl->mNodes.size() ) {
            MKT_THROW_RUNTIME_ERROR( "Per-frame resource bindings introduce a dependency cycle." );
        }
    }

    auto FrameGraph::SubmitResourceBarriers( const FrameGraphPass &pass, CommandContext &context ) -> void {
        eastl::vector<eastl::pair<FGResource *, FGBarrier>> barriers{};
        const auto &staticBarriers{ mExecutionPlan->mBarriers.at( pass.mName ) };
        barriers.reserve( staticBarriers.size() + pass.mFrameResourceUsages.size() );
        for ( const auto &[handle, namedBarrier]: staticBarriers ) {
            if ( !pass.mFrameResourceUsages.contains( handle ) ) {
                auto &resource{ mResourceManager->Get( handle ) };
                if ( !resource.mIsDeferredImport || resource.mResource ) {
                    barriers.emplace_back( &resource, namedBarrier.second );
                }
            }
        }
        for ( const auto &[handle, usage]: pass.mFrameResourceUsages ) {
            auto &resource{ mResourceManager->Get( handle ) };
            if ( resource.mIsDeferredImport && !resource.mResource ) {
                // Inactive optional imports have no native allocation to transition.
                continue;
            }
            barriers.emplace_back( &resource, FGBarrier{
                .mResourceID = handle,
                .mNewStages = usage.mStages,
                .mNewAccess = usage.mAccess,
            } );
        }
        context.SubmitBarriers( barriers );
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
            for ( const auto &[name, pass]: mNodeControl->mNodes ) {
                mNodeControl->GetContext( name ).ForgetResource( handle );
            }
            ( void )mResourceManager->Free( handle );
            mNodeControl->mResources.erase( handle );
            mNodeControl->mTextureStorage.erase( handle );
            entry = mNodeControl->mFrameImports.erase( entry );
        }
    }

}// namespace mikoto::renderer
