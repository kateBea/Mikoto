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
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/DotGraph.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/WorkStatus.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/HeapAllocator.hh>

#include <Threading/TaskService.hh>

#include <FrameGraph/FGCompiler.hh>
#include <FrameGraph/FGPlanner.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Rhi/CommandList.hh>
#include <Rhi/CommandQueue.hh>
#include <Rhi/Descriptor.hh>
#include <Rhi/Utility.hh>

namespace mikoto::graphics {

    static constexpr core::u64 kWaitMilliseconds{ 1000 };

    // What a resource is left in once its contents are written.
    static constexpr rhi::ResourceUsage kWrittenTexture{
        .mStages = rhi::PipelineStageFlagsBits::AllCommands,
        .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = rhi::TextureLayoutBits::ShaderResource,
    };
    static constexpr rhi::ResourceUsage kWrittenBuffer{
        .mStages = rhi::PipelineStageFlagsBits::Copy,
        .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
    };

    // =================================================
    // Who waits for whom
    // =================================================

    static auto AddOnce( eastl::vector<FGPassIndex> &passes, const FGPassIndex pass ) -> void {
        if ( eastl::find( passes.begin(), passes.end(), pass ) == passes.end() ) {
            passes.push_back( pass );
        }
    }

    FGDependencyTracker::FGDependencyTracker( const core::u32 passCount )
        : mDependencies( passCount ) {
    }

    auto FGDependencyTracker::Require( const FGPassIndex pass, const FGPassIndex earlier ) -> void {
        // A pass that uses one resource twice never waits for itself.
        if ( pass != earlier ) {
            MKT_ASSERT( earlier < pass, "A frame graph pass can only wait for one that was added before it." );
            AddOnce( mDependencies[pass], earlier );
        }
    }

    auto FGDependencyTracker::RequireAll( const FGPassIndex pass, const eastl::vector<FGPassIndex> &earlier ) -> void {
        for ( const auto other: earlier ) {
            Require( pass, other );
        }
    }

    auto FGDependencyTracker::Use( const FGPassIndex pass, const void *storage, const FGResourceAccess access ) -> void {
        auto &users{ mUsers[storage] };

        if ( access == FGResourceAccess::eWriteConcurrent ) {
            const bool joinsRun{ !users.mRun.empty() && users.mReaders.empty() };

            if ( !joinsRun ) {
                users.mBeforeRun = eastl::move( users.mReaders );
                users.mBeforeRun.insert( users.mBeforeRun.end(), users.mRun.begin(), users.mRun.end() );

                if ( users.mWriter ) {
                    users.mBeforeRun.push_back( *users.mWriter );
                }

                users.mWriter.reset();
                users.mReaders.clear();
                users.mRun.clear();
            }

            RequireAll( pass, users.mBeforeRun );
            AddOnce( users.mRun, pass );
            return;
        }

        if ( users.mWriter ) {
            Require( pass, *users.mWriter );
        }

        RequireAll( pass, users.mRun );

        if ( access == FGResourceAccess::eWrite ) {
            RequireAll( pass, users.mReaders );
            users = Users{ .mWriter = pass };
            return;
        }

        AddOnce( users.mReaders, pass );
    }

    auto FGDependencyTracker::GetDependencies( const FGPassIndex pass ) const -> const eastl::vector<FGPassIndex> & {
        return mDependencies[pass];
    }

    // =================================================
    // The plan
    // =================================================

    FGCompiler::FGCompiler( rhi::IGpuDevice *device, ShaderLibrary *shaderLibrary, const FrameGraphFlags flags )
        : mDevice{ device },
          mShaderLibrary{ shaderLibrary },
          mFlags{ flags } {
        MKT_ASSERT( mDevice, "Frame graph compiler requires a GPU device." );

        if ( const auto *heap{ mDevice->GetDescriptorHeap() } ) {
            mBindlessLayout = heap->GetPipelineLayout();
        }
    }

    auto FGCompiler::Compile( FGPassList &passes, FGResources &resources, const FGOptimizations optimizations ) -> FGExecutionPlan {
        MKT_BEGIN_PROFILER();

        const memory::AllocationScope allocations{ "Renderer/Frame graph" };

        mReportsOrder = true;

        auto plan{ MakePlan( passes, resources, optimizations ) };
        BuildResources( resources );

#if !defined( NDEBUG )
        DumpHierarchy( plan, passes );
#endif

        return plan;
    }

