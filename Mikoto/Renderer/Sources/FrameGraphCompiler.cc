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

#include <ranges>

#include <EASTL/heap.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Exception.hh>
#include <Core/WorkStatus.hh>

#include <Memory/HeapAllocator.hh>

#include <Threading/TaskService.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphCompiler.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {

    static constexpr core::u64 kWaitMilliseconds{ 1000 };

    // What a resource is left in once its contents are written.
    static constexpr FGBarrierHistory kWrittenTexture{
        .mStages = rhi::PipelineStageFlagsBits::AllCommands,
        .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = rhi::TextureLayoutBits::ShaderResource,
        .mIsValid = true,
    };
    static constexpr FGBarrierHistory kWrittenBuffer{
        .mStages = rhi::PipelineStageFlagsBits::Copy,
        .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
        .mIsValid = true,
    };

    FGCompiler::FGCompiler( rhi::IGpuDevice* device )
        : mDevice{ device } {
        MKT_ASSERT( mDevice, "Frame graph compiler requires a GPU device." );
    }

    auto FGCompiler::Compile( FrameGraph& graph ) -> core::Ref<FGExecutionPlan> {
        MKT_BEGIN_PROFILER();

        const memory::AllocationScope allocations{ "Renderer/Frame graph" };

        if ( !graph.mNodeControl ) {
            MKT_THROW_INVALID_ARGUMENT( "Frame graph compiler requires node control." );
        }

        mGraph = MKT_ADDRESSOF( graph );
        mNodeControl = graph.mNodeControl.get();
        mResources = graph.mResourceManager.get();
        mExecutionPlan = core::Ref<FGExecutionPlan>::New();

        // Resolve pass dependencies and discard 
        // work that cannot contribute to an output.
        BuildNodeEdges();
        BuildExecutionContext();

        CullGraphNodes();

        // Allocate only after the execution plan is known.
        BuildResources();

        return mExecutionPlan;
    }

    auto FGCompiler::BuildResources() -> void {
        MKT_BEGIN_PROFILER();

        struct ResourceBuild {
            FGResource* mTarget{};
            FGNodeResource* mDescription{};
            core::Ref<core::Resource> mResult{};
            tf::Task mTask{};
        };

        eastl::vector<ResourceBuild> builds{};
        builds.reserve( mNodeControl->mResources.size() );

        ankerl::unordered_dense::map<FGResourceHandle, core::usize> pending{};

        // A shader table belongs to its pipeline generation and must be rebuilt
        // along with it, even when its own description has not changed.
        for ( const auto& [handle, description]: mNodeControl->mResources ) {
            auto& resource{ mResources->Get( handle ) };

            if ( description.mIsImported || resource.mType != FGResourceType::eShaderTable ) {
                continue;
            }

            const auto& table{ eastl::any_cast<const FGShaderTableDescription&>( description.mDescription ) };
            const auto& pipeline{ mResources->Get( table.mPipeline.mHandle ) };

            if ( pipeline.mType != FGResourceType::ePipeline ) {
                MKT_THROW_INVALID_ARGUMENT( "A graph shader table must reference a pipeline." );
            }

            resource.mNeedsRebuild |= pipeline.mNeedsRebuild;
        }

        // Snapshot stable slots before starting workers. Jobs never insert into
        // either resource map or publish a partially completed GPU generation.
        for ( auto& [handle, description]: mNodeControl->mResources ) {
            auto& resource{ mResources->Get( handle ) };

            if ( description.mIsImported || !resource.mNeedsRebuild ) {
                continue;
            }

            pending.emplace( handle, builds.size() );
            builds.push_back( ResourceBuild{ .mTarget = &resource, .mDescription = &description } );
        }

        if ( builds.empty() ) {
            return;
        }

        const auto create{ [this, &builds, &pending]( core::usize index ) {
            // Worker threads start their own attribution scope; TLS tags from
            // the graph compilation thread do not propagate through Taskflow.
            const memory::AllocationScope allocations{ "Renderer/Render targets" };
            auto& build{ builds[index] };
            const core::WorkScope work{ "Preparing", build.mDescription->mName };

            if ( build.mTarget->mType == FGResourceType::eAccelerationStructure ) {
                // Its description only reserves a slot. Geometry-dependent
                // BLAS/TLAS creation and GPU builds remain in the upload pass.
                return;
            }

            if ( build.mTarget->mType == FGResourceType::eShaderTable ) {
                const auto& table{ eastl::any_cast<const FGShaderTableDescription&>( build.mDescription->mDescription ) };
                const auto pipelineBuild{ pending.find( table.mPipeline.mHandle ) };
                const rhi::PipelineHandle pipeline{ pipelineBuild == pending.end()
                                                        ? mResources->Get( table.mPipeline.mHandle ).mResource
                                                        : builds[pipelineBuild->second].mResult };
                build.mResult = mGraph->CreateResource( build.mTarget->mType, *build.mDescription, pipeline );
            }
            else {
                build.mResult = mGraph->CreateResource( build.mTarget->mType, *build.mDescription );
            }
        } };

        tf::Taskflow flow{ "FrameGraph resources" };

        for ( core::usize index{}; index < builds.size(); ++index ) {
            builds[index].mTask = flow
            .emplace( [create, index] {
                create( index );
            } )
            .name( builds[index].mDescription->mName.c_str() );
        }

        for ( auto& build: builds ) {
            if ( build.mTarget->mType != FGResourceType::eShaderTable ) {
                continue;
            }

            const auto& table{ eastl::any_cast<const FGShaderTableDescription&>( build.mDescription->mDescription ) };

            if ( const auto pipeline{ pending.find( table.mPipeline.mHandle ) }; pipeline != pending.end() ) {
                builds[pipeline->second].mTask.precede( build.mTask );
            }
        }

        auto* tasks{ threading::TaskService::GetPtr() };

        if ( mDevice->IsGraphicsApi( rhi::GraphicsAPI::eOpenGL ) ) {
            // It only creates on the thread that has its context. The order doesn't matter here:
            // shader tables, which need their pipeline first, come with ray tracing.
            for ( core::usize index{}; index < builds.size(); ++index ) {
                create( index );
            }
        }
        else if ( tasks && tasks->IsInitialized() ) {
            tasks->ExecuteTaskGraph( flow, true );
        }

        // Submit(..., true) joined all jobs and propagated failures.
        eastl::vector<ResourceContents> contents{};

        for ( const auto& build: builds ) {
            if ( build.mDescription->mContents ) {
                contents.push_back( {
                    .mResource = build.mResult,
                    .mBytes = build.mDescription->mContents,
                } );
            }
        }

        WriteContents( contents );

        // Publish only after the entire batch succeeds; failures leave dirty slots retryable.
        for ( auto& build: builds ) {
            auto& target{ *build.mTarget };

            if ( target.mType == FGResourceType::eAccelerationStructure ) {
                target.mNeedsRebuild = false;
                continue;
            }

            mResources->SetResource( target.mResourceID, eastl::move( build.mResult ) );

            if ( auto& node{ *build.mDescription }; node.mContents ) {
                target.GetBarrierHistory() = target.mType == FGResourceType::eTexture ? kWrittenTexture : kWrittenBuffer;
                node.mContents.Reset();
                node.mIsContentsReleased = true;
            }
        }
    }

    auto FGCompiler::WriteContents( const eastl::span<ResourceContents> contents ) -> void {
        MKT_BEGIN_PROFILER();

        if ( contents.empty() ) {
            return;
        }

        const auto toUsage{ []( const FGBarrierHistory& history ) {
            return rhi::ResourceUsage{
                .mStages = history.mStages,
                .mAccess = history.mAccess,
                .mLayout = history.mLayout,
            };
        } };

        constexpr rhi::ResourceUsage copy{
            .mStages = rhi::PipelineStageFlagsBits::Copy,
            .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
            .mLayout = rhi::TextureLayoutBits::CopyDest,
        };

        auto commands{ mDevice->CreateCommandList( rhi::QueueType::eGraphics ) };
        commands->Open( { .mScopeName = "Frame graph contents" } );

        for ( auto& [resource, bytes]: contents ) {
            if ( auto* texture{ dynamic_cast<rhi::ITexture*>( resource.GetPtr() ) } ) {
                commands->SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( texture, { .mLayout = texture->GetInitialLayout() }, copy ) ) );
                commands->Write( texture, bytes->GetData(), bytes->GetSize() );
                commands->SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( texture, copy, toUsage( kWrittenTexture ) ) ) );
                continue;
            }

            // The barrier of its first pass makes the copy visible.
            commands->Write( core::checked_cast<rhi::IBuffer*>( resource.GetPtr() ), bytes->GetData(), bytes->GetSize() );
        }

        commands->Close();

        auto fence{ mDevice->CreateFence( 0 ) };
        mDevice->GetQueue( rhi::QueueType::eGraphics )->ExecuteCommandLists( rhi::SubmitInfo{}
            .AddCommandList( commands )
            .AddSignal( fence, 1 ) );

        while ( !fence->Wait( 1, kWaitMilliseconds ) ) {
        }
    }

    auto FGCompiler::BuildNodeEdges() -> void {
        MKT_BEGIN_PROFILER();

        // Compilation may be repeated after editing the graph.
        for ( auto& [name, pass]: mNodeControl->mNodes ) {
            pass.mSuccessors.clear();
            pass.mInDegree = 0;
        }

        for ( auto& [name, pass]: mNodeControl->mNodes ) {
            for ( const auto& dependency: pass.mDependsOn ) {
                auto producer{ mNodeControl->mNodes.find( dependency ) };

                if ( producer == mNodeControl->mNodes.end() ) {
                    MKT_THROW_RUNTIME_ERROR( "Frame graph pass references a missing dependency." );
                }

                producer->second.mSuccessors.push_back( pass.mName );
                ++pass.mInDegree;
            }
        }
    }

    auto FGCompiler::BuildExecutionContext() -> void {
        MKT_BEGIN_PROFILER();

        // Kahn's topological sort. Ready passes form a min-heap of registration
        // indices, so ties follow registration order rather than hash-map order,
        // and each module's pass chain stays contiguous (see BuildFramePassOrder).
        auto& passesMap{ mNodeControl->mNodes };
        const auto& passOrder{ mNodeControl->mPassOrder };

        eastl::vector<core::usize> ready{};
        ankerl::unordered_dense::map<eastl::string, core::u32> inDegrees{};
        ankerl::unordered_dense::map<eastl::string, core::usize> registration{};

        const auto readyOrder{ []( core::usize left, core::usize right ) {
            return left > right;
        } };

        for ( core::usize index{}; index < passOrder.size(); ++index ) {
            const auto& name{ passOrder[index] };
            registration[name] = index;
            inDegrees[name] = passesMap.at( name ).mInDegree;

            if ( inDegrees[name] == 0 ) {
                ready.push_back( index );
                eastl::push_heap( ready.begin(), ready.end(), readyOrder );
            }
        }

        while ( !ready.empty() ) {
            eastl::pop_heap( ready.begin(), ready.end(), readyOrder );
            const auto& current{ passOrder[ready.back()] };
            ready.pop_back();

            mExecutionPlan->mSortedPasses.push_back( current );

            for ( const auto& successor: passesMap.at( current ).mSuccessors ) {
                if ( --inDegrees[successor] == 0 ) {
                    ready.push_back( registration.at( successor ) );
                    eastl::push_heap( ready.begin(), ready.end(), readyOrder );
                }
            }
        }

        // If we didn't visit every pass, the graph has a cycle, invalid.
        if ( mExecutionPlan->mSortedPasses.size() != passesMap.size() ) {
            MKT_THROW_RUNTIME_ERROR( "Frame graph contains a dependency cycle." );
        }
    }

    auto FGCompiler::CullGraphNodes() -> void {
        MKT_BEGIN_PROFILER();
        auto& passesMap{ mNodeControl->mNodes };

        // NOTE: No proper Dead Stripping (remove nodes that do not contribute to final image)
        // is done yet cause I usually have nodes I wanna see they output for debug purposes

        // Cull Passes
        // This step is done if we for instance remove or disable a pass
        // we need to disable the ones depending on it?
        if ( !mExecutionPlan->mSortedPasses.empty() ) {
            for ( auto reverseIt{ mExecutionPlan->mSortedPasses.rbegin() }; reverseIt != mExecutionPlan->mSortedPasses.rend(); ++reverseIt ) {
                if ( !passesMap[*reverseIt].mIsAlive ) {
                    continue;// skip dead passes
                }

                // Commenting this works for now because all frame graph resources
                // are persistent across frames so I can disable a node and not
                // have to worry about resource lifetime if needed somewhere else
                // for (const auto& pass: passesMap[*reverseIt].mDependsOn) {
                //     passesMap[pass].mIsAlive = true; // my dependency is needed -> keep it alive
                // }
            }
        }
    }

}// namespace mikoto::renderer
