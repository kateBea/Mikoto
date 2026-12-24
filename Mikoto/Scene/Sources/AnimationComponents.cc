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

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/Components/AnimationComponents.hh>
#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // Preserve constness when reading a property's editor or runtime value.
    template<typename Component>
    static auto VisitLight( Component &component, renderer::LightType type, auto &&visitor ) -> void {
        switch ( type ) {
            case renderer::LightType::eDirectional:
                visitor( component.template Get<renderer::DirectionalLight>() );
                break;
            case renderer::LightType::ePoint:
                visitor( component.template Get<renderer::PointLight>() );
                break;
            case renderer::LightType::eSpot:
                visitor( component.template Get<renderer::SpotLight>() );
                break;
            default:
                break;
        }
    }

    KeyframeAnimationComponent::KeyframeAnimationComponent( const KeyframeAnimationComponent &other )
        : mClip{ other.mClip } {
    }

    auto KeyframeAnimationComponent::operator=( const KeyframeAnimationComponent &other ) -> KeyframeAnimationComponent & {
        if ( this != &other ) {
            *this = KeyframeAnimationComponent{ other };
        }

        return *this;
    }

    auto KeyframeAnimationComponent::ReadProperty( const Actor &entity, animation::KeyframeChannel channel ) -> core::float3 {
        const auto &transform{ entity.GetComponent<TransformComponent>() };

        switch ( channel ) {
            case animation::KeyframeChannel::ePosition:
                return transform.GetTranslation();
            case animation::KeyframeChannel::eRotation:
                return transform.GetRotation();
            case animation::KeyframeChannel::eScale:
                return transform.GetScale();
            default:
                break;
        }

        core::float3 result{};

        if ( entity.HasComponent<LightComponent>() ) {
            const auto &light{ entity.GetComponent<LightComponent>() };
            VisitLight( light, light.GetActiveType(), [&]( const auto &value ) {
                result = channel == animation::KeyframeChannel::eLightColor ? value.GetColor() : core::float3{ value.GetIntensity(), 0.0f, 0.0f };
            } );
        }

        return result;
    }

    auto KeyframeAnimationComponent::CaptureRest( const Actor &entity ) -> void {
        if ( mHasSnapshot ) {
            return;
        }

        mRestTransform = entity.GetComponent<TransformComponent>().GetTransform();
        mHadLight = entity.HasComponent<LightComponent>();

        if ( mHadLight ) {
            const auto &light{ entity.GetComponent<LightComponent>() };

            for ( core::usize index{}; index < mRestLightColors.size(); ++index ) {
                VisitLight( light, static_cast<renderer::LightType>( index ), [&]( const auto &value ) {
                    mRestLightColors[index] = value.GetColor();
                    mRestLightIntensities[index] = value.GetIntensity();
                } );
            }
        }

        mHasSnapshot = true;
    }

    auto KeyframeAnimationComponent::Play( Actor &entity, bool preview ) -> void {
        mClip.Sanitize();
        CaptureRest( entity );
        mPreviewing = preview;
        mPlaying = true;

        if ( mFrame >= mClip.mLastFrame ) {
            mFrame = 0.0;
        }

        Apply( entity );
    }

    auto KeyframeAnimationComponent::Pause() -> void {
        mPlaying = false;
    }

    auto KeyframeAnimationComponent::RestoreLightProperties( LightComponent &light ) const -> void {
        if ( mHasSnapshot && mHadLight ) {
            for ( core::usize index{}; index < mRestLightColors.size(); ++index ) {
                VisitLight( light, static_cast<renderer::LightType>( index ), [&]( auto &value ) {
                    value.SetColor( mRestLightColors[index] );
                    value.SetIntensity( mRestLightIntensities[index] );
                } );
            }
        }
    }

    auto KeyframeAnimationComponent::Stop( Actor &entity ) -> void {
        if ( mHasSnapshot ) {
            entity.GetComponent<TransformComponent>().SetTransform( mRestTransform );

            if ( entity.HasComponent<LightComponent>() ) {
                RestoreLightProperties( entity.GetComponent<LightComponent>() );
            }
        }

        mHasSnapshot = false;
        mPlaying = false;
        mPreviewing = false;
        mFrame = 0.0;
    }

    auto KeyframeAnimationComponent::Seek( Actor &entity, core::f64 frame ) -> void {
        mClip.Sanitize();
        CaptureRest( entity );
        mPreviewing = true;
        mFrame = glm::clamp( frame, 0.0, static_cast<core::f64>( mClip.mLastFrame ) );
        Apply( entity );
    }

    auto KeyframeAnimationComponent::Update( Actor &entity, core::f64 seconds ) -> void {
        if ( !mPlaying ) {
            return;
        }

        mFrame = mClip.Advance( mFrame, seconds );
        Apply( entity );

        if ( !mClip.mLoop && mFrame >= mClip.mLastFrame ) {
            mPlaying = false;
        }
    }

    auto KeyframeAnimationComponent::Apply( Actor &entity ) const -> void {
        MKT_BEGIN_PROFILER();
        auto &transform{ entity.GetComponent<TransformComponent>() };

        for ( core::usize index{}; index < mClip.mTracks.size(); ++index ) {
            const auto &track{ mClip.mTracks[index] };

            if ( track.GetKeys().empty() ) {
                continue;
            }

            const auto channel{ static_cast<animation::KeyframeChannel>( index ) };
            const core::float3 value{ track.Sample( mFrame, ReadProperty( entity, channel ) ) };

            switch ( channel ) {
                case animation::KeyframeChannel::ePosition:
                    transform.SetTranslation( value );
                    break;
                // Euler degrees are intentional: 0 -> 360 must make a full
                // turn, unlike shortest-path quaternion interpolation.
                case animation::KeyframeChannel::eRotation:
                    transform.SetRotation( value );
                    break;
                case animation::KeyframeChannel::eScale: {
                    const bool uniform{ transform.HasUniformScale() };
                    transform.SetUniformSale( false );
                    transform.SetScale( value );
                    transform.SetUniformSale( uniform );
                    break;
                }

                default: {
                    if ( entity.HasComponent<LightComponent>() ) {
                        auto &light{ entity.GetComponent<LightComponent>() };
                        VisitLight( light, light.GetActiveType(), [&]( auto &target ) {
                            if ( channel == animation::KeyframeChannel::eLightColor ) {
                                target.SetColor( glm::max( value, core::float3{ 0.0f } ) );
                            }
                            else {
                                target.SetIntensity( value.x );
                            }
                        } );
                    }

                    break;
                }
            }
        }
    }

    auto KeyframeAnimationComponent::GetFrame() const -> core::f64 {
        return mFrame;
    }

    auto KeyframeAnimationComponent::IsPlaying() const -> bool {
        return mPlaying;
    }

    auto KeyframeAnimationComponent::IsPreviewing() const -> bool {
        return mPreviewing;
    }

    auto KeyframeAnimationComponent::GetRestTransform() const -> const core::float4x4 & {
        return mRestTransform;
    }

    AnimatorComponent::AnimatorComponent( core::u64 ID )
        : mAnimatorID{ ID } {
    }

    auto AnimatorComponent::SetAnimatorID( core::u64 ID ) -> void {
        MKT_BEGIN_PROFILER();
        mAnimatorID = ID;
    }

    auto AnimatorComponent::GetAnimatorID() const -> core::u64 {
        MKT_BEGIN_PROFILER();
        return mAnimatorID;
    }

    auto AnimatorComponent::SetGoal( const AnimatorGoal &goal ) -> void {
        const auto found{ eastl::find_if( mGoals.begin(), mGoals.end(), [&goal]( const AnimatorGoal &other ) {
            return other.mName == goal.mName;
        } ) };

        if ( found == mGoals.end() ) {
            mGoals.push_back( goal );
        }
        else {
            *found = goal;
        }
    }

    auto AnimatorComponent::RemoveGoal( eastl::string_view name ) -> void {
        eastl::erase_if( mGoals, [name]( const AnimatorGoal &goal ) {
            return name == eastl::string_view{ goal.mName };
        } );
    }

    auto AnimatorComponent::SetRootMotion( bool moves ) -> void {
        mRootMotion = moves;
    }

    auto AnimatorComponent::HasRootMotion() const -> bool {
        return mRootMotion;
    }

    auto AnimatorComponent::GetGoals() const -> const eastl::vector<AnimatorGoal> & {
        return mGoals;
    }

    SkinnedMeshRenderer::SkinnedMeshRenderer( core::u64 ID )
        : mAnimatorID{ ID } {
    }

    auto SkinnedMeshRenderer::SetAnimatorID( core::u64 id ) -> void {
        mAnimatorID = id;
    }

    auto SkinnedMeshRenderer::GetAnimatorID() const -> core::u64 {
        return mAnimatorID;
    }
}// namespace mikoto::scene
