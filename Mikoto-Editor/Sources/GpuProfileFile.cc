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

#include <array>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include <Logging/Logger.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Application/GpuProfileFile.hh>

namespace mikoto::editor {
    using namespace core;
    using namespace renderer;

    static constexpr int kFileVersion{ 1 };

    // Names the queues in files and in what tools read.
    static constexpr cstr kQueueNames[]{ "graphics", "compute" };

    static auto ToString( const eastl::string_view text ) -> std::string {
        return { text.data(), text.size() };
    }

    static auto ToName( const nlohmann::json &text ) -> eastl::string_view {
        const auto name{ text.get<std::string>() };
        return KeepGpuName( { name.data(), name.size() } );
    }

    static auto ToText( const nlohmann::json &json, const cstr key ) -> eastl::string {
        return json.value( key, std::string{} ).c_str();
    }

    static auto ToVector( const nlohmann::json &json, const cstr key ) -> float3 {
        const auto values{ json.value( key, std::array<f32, 3>{} ) };
        return { values[0], values[1], values[2] };
    }

    static auto WriteCommands( const rhi::CommandListStatistics &commands ) -> nlohmann::json {
        return {
            { "draws", commands.mDrawCallCount },
            { "indirectDraws", commands.mIndirectDrawCallCount },
            { "dispatches", commands.mDispatchCallCount },
            { "rayDispatches", commands.mRayDispatchCallCount },
            { "pipelines", commands.mPipelineBindCount },
            { "imageBarriers", commands.mBarriers.mImageCount },
            { "bufferBarriers", commands.mBarriers.mBufferCount },
            { "memoryBarriers", commands.mBarriers.mMemoryCount },
            { "barrierCalls", commands.mBarriers.mCallCount },
        };
    }

    static auto ReadCommands( const nlohmann::json &json ) -> rhi::CommandListStatistics {
        return {
            .mDrawCallCount = json.at( "draws" ),
            .mIndirectDrawCallCount = json.at( "indirectDraws" ),
            .mDispatchCallCount = json.at( "dispatches" ),
            .mRayDispatchCallCount = json.at( "rayDispatches" ),
            .mPipelineBindCount = json.at( "pipelines" ),
            .mBarriers = {
                .mImageCount = json.at( "imageBarriers" ),
                .mBufferCount = json.at( "bufferBarriers" ),
                .mMemoryCount = json.at( "memoryBarriers" ),
                .mCallCount = json.at( "barrierCalls" ),
            },
        };
    }

    // What follows from the scopes ( busy times, overlaps ) is worked out again when the file is read.
    static auto WriteFrame( const GpuFrameCapture &frame ) -> nlohmann::json {
        auto views = nlohmann::json::array();
        auto scopes = nlohmann::json::array();

        for ( const auto &view: frame.mViews ) {
            views.push_back( {
                { "id", view.mID },
                { "name", ToString( view.mName ) },
                { "begin", view.mBegin },
                { "ms", view.mMilliseconds },
            } );
        }

        for ( usize index{}; index < frame.mScopes.size(); ++index ) {
            const auto &scope{ frame.mScopes[index] };
            nlohmann::json entry = {
                { "name", ToString( scope.mName ) },
                { "group", ToString( scope.mGroup ) },
                { "view", scope.mView },
                { "queue", static_cast<u32>( scope.mQueue ) },
                { "begin", scope.mBegin },
                { "ms", scope.mMilliseconds },
                { "width", scope.mSize.x },
                { "height", scope.mSize.y },
                { "commands", WriteCommands( scope.mCommands ) },
            };

            if ( scope.mParent != GpuScope::kNoParent ) {
                entry["parent"] = scope.mParent;
            }

            if ( index < frame.mCounters.size() ) {
                entry["counters"] = std::vector<u64>{ frame.mCounters[index].begin(), frame.mCounters[index].end() };
            }

            scopes.push_back( std::move( entry ) );
        }

        return {
            { "frame", frame.mFrame },
            { "ms", frame.mMilliseconds },
            { "hasPasses", frame.mHasPasses },
            { "counterMask", frame.mCounterMask },
            { "coreMhz", frame.mClocks.mCore },
            { "memoryMhz", frame.mClocks.mMemory },
            { "alone", frame.mIsAlone },
            { "views", std::move( views ) },
            { "scopes", std::move( scopes ) },
        };
    }

