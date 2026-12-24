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

#include <Audio/AudioListener.hh>
#include <Audio/AudioSource.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/AudioListenerView.hh>

#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    static constexpr core::f32 kMinDirectionLength{ 0.001f };

    // A listener's own directions, in meters and in the colors of their axes.
    static constexpr core::f32 kForwardLength{ 1.0f };
    static constexpr core::f32 kSideLength{ 0.5f };
    static constexpr core::float4 kForwardColor{ 0.3f, 0.55f, 1.0f, 1.0f };
    static constexpr core::float4 kUpColor{ 0.35f, 0.9f, 0.35f, 1.0f };
    static constexpr core::float4 kRightColor{ 1.0f, 0.35f, 0.3f, 1.0f };
    static constexpr core::float4 kVelocityColor{ 1.0f, 0.8f, 0.25f, 1.0f };
    static constexpr core::float4 kSilentColor{ 0.5f, 0.5f, 0.5f, 1.0f };

    // The velocity arrow is as long as the way covered in this time.
    static constexpr core::f32 kVelocitySeconds{ 0.25f };
    static constexpr core::f32 kMaxVelocityLength{ 5.0f };

    // The line to a sound goes from quiet to loud in decibels, as ears do.
    static constexpr core::f32 kQuietDecibels{ -60.0f };
    static constexpr core::f32 kDecibelsPerDoubling{ 6.02f };
    static constexpr core::f32 kMinGain{ 0.0001f };
    static constexpr core::float4 kQuietColor{ 0.2f, 0.12f, 0.25f, 1.0f };
    static constexpr core::float4 kLoudColor{ 1.0f, 0.45f, 0.95f, 1.0f };

    // Sounds without a place in the world reach every listener alike, so they have no line.
    static auto GatherHeardSounds( const entt::registry &registry, const audio::AudioListener &listener, AudioListenerView &view ) -> void {
        for ( const auto [entity, tag, voice]: registry.view<scene::TagComponent, scene::AudioVoice>().each() ) {
            const auto source{ voice.GetSource() };

            if ( source.IsEmpty() || !source->IsPlaying() || !source->IsSpatialized() || source->GetListenerIndex() != listener.GetIndex() ) {
                continue;
            }

            const auto gain{ source->GetSettings().GetGain( glm::distance( view.mPosition, source->GetPosition() ) ) };
            const auto decibels{ kDecibelsPerDoubling * glm::log2( glm::max( gain, kMinGain ) ) };
            const auto loudness{ glm::clamp( 1.0f - decibels / kQuietDecibels, 0.0f, 1.0f ) };

            view.mSounds.push_back( {
                .mActorID = tag.GetGuid(),
                .mPosition = source->GetPosition(),
                .mDecibels = decibels,
                .mColor = glm::mix( kQuietColor, kLoudColor, loudness ),
            } );
        }
    }

    auto GetAudioListenerViews( const scene::World &world, const bool showAll, const core::u64 selectedActor ) -> eastl::vector<AudioListenerView> {
        const auto &registry{ world.GetRegistry() };
        eastl::vector<AudioListenerView> views{};

        for ( const auto [entity, tag, transform, component]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::AudioListenerComponent>().each() ) {
            if ( !tag.IsActive() || ( !showAll && tag.GetGuid() != selectedActor ) ) {
                continue;
            }

            const auto *slot{ registry.try_get<scene::AudioListenerSlot>( entity ) };
            const auto *listener{ slot ? slot->GetListener() : nullptr };
            auto pose{ component.GetListeningPose( transform.GetWorldTransform(), world.GetOrigin() ) };

            // What the device got, once it has a slot: orthogonal, and with the velocity it measured.
            if ( listener ) {
                pose = {
                    .mPosition = listener->GetPosition(),
                    .mForward = listener->GetForward(),
                    .mUp = listener->GetUp(),
                    .mVelocity = listener->GetVelocity(),
                };
            }

            const bool hears{ listener && component.IsEnabled() };

            AudioListenerView view{
                .mPosition = pose.mPosition,
                .mSpeed = hears ? glm::length( pose.mVelocity ) : 0.0f,
            };

            const auto addArrow = [&]( const AudioListenerArrowType type, const core::float3 &vector, const core::f32 length, const core::float4 &color ) {
                const auto size{ glm::length( vector ) };

                if ( size > kMinDirectionLength && length > kMinDirectionLength ) {
                    view.mArrows.push_back( {
                        .mType = type,
                        .mVector = vector * ( length / size ),
                        .mColor = hears ? color : kSilentColor,
                    } );
                }
            };

            addArrow( AudioListenerArrowType::eForward, pose.mForward, kForwardLength, kForwardColor );
            addArrow( AudioListenerArrowType::eUp, pose.mUp, kSideLength, kUpColor );
            addArrow( AudioListenerArrowType::eRight, glm::cross( pose.mForward, pose.mUp ), kSideLength, kRightColor );
            addArrow( AudioListenerArrowType::eVelocity, pose.mVelocity, glm::min( view.mSpeed * kVelocitySeconds, kMaxVelocityLength ), kVelocityColor );

            if ( hears ) {
                GatherHeardSounds( registry, *listener, view );
            }

            views.push_back( eastl::move( view ) );
        }

        return views;
    }
}// namespace mikoto::renderer
