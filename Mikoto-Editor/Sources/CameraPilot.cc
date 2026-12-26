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

#include <cmath>

#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <imgui.h>

#include <Application/CameraPilot.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Math/Math.hh>
#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // Less than this is rounding, not a flight.
    static constexpr f64 kMovedDistance{ 1.0e-4 };
    static constexpr f32 kTurned{ 1.0e-4f };
    // Looking this steeply, up is no help to tell where the picture's top is.
    static constexpr f32 kVertical{ 0.9999f };

    static auto GetId( const scene::Actor &actor ) -> u64 {
        return static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() );
    }

    auto CameraPilot::GetView( const EditorState &state ) -> View {
        const auto &camera{ *state.mEditorCamera };
        const auto &view{ camera.GetViewMatrix() };

        return {
            .mPosition = state.mActiveScene->GetOrigin() + double3{ camera.GetPosition() },
            .mDirection = -glm::normalize( float3{ view[0][2], view[1][2], view[2][2] } ),
        };
    }

    auto CameraPilot::GetView( const scene::World &world, const scene::Actor &camera ) -> View {
        const auto place{ camera.GetComponent<scene::TransformComponent>().GetWorldTransform() };

        return {
            .mPosition = world.GetOrigin() + double3{ float3{ place[3] } },
            .mDirection = -glm::normalize( float3{ place[2] } ),
        };
    }

    auto CameraPilot::GetLens( const scene::Camera &camera ) -> Lens {
        return {
            .mFieldOfView = camera.GetFOV(),
            .mNear = camera.GetNearPlane(),
            .mFar = camera.GetFarPlane(),
            .mHeight = camera.GetOrthographicHeight(),
            .mProjection = camera.GetProjectionType(),
        };
    }

    auto CameraPilot::Differs( const View &left, const View &right ) -> bool {
        return glm::distance( left.mPosition, right.mPosition ) > kMovedDistance || glm::distance( left.mDirection, right.mDirection ) > kTurned;
    }

    auto CameraPilot::SetView( EditorState &state, const View &view ) -> void {
        state.mEditorCamera->SetViewPose( float3{ view.mPosition - state.mActiveScene->GetOrigin() }, view.mDirection );
    }

    auto CameraPilot::SetLens( EditorState &state, const Lens &lens ) -> void {
        auto &camera{ *state.mEditorCamera };

        if ( camera.GetProjectionType() != lens.mProjection ) {
            camera.SetProjectionType( lens.mProjection );
        }

        if ( camera.GetNearPlane() != lens.mNear || camera.GetFarPlane() != lens.mFar ) {
            camera.SetClipPlanes( lens.mNear, lens.mFar );
        }

        if ( camera.IsOrthographic() ) {
            camera.SetOrthographicHeight( lens.mHeight );
        }
        else if ( camera.GetFOV() != lens.mFieldOfView ) {
            camera.SetFieldOfView( lens.mFieldOfView );
        }
    }

    auto CameraPilot::Start( EditorState &state, const scene::Actor &camera ) -> void {
        if ( !state.mEditorCamera || !state.mActiveScene || state.mRuntimeActive || !camera.HasComponent<scene::CameraComponent>() ) {
            return;
        }

        // From one camera to the next, the view to come back to stays the editor's own.
        if ( mCamera == 0 ) {
            mViewBefore = GetView( state );
            mLensBefore = GetLens( *state.mEditorCamera );
        }

        FinishFlight( state );
        mCamera = GetId( camera );
        mWorld = state.mActiveScene;
        SetView( state, GetView( *state.mActiveScene, camera ) );
        mShown = GetView( state );
    }

    auto CameraPilot::Stop( EditorState &state ) -> void {
        if ( mCamera == 0 ) {
            return;
        }

        FinishFlight( state );

        if ( state.mActiveScene == mWorld && state.mEditorCamera ) {
            SetView( state, mViewBefore );
            SetLens( state, mLensBefore );
        }

        Forget();
    }

    auto CameraPilot::Forget() -> void {
        mCamera = 0;
        mWorld = nullptr;
        mFlightStart.reset();
    }

    auto CameraPilot::Update( EditorState &state ) -> void {
        if ( mCamera == 0 ) {
            return;
        }

        // Another scene has brought a view of its own.
        if ( state.mActiveScene != mWorld ) {
            if ( state.mEditorCamera ) {
                SetLens( state, mLensBefore );
            }

            Forget();
            return;
        }

        const auto *camera{ state.mActiveScene->FindByID( mCamera ) };

        if ( !camera || !camera->HasComponent<scene::CameraComponent>() || state.mRuntimeActive ) {
            Stop( state );
            return;
        }

        if ( const auto view{ GetView( state ) }; Differs( view, mShown ) ) {
            Move( state, *camera, view );
            mShown = view;
        }
        else {
            // Released, and the view has come to rest.
            if ( !ImGui::IsAnyMouseDown() ) {
                FinishFlight( state );
            }

            if ( const auto place{ GetView( *state.mActiveScene, *camera ) }; Differs( place, mShown ) ) {
                SetView( state, place );
                mShown = GetView( state );
            }
        }

        SetLens( state, GetLens( camera->GetComponent<scene::CameraComponent>().GetCamera() ) );
    }

    auto CameraPilot::Move( EditorState &state, const scene::Actor &camera, const View &view ) -> void {
        const auto &transform{ camera.GetComponent<scene::TransformComponent>() };
        const auto local{ transform.GetTransform() };
        const auto world{ transform.GetWorldTransform() };

        if ( !mFlightStart ) {
            mFlightStart = local;
        }

        const auto look{ []( const float3 &direction, const float3 &top ) {
            return glm::quatLookAt( direction, std::abs( direction.y ) < kVertical ? math::constants::kUnitVectorY : top );
        } };
        const float3 scale{ glm::length( float3{ world[0] } ), glm::length( float3{ world[1] } ), glm::length( float3{ world[2] } ) };
        const float3 top{ glm::normalize( float3{ world[1] } ) };
        const auto before{ glm::quat_cast( glm::mat3{ float3{ world[0] } / scale.x, float3{ world[1] } / scale.y, float3{ world[2] } / scale.z } ) };

        // The viewport's camera is always level; how far this one leans stays.
        const auto lean{ glm::inverse( look( glm::normalize( -float3{ world[2] } ), top ) ) * before };
        const auto rotation{ look( view.mDirection, top ) * lean };
        const float3 position{ view.mPosition - state.mActiveScene->GetOrigin() };
        const auto place{ glm::translate( float4x4{ 1.0f }, position ) * glm::mat4_cast( rotation ) * glm::scale( float4x4{ 1.0f }, scale ) };
        const auto parent{ world * glm::inverse( local ) };
        state.mActiveScene->SetLocalTransform( mCamera, glm::inverse( parent ) * place, true );
        state.mHasUnsavedChanges = true;
    }

    auto CameraPilot::FinishFlight( EditorState &state ) -> void {
        const auto start{ eastl::exchange( mFlightStart, eastl::nullopt ) };
        const auto *camera{ start && state.mActiveScene == mWorld ? mWorld->FindByID( mCamera ) : nullptr };

        if ( !camera ) {
            return;
        }

        eastl::vector<TransformCommand::Record> records{};
        records.push_back( { .mID = mCamera, .mBefore = *start, .mAfter = camera->GetComponent<scene::TransformComponent>().GetTransform() } );
        state.mUndo.Push( state, MKT_LOC( "pilot_undo" ), eastl::make_unique<TransformCommand>( eastl::move( records ) ) );
    }

    auto CameraPilot::GetCamera() const -> u64 {
        return mCamera;
    }

}// namespace mikoto::editor
