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


#include <algorithm>

#include <EASTL/sort.h>

#include <fmt/format.h>

#include <Engine/RuntimeConsole.hh>

#include <Renderer/Core/GpuProfileSummary.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/World.hh>

#include <Application/EditorState.hh>
#include <Application/GpuProfileFile.hh>
#include <Application/RendererTools.hh>

#include <Layers/EditorContext.hh>

#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i64 kDefaultLogLines{ 100 };
    static constexpr core::i64 kMaxLogLines{ 1000 };
    static constexpr core::i64 kDefaultProfileFrames{ 64 };

    // Severity, most severe first; read_console keeps a level and everything above it.
    static auto GetSeverity( const engine::ConsoleLogLevel level ) -> core::i32 {
        switch ( level ) {
            case engine::ConsoleLogLevel::eError: return 0;
            case engine::ConsoleLogLevel::eWarning: return 1;
            case engine::ConsoleLogLevel::eInfo: return 2;
            case engine::ConsoleLogLevel::eDebug: return 3;
        }

        return 3;
    }

    static auto GetLevelName( const engine::ConsoleLogLevel level ) -> std::string_view {
        switch ( level ) {
            case engine::ConsoleLogLevel::eError: return "error";
            case engine::ConsoleLogLevel::eWarning: return "warning";
            case engine::ConsoleLogLevel::eInfo: return "info";
            case engine::ConsoleLogLevel::eDebug: return "debug";
        }

        return "debug";
    }

    static auto ParseSeverity( const std::string& name ) -> core::i32 {
        for ( const auto level: { engine::ConsoleLogLevel::eError, engine::ConsoleLogLevel::eWarning, engine::ConsoleLogLevel::eInfo, engine::ConsoleLogLevel::eDebug } ) {
            if ( GetLevelName( level ) == name ) {
                return GetSeverity( level );
            }
        }

        return GetSeverity( engine::ConsoleLogLevel::eDebug );
    }

    auto RegisterDiagnosticTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "read_console",
            .mTitle = "Read the console",
            .mDescription = "Console messages: engine, script and build output. Pass the returned next_id as since_id to read only what came after. Read errors after anything fails.",
            .mGroup = "Diagnostics",
            .mInputSchema = SchemaBuilder{}
                                .Integer( "since_id", "Only messages from this id on ( default: the retained history )." )
                                .Enum( "level", "The least severe level to include ( default info ).", { "error", "warning", "info", "debug" } )
                                .String( "category", "Only categories containing this text ( \"Script\", \"Physics\" )." )
                                .Integer( "limit", "The newest messages to return ( default 100, at most 1000 )." )
                                .Build(),
            .mHandler = []( ToolCall& call ) {
                auto* console{ engine::RuntimeConsole::GetPtr() };

                if ( !console ) {
                    call.Finish( ToolResult::Error( "The console is not running." ) );
                    return;
                }

                core::u64 next{ call.Get<core::u64>( "since_id", 0 ) };
                eastl::vector<engine::ConsoleLogEntry> entries{};
                ( void )console->ReadLogUpdates( next, entries );

                const auto severity{ ParseSeverity( call.Get<std::string>( "level", "info" ) ) };
                const auto category{ call.Get<std::string>( "category", {} ) };
                const auto limit{ std::clamp<core::i64>( call.Get<core::i64>( "limit", kDefaultLogLines ), 1, kMaxLogLines ) };

                eastl::vector<const engine::ConsoleLogEntry*> matches{};

                for ( const auto& entry: entries ) {
                    const std::string_view entryCategory{ entry.mCategory.data(), entry.mCategory.size() };

                    if ( GetSeverity( entry.mLevel ) <= severity && ( category.empty() || entryCategory.find( category ) != std::string_view::npos ) ) {
                        matches.push_back( &entry );
                    }
                }

                const auto first{ matches.size() > static_cast<core::usize>( limit ) ? matches.size() - static_cast<core::usize>( limit ) : 0 };
                nlohmann::json messages = nlohmann::json::array();

                for ( auto index{ first }; index < matches.size(); ++index ) {
                    const auto& entry{ *matches[index] };
                    messages.push_back( {
                        { "id", entry.mID },
                        { "level", GetLevelName( entry.mLevel ) },
                        { "category", std::string{ entry.mCategory.c_str() } },
                        { "time", std::string{ entry.mTimestamp.c_str() } },
                        { "text", std::string{ entry.mText.c_str() } },
                    } );
                }

                const auto counts{ console->GetLogCounts() };
                call.Finish( ToolResult::Json( {
                    { "messages", std::move( messages ) },
                    { "skipped", first },
                    { "next_id", next },
                    { "totals", {
                                    { "error", counts[static_cast<core::usize>( engine::ConsoleLogLevel::eError )] },
                                    { "warning", counts[static_cast<core::usize>( engine::ConsoleLogLevel::eWarning )] },
                                } },
                } ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "get_stats",
            .mTitle = "Performance statistics",
            .mDescription = "CPU and GPU frame times of the scene view, GPU memory and the scene's actor count. get_gpu_profile has the passes.",
            .mGroup = "Diagnostics",
            .mInputSchema = SchemaBuilder{}.Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto* system{ renderer::RenderSystem::GetPtr() };
                nlohmann::json stats{};

                if ( system ) {
                    stats["cpuFrameMs"] = system->GetCpuFrameMilliseconds();

                    if ( const auto* device{ system->GetGpuDevice() } ) {
                        stats["gpuMemoryBytes"] = device->GetMemoryUsage();
                    }
                }

                const auto* renderer{ context.mEditorState ? context.mEditorState->mEditorRenderer : nullptr };
                const auto view{ renderer ? GetGraphInspection( *renderer ).GetGpuView() : renderer::GpuView::kNone };

                if ( system && system->GetContext()->GetGpuProfiler().GetViewMilliseconds( view ) > 0.0 ) {
                    stats["gpuFrameMs"] = system->GetContext()->GetGpuProfiler().GetViewMilliseconds( view );
                }
                else {
                    stats["gpuFrameMs"] = nullptr;
                    stats["note"] = "GPU times appear while the Scene view is drawn.";
                }

                if ( const auto* world{ context.mEditorState ? context.mEditorState->mActiveScene : nullptr } ) {
                    stats["actors"] = world->GetActorCount();
                }

                call.Finish( ToolResult::Json( std::move( stats ) ) );
            },
        } );

        // Passes are only timed while somebody asks for them, so the call waits for its frames.
        catalog.Register( Tool{
            .mName = "get_gpu_profile",
            .mTitle = "GPU profile",
            .mDescription = "What a frame costs on the graphics card: every group and pass with the median, slow ( 95 % ) and worst time over several frames, by queue. "
                            "Passes are timed from the first call on; when frameCount is lower than asked for, call it again.",
            .mGroup = "Diagnostics",
            .mInputSchema = SchemaBuilder{}
                                .Integer( "frames", "How many of the newest frames to sum up ( default 64, at most 300 )." )
                                .Boolean( "alone", "Let every pass wait for the one before it, so that each time is the pass's own. The frame takes longer." )
                                .String( "view", "Only this view: its name in \"views\", for example \"Scene view\". All of them when it is left out." )
                                .Build(),
            .mHandler = []( ToolCall& call ) {
                auto* system{ renderer::RenderSystem::GetPtr() };

                if ( !system ) {
                    call.Finish( ToolResult::Error( "Nothing is rendered." ) );
                    return;
                }

                auto& profiler{ system->GetContext()->GetGpuProfiler() };
                profiler.Request( call.Get<bool>( "alone", false ) ? renderer::GpuDetail::eAlone : renderer::GpuDetail::ePasses );

                const auto frames{ std::clamp<core::i64>( call.Get<core::i64>( "frames", kDefaultProfileFrames ), 1, renderer::GpuProfiler::kHistoryFrames ) };
                const auto wanted{ call.Get<std::string>( "view", {} ) };
                auto view{ renderer::GpuView::kNone };
                auto views = nlohmann::json::array();

                if ( profiler.GetCaptureCount() != 0 ) {
                    for ( const auto& candidate: profiler.GetCapture().mViews ) {
                        const std::string name{ candidate.mName.data(), candidate.mName.size() };
                        view = name == wanted ? candidate.mID : view;
                        views.push_back( { { "name", name }, { "ms", candidate.mMilliseconds } } );
                    }
                }

                if ( !wanted.empty() && view == renderer::GpuView::kNone ) {
                    call.Finish( ToolResult::Error( "No view of that name was drawn in the last frame." ) );
                    return;
                }

                auto profile = DescribeGpuProfile( renderer::SummarizeGpuProfile( renderer::GetNewestGpuCaptures( profiler, static_cast<core::u32>( frames ) ), view ) );
                profile["views"] = std::move( views );
                call.Finish( ToolResult::Json( std::move( profile ) ) );
            },
        } );
    }
}// namespace mikoto::editor::mcp