    auto FGCompiler::MakePlan( FGPassList &passes, const FGResources &resources, const FGOptimizations optimizations ) -> FGExecutionPlan {
        MKT_BEGIN_PROFILER();

        auto plan{ FindDependencies( passes, resources ) };

        if ( optimizations.Has( FGOptimizationBits::ReorderPasses ) ) {
            OrderPasses( plan, passes, resources, optimizations );
        }

#if MIKOTO_DEBUG
        CheckOrder( plan, passes, resources );
#endif

        plan.mCulledPassCount = CullPasses( passes, resources, optimizations );
        plan.mVersion = ++mPlanCount;

        return plan;
    }

    auto FGCompiler::FindDependencies( const FGPassList &passes, const FGResources &resources ) -> FGExecutionPlan {
        MKT_BEGIN_PROFILER();

        const auto passCount{ passes.GetCount() };
        FGDependencyTracker tracker{ passCount };
        FGExecutionPlan plan{};
        plan.mOrder.reserve( passCount );
        plan.mDependencies.reserve( passCount );

        for ( FGPassIndex index{}; index < passCount; ++index ) {
            const auto &pass{ passes.Get( index ) };

            for ( const auto *uses: { MKT_ADDRESSOF( pass.mUses ), MKT_ADDRESSOF( pass.mFrameUses ) } ) {
                for ( const auto &[handle, use]: *uses ) {
                    tracker.Use( index, resources.GetAccessHistory( handle ), use.mAccess );
                }
            }

            // Whatever it does to a resource it didn't declare, it stays behind the writer it followed.
            for ( const auto handle: pass.mUndeclaredUses ) {
                tracker.Use( index, resources.GetAccessHistory( handle ), FGResourceAccess::eRead );
            }

            plan.mOrder.push_back( index );
            plan.mDependencies.push_back( tracker.GetDependencies( index ) );
        }

        return plan;
    }

    auto FGCompiler::DumpHierarchy( const FGExecutionPlan &plan, const FGPassList &passes ) -> void {
        MKT_BEGIN_PROFILER();

        core::DotGraph graph{ "FrameGraph dependencies" };
        eastl::vector<core::DotGraph::NodeID> nodes{};
        nodes.reserve( plan.mOrder.size() );

        for ( const auto index: plan.mOrder ) {
            const auto &pass{ passes.Get( index ) };
            auto label{ pass.mName };

            if ( !pass.mIsAlive ) {
                label += "\n[inactive]";
            }

            if ( pass.mIsCulled ) {
                label += "\n[culled]";
            }

            nodes.push_back( graph.AddNode( { label.data(), label.size() } ) );
        }

        // An arrow means the destination depends on the source.
        for ( core::usize place{}; place < nodes.size(); ++place ) {
            for ( const auto producer: plan.mDependencies[place] ) {
                ( void )graph.AddEdge( nodes[producer], nodes[place] );
            }
        }

        graph.Dump();
    }

#if MIKOTO_DEBUG
    // Without the tracker: of two passes that use a resource and don't both only read it, the one added first comes first.
    // Writers that may overlap are free among themselves while nobody reads between them.
    auto FGCompiler::CheckOrder( const FGExecutionPlan &plan, const FGPassList &passes, const FGResources &resources ) -> void {
        struct Use {
            core::u32 mAdded{};
            core::u32 mPlace{};
            FGResourceAccess mAccess{};
        };

        eastl::vector<core::u32> places( passes.GetCount() );
        ankerl::unordered_dense::map<const FGBarrierHistory *, eastl::vector<Use>> users{};

        for ( core::u32 place{}; place < plan.mOrder.size(); ++place ) {
            places[plan.mOrder[place]] = place;
        }

        for ( core::u32 added{}; added < passes.GetCount(); ++added ) {
            ForEachPassUse( passes.Get( added ), [&]( const FGResourceHandle handle, const FGResourceTrack &usage ) {
                users[resources.GetAccessHistory( handle )].push_back( { .mAdded = added, .mPlace = places[added], .mAccess = usage.mAccess } );
            } );
        }

        for ( const auto &[history, uses]: users ) {
            for ( core::usize later{}; later < uses.size(); ++later ) {
                bool isRun{ uses[later].mAccess == FGResourceAccess::eWriteConcurrent };

                for ( auto earlier{ later }; earlier-- > 0; ) {
                    isRun = isRun && uses[earlier].mAccess == FGResourceAccess::eWriteConcurrent;

                    const bool conflicts{ IsWriteAccess( uses[later].mAccess ) || IsWriteAccess( uses[earlier].mAccess ) };

                    if ( conflicts && !isRun && uses[earlier].mAdded != uses[later].mAdded && uses[earlier].mPlace > uses[later].mPlace ) {
                        MKT_CORE_LOGGER_ERROR( "Frame graph runs pass '{}' before pass '{}', which it has to wait for.",
                            passes.Get( uses[later].mAdded ).mName.c_str(), passes.Get( uses[earlier].mAdded ).mName.c_str() );
                    }
                }
            }
        }
    }
#endif

