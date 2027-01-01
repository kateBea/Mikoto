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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <imgui.h>

#include <Animation/AnimationGraph.hh>
#include <Animation/AnimationWorld.hh>
#include <Assets/AssetRegistryService.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SequenceDetails.hh>
#include <Application/SequenceKeys.hh>
#include <Core/String.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <Math/Math.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Sequencer/SequenceRun.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::sequencer;

    static constexpr f32 kLongest{ 3600.0f };
    static constexpr float2 kSpeedBounds{ 0.0f, 4.0f };

    struct FrameRate {
        cstr mName{};
        Tick mFrameLength{};
    };

    // 23.976 is 24000 frames in 1001 seconds.
    static constexpr FrameRate kFrameRates[]{
        { "23.976", 1001 },
        { "24", 1000 },
        { "25", 960 },
        { "30", 800 },
        { "48", 500 },
        { "50", 480 },
        { "60", 400 },
        { "120", 200 },
    };

    static auto DrawTimeRow( const cstr key, Tick &time, const float2 &bounds, const cstr help = nullptr ) -> bool {
        auto seconds{ static_cast<f32>( ToSeconds( static_cast<f64>( time ) ) ) };

        if ( !DrawFloatRow( key, seconds, bounds, "%.3f s", true, help ) ) {
            return false;
        }

        time = ToTicks( static_cast<f64>( seconds ) );
        return true;
    }

    // One of the sequence's actors, or none.
    static auto DrawBindingRow( const cstr key, const SequenceDocument &document, SequenceID &binding ) -> bool {
        const auto *chosen{ document.FindBinding( binding ) };
        auto changed{ false };
        NextProperty( MKT_LOC( key ) );

        if ( ImGui::BeginCombo( string::Format( "##{}", key ).c_str(), chosen ? chosen->mName.c_str() : MKT_LOC( "seq_none" ).c_str() ) ) {
            for ( const auto &candidate: document.mBindings ) {
                if ( ImGui::Selectable( string::Format( "{}##{}", candidate.mName, candidate.mID ).c_str(), candidate.mID == binding ) ) {
                    binding = candidate.mID;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    // A name out of a list; one the list doesn't have can still stand there.
    static auto DrawNameRow( const cstr key, eastl::string &name, const eastl::vector<eastl::string> &names ) -> bool {
        auto changed{ false };
        NextProperty( MKT_LOC( key ) );

        if ( ImGui::BeginCombo( string::Format( "##{}", key ).c_str(), name.empty() ? MKT_LOC( "seq_none" ).c_str() : name.c_str() ) ) {
            for ( const auto &candidate: names ) {
                if ( ImGui::Selectable( candidate.c_str(), candidate == name ) ) {
                    name = candidate;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    static auto DrawFileRow( const cstr key, filesystem::Path &path, const cstr kind, const cstr extensions ) -> bool {
        NextProperty( MKT_LOC( key ) );
        const auto label{ path.IsEmpty() ? MKT_LOC( "seq_choose_file" ) : eastl::string{ path.GetFilename() } };

        if ( !ImGui::Button( string::Format( "{}###{}", label, key ).c_str(), { -1.0f, 0.0f } ) ) {
            return false;
        }

        if ( const auto chosen{ filesystem::OpenFileDialog( { { MKT_LOC( kind ).c_str(), extensions } } ) }; !chosen.IsEmpty() ) {
            path = chosen;
            return true;
        }

        return false;
    }

    static auto FindActor( const EditorState &state, const SequenceDocument &document, const SequenceID binding ) -> scene::Actor * {
        const auto *found{ document.FindBinding( binding ) };
        const auto *instance{ state.mSequencePreview.GetInstance() };

        if ( !found || !state.mActiveScene ) {
            return nullptr;
        }

        // Only the preview knows the actor it made from a prefab.
        return state.mActiveScene->FindByID( found->IsSpawned() && instance ? instance->GetActor( binding ) : found->mActor );
    }

    static auto FindAnimator( const EditorState &state, const SequenceDocument &document, const SequenceID binding ) -> const animation::Animator * {
        const auto *actor{ FindActor( state, document, binding ) };
        const auto *animated{ actor ? FindAnimated( *state.mActiveScene, static_cast<u64>( actor->GetComponent<scene::TagComponent>().GetGuid() ) ) : nullptr };

        return animated ? state.mActiveScene->GetAnimation().Find( animated->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) : nullptr;
    }

    // ---------------------------------------------------------------- The parts

    static auto DrawDocument( SequenceDocument &document ) -> bool {
        auto changed{ false };
        ImGui::SeparatorText( MKT_LOC( "seq_whole" ).c_str() );

        if ( !BeginPropertyTable( "Sequence" ) ) {
            return false;
        }

        NextProperty( MKT_LOC( "seq_frame_rate" ), MKT_LOC( "seq_frame_rate_help" ) );
        const auto rate{ eastl::find_if( std::begin( kFrameRates ), std::end( kFrameRates ), [&document]( const FrameRate &candidate ) { return candidate.mFrameLength == document.mFrameLength; } ) };

        if ( ImGui::BeginCombo( "##FrameRate", rate != std::end( kFrameRates ) ? rate->mName : "" ) ) {
            for ( const auto &candidate: kFrameRates ) {
                if ( ImGui::Selectable( candidate.mName, candidate.mFrameLength == document.mFrameLength ) ) {
                    document.mFrameLength = candidate.mFrameLength;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        changed |= DrawTimeRow( "seq_start", document.mRange.mStart, { -kLongest, kLongest } );
        changed |= DrawTimeRow( "seq_end", document.mRange.mEnd, { -kLongest, kLongest } );
        document.mRange.mEnd = eastl::max( document.mRange.mEnd, document.mRange.mStart + document.mFrameLength );
        ImGui::EndTable();
        return changed;
    }

    static auto DrawBinding( const EditorState &state, SequenceDocument &document, SequenceBinding &binding ) -> bool {
        auto changed{ false };
        ImGui::SeparatorText( binding.mName.c_str() );

        if ( BeginPropertyTable( "Binding" ) ) {
            changed |= DrawTextRow( "seq_role", binding.mName, "seq_role_help" );

            if ( binding.IsSpawned() ) {
                changed |= DrawFileRow( "seq_prefab", binding.mPrefab, "seq_prefab", "mktprefab" );
            }
            else {
                const auto *actor{ FindActor( state, document, binding.mID ) };
                NextProperty( MKT_LOC( "seq_actor" ) );
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( actor ? actor->GetComponent<scene::TagComponent>().GetTag().c_str() : MKT_LOC( "seq_actor_missing" ).c_str() );
            }

            ImGui::EndTable();
        }

        ImGui::BeginDisabled( binding.IsSpawned() || state.mSelectedEntityID == 0 || state.mSelectedEntityID == binding.mActor );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "seq_use_selected" ).c_str(), { -1.0f, 0.0f } ) ) {
            binding.mActor = state.mSelectedEntityID;
            changed = true;
        }

        ImGui::EndDisabled();
        return changed;
    }

    static auto DrawKeys( SequenceDocument &document, SequenceSelection &selection ) -> bool {
        const CurveKey *shown{};

        for ( const auto &track: document.mTracks ) {
            const auto &place{ selection.mKeys.front() };
            const auto *section{ track.FindSection( place.mSection ) };
            shown = section && place.mChannel < section->mCurves.size() ? section->mCurves[place.mChannel].FindKey( place.mTime ) : shown;
        }

        if ( !shown ) {
            return false;
        }

        auto key{ *shown };
        const auto before{ key };
        ImGui::SeparatorText( string::Format( fmt::runtime( MKT_LOC( "seq_keys" ).c_str() ), selection.mKeys.size() ).c_str() );

        if ( !BeginPropertyTable( "Keys" ) ) {
            return false;
        }

        ( void )DrawTimeRow( "seq_time", key.mTime, { -kLongest, kLongest } );
        NextProperty( MKT_LOC( "seq_value" ) );
        ImGui::InputDouble( "##Value", &key.mValue, 0.0, 0.0, "%.4f" );

        const auto combo{ []( const cstr name, auto &value, const eastl::span<const cstr> keys ) {
            NextProperty( MKT_LOC( name ) );

            if ( ImGui::BeginCombo( string::Format( "##{}", name ).c_str(), MKT_LOC( keys[static_cast<usize>( value )] ).c_str() ) ) {
                for ( usize index{}; index < keys.size(); ++index ) {
                    if ( ImGui::Selectable( MKT_LOC( keys[index] ).c_str(), index == static_cast<usize>( value ) ) ) {
                        value = static_cast<eastl::decay_t<decltype( value )>>( index );
                    }
                }

                ImGui::EndCombo();
            }
        } };
        static constexpr eastl::array<cstr, static_cast<usize>( CurveInterpolation::eCount )> kWays{ "seq_cubic", "seq_linear", "seq_constant" };
        static constexpr eastl::array<cstr, static_cast<usize>( CurveTangent::eCount )> kTangents{ "seq_tangent_auto", "seq_tangent_free", "seq_tangent_broken" };
        combo( "seq_interpolation", key.mInterpolation, kWays );

        if ( key.mInterpolation == CurveInterpolation::eCubic ) {
            combo( "seq_tangents", key.mTangent, kTangents );
        }

        ImGui::EndTable();

        if ( key == before ) {
            return false;
        }

        // Every selected key moves by as much, and takes the rest as it is.
        EditKeys( document, selection, [&]( CurveKey &edited ) {
            edited.mTime += key.mTime - before.mTime;
            edited.mValue = selection.mKeys.size() == 1 ? key.mValue : edited.mValue + ( key.mValue - before.mValue );

            if ( key.mInterpolation != before.mInterpolation || key.mTangent != before.mTangent ) {
                edited.mInterpolation = key.mInterpolation;
                edited.mTangent = key.mTangent;
            }
        } );

        return true;
    }

    /** What is done to all selected keys at once. */
    static auto DrawKeyTools( SequenceDocument &document, SequenceSelection &selection ) -> bool {
        auto changed{ false };

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "seq_flatten" ).c_str(), { -1.0f, 0.0f } ) ) {
            EditKeys( document, selection, []( CurveKey &key ) {
                key.mInterpolation = CurveInterpolation::eCubic;
                key.mTangent = CurveTangent::eFree;
                key.mArrive = 0.0;
                key.mLeave = 0.0;
            } );
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_flatten_help" ).c_str() );

        if ( selection.mKeys.size() < 2 || !BeginPropertyTable( "KeyTools" ) ) {
            return changed;
        }

        // Typed in, done, and back to 1.
        const auto factor{ []( const cstr key ) -> eastl::optional<f64> {
            auto value{ 1.0 };
            NextProperty( MKT_LOC( key ) );
            const auto entered{ ImGui::InputDouble( string::Format( "##{}", key ).c_str(), &value, 0.0, 0.0, "x %.3f", ImGuiInputTextFlags_EnterReturnsTrue ) };
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_stretch_help" ).c_str() );
            return entered && value != 1.0 ? eastl::optional{ value } : eastl::nullopt;
        } };

        if ( const auto stretch{ factor( "seq_stretch_time" ) }; stretch && *stretch > 0.0 ) {
            auto first{ selection.mKeys.front().mTime };

            for ( const auto &place: selection.mKeys ) {
                first = eastl::min( first, place.mTime );
            }

            EditKeys( document, selection, [&]( CurveKey &key ) {
                key.mTime = first + static_cast<Tick>( std::llround( static_cast<f64>( key.mTime - first ) * *stretch ) );
                key.mArrive /= *stretch;
                key.mLeave /= *stretch;
            } );
            changed = true;
        }

        if ( const auto stretch{ factor( "seq_stretch_values" ) } ) {
            EditKeys( document, selection, [&]( CurveKey &key ) {
                key.mValue *= *stretch;
                key.mArrive *= *stretch;
                key.mLeave *= *stretch;
            } );
            changed = true;
        }

        ImGui::EndTable();
        return changed;
    }

    static auto DrawTrack( SequenceTrack &track ) -> bool {
        auto changed{ false };
        ImGui::SeparatorText( GetTrackLabel( track ).c_str() );

        if ( BeginPropertyTable( "Track" ) ) {
            changed |= DrawSwitchRow( "seq_mute", track.mMuted );

            if ( track.mType == SequenceTrackType::eTransform ) {
                changed |= DrawSwitchRow( "seq_shortest_turn", track.mShortestTurn, "seq_shortest_turn_help" );
            }

            ImGui::EndTable();
        }

        return changed;
    }

    static auto DrawEvent( SequenceTrack &track, const usize index ) -> bool {
        auto changed{ false };

        if ( index < track.mEvents.size() && BeginPropertyTable( "Event" ) ) {
            changed |= DrawTextRow( "seq_event_name", track.mEvents[index].mName, "seq_event_name_help" );
            changed |= DrawTimeRow( "seq_time", track.mEvents[index].mTime, { -kLongest, kLongest } );
            ImGui::EndTable();
        }

        return changed;
    }

    // Keys the offset an actor has now from what holds it.
    static auto KeepPlace( const EditorState &state, const SequenceDocument &document, const SequenceTrack &track, SequenceSection &section ) -> bool {
        const auto *holder{ FindActor( state, document, section.mTarget ) };
        const auto *actor{ FindActor( state, document, track.mBinding ) };

        if ( !holder || !actor ) {
            return false;
        }

        const auto held{ GetHolderPose( *state.mActiveScene, *holder, section.mName ) };
        const auto now{ GetHolderPose( *state.mActiveScene, *actor, {} ) };
        const auto back{ glm::inverse( held.mRotation ) };
        const auto offset{ back * float3{ now.mPosition - held.mPosition } };
        const auto degrees{ math::EntityRotationDegrees( glm::mat4_cast( back * now.mRotation ) ) };

        for ( glm::length_t axis{}; axis < 3; ++axis ) {
            section.mCurves[kPositionChannel + static_cast<usize>( axis )].SetKeys( { { .mTime = section.mRange.mStart, .mValue = static_cast<f64>( offset[axis] ) } } );
            section.mCurves[kRotationChannel + static_cast<usize>( axis )].SetKeys( { { .mTime = section.mRange.mStart, .mValue = static_cast<f64>( degrees[axis] ) } } );
        }

        return true;
    }

    static auto DrawSection( const EditorState &state, const SequenceDocument &document, const SequenceTrack &track, SequenceSection &section ) -> bool {
        const auto type{ track.mType };
        auto changed{ false };
        ImGui::SeparatorText( MKT_LOC( "seq_section" ).c_str() );

        if ( !BeginPropertyTable( "Section" ) ) {
            return false;
        }

        switch ( type ) {
            case SequenceTrackType::eAnimation: {
                eastl::vector<eastl::string> names{};

                if ( const auto *animator{ FindAnimator( state, document, track.mBinding ) } ) {
                    for ( const auto &[name, clip]: animator->GetAnimationList() ) {
                        names.push_back( name );
                    }

                    // The model its graph was made with lends its clips.
                    const auto graph{ animation::AnimationGraph::Load( animator->GetGraphPath() ) };
                    const auto library{ graph && !graph->mModel.IsEmpty() ? asset::AssetRegistryService::Get()->LoadNow<asset::Model>( graph->mModel ).Get() : asset::ModelHandle{} };

                    if ( library ) {
                        for ( const auto &[name, clip]: library->GetAnimations() ) {
                            names.push_back( name );
                        }
                    }
                }

                eastl::sort( names.begin(), names.end() );
                names.erase( eastl::unique( names.begin(), names.end() ), names.end() );

                if ( DrawNameRow( "seq_clip", section.mName, names ) ) {
                    section.mPath = {};
                    changed = true;
                }

                if ( DrawFileRow( "seq_clip_file", section.mPath, "seq_clip", "mktanim" ) ) {
                    section.mName = section.mPath.GetStem();
                    changed = true;
                }

                changed |= DrawSwitchRow( "seq_root_motion", section.mRootMotion, "seq_root_motion_help" );
                break;
            }
            case SequenceTrackType::eGoal: {
                eastl::vector<eastl::string> names{};
                const auto *animator{ FindAnimator( state, document, track.mBinding ) };

                if ( const auto *rig{ animator ? animator->GetRig() : nullptr } ) {
                    for ( const auto &goal: rig->GetRig()->mGoals ) {
                        names.push_back( goal.mName );
                    }
                }

                changed |= DrawNameRow( "seq_goal", section.mName, names );
                changed |= DrawBindingRow( "seq_target", document, section.mTarget );
                break;
            }
            case SequenceTrackType::eAttach:
                changed |= DrawBindingRow( "seq_holder", document, section.mTarget );
                changed |= DrawTextRow( "seq_joint", section.mName, "seq_joint_help" );
                break;
            case SequenceTrackType::eAudio: changed |= DrawFileRow( "seq_sound", section.mPath, "seq_sound", "wav,mp3,ogg,flac" ); break;
            case SequenceTrackType::eSequence: changed |= DrawFileRow( "seq_whole", section.mPath, "seq_whole", SequenceDocument::kExtension + 1 ); break;
            case SequenceTrackType::eCamera: changed |= DrawBindingRow( "seq_track_camera", document, section.mTarget ); break;
            case SequenceTrackType::eSubtitle: changed |= DrawTextRow( "seq_text", section.mName ); break;
            case SequenceTrackType::eFade:
                NextProperty( MKT_LOC( "seq_color" ) );
                changed |= ImGui::ColorEdit4( "##Color", &section.mColor.x );
                break;
            default: break;
        }

        auto length{ section.mRange.GetLength() };
        auto start{ section.mRange.mStart };

        if ( DrawTimeRow( "seq_start", start, { -kLongest, kLongest } ) ) {
            for ( auto &curve: section.mCurves ) {
                curve.Move( start - section.mRange.mStart );
            }

            section.mRange = { start, start + length };
            changed = true;
        }

        if ( DrawTimeRow( "seq_length", length, { 0.0f, kLongest } ) ) {
            section.mRange.mEnd = section.mRange.mStart + eastl::max( length, document.mFrameLength );
            changed = true;
        }

        // Where it switches, there is nothing to ease.
        if ( type != SequenceTrackType::eActive && type != SequenceTrackType::ePlay && type != SequenceTrackType::eSequence ) {
            changed |= DrawTimeRow( "seq_ease_in", section.mEaseIn, { 0.0f, kLongest }, "seq_ease_help" );
            changed |= DrawTimeRow( "seq_ease_out", section.mEaseOut, { 0.0f, kLongest }, "seq_ease_help" );
        }

        if ( HasClips( type ) ) {
            changed |= DrawTimeRow( "seq_offset", section.mOffset, { 0.0f, kLongest }, "seq_offset_help" );
        }

        if ( HasClips( type ) && type != SequenceTrackType::ePlay ) {
            changed |= DrawFloatRow( "seq_speed", section.mSpeed, kSpeedBounds, "%.2f", true );
            changed |= DrawSwitchRow( "seq_loops", section.mLoops );
        }

        if ( type == SequenceTrackType::eTransform || type == SequenceTrackType::eProperty || type == SequenceTrackType::eMorph || type == SequenceTrackType::eActive || type == SequenceTrackType::eAttach || type == SequenceTrackType::eAnimation ||
             type == SequenceTrackType::eSequence ) {
            changed |= DrawSwitchRow( "seq_keeps", section.mKeeps, "seq_keeps_help" );
        }

        ImGui::EndTable();

        if ( type == SequenceTrackType::eAttach ) {
            ImGui::BeginDisabled( section.mTarget == 0 );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "seq_keep_place" ).c_str(), { -1.0f, 0.0f } ) ) {
                changed |= KeepPlace( state, document, track, section );
            }

            ImGui::EndDisabled();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_keep_place_help" ).c_str() );
        }

        return changed;
    }

    auto DrawSequenceDetails( EditorState &state, SequenceDocument &document, SequenceSelection &selection ) -> bool {
        auto changed{ false };

        if ( selection.mMarker && *selection.mMarker < document.mMarkers.size() ) {
            auto &marker{ document.mMarkers[*selection.mMarker] };
            ImGui::SeparatorText( MKT_LOC( "seq_marker" ).c_str() );

            if ( BeginPropertyTable( "Marker" ) ) {
                changed |= DrawTextRow( "seq_marker_name", marker.mName, "seq_marker_help" );
                changed |= DrawTimeRow( "seq_time", marker.mTime, { -kLongest, kLongest } );
                ImGui::EndTable();
            }

            return changed;
        }

        if ( !selection.mKeys.empty() ) {
            changed |= DrawKeys( document, selection );
            changed |= DrawKeyTools( document, selection );
        }

        auto *track{ document.FindTrack( selection.mTrack ) };

        if ( !track ) {
            auto *binding{ document.FindBinding( selection.mBinding ) };
            return ( binding ? DrawBinding( state, document, *binding ) : DrawDocument( document ) ) || changed;
        }

        changed |= DrawTrack( *track );

        if ( selection.mEvent ) {
            changed |= DrawEvent( *track, *selection.mEvent );
        }

        if ( auto *section{ track->FindSection( selection.mSection ) } ) {
            if ( DrawSection( state, document, *track, *section ) ) {
                ArrangeSections( *track );
                changed = true;
            }
        }

        return changed;
    }

}// namespace mikoto::editor
