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

#include <string>
#include <utility>

#include <ankerl/unordered_dense.h>
#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Diagnostics/FrameGraphReport.hh>

#include <Math/Math.hh>

#include <Renderer/Rhi/Utility.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr u32 kNone{ FGSnapshotResource::kNone };
    static constexpr usize kLargestImages{ 20 }; /**< in a summary */

    // Names in files and in what tools read, by the values of their enumerations.
    static constexpr eastl::array kKindNames{ "draws", "compute", "rays", "copies", "decode", "encode", "generic" };
    static constexpr eastl::array kStateNames{ "ran", "idle", "unused", "disabled" };
    static constexpr eastl::array kPolicyNames{ "frame", "wake", "once" };

    static auto ToString( const eastl::string_view text ) -> std::string {
        return { text.data(), text.size() };
    }

    template<usize Count, typename Enumeration>
    static auto GetName( const eastl::array<const char *, Count> &names, const Enumeration value ) -> cstr {
        return names[static_cast<usize>( value )];
    }

    static auto GetQueueName( const rhi::QueueType queue ) -> cstr {
        return queue == rhi::QueueType::eCompute ? "compute" : "graphics";
    }

    auto DescribeStages( const u32 stages ) -> eastl::string {
        eastl::string names{};

        for ( const auto &[stage, name]: magic_enum::enum_entries<FGPipelineStage>() ) {
            if ( stages & ( 1u << static_cast<u32>( stage ) ) ) {
                names += names.empty() ? "" : ", ";

                // Without the letter that marks an enumerator.
                names.append( name.data() + 1, name.size() - 1 );
            }
        }

        return names;
    }

    /** What a resource is, apart from who uses it. */
    static auto DescribeResource( const FGSnapshotResource &resource ) -> nlohmann::json {
        nlohmann::json result = {
            { "name", ToString( resource.mName ) },
            { "bytes", resource.mBytes },
        };

        switch ( resource.mType ) {
            case FGResourceType::eTexture:
                result["type"] = "image";
                result["width"] = resource.mSize.x;
                result["height"] = resource.mSize.y;
                result["depth"] = resource.mSize.z;
                result["mips"] = resource.mMipCount;
                result["format"] = rhi::GetFormatInfo( resource.mFormat ).mName;
                break;
            case FGResourceType::eBuffer:
                result["type"] = "buffer";
                break;
            default:
                result["type"] = "other";
                break;
        }

        return result;
    }

    static auto DescribeCommands( const rhi::CommandListStatistics &commands ) -> nlohmann::json {
        return {
            { "draws", commands.mDrawCallCount + commands.mIndirectDrawCallCount },
            { "dispatches", commands.mDispatchCallCount },
            { "rayDispatches", commands.mRayDispatchCallCount },
            { "barriers", commands.mBarriers.mImageCount + commands.mBarriers.mBufferCount + commands.mBarriers.mMemoryCount },
            { "barrierCalls", commands.mBarriers.mCallCount },
        };
    }

    static auto DescribeUses( const eastl::vector<u32> &resources, const eastl::vector<u32> &stages ) -> nlohmann::json {
        auto uses = nlohmann::json::array();

        for ( usize index{}; index < resources.size(); ++index ) {
            uses.push_back( {
                { "resource", resources[index] },
                { "stages", ToString( DescribeStages( index < stages.size() ? stages[index] : 0 ) ) },
            } );
        }

        return uses;
    }

    static auto DescribeMemory( const FrameGraphSnapshot &graph ) -> nlohmann::json {
        return {
            { "requestedBytes", graph.mRequestedBytes },
            { "takenBytes", graph.mCommittedBytes },
            { "keptBytes", graph.mKeptBytes },
        };
    }

    auto DescribeFrameGraph( const FrameGraphReport &report ) -> nlohmann::json {
        MKT_BEGIN_PROFILER();
        const auto &graph{ report.mGraph };
        auto passes = nlohmann::json::array();
        auto resources = nlohmann::json::array();
        auto problems = nlohmann::json::array();

        for ( usize index{}; index < graph.mPasses.size(); ++index ) {
            const auto &pass{ graph.mPasses[index] };
            const auto numbers{ index < report.mNumbers.size() ? report.mNumbers[index] : FrameGraphPassNumbers{} };
            passes.push_back( {
                { "name", ToString( pass.mName ) },
                { "step", ToString( pass.mGroup ) },
                { "kind", GetName( kKindNames, pass.mType ) },
                { "state", GetName( kStateNames, pass.mState ) },
                { "policy", GetName( kPolicyNames, pass.mPolicy ) },
                { "queue", GetQueueName( pass.mQueue ) },
                { "width", pass.mOutputSize.x },
                { "height", pass.mOutputSize.y },
                { "gpuMs", numbers.mGpu },
                { "cpuMs", numbers.mCpu },
                { "commands", DescribeCommands( numbers.mCommands ) },
                { "reads", DescribeUses( pass.mReads, pass.mReadStages ) },
                { "writes", DescribeUses( pass.mWrites, pass.mWriteStages ) },
            } );
        }

        for ( const auto &resource: graph.mResources ) {
            auto entry = DescribeResource( resource );
            entry["storage"] = resource.mHandle;
            entry["readers"] = std::vector<u32>{ resource.mReaders.begin(), resource.mReaders.end() };
            entry["isOutput"] = resource.mIsOutput;
            entry["isFromOutside"] = resource.mIsImported;

            if ( resource.mWriter != kNone ) {
                entry["writer"] = resource.mWriter;
            }

            if ( resource.mIsTransient ) {
                entry["block"] = resource.mBlock;
                entry["offset"] = resource.mOffset;
                entry["firstPass"] = resource.mFirstPass;
                entry["lastPass"] = resource.mLastPass;
            }

            resources.push_back( std::move( entry ) );
        }

        for ( const auto &problem: report.mProblems ) {
            nlohmann::json entry = {
                { "title", ToString( problem.mTitle ) },
                { "text", ToString( problem.mText ) },
                { "gain", ToString( problem.mGain ) },
            };

            if ( problem.mPass ) {
                entry["pass"] = *problem.mPass;
            }

            problems.push_back( std::move( entry ) );
        }

        auto memory = DescribeMemory( graph );
        memory["blocks"] = std::vector<u64>{ graph.mBlockSizes.begin(), graph.mBlockSizes.end() };

        return {
            { "view", ToString( report.mView ) },
            { "scene", ToString( report.mScene ) },
            { "device", ToString( report.mDevice ) },
            { "graphicsApi", ToString( report.mGraphicsApi ) },
            { "driver", ToString( report.mDriver ) },
            { "gpuMs", report.mMilliseconds },
            { "memory", std::move( memory ) },
            { "passes", std::move( passes ) },
            { "resources", std::move( resources ) },
            { "problems", std::move( problems ) },
        };
    }

    auto SummarizeFrameGraph( const FrameGraphSnapshot &graph ) -> nlohmann::json {
        MKT_BEGIN_PROFILER();
        auto steps = nlohmann::json::array();
        eastl::string_view step{};

        // A step's passes follow one another. Those without one are a step of their own.
        for ( const auto &pass: graph.mPasses ) {
            if ( steps.empty() || pass.mGroup.empty() || pass.mGroup != step ) {
                steps.push_back( {
                    { "name", ToString( pass.mGroup.empty() ? pass.mName : pass.mGroup ) },
                    { "passes", nlohmann::json::array() },
                    { "didNotRun", nlohmann::json::array() },
                } );
            }

            step = pass.mGroup;
            steps.back()[pass.mState == FGPassState::eRan ? "passes" : "didNotRun"].push_back( ToString( pass.mName ) );
        }

        // Each once, although every write makes another one.
        eastl::vector<const FGSnapshotResource *> images{};
        ankerl::unordered_dense::set<FGResourceHandle> known{};

        for ( const auto &resource: graph.mResources ) {
            if ( resource.mType == FGResourceType::eTexture && known.insert( resource.mHandle ).second ) {
                images.push_back( MKT_ADDRESSOF( resource ) );
            }
        }

        eastl::stable_sort( images.begin(), images.end(), []( const auto *left, const auto *right ) { return left->mBytes > right->mBytes; } );
        images.resize( glm::min( images.size(), kLargestImages ) );
        auto largest = nlohmann::json::array();

        for ( const auto *image: images ) {
            auto entry = DescribeResource( *image );
            entry["sharesMemory"] = image->mIsTransient;
            largest.push_back( std::move( entry ) );
        }

        return {
            { "steps", std::move( steps ) },
            { "memory", DescribeMemory( graph ) },
            { "largestImages", std::move( largest ) },
        };
    }

    auto DescribeFrameGraphPass( const FrameGraphSnapshot &graph, const u32 index ) -> nlohmann::json {
        const auto &pass{ graph.mPasses[index] };
        auto reads = nlohmann::json::array();
        auto writes = nlohmann::json::array();

        for ( usize place{}; place < pass.mReads.size(); ++place ) {
            const auto &resource{ graph.mResources[pass.mReads[place]] };
            auto entry = DescribeResource( resource );
            entry["stages"] = ToString( DescribeStages( pass.mReadStages[place] ) );
            entry["from"] = resource.mWriter == kNone ? "outside, or the frame before" : ToString( graph.mPasses[resource.mWriter].mName );
            reads.push_back( std::move( entry ) );
        }

        for ( usize place{}; place < pass.mWrites.size(); ++place ) {
            const auto &resource{ graph.mResources[pass.mWrites[place]] };
            auto entry = DescribeResource( resource );
            auto readers = nlohmann::json::array();

            for ( const auto reader: resource.mReaders ) {
                readers.push_back( ToString( graph.mPasses[reader].mName ) );
            }

            entry["stages"] = ToString( DescribeStages( pass.mWriteStages[place] ) );
            entry["readBy"] = std::move( readers );
            entry["leavesTheGraph"] = resource.mIsOutput;
            writes.push_back( std::move( entry ) );
        }

        return {
            { "name", ToString( pass.mName ) },
            { "step", ToString( pass.mGroup ) },
            { "kind", GetName( kKindNames, pass.mType ) },
            { "state", GetName( kStateNames, pass.mState ) },
            { "runs", GetName( kPolicyNames, pass.mPolicy ) },
            { "queue", GetQueueName( pass.mQueue ) },
            { "file", pass.mFile ? pass.mFile : "" },
            { "line", pass.mLine },
            { "reads", std::move( reads ) },
            { "writes", std::move( writes ) },
        };
    }
}// namespace mikoto::editor
