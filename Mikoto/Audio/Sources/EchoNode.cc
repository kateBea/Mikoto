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

    // Each place keeps its echo. One that is gone rings out, and its slot is free once it is quiet.
    static auto TakePlaces( EchoNode &node ) -> void {
        for ( auto &slot: node.mSlots ) {
            slot.mEcho.SetPresence( 0.0f );
        }

        for ( const auto &place: node.mPlaces ) {
            if ( place.mID == 0 ) {
                continue;
            }

            auto *slot{ eastl::find_if( node.mSlots.begin(), node.mSlots.end(), [&place]( const EchoNode::Slot &candidate ) {
                return candidate.mID == place.mID;
            } ) };

            if ( slot == node.mSlots.end() ) {
                slot = eastl::find_if( node.mSlots.begin(), node.mSlots.end(), []( const EchoNode::Slot &candidate ) {
                    return candidate.mEcho.IsAtRest();
                } );
            }

            // All of them still ring. It gets its turn with one of the next blocks.
            if ( slot == node.mSlots.end() ) {
                node.mHasNewPlaces = true;
                continue;
            }

            slot->mID = place.mID;
            slot->mEcho.SetSettings( place.mSettings );
            slot->mEcho.SetPresence( place.mPresence );
        }
    }

    static auto ProcessEcho( ma_node *base, const float **input, ma_uint32 *inputFrames, float **output, ma_uint32 *outputFrames ) -> void {
        auto &node{ *reinterpret_cast<EchoNode *>( base ) };
        const auto frames{ eastl::min( *inputFrames, *outputFrames ) };
        *inputFrames = frames;
        *outputFrames = frames;
        eastl::fill_n( output[0], frames * 2, 0.0f );

        // The mixer never waits for someone who is writing.
        if ( std::unique_lock lock{ node.mPlacesMutex, std::try_to_lock }; lock.owns_lock() && node.mHasNewPlaces ) {
            node.mHasNewPlaces = false;
            TakePlaces( node );
        }

        for ( auto &slot: node.mSlots ) {
            if ( slot.mID != 0 && !slot.mEcho.IsAtRest() ) {
                slot.mEcho.Process( input[0], output[0], frames );
            }
        }
    }

    static const ma_node_vtable kEchoVTable{ ProcessEcho, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING };

    auto EchoNode::Initialize( ma_engine &engine ) -> bool {
        for ( auto &slot: mSlots ) {
            slot.mEcho.Prepare( static_cast<core::f32>( ma_engine_get_sample_rate( &engine ) ) );
        }

        const ma_uint32 channels{ 2 };
        auto config{ ma_node_config_init() };
        config.vtable = &kEchoVTable;
        config.pInputChannels = &channels;
        config.pOutputChannels = &channels;

        if ( ma_node_init( ma_engine_get_node_graph( &engine ), &config, nullptr, &mNode ) != MA_SUCCESS ) {
            return false;
        }

        mIsReady = true;

        if ( ma_node_attach_output_bus( &mNode, 0, ma_engine_get_endpoint( &engine ), 0 ) != MA_SUCCESS ) {
            Shutdown();
        }

        return mIsReady;
    }

    auto EchoNode::Shutdown() -> void {
        if ( mIsReady ) {
            ma_node_uninit( &mNode, nullptr );
            mIsReady = false;
        }
    }
}// namespace mikoto::audio
