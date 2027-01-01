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

#include <atomic>
#include <exception>
#include <mutex>
#include <thread>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/utility.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGeometryModule.hh>
#include <Renderer/Core/GameShaders.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Renderer/Gui/FixedCanvasStream.hh>
#include <Renderer/UserShaders/UserShader.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    namespace fs = std::filesystem;

    // Beside the folder of the other shaders.
    static constexpr cstr kCompatibilityFolder{ "../compatibility/slang/" };
    static constexpr eastl::string_view kVertexEnding{ "_Vert" };
    static constexpr eastl::string_view kPixelEnding{ "_Frag" };
    static constexpr eastl::string_view kSampleBeginning{ "Hello" };

    // What the compatibility renderer shares with the large one.
    static constexpr eastl::array<cstr, 4> kSharedShaders{ "BRDFLut_Vert.slang", "BRDFLut_Frag.slang", "UserScreenEffect_Vert.slang", "UserScreenCopy_Frag.slang" };

    // Each thread keeps a compiler of its own, with a few hundred megabytes.
    static constexpr u32 kMaxWorkers{ 8 };

    /** A stage, and the project's file it belongs to; none for the engine's. */
    struct GameStage {
        ShaderStageRequest mRequest{};
        const filesystem::Path *mFile{};
    };

    static auto AddEngineStage( const eastl::string &uri, eastl::vector<GameStage> &stages ) -> void {
        const auto name{ filesystem::Path{ uri }.GetStem() };
        const bool isVertex{ eastl::string_view{ name }.ends_with( kVertexEnding ) };

        if ( !isVertex && !eastl::string_view{ name }.ends_with( kPixelEnding ) ) {
            return;
        }

        stages.push_back( { .mRequest = { .mUri = uri, .mStage = isVertex ? rhi::ShaderType::eVertex : rhi::ShaderType::ePixel } } );
    }

    static auto GetEngineStages( const ShaderLibrary &library ) -> eastl::vector<GameStage> {
        eastl::vector<GameStage> stages{};
        const auto folder{ library.Resolve( kCompatibilityFolder ).GetPathTyped<fs::path>() };

        for ( const auto &entry: fs::directory_iterator{ folder } ) {
            if ( const eastl::string name{ entry.path().filename().string().c_str() }; entry.is_regular_file() && !eastl::string_view{ name }.starts_with( kSampleBeginning ) ) {
                AddEngineStage( kCompatibilityFolder + name, stages );
            }
        }

        for ( const auto *shared: kSharedShaders ) {
            AddEngineStage( shared, stages );
        }

        for ( auto &variants: { CompatibilityGeometryModule::GetSkinnedStages(), FixedCanvasStream::GetLetterStages() } ) {
            for ( const auto &variant: variants ) {
                stages.push_back( { .mRequest = variant } );
            }
        }

        return stages;
    }

    auto WriteGameShaders( const rhi::GraphicsAPI api, shaders::ShaderCompiler &compiler, const eastl::span<const filesystem::Path> shaders, const std::filesystem::path &folder,
        const GameShaderProgress &progress ) -> eastl::vector<GameShaderProblem> {
        MKT_BEGIN_PROFILER_NAMED();

        ShaderLibrary library{ ShaderLibraryDescription{ .mApi = api, .mCompiler = &compiler, .mCacheShaders = false } };
        eastl::vector<GameShaderProblem> problems{};
        auto stages{ GetEngineStages( library ) };

        for ( const auto &file: shaders ) {
            try {
                const auto reflection{ library.Reflect( file ) };
                auto own{ GetUserDrawStages( file, reflection ) };

                if ( own.empty() ) {
                    continue;
                }

                library.WriteSealed( file, reflection, folder );

                for ( auto &stage: own ) {
                    stages.push_back( { .mRequest = eastl::move( stage ), .mFile = &file } );
                }
            } catch ( const std::exception &error ) {
                problems.push_back( { .mFile = file, .mMessage = error.what() } );
            }
        }

        const auto total{ static_cast<u32>( stages.size() ) };
        std::atomic<u32> next{};
        std::mutex mutex{};
        std::exception_ptr failure{};
        u32 done{};

        const auto work{ [&] {
            for ( auto index{ next.fetch_add( 1 ) }; index < total; index = next.fetch_add( 1 ) ) {
                const auto &stage{ stages[index] };

                try {
                    library.WriteSealed( stage.mRequest, folder );
                } catch ( const std::exception &error ) {
                    const std::lock_guard lock{ mutex };

                    if ( stage.mFile ) {
                        problems.push_back( { .mFile = *stage.mFile, .mMessage = error.what() } );
                    }
                    else {
                        failure = std::current_exception();
                        next = total;
                    }
                }

                const std::lock_guard lock{ mutex };
                ++done;

                if ( progress ) {
                    progress( done, total );
                }
            }
        } };

        {
            eastl::vector<std::jthread> workers{};

            for ( u32 index{}; index < eastl::clamp( std::thread::hardware_concurrency(), 1u, kMaxWorkers ); ++index ) {
                workers.emplace_back( work );
            }
        }

        if ( failure ) {
            std::rethrow_exception( failure );
        }

        return problems;
    }
}// namespace mikoto::renderer