    static auto ReadFrame( const nlohmann::json &json ) -> GpuFrameCapture {
        GpuFrameCapture frame{
            .mFrame = json.at( "frame" ),
            .mMilliseconds = json.at( "ms" ),
            .mCounterMask = json.at( "counterMask" ),
            .mClocks = {
                .mCore = json.value( "coreMhz", 0.0f ),
                .mMemory = json.value( "memoryMhz", 0.0f ),
            },
            .mHasPasses = json.at( "hasPasses" ),
            .mIsAlone = json.value( "alone", false ),
        };

        for ( const auto &view: json.at( "views" ) ) {
            frame.mViews.push_back( {
                .mID = view.at( "id" ),
                .mName = ToName( view.at( "name" ) ),
                .mBegin = view.at( "begin" ),
                .mMilliseconds = view.at( "ms" ),
            } );
        }

        for ( const auto &entry: json.at( "scopes" ) ) {
            const auto index{ static_cast<u32>( frame.mScopes.size() ) };
            const u32 parent{ entry.value( "parent", GpuScope::kNoParent ) };
            const u32 queue{ entry.at( "queue" ) };

            // A scope follows the one it lies in, so a file can't send the readers around in circles.
            if ( ( parent != GpuScope::kNoParent && parent >= index ) || queue >= kGpuQueueCount ) {
                throw std::runtime_error{ "a pass refers to something that isn't there" };
            }

            frame.mScopes.push_back( {
                .mName = ToName( entry.at( "name" ) ),
                .mGroup = ToName( entry.at( "group" ) ),
                .mView = entry.at( "view" ),
                .mParent = parent,
                .mQueue = static_cast<GpuQueue>( queue ),
                .mBegin = entry.at( "begin" ),
                .mMilliseconds = entry.at( "ms" ),
                .mSize = { entry.value( "width", 0u ), entry.value( "height", 0u ) },
                .mCommands = ReadCommands( entry.at( "commands" ) ),
            } );

            if ( entry.contains( "counters" ) ) {
                GpuCounters counters{};
                const auto &values{ entry.at( "counters" ) };

                for ( usize counter{}; counter < counters.size() && counter < values.size(); ++counter ) {
                    counters[counter] = values[counter];
                }

                frame.mCounters.resize( index + 1 );
                frame.mCounters[index] = counters;
            }
        }

        if ( !frame.mCounters.empty() ) {
            frame.mCounters.resize( frame.mScopes.size() );
        }

        CompleteGpuCapture( frame );
        return frame;
    }

    auto SaveGpuProfile( const filesystem::Path &path, const GpuProfileDocument &document ) -> bool {
        MKT_BEGIN_PROFILER();

        auto frames = nlohmann::json::array();

        for ( const auto &frame: document.mFrames ) {
            frames.push_back( WriteFrame( frame ) );
        }

        const nlohmann::json json = {
            { "version", kFileVersion },
            { "device", ToString( document.mDevice ) },
            { "graphicsApi", ToString( document.mGraphicsApi ) },
            { "driver", ToString( document.mDriver ) },
            { "scene", ToString( document.mScene ) },
            { "resolution", { document.mResolution.x, document.mResolution.y } },
            { "cameraPosition", { document.mCameraPosition.x, document.mCameraPosition.y, document.mCameraPosition.z } },
            { "cameraRotation", { document.mCameraRotation.x, document.mCameraRotation.y, document.mCameraRotation.z } },
            { "settings", ToString( document.mSettings ) },
            { "frames", std::move( frames ) },
        };

        std::ofstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        stream << json.dump( -1, ' ', false, nlohmann::json::error_handler_t::replace );
        return static_cast<bool>( stream );
    }

