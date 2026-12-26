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

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SmokeComponent.hh>
#include <Scene/Systems/SmokeSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    auto SmokeSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eSimulation;
    }

    auto SmokeSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        const auto delta{ frame.mTime.mDelta };

        for ( auto [entity, tag, smoke]: frame.mWorld.GetRegistry().view<TagComponent, SmokeComponent>().each() ) {
            if ( !tag.IsActive() || smoke.mIsPaused ) {
                continue;
            }

            smoke.mClipTime += static_cast<core::f64>( delta * smoke.mSpeed );

            // A burst lasts for at least one frame, however short it is.
            smoke.mBursts.erase( eastl::remove_if( smoke.mBursts.begin(), smoke.mBursts.end(), []( const SmokeBurst &burst ) {
                return burst.mSeconds < 0.0f;
            } ), smoke.mBursts.end() );

            for ( auto &burst: smoke.mBursts ) {
                burst.mSeconds -= delta;
            }
        }
    }
}// namespace mikoto::scene
