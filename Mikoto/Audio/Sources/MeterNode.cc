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

#include <Audio/AudioBackend.hh>

namespace mikoto::audio {

    static auto ProcessMeter( ma_node *base, const float **input, ma_uint32 *inputFrames, float **output, ma_uint32 *outputFrames ) -> void {
        auto &node{ *reinterpret_cast<MeterNode *>( base ) };
        const auto frames{ eastl::min( *inputFrames, *outputFrames ) };

        eastl::copy_n( input[0], frames * 2, output[0] );
        
        node.mLevels.Measure( input[0], frames, ma_engine_get_time_in_pcm_frames( node.mEngine ) );
        *inputFrames = frames;
        *outputFrames = frames;
    }

    static const ma_node_vtable kMeterVTable{ ProcessMeter, nullptr, 1, 1, 0 };

    auto MeterNode::Initialize( ma_engine &engine, ma_node *input, ma_node *output ) -> bool {
        const ma_uint32 channels{ 2 };
        auto config{ ma_node_config_init() };
        config.vtable = &kMeterVTable;
        config.pInputChannels = &channels;
        config.pOutputChannels = &channels;
        mEngine = &engine;

        if ( ma_node_init( ma_engine_get_node_graph( &engine ), &config, nullptr, &mNode ) != MA_SUCCESS ) {
            return false;
        }

        // The way out first, so nothing that plays is lost on the way.
        if ( ma_node_attach_output_bus( &mNode, 0, output, 0 ) != MA_SUCCESS || ma_node_attach_output_bus( input, 0, &mNode, 0 ) != MA_SUCCESS ) {
            Shutdown();
            return false;
        }

        return true;
    }

    auto MeterNode::Shutdown() -> void {
        ma_node_uninit( &mNode, nullptr );
    }

}// namespace mikoto::audio