    // =================================================
    // Passes side by side
    // =================================================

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
    auto FGCompiler::OrderPasses( FGExecutionPlan &plan, const FGPassList &passes, const FGResources &resources, const FGOptimizations optimizations ) -> void {
        MKT_BEGIN_PROFILER();

        const auto passCount{ passes.GetCount() };
        const bool keepAsyncPlaces{ optimizations.Has( FGOptimizationBits::AsyncCompute ) };
        const bool groupWorkloads{ optimizations.Has( FGOptimizationBits::GroupWorkloads ) };
        const auto &shared{ resources.GetTransients() };

        eastl::vector<core::i32> levels( passCount );
        eastl::vector<eastl::vector<core::u32>> successors( passCount );
        eastl::vector<bool> keepsPlace( passCount );
        eastl::vector<bool> usesTransient( passCount );
        const auto &predecessors{ plan.mDependencies };

        // The transients in use, by storage: views of one texture share it.
        eastl::vector<TransientUse> transients{};
        ankerl::unordered_dense::map<FGResourceHandle, core::usize> transientIndices{};

        const auto useTransient{ [&]( FGResourceHandle handle, core::u32 pass ) {
            handle = resources.GetStorage( handle );

            if ( !shared.IsTransient( handle ) ) {
                return false;
            }

            const auto [entry, isNew]{ transientIndices.try_emplace( handle, transients.size() ) };

            if ( isNew ) {
                transients.push_back( TransientUse{ .mSize = shared.GetSize( handle ) } );
            }

            auto &users{ transients[entry->second].mPasses };

            if ( users.empty() || users.back() != pass ) {
                users.push_back( pass );
            }

            return true;
        } };

        // Lowest level a pass may take, set by the last pass that keeps its place.
        core::i32 lowest{};
        core::i32 highest{};

        for ( core::u32 index{}; index < passCount; ++index ) {
            const auto &pass{ passes.Get( index ) };
            core::i32 level{ lowest };
            bool writes{};

            for ( const auto producer: predecessors[index] ) {
                level = eastl::max( level, levels[producer] + 1 );
                successors[producer].push_back( index );
            }

            const auto note{ [&]( const FGResourceHandle handle, const FGResourceAccess access ) {
                const bool isTransient{ useTransient( handle, index ) };

                usesTransient[index] = usesTransient[index] || isTransient;
                writes |= IsWriteAccess( access );
            } };

            ForEachPassUse( pass, [&]( const FGResourceHandle handle, const FGResourceTrack &usage ) {
                note( handle, usage.mAccess );
            } );

            for ( const auto handle: pass.mUndeclaredUses ) {
                note( handle, FGResourceAccess::eRead );
            }

            // The same queue preference the planner starts from ( FGPlanner ); it still decides.
            const bool mayRunAsync{ pass.mQueue == rhi::QueueType::eCompute && IsComputeQueuePass( pass.mType ) };

            if ( pass.mType == FGPassType::eGeneric || !writes || ( keepAsyncPlaces && mayRunAsync ) ) {
                level = eastl::max( level, highest + 1 );
                lowest = level + 1;
                keepsPlace[index] = true;
            }

            highest = eastl::max( highest, level );
            levels[index] = level;
        }

        const auto earliestArea{ GetTransientArea( levels, transients ) };
        MoveForTransientArea( levels, transients, predecessors, successors, keepsPlace );

        eastl::vector<FGWorkload> workloads( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            workloads[index] = GetPassWorkload( passes.Get( index ).mType );
        }

        if ( groupWorkloads ) {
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
        const auto sequence{ SequenceLevels( order, workloads, groupWorkloads ) };
        eastl::vector<core::u32> places( passCount );

        for ( core::u32 place{}; place < passCount; ++place ) {
            places[sequence[place].second] = place;
        }

        eastl::vector<eastl::vector<core::u32>> dependencies( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            plan.mOrder[places[index]] = index;

            for ( const auto producer: plan.mDependencies[index] ) {
                dependencies[places[index]].push_back( places[producer] );
            }
        }

        plan.mDependencies = eastl::move( dependencies );

        // Once per compiled graph: per-frame declarations may change the order every few frames
        // ( a realtime reflection probe filters in some frames and only collects faces in others ).
        if ( mReportsOrder ) {
            constexpr core::usize kMebibyte{ 1024 * 1024 };
            MKT_CORE_LOGGER_INFO( "Frame graph ordered {} passes into {} levels; transients take {} MiB x levels ({} before moving passes).",
                passCount, highest + 1, GetTransientArea( levels, transients ) / kMebibyte, earliestArea / kMebibyte );
            mReportsOrder = false;
        }
    }

    // =================================================
    // Passes nobody needs
    // =================================================

    auto FGCompiler::CullPasses( FGPassList &passes, const FGResources &resources, const FGOptimizations optimizations ) -> core::u32 {
        MKT_BEGIN_PROFILER();

        bool hasOutput{};

        resources.ForEach( [&hasOutput]( const FGResource &resource ) {
            hasOutput |= resource.mIsOutput;
        } );

        // Without an output nothing would be left.
        if ( !optimizations.Has( FGOptimizationBits::CullPasses ) || !hasOutput ) {
            passes.ForEach( []( FGPass &pass ) {
                pass.mIsCulled = false;
            } );

            return 0;
        }

        // A write is a root when its result leaves the graph or its kind cannot be
        // reasoned about: outputs, imports, host-visible buffers, AS, denoisers.
        const auto isRootWrite{ [&resources]( FGResourceHandle handle ) -> bool {
            const auto &resource{ resources.Get( handle ) };

            if ( resource.mIsOutput || resource.mIsImported ) {
                return true;
            }

            if ( resource.mType != FGResourceType::eTexture && resource.mType != FGResourceType::eBuffer ) {
                return true;
            }

            if ( resource.mType == FGResourceType::eBuffer ) {
                const auto *buffer{ std::get_if<rhi::BufferCreateDescription>( MKT_ADDRESSOF( resource.mDescription ) ) };

                if ( !buffer || buffer->mHeapType != rhi::HeapType::eDeviceLocal ) {
                    return true;
                }
            }

            return false;
        } };

        const core::usize passCount{ passes.GetCount() };
        eastl::vector<eastl::vector<FGResourceHandle>> writes{};
        eastl::vector<eastl::vector<FGResourceHandle>> uses{};
        eastl::vector<bool> live( passCount, false );
        eastl::vector<bool> expanded( passCount, false );

        writes.resize( passCount );
        uses.resize( passCount );

        for ( core::usize index{}; index < passCount; ++index ) {
            const auto &pass{ passes.Get( index ) };

            const auto collect{ [&]( const auto &usages ) {
                for ( const auto &[handle, usage]: usages ) {
                    uses[index].push_back( handle );

                    if ( IsWriteAccess( usage.mAccess ) ) {
                        writes[index].push_back( handle );
                    }
                }
            } };

            collect( pass.mUses );
            collect( pass.mFrameUses );

            for ( const auto handle: pass.mUndeclaredUses ) {
                uses[index].push_back( handle );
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

        core::u32 previousCount{};
        core::u32 culledCount{};

        for ( core::usize index{}; index < passCount; ++index ) {
            auto &pass{ passes.Get( index ) };

            previousCount += pass.mIsCulled ? 1u : 0u;
            pass.mIsCulled = !live[index];
            culledCount += pass.mIsCulled ? 1u : 0u;
        }

        if ( culledCount != previousCount ) {
            MKT_CORE_LOGGER_INFO( "Frame graph culled {} of {} passes.", culledCount, passCount );

            passes.ForEach( []( const FGPass &pass ) {
                if ( pass.mIsCulled ) {
                    MKT_CORE_LOGGER_DEBUG( "  culled: {}", pass.mName.c_str() );
                }
            } );
        }

        return culledCount;
    }

    // =================================================
    // The GPU's objects
    // =================================================

    auto FGCompiler::BuildResources( FGResources &resources ) -> void {
        MKT_BEGIN_PROFILER();

        struct ResourceBuild {
            FGResource *mTarget{};
            core::Ref<core::Resource> mResult{};
            tf::Task mTask{};
        };

        eastl::vector<ResourceBuild> builds{};

        ankerl::unordered_dense::map<FGResourceHandle, core::usize> pending{};

        // A shader table belongs to its pipeline generation and must be rebuilt
        // along with it, even when its own description has not changed.
        resources.ForEach( [&]( FGResource &resource ) {
            if ( resource.mIsImported || resource.mType != FGResourceType::eShaderTable ) {
                return;
            }

            const auto &table{ std::get<FGShaderTableDescription>( resource.mDescription ) };
            const auto &pipeline{ resources.Get( table.mPipeline.mHandle ) };

            if ( pipeline.mType != FGResourceType::ePipeline ) {
                MKT_THROW_INVALID_ARGUMENT( "A graph shader table must reference a pipeline." );
            }

            resource.mNeedsRebuild |= pipeline.mNeedsRebuild;
        } );

        // Snapshot stable slots before starting workers. Jobs never insert into
        // the resources or publish a partially completed GPU generation.
        resources.ForEach( [&]( FGResource &resource ) {
            if ( resource.mIsImported || !resource.mNeedsRebuild ) {
                return;
            }

            pending.emplace( resource.mResourceID, builds.size() );
            builds.push_back( ResourceBuild{ .mTarget = MKT_ADDRESSOF( resource ) } );
        } );

        if ( builds.empty() ) {
            return;
        }

        const auto create{ [this, &resources, &builds, &pending]( core::usize index ) {
            // Worker threads start their own attribution scope; TLS tags from
            // the graph compilation thread do not propagate through Taskflow.
            const memory::AllocationScope allocations{ "Renderer/Render targets" };
            auto &build{ builds[index] };
            const core::WorkScope work{ "Preparing", build.mTarget->mName };

            if ( build.mTarget->mType == FGResourceType::eAccelerationStructure ) {
                // Its description only reserves a slot. Geometry-dependent
                // BLAS/TLAS creation and GPU builds remain in the upload pass.
                return;
            }

            if ( build.mTarget->mType == FGResourceType::eShaderTable ) {
                const auto &table{ std::get<FGShaderTableDescription>( build.mTarget->mDescription ) };
                const auto pipelineBuild{ pending.find( table.mPipeline.mHandle ) };
                const rhi::PipelineHandle pipeline{ pipelineBuild == pending.end()
                                                        ? resources.Get( table.mPipeline.mHandle ).mResource
                                                        : builds[pipelineBuild->second].mResult };
                build.mResult = CreateResource( *build.mTarget, pipeline );
            }
            else {
                build.mResult = CreateResource( *build.mTarget );
            }
        } };

        tf::Taskflow flow{ "FrameGraph resources" };

        for ( core::usize index{}; index < builds.size(); ++index ) {
            builds[index].mTask = flow.emplace( [create, index] {
                create( index );
            } ).name( builds[index].mTarget->mName.c_str() );
        }

        for ( auto &build: builds ) {
            if ( build.mTarget->mType != FGResourceType::eShaderTable ) {
                continue;
            }

            const auto &table{ std::get<FGShaderTableDescription>( build.mTarget->mDescription ) };

            if ( const auto pipeline{ pending.find( table.mPipeline.mHandle ) }; pipeline != pending.end() ) {
                builds[pipeline->second].mTask.precede( build.mTask );
            }
        }

        auto *tasks{ threading::TaskService::GetPtr() };

        if ( tasks && tasks->IsInitialized() ) {
            tasks->ExecuteTaskGraph( flow, true );
        }

        // Submit(..., true) joined all jobs and propagated failures.
        eastl::vector<ResourceContents> contents{};

        for ( const auto &build: builds ) {
            if ( build.mTarget->mContents ) {
                contents.push_back( {
                    .mResource = build.mResult,
                    .mBytes = build.mTarget->mContents,
                } );
            }
        }

        WriteContents( contents );

        // Publish only after the entire batch succeeds; failures leave dirty slots retryable.
        for ( auto &build: builds ) {
            auto &target{ *build.mTarget };

            if ( target.mType == FGResourceType::eAccelerationStructure ) {
                target.mNeedsRebuild = false;
                continue;
            }

            resources.SetResource( target.mResourceID, eastl::move( build.mResult ) );

            if ( target.mContents ) {
                target.GetBarrierHistory() = {
                    .mUsage = target.mType == FGResourceType::eTexture ? kWrittenTexture : kWrittenBuffer,
                    .mIsValid = true,
                };
                target.mContents.Reset();
                target.mIsContentsReleased = true;
            }
        }
    }

    auto FGCompiler::WriteContents( const eastl::span<ResourceContents> contents ) -> void {
        MKT_BEGIN_PROFILER();

        if ( contents.empty() ) {
            return;
        }

        constexpr rhi::ResourceUsage copy{
            .mStages = rhi::PipelineStageFlagsBits::Copy,
            .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
            .mLayout = rhi::TextureLayoutBits::CopyDest,
        };

        auto commands{ mDevice->CreateCommandList( rhi::QueueType::eGraphics ) };
        commands->Open( { .mScopeName = "Frame graph contents" } );

        for ( auto &[resource, bytes]: contents ) {
            if ( auto *texture{ dynamic_cast<rhi::ITexture *>( resource.GetPtr() ) } ) {
                commands->SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( texture, { .mLayout = texture->GetInitialLayout() }, copy ) ) );
                commands->Write( texture, bytes->GetData(), bytes->GetSize() );
                commands->SetBarrier( rhi::BarrierDescription{}.AddTexture( rhi::GetTextureBarrier( texture, copy, kWrittenTexture ) ) );
                continue;
            }

            // The barrier of its first pass makes the copy visible.
            commands->Write( core::checked_cast<rhi::IBuffer *>( resource.GetPtr() ), bytes->GetData(), bytes->GetSize() );
        }

        commands->Close();

        auto fence{ mDevice->CreateFence( 0 ) };
        mDevice->GetQueue( rhi::QueueType::eGraphics )->ExecuteCommandLists( rhi::SubmitInfo{}
            .AddCommandList( commands )
            .AddSignal( fence, 1 ) );

        while ( !fence->Wait( 1, kWaitMilliseconds ) ) {
        }
    }

    MKT_NODISCARD static constexpr auto GetShaderFlagsFromStage( FGStageType type ) -> rhi::ShaderType {
        switch ( type ) {
            case FGStageType::eVertex:
                return rhi::ShaderType::eVertex;
            case FGStageType::ePixel:
                return rhi::ShaderType::ePixel;
            case FGStageType::eTask:
                return rhi::ShaderType::eTask;
            case FGStageType::eMesh:
                return rhi::ShaderType::eMesh;
            case FGStageType::eCompute:
                return rhi::ShaderType::eCompute;
            default:;
        }

        return rhi::ShaderType::eInvalid;
    }

    auto FGCompiler::CreateResource( FGResource &target, rhi::PipelineHandle pipeline ) -> core::Ref<core::Resource> {
        MKT_BEGIN_PROFILER();

        const auto &description{ target.mDescription };
        core::Ref<core::Resource> resource{};

        switch ( target.mType ) {
            case FGResourceType::eDenoiser: {
                resource = mDevice->CreateDenoiser( std::get<rhi::DenoiserDescription>( description ) );
                break;
            }
            case FGResourceType::eBuffer: {
                if ( target.mIsContentsReleased && !target.mContents ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format(
                        "Supply fresh initializer data before rebuilding buffer '{}'.", target.mName ) );
                }

                resource = mDevice->CreateBuffer( std::get<rhi::BufferCreateDescription>( description ) );
                break;
            }

            case FGResourceType::eTexture: {
                const auto &texture{ std::get<rhi::TextureCreateDescription>( description ) };

                if ( !target.mContents ) {
                    const auto &source{ target.mSourcePath };

                    if ( !source.IsEmpty() ) {
                        auto image{ asset::ProcessImage2D( source ) };

                        if ( !image || image->mWidth != texture.mWidth || image->mHeight != texture.mHeight ||
                             image->mMipCount != texture.mMipCount || asset::GetTextureFormat( image->mFormat ) != texture.mFormat ) {
                            MKT_THROW_RUNTIME_ERROR( string::Format(
                                "Cannot reload texture '{}': source is unavailable or its dimensions, format or mip count changed. Reimport the texture.",
                                source.GetPath() ) );
                        }

                        target.mContents = image->mBufferSpan;
                    }
                    else if ( target.mIsContentsReleased ) {
                        MKT_THROW_RUNTIME_ERROR( string::Format(
                            "Supply fresh initializer data before rebuilding texture '{}'.", target.mName ) );
                    }
                }

                resource = mDevice->CreateTexture( texture );
                break;
            }

            case FGResourceType::eSampler:
                resource = mDevice->CreateSampler( std::get<rhi::SamplerCreateDescription>( description ) );
                break;
            case FGResourceType::ePipeline:
                resource = CreatePipeline( std::get<FGPipelineDescription>( description ) );
                break;
            case FGResourceType::eShaderTable:
                if ( !pipeline || pipeline->GetPipelineType() != rhi::PipelineType::eRayTracing ) {
                    MKT_THROW_INVALID_ARGUMENT( "A graph shader table requires a compiled ray-tracing pipeline." );
                }

                resource = mDevice->CreateShaderTable( rhi::ShaderTableDescription{}.SetPipeline( pipeline.GetPtr() ) );
                break;
            default:
                MKT_THROW_INVALID_ARGUMENT( "Cannot build this frame graph resource type." );
        }

        if ( !resource ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Failed to create frame graph resource '{}'.", target.mName ).c_str() );
        }

        if ( mFlags.Has( FrameGraphFlagsBits::EnableDebugNames ) ) {
            core::checked_cast<rhi::DeviceObject *>( resource.GetPtr() )->SetDebugName( target.mName );
        }

        return resource;
    }

