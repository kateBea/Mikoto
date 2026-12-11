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

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    WeatherModule::WeatherModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto WeatherModule::RegisterWindSimulation( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto field{ graph.Create( FGBufferDescription{}
            .SetName( "Wind_Field" )
            .SetSizeBytes( scene::kWindFieldBytes )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured |
                           rhi::BufferUsageFlagsBits::CopyDest |
                           rhi::BufferUsageFlagsBits::CopySource ) ) };

        graph.GetOrCreate<WeatherModuleInfo>().mWindField = field;

        graph.AddTask( FGTask::Transfer( "Wind_UploadField" )
            .CopyDestination( field )
            .Executes( [this, field]( TransferContext &ctx ) {
                // Layout read by base/Wind_Helpers.slang: header, area records, emitter records.
                static const scene::WindField kCalm{};
                const auto &wind{ mScene ? mScene->GetWindField() : kCalm };
                const auto header{ wind.GetHeader() };
                const auto &areas{ wind.GetAreas() };
                const auto &emitters{ wind.GetEmitters() };

                ctx.UploadValue( field, 0, header );

                if ( !areas.empty() ) {
                    ctx.Upload( field, scene::kWindFieldAreasOffset, areas.data(), areas.size() * sizeof( scene::WindAreaData ) );
                }

                if ( !emitters.empty() ) {
                    ctx.Upload( field, scene::kWindFieldEmittersOffset, emitters.data(), emitters.size() * sizeof( scene::WindEmitterData ) );
                }
            } ) );
    }

    auto WeatherModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
    }

    auto WeatherModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }
}// namespace mikoto::renderer