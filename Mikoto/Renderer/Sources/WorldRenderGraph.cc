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

#include <Core/Profiler.hh>

#include <Memory/HeapAllocator.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderGraph.hh>

namespace mikoto::renderer {
    WorldRenderGraph::WorldRenderGraph( const core::cstr name )
        : mName{ name } {
    }

    WorldRenderGraph::~WorldRenderGraph() = default;

    auto WorldRenderGraph::AddWork( eastl::string_view name, Registration registration, Preparation preparation ) -> void {
        if ( HasWork( name ) ) {
            return;
        }

        mWork.push_back( { .mName = eastl::string{ name }, .mRegistration = eastl::move( registration ), .mPreparation = eastl::move( preparation ) } );
        mRebuild = true;
    }

    auto WorldRenderGraph::HasWork( eastl::string_view name ) const -> bool {
        return eastl::any_of( mWork.begin(), mWork.end(), [name]( const Work &work ) {
            return work.mName == name;
        } );
    }

    auto WorldRenderGraph::Prepare( core::u64 frame ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Renderer/World" };

        if ( mWork.empty() || frame == mPreparedFrame ) {
            return;
        }

        if ( mRebuild || !mGraph ) {
            auto *system{ RenderSystem::GetPtr() };
            mGraph = eastl::make_unique<FrameGraph>( system->GetGpuDevice(), system->GetShaderLibrary() );

            // Its passes write shared storages that only other graphs read: nothing may be culled.
            mGraph->SetPassCullingEnabled( false );

            auto &profiler{ system->GetContext()->GetGpuProfiler() };

            if ( mGpuView == GpuView::kNone ) {
                mGpuView = profiler.AddView( mName );
            }

            mGraph->SetGpuProfiler( profiler, mGpuView );

            for ( const auto &work: mWork ) {
                mGraph->SetPassGroup( work.mName );
                work.mRegistration( *mGraph );
            }

            mGraph->Compile();
            mRebuild = false;
        }

        mGraph->PrepareResources( [this]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
            for ( const auto &work: mWork ) {
                if ( work.mPreparation ) {
                    work.mPreparation( context, blackboard );
                }
            }
        } );

        mPreparedFrame = frame;
    }

    auto WorldRenderGraph::Execute( core::u64 frame ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Renderer/World" };

        // Execution needs this frame's preparation; a view that only executes cannot run it.
        if ( !mGraph || frame == mExecutedFrame || frame != mPreparedFrame ) {
            return;
        }

        // Readbacks whose copies completed since the last frame report first.
        mGraph->ExecuteReadbacks();
        mGraph->Execute();
        mExecutedFrame = frame;
    }

    auto WorldRenderGraph::GetGpuView() const -> core::u32 {
        return mGpuView;
    }
}// namespace mikoto::renderer
