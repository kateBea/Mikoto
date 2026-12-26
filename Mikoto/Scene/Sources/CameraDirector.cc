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


#include <glm/glm.hpp>

#include <Core/Profiler.hh>
#include <Scene/Actor.hh>
#include <Scene/CameraDirector.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    static auto GetId( const Actor *actor ) -> core::u64 {
        return actor ? static_cast<core::u64>( actor->GetComponent<TagComponent>().GetGuid() ) : 0;
    }

    auto CameraDirector::SetCut( const eastl::optional<CameraCut> &cut ) -> void {
        mCut = cut;
    }

    auto CameraDirector::Reset() -> void {
        *this = CameraDirector{};
    }

    auto CameraDirector::FindCamera( const World &world, const core::u64 id ) -> const Actor * {
        const auto *actor{ id != 0 ? world.FindByID( id ) : nullptr };
        const auto usable{ actor && actor->HasComponent<CameraComponent>() && actor->GetComponent<CameraComponent>().HasCamera() };

        return usable ? actor : nullptr;
    }

    auto CameraDirector::FindGameCamera( const World &world ) -> const Actor * {
        const CameraComponent *chosen{};
        core::u64 chosenID{};

        // Between equals the lowest id wins, so the choice is the same on every run.
        for ( const auto [handle, camera, tag]: world.GetRegistry().view<CameraComponent, TagComponent>().each() ) {
            if ( !tag.IsActive() || !camera.HasCamera() || !camera.IsMainCamera() ) {
                continue;
            }

            const auto id{ static_cast<core::u64>( tag.GetGuid() ) };

            if ( !chosen || camera.GetPriority() > chosen->GetPriority() || ( camera.GetPriority() == chosen->GetPriority() && id < chosenID ) ) {
                chosen = &camera;
                chosenID = id;
            }
        }

        return world.FindByID( chosenID );
    }

    auto CameraDirector::Update( const World &world, const core::f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        const auto *camera{ FindGameCamera( world ) };
        const auto id{ GetId( camera ) };
        mElapsed += seconds;

        if ( id == mCurrent ) {
            return;
        }

        // The first camera has nothing to come from.
        mBlendTime = camera && mCurrent != 0 ? camera->GetComponent<CameraComponent>().GetBlendTime() : 0.0f;
        mPrevious = mCurrent;
        mCurrent = id;
        mElapsed = 0.0f;
    }

    auto CameraDirector::GetCamera( const World &world ) const -> const Actor * {
        const auto *cut{ mCut ? FindCamera( world, mCut->mTo ) : nullptr };
        return cut ? cut : FindGameCamera( world );
    }

    auto CameraDirector::GetLayers( const World &world ) const -> Layers {
        Layers layers{};

        const auto add{ [&layers]( const Actor *camera, const core::f32 weight ) {
            if ( camera ) {
                layers.push_back( { .mCamera = camera, .mWeight = layers.empty() ? 1.0f : weight } );
            }
        } };
        const auto addGame{ [&]( const core::f32 weight ) {
            const auto *camera{ FindGameCamera( world ) };

            // On its own the game's view may be on the way from one camera to the next.
            if ( layers.empty() && mElapsed < mBlendTime && GetId( camera ) == mCurrent ) {
                add( FindCamera( world, mPrevious ), 1.0f );
                add( camera, glm::smoothstep( 0.0f, 1.0f, mElapsed / mBlendTime ) );
                return;
            }

            add( camera, weight );
        } };

        if ( !mCut ) {
            addGame( 1.0f );
            return layers;
        }

        if ( mCut->mWeight < 1.0f ) {
            if ( const auto *from{ FindCamera( world, mCut->mFrom ) } ) {
                add( from, 1.0f );
            }
            else {
                addGame( 1.0f );
            }
        }

        if ( const auto *to{ FindCamera( world, mCut->mTo ) } ) {
            add( to, mCut->mWeight );
        }
        else {
            addGame( mCut->mWeight );
        }

        return layers;
    }

}// namespace mikoto::scene