    auto LoadGpuProfile( const filesystem::Path &path ) -> eastl::optional<GpuProfileDocument> {
        MKT_BEGIN_PROFILER();

        try {
            std::ifstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
            const auto json = nlohmann::json::parse( stream );

            if ( json.at( "version" ) != kFileVersion ) {
                return {};
            }

            GpuProfileDocument document{
                .mDevice = json.at( "device" ).get<std::string>().c_str(),
                .mGraphicsApi = json.at( "graphicsApi" ).get<std::string>().c_str(),
                .mDriver = ToText( json, "driver" ),
                .mScene = ToText( json, "scene" ),
                .mCameraPosition = ToVector( json, "cameraPosition" ),
                .mCameraRotation = ToVector( json, "cameraRotation" ),
                .mSettings = ToText( json, "settings" ),
            };

            const auto resolution{ json.value( "resolution", std::array<u32, 2>{} ) };
            document.mResolution = { resolution[0], resolution[1] };

            for ( const auto &frame: json.at( "frames" ) ) {
                document.mFrames.push_back( ReadFrame( frame ) );
            }

            return document;
        }
        catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_WARN( "GPU profile {} could not be read: {}", path.GetC_Str(), error.what() );
            return {};
        }
    }

    static auto DescribeTiming( const GpuTiming &timing ) -> nlohmann::json {
        return {
            { "median", timing.mMedian },
            { "slow", timing.mSlow },
            { "worst", timing.mWorst },
            { "frames", timing.mFrames },
        };
    }

    auto DescribeGpuProfile( const GpuProfileSummary &summary ) -> nlohmann::json {
        auto groups = nlohmann::json::array();

        for ( const auto &group: summary.mGroups ) {
            auto passes = nlohmann::json::array();

            for ( const auto &pass: group.mPasses ) {
                passes.push_back( {
                    { "name", ToString( pass.mName ) },
                    { "depth", pass.mDepth },
                    { "ms", DescribeTiming( pass.mTiming ) },
                } );
            }

            groups.push_back( {
                { "name", ToString( group.mName ) },
                { "queue", kQueueNames[static_cast<usize>( group.mQueue )] },
                { "ms", DescribeTiming( group.mTiming ) },
                { "passes", std::move( passes ) },
            } );
        }

        return {
            { "frameCount", summary.mFrameCount },
            { "frameMs", DescribeTiming( summary.mFrame ) },
            { "graphicsBusyMs", DescribeTiming( summary.mBusy[static_cast<usize>( GpuQueue::eGraphics )] ) },
            { "computeBusyMs", DescribeTiming( summary.mBusy[static_cast<usize>( GpuQueue::eCompute )] ) },
            { "bothBusyMs", DescribeTiming( summary.mOverlap ) },
            { "graphicsWaitingMs", DescribeTiming( summary.mWaiting ) },
            { "lowestClockMhz", summary.mLowestClock },
            { "highestClockMhz", summary.mHighestClock },
            { "passesAlone", summary.mIsAlone },
            { "groups", std::move( groups ) },
        };
    }

    auto FormatGpuProfile( const GpuProfileSummary &summary ) -> eastl::string {
        static constexpr cstr kRow{ "| {} | {} | {:.3f} | {:.3f} | {:.3f} |\n" };

        eastl::string text{ "| Pass | Queue | Median ms | Slow ms | Worst ms |\n|---|---|---:|---:|---:|\n" };
        text += string::Format( kRow, "**Frame**", "", summary.mFrame.mMedian, summary.mFrame.mSlow, summary.mFrame.mWorst );

        for ( const auto &group: summary.mGroups ) {
            const auto *queue{ kQueueNames[static_cast<usize>( group.mQueue )] };
            text += string::Format( kRow, string::Format( "**{}**", group.mName ), queue, group.mTiming.mMedian, group.mTiming.mSlow, group.mTiming.mWorst );

            for ( const auto &pass: group.mPasses ) {
                const eastl::string indentation( pass.mDepth * 2, '-' );
                text += string::Format( kRow, string::Format( "{} {}", indentation, pass.mName ), queue, pass.mTiming.mMedian, pass.mTiming.mSlow, pass.mTiming.mWorst );
            }
        }

        return text;
    }
}// namespace mikoto::editor