    auto FGCompiler::CreatePipeline( const FGPipelineDescription &desc ) -> rhi::PipelineHandle {
        if ( !mShaderLibrary ) {
            MKT_THROW_INVALID_ARGUMENT( "Frame graph pipeline creation requires a shader library." );
        }

        const auto loadShader{ [this, &desc]( const filesystem::Path &path, rhi::ShaderType stage, eastl::string_view entry ) {
            return mShaderLibrary->LoadShader( path.GetPath(), stage, entry, desc.mMacros );
        } };

        const auto entryPoint{ [&]( FGStageType stage ) -> eastl::string_view {
            const auto found{ desc.mEntryPoints.find( stage ) };
            return found != desc.mEntryPoints.end() ? eastl::string_view{ found->second } : eastl::string_view{ "main" };
        } };

        const bool explicitBindings{ !desc.mBindings.empty() || !desc.mVertexStreams.empty() };

        if ( mBindlessLayout && explicitBindings ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Pipeline '{}' declares fixed slots or vertex input, but this graph is bindless.", desc.mName ) );
        }

        const auto layout{ mBindlessLayout ? mBindlessLayout : CreateExplicitLayout( desc ) };

        rhi::PipelineHandle pipeline{};
        if ( desc.mPipelineType == rhi::PipelineType::eGraphics ) {
            MKT_ASSERT( !desc.mShaders.empty(), "Creating graphics pipeline without shaders." );
            auto graphicsPipelineDesc{ rhi::GraphicsPipelineDescription{}
                .SetPipelineLayout( layout )
                .SetTopology( desc.mTopology )
                .SetCullMode( desc.mCullMode )
                .SetMultisampling( desc.mMultisampling )
                .SetAlphaToCoverage( desc.mAlphaToCoverage )
                .SetPolygonMode( desc.mPolygonMode )
                .SetAlphaBlendState( desc.mAlphaBlendState )
                .SetDepthTest( desc.mEnableDepthTest )
                .SetDepthWrite( desc.mEnableDepthWrite )
                .SetDepthClamp( desc.mEnableDepthClamp )
                .SetDepthFormat( desc.mDepthFormat ) };

            // Color formats
            for ( const auto &format: desc.mColorFormats ) {
                graphicsPipelineDesc.AddColorFormat( format );
            }

            // Shaders
            for ( const auto &shader: desc.mShaders ) {
                auto module{ loadShader( shader.second, GetShaderFlagsFromStage( shader.first ), entryPoint( shader.first ) ) };

                if ( shader.first == FGStageType::eVertex && !desc.mVertexStreams.empty() ) {
                    graphicsPipelineDesc.SetInputLayout( CreateInputLayout( desc, module ) );
                }

                graphicsPipelineDesc.AddShader( eastl::move( module ) );
            }

            pipeline = mDevice->CreatePipeline( graphicsPipelineDesc );
        }
        else if ( desc.mPipelineType == rhi::PipelineType::eCompute ) {
            MKT_ASSERT( desc.mShaders.contains( FGStageType::eCompute ), "Creating compute pipeline without compute shader." );
            auto computePipelineDesc{ rhi::ComputePipelineDescription{}
                .SetPipelineLayout( layout )
                .SetComputeStage( loadShader( desc.mShaders.at( FGStageType::eCompute ),
                        rhi::ShaderType::eCompute, entryPoint( FGStageType::eCompute ) ) ) };

            pipeline = mDevice->CreatePipeline( computePipelineDesc );
        }
        else if ( desc.mPipelineType == rhi::PipelineType::eRayTracing ) {
            if ( !desc.mShaders.contains( FGStageType::eRayGen ) || !desc.mShaders.contains( FGStageType::eMiss ) ||
                 !desc.mShaders.contains( FGStageType::eClosestHit ) ) {
                MKT_THROW_RUNTIME_ERROR( "Ray-tracing graph pipelines require ray-generation, miss and closest-hit shaders." );
            }

            rhi::RayTracingPipelineDescription rayDescription{};
            rayDescription.mPipelineLayout = layout;
            rayDescription.mPayloadBytes = desc.mRayPayloadBytes;
            rayDescription.mRecursionDepth = desc.mRayRecursionDepth;
            rayDescription.mRayGenerationEntry = entryPoint( FGStageType::eRayGen );
            rayDescription.mMissEntry = entryPoint( FGStageType::eMiss );
            rayDescription.mClosestHitEntry = entryPoint( FGStageType::eClosestHit );
            rayDescription.mRayGeneration = loadShader( desc.mShaders.at( FGStageType::eRayGen ),
                rhi::ShaderType::eRayGeneration, rayDescription.mRayGenerationEntry );
            rayDescription.mMiss = loadShader( desc.mShaders.at( FGStageType::eMiss ),
                rhi::ShaderType::eMiss, rayDescription.mMissEntry );
            rayDescription.mClosestHit = loadShader( desc.mShaders.at( FGStageType::eClosestHit ),
                rhi::ShaderType::eClosestHit, rayDescription.mClosestHitEntry );
            try {
                pipeline = mDevice->CreatePipeline( rayDescription );
            } catch ( const std::exception &error ) {
                // Startup prepares several graph pipelines concurrently. Preserve
                // the graph/shader identity when a backend rejects one program;
                // a native error code alone does not identify the failing variant.
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create ray-tracing pipeline '{}' with ray-generation shader '{}': {}",
                    desc.mName, desc.mShaders.at( FGStageType::eRayGen ).GetPath(), error.what() ) );
            }
        }

        if ( !pipeline ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to create framegraph pipeline." );
        }

        return pipeline;
    }

    auto FGCompiler::CreateExplicitLayout( const FGPipelineDescription &desc ) -> rhi::PipelineLayoutHandle {
        rhi::PipelineLayoutCreateDescription layout{};

        // Fixed-slot backends have no push constants: parameters travel in constant buffers.
        layout.SetPushConstantSize( 0 );

        if ( !desc.mBindings.empty() ) {
            auto bindings{ rhi::BindingLayoutDescription{}
                .SetRegisterSpace( 0 )
                .SetShaderVisibility( desc.mBindingVisibility ) };

            for ( const auto &item: desc.mBindings ) {
                bindings.AddItem( item );
            }

            layout.AddBindingLayout( mDevice->CreateBindingLayout( bindings ) );
        }

        auto result{ mDevice->CreatePipelineLayout( layout ) };

        if ( !result ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create the binding layout of pipeline '{}'.", desc.mName ) );
        }

        return result;
    }

    auto FGCompiler::CreateInputLayout( const FGPipelineDescription &desc, const rhi::ShaderModuleHandle &vertex ) -> rhi::InputLayoutHandle {
        auto input{ mDevice->CreateInputLayout( rhi::InputLayoutCreateDescription{}
            .SetBindings( desc.mVertexStreams )
            .SetAttributes( desc.mVertexAttributes )
            .SetShader( vertex ) ) };

        if ( !input ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot create the vertex input of pipeline '{}'.", desc.mName ) );
        }

        return input;
    }
}// namespace mikoto::graphics
