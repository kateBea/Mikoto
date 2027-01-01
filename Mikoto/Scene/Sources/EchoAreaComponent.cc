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

#include <limits>

#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Scene/BoxPresence.hh>
#include <Scene/Component.hh>
#include <Scene/Components/EchoAreaComponent.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    auto GetEchoPlaces( const World &world, const core::float3 &position ) -> eastl::vector<audio::EchoPlace> {
        MKT_BEGIN_PROFILER();

        struct Found {
            audio::EchoPlace mPlace{};
            core::f32 mVolume{};
        };

        eastl::vector<Found> found{};

        for ( const auto [entity, area, transform, tag]: world.GetRegistry().view<EchoAreaComponent, TransformComponent, TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto &matrix{ transform.GetWorldTransform() };
            const auto presence{ area.mIsEverywhere ? 1.0f : GetBoxPresence( area.mHalfExtents, area.mFadeDistance, matrix, position ) };

            if ( presence > 0.0f ) {
                const auto &half{ area.mHalfExtents };
                found.push_back( {
                    .mPlace = { .mID = tag.GetGuid(), .mSettings = area.mEcho, .mPresence = presence },
                    .mVolume = area.mIsEverywhere ? std::numeric_limits<core::f32>::max() : half.x * half.y * half.z * glm::abs( glm::determinant( core::float3x3{ matrix } ) ),
                } );
            }
        }

        eastl::sort( found.begin(), found.end(), []( const Found &a, const Found &b ) {
            return a.mVolume != b.mVolume ? a.mVolume < b.mVolume : a.mPlace.mID < b.mPlace.mID;
        } );

        // What one of them leaves, the next one gets.
        eastl::vector<audio::EchoPlace> places{};
        core::f32 left{ 1.0f };

        for ( auto &[place, volume]: found ) {
            const auto share{ place.mPresence };
            place.mPresence *= left;
            left *= 1.0f - share;

            if ( place.mPresence > 0.0f ) {
                places.push_back( place );
            }
        }

        return places;
    }
}// namespace mikoto::scene
