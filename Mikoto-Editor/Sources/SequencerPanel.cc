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

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <imgui.h>

#include <Animation/AnimationDocument.hh>
#include <Animation/AnimationWorld.hh>
#include <Application/AnimationAssignment.hh>
#include <Application/BehaviourFieldsEditor.hh>
#include <Application/EditorState.hh>
#include <Application/MorphInspector.hh>
#include <Application/SequenceDetails.hh>
#include <Application/SequenceKeyMenu.hh>
#include <Application/SequencePlayerInspector.hh>
#include <Assets/AssetRegistryService.hh>
#include <Audio/AudioService.hh>
#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>
#include <Panels/HierarchyPanel.hh>
#include <Panels/SequencerPanel.hh>
#include <Scene/Component.hh>
#include <Scene/Systems/MorphSystem.hh>
#include <Scene/World.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Sequencer/SequencePlayerSystem.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::sequencer;

    // A new section is this long; a clip is cut or stretched from there.
    static constexpr Tick kNewSection{ kTicksPerSecond * 2 };
    // Less than this is rounding, not someone's hand.
    static constexpr f64 kMovedDistance{ 1.0e-5 };
    static constexpr f32 kMovedValue{ 1.0e-5f };

    static auto GetExtension() -> cstr {
        // Without its dot, as file dialogs want it.
        return SequenceDocument::kExtension + 1;
    }

    static auto Label( const cstr key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key );
    }

    static auto GetId( const scene::Actor &actor ) -> u64 {
        return static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() );
    }

    SequencerPanel::SequencerPanel( const SequencerPanelCreateInfo &info )
        : Panel{ "Sequencer", "Panel", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MDI_FILMSTRIP, mPanelName );
    }

    // ---------------------------------------------------------------- The document

    auto SequencerPanel::Changed() -> void {
        mUnsaved = true;
        SequenceDocument::Preview( mPath, mDocument );
    }

    auto SequencerPanel::Open( const filesystem::Path &path ) -> void {
        const auto document{ SequenceDocument::Load( path ) };

        if ( !document ) {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_open" ).c_str() ), path.GetC_Str() );
            return;
        }

        mDocument = *document;
        mPath = path;
        mUnsaved = false;
        mMessage.clear();
        mTimeline.Reset();
        mTime = static_cast<f64>( mDocument.mRange.mStart );
        mState->mSequencePreview.SetSequence( path );
    }

    auto SequencerPanel::RequestOpen( const filesystem::Path &path ) -> void {
        if ( path == mPath ) {
            return;
        }

        if ( mUnsaved ) {
            mPendingPath = path;
            mAsksToDiscard = true;
        }
        else {
            Open( path );
        }
    }

    auto SequencerPanel::New() -> void {
        const auto name{ string::Format( "Sequence{}", SequenceDocument::kExtension ) };
        const auto path{ filesystem::SaveFileDialog( name.c_str(), { { MKT_LOC( "seq_whole" ).c_str(), GetExtension() } } ) };

        if ( path.IsEmpty() ) {
            return;
        }

        if ( !SequenceDocument{}.Save( path ) ) {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_save" ).c_str() ), path.GetC_Str() );
            return;
        }

        SequenceDocument::Reload( path );
        RequestOpen( path );
    }

    auto SequencerPanel::Save() -> void {
        if ( mDocument.Save( mPath ) ) {
            mUnsaved = false;
            mMessage.clear();
        }
        else {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_save" ).c_str() ), mPath.GetC_Str() );
        }
    }

    auto SequencerPanel::PushUndo( UndoState before, UndoState after ) -> void {
        const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = eastl::string{ after.mPath.GetPath() } };
        usize memory{};

        for ( const auto &track: after.mDocument.mTracks ) {
            for ( const auto &section: track.mSections ) {
                for ( const auto &curve: section.mCurves ) {
                    memory += 2 * curve.GetKeys().size() * sizeof( CurveKey );
                }
            }
        }

        mState->mUndo.Push( *mState, MKT_LOC( "seq_undo" ),
            eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                [this]( EditorState &, const UndoState &state ) { ApplyUndoState( state ); }, memory ) );
    }

    auto SequencerPanel::ApplyUndoState( const UndoState &state ) -> void {
        // The panel holds one sequence: another file's unsaved changes are never dropped.
        if ( !( state.mPath == mPath ) && mUnsaved ) {
            MKT_THROW_RUNTIME_ERROR( "The Sequencer has unsaved changes to another file." );
        }

        if ( !( state.mPath == mPath ) ) {
            mTimeline.Reset();
            mState->mSequencePreview.SetSequence( state.mPath );
        }

        mDocument = state.mDocument;
        mPath = state.mPath;
        mPanelIsVisible = true;
        mTimeline.GetSelection().mKeys.clear();
        Changed();
    }

    auto SequencerPanel::DrawDiscardPrompt() -> void {
        const auto title{ Label( "anim_discard_title" ) };

        if ( eastl::exchange( mAsksToDiscard, false ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            return;
        }

        ImGui::TextUnformatted( MKT_LOC( "anim_discard_text" ).c_str() );
        const auto open{ [this] {
            ImGui::CloseCurrentPopup();
            Open( eastl::exchange( mPendingPath, {} ) );
        } };

        if ( ImGui::Button( Label( "anim_save_and_open" ).c_str() ) ) {
            Save();
            open();
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_discard" ).c_str() ) ) {
            // Whoever plays it sees the file again.
            SequenceDocument::Reload( mPath );
            open();
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_cancel" ).c_str() ) ) {
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
    }

    // ---------------------------------------------------------------- Time

    auto SequencerPanel::FindRunning() const -> SequenceInstance * {
        auto *world{ mState->mActiveScene };

        if ( !world || !world->IsPlaying() ) {
            return nullptr;
        }

        for ( auto &[actor, player]: SequencePlayers::Get( *world ).mPlayers ) {
            if ( player.mInstance && animation::GetDocumentKey( scripting::ProjectScripts::Resolve( player.mPath ) ) == animation::GetDocumentKey( mPath ) ) {
                return player.mInstance.get();
            }
        }

        return nullptr;
    }

    auto SequencerPanel::GetTime() const -> f64 {
        const auto *running{ FindRunning() };
        return running ? running->GetTime() : mTime;
    }

    auto SequencerPanel::GetFrameTime() const -> Tick {
        return mDocument.SnapToFrame( static_cast<Tick>( std::llround( mTime ) ) );
    }

    auto SequencerPanel::SetTime( const f64 time ) -> void {
        if ( auto *running{ FindRunning() } ) {
            running->SetTime( time );
            return;
        }

        mTime = time;
        mState->mSequencePreview.Pause();

        if ( mState->mActiveScene ) {
            mState->mSequencePreview.Show( *mState->mActiveScene, time );
        }
    }

    auto SequencerPanel::TogglePlay() -> void {
        auto &preview{ mState->mSequencePreview };

        if ( auto *running{ FindRunning() } ) {
            running->IsPlaying() ? running->Pause() : running->Play();
            return;
        }

        if ( preview.IsPlaying() ) {
            preview.Pause();
        }
        else if ( mState->mActiveScene ) {
            preview.Show( *mState->mActiveScene, mTime );
            preview.Play( *mState->mActiveScene, mLoops );
        }
    }

    auto SequencerPanel::StepKey( const i32 way ) -> void {
        const auto &selection{ mTimeline.GetSelection() };
        eastl::optional<Tick> next{};
        const auto now{ static_cast<Tick>( std::llround( mTime ) ) };

        const auto offer{ [&]( const Tick time ) {
            if ( ( way > 0 && time > now && ( !next || time < *next ) ) || ( way < 0 && time < now && ( !next || time > *next ) ) ) {
                next = time;
            }
        } };

        for ( const auto &track: mDocument.mTracks ) {
            if ( selection.mTrack != 0 && track.mID != selection.mTrack ) {
                continue;
            }

            for ( const auto &event: track.mEvents ) {
                offer( event.mTime );
            }

            for ( const auto &section: track.mSections ) {
                for ( const auto &curve: section.mCurves ) {
                    for ( const auto &key: curve.GetKeys() ) {
                        offer( key.mTime );
                    }
                }
            }
        }

        SetTime( static_cast<f64>( next.value_or( way > 0 ? mDocument.mRange.mEnd : mDocument.mRange.mStart ) ) );
    }

    // ---------------------------------------------------------------- Actors, tracks and keys

    auto SequencerPanel::FindActor( const SequenceID binding ) const -> scene::Actor * {
        const auto *found{ mDocument.FindBinding( binding ) };
        const auto *instance{ mState->mSequencePreview.GetInstance() };

        if ( !found || !mState->mActiveScene ) {
            return nullptr;
        }

        return mState->mActiveScene->FindByID( found->IsSpawned() && instance ? instance->GetActor( binding ) : found->mActor );
    }

    auto SequencerPanel::AddActor( const u64 id ) -> void {
        if ( const auto *actor{ mState->mActiveScene ? mState->mActiveScene->FindByID( id ) : nullptr } ) {
            mTimeline.GetSelection().Clear();
            mTimeline.GetSelection().mBinding = BindActor( mDocument, *actor );
        }
    }

    auto SequencerPanel::AddTrack( const SequenceTrackType type, const SequenceID binding ) -> void {
        auto &track{ mDocument.AddTrack( type, binding ) };
        auto &selection{ mTimeline.GetSelection() };
        selection.Clear();
        selection.mBinding = binding;
        selection.mTrack = track.mID;

        if ( type != SequenceTrackType::eEvent ) {
            KeyTrack( track );
        }
    }

    // How long what is in the file plays; 0 when it can't tell.
    static auto GetFileLength( const SequenceTrackType type, const filesystem::Path &file ) -> Tick {
        if ( type == SequenceTrackType::eSequence ) {
            const auto document{ SequenceDocument::Load( file ) };
            return document ? document->mRange.GetLength() : Tick{};
        }

        if ( type == SequenceTrackType::eAnimation ) {
            const auto clip{ asset::AssetRegistryService::Get()->LoadNow<asset::Animation>( file ).Get() };
            return clip && clip->GetResource() ? ToTicks( static_cast<f64>( clip->GetResource()->GetDuration() ) ) : Tick{};
        }

        auto *service{ audio::AudioService::GetPtr() };
        const auto source{ service && service->GetDevice() ? service->GetDevice()->CreateSource( file ) : audio::AudioSourceHandle{} };
        return source ? ToTicks( static_cast<f64>( source->GetAudioDuration() ) ) : Tick{};
    }

    auto SequencerPanel::AddFile( const SequenceTrackType type, const filesystem::Path &file, const Tick time ) -> void {
        auto &selection{ mTimeline.GetSelection() };
        // A clip needs a character: the one whose track or name is selected.
        const auto binding{ type == SequenceTrackType::eAnimation ? selection.mBinding : SequenceID{} };

        if ( type == SequenceTrackType::eAnimation && binding == 0 ) {
            mMessage = MKT_LOC( "seq_drop_needs_actor" );
            return;
        }

        const auto length{ GetFileLength( type, file ) };
        auto *track{ mDocument.FindTrack( type, binding ) };

        if ( !track ) {
            track = &mDocument.AddTrack( type, binding );
        }

        const auto id{ track->mID };
        auto &section{ mDocument.AddSection( *track, { time, time + ( length > 0 ? length : kNewSection ) } ) };
        section.mPath = file;
        section.mName = type == SequenceTrackType::eAnimation ? eastl::string{ file.GetStem() } : eastl::string{};
        const auto sectionID{ section.mID };
        ArrangeSections( *track );
        selection.Clear();
        selection.mBinding = binding;
        selection.mTrack = id;
        selection.mSection = sectionID;
        mMessage.clear();
    }

    auto SequencerPanel::TakeDrop() -> bool {
        if ( !ImGui::BeginDragDropTarget() ) {
            return false;
        }

        auto taken{ false };
        const auto time{ eastl::max( mDocument.SnapToFrame( static_cast<Tick>( std::llround( mTimeline.GetView().ToTime( ImGui::GetMousePos().x ) ) ) ), mDocument.mRange.mStart ) };
        static constexpr eastl::pair<cstr, SequenceTrackType> kFiles[]{
            { kAudioDragPayload, SequenceTrackType::eAudio },
            { kAnimationDragPayload, SequenceTrackType::eAnimation },
            { kSequenceDragPayload, SequenceTrackType::eSequence },
        };

        for ( const auto &[payloadType, type]: kFiles ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( payloadType ) }; payload && payload->DataSize > 1 ) {
                AddFile( type, filesystem::Path{ static_cast<const char *>( payload->Data ) }, time );
                taken = true;
            }
        }

        if ( const auto *payload{ ImGui::AcceptDragDropPayload( kEntityDragPayload ) }; payload && payload->DataSize == sizeof( u64 ) ) {
            const auto id{ *static_cast<const u64 *>( payload->Data ) };
            const auto *actor{ mState->mActiveScene ? mState->mActiveScene->FindByID( id ) : nullptr };

            if ( actor && actor->HasComponent<scene::CameraComponent>() ) {
                // From here on it is the one that is shown.
                const auto target{ BindActor( mDocument, *actor ) };
                auto *track{ mDocument.FindTrack( SequenceTrackType::eCamera, 0 ) };

                if ( !track ) {
                    track = &mDocument.AddTrack( SequenceTrackType::eCamera, 0 );
                }

                mDocument.AddSection( *track, { time, time + kNewSection } ).mTarget = target;
                ArrangeSections( *track );
            }
            else if ( actor ) {
                AddActor( id );
            }

            taken = true;
        }

        ImGui::EndDragDropTarget();
        return taken;
    }

    auto SequencerPanel::KeyTrack( SequenceTrack &track ) -> void {
        const auto time{ GetFrameTime() };
        auto *actor{ FindActor( track.mBinding ) };

        if ( track.mType == SequenceTrackType::eTransform ) {
            if ( actor ) {
                KeyTransform( mDocument, track.mBinding, *actor, time, {} );
            }

            return;
        }

        if ( track.mType == SequenceTrackType::eProperty ) {
            const auto *property{ scripting::api::FindAnimatableProperty( track.mProperty ) };

            if ( actor && property ) {
                ( void )KeyProperty( mDocument, track.mBinding, *mState->mActiveScene, *actor, *property, time );
            }

            return;
        }

        if ( track.mType == SequenceTrackType::eMorph ) {
            if ( const auto *morphed{ actor ? FindMorphed( *mState->mActiveScene, GetId( *actor ) ) : nullptr } ) {
                KeyMorph( mDocument, track.mBinding, *mState->mActiveScene, *morphed, eastl::string{ track.mProperty }, time );
            }

            return;
        }

        auto &selection{ mTimeline.GetSelection() };

        if ( track.mType == SequenceTrackType::eEvent ) {
            track.mEvents.push_back( { .mTime = time, .mName = MKT_LOC( "seq_new_event" ) } );
            selection.Clear();
            selection.mTrack = track.mID;
            selection.mEvent = track.mEvents.size() - 1;
            return;
        }

        auto &section{ mDocument.AddSection( track, { time, time + kNewSection } ) };
        selection.mTrack = track.mID;
        selection.mSection = section.mID;

        if ( track.mType == SequenceTrackType::eSlowMotion ) {
            KeySection( track, section, time );
        }

        // A camera that is selected is most likely the one to cut to.
        if ( const auto *chosen{ mState->mSelectedEntity }; track.mType == SequenceTrackType::eCamera && chosen && chosen->HasComponent<scene::CameraComponent>() ) {
            const auto id{ section.mID };
            const auto target{ BindActor( mDocument, *chosen ) };
            track.FindSection( id )->mTarget = target;
        }

        ArrangeSections( track );
    }

    auto SequencerPanel::KeySelected() -> void {
        for ( const auto id: mState->mSelectedEntityIDs ) {
            if ( const auto *actor{ mState->mActiveScene ? mState->mActiveScene->FindByID( id ) : nullptr } ) {
                KeyTransform( mDocument, BindActor( mDocument, *actor ), *actor, GetFrameTime(), {} );
            }
        }

        Changed();
    }

    auto SequencerPanel::AnswerKeyRequest() -> void {
        const auto request{ mState->mSequenceKey.Take() };
        auto *actor{ request && mState->mActiveScene && !mState->mActiveScene->IsPlaying() ? mState->mActiveScene->FindByID( request->mActor ) : nullptr };

        if ( !actor || mPath.IsEmpty() ) {
            return;
        }

        UndoState before{ .mPath = mPath, .mDocument = mDocument };
        const auto binding{ BindActor( mDocument, *actor ) };

        if ( request->mProperty.empty() ) {
            KeyTransform( mDocument, binding, *actor, GetFrameTime(), request->mParts );
        }
        else if ( const auto *property{ scripting::api::FindAnimatableProperty( request->mProperty ) } ) {
            ( void )KeyProperty( mDocument, binding, *mState->mActiveScene, *actor, *property, GetFrameTime() );
        }

        Changed();
        PushUndo( eastl::move( before ), { .mPath = mPath, .mDocument = mDocument } );
    }

    auto SequencerPanel::UpdateAutoKeys() -> void {
        const auto &preview{ mState->mSequencePreview };
        const auto *instance{ preview.IsShown() && !preview.IsPlaying() ? preview.GetInstance() : nullptr };

        // One step of undo for a whole drag, when it is over.
        if ( mBeforeAutoKey && !ImGui::IsAnyMouseDown() && !ImGui::IsAnyItemActive() ) {
            PushUndo( eastl::move( *mBeforeAutoKey ), { .mPath = mPath, .mDocument = mDocument } );
            mBeforeAutoKey.reset();
        }

        if ( !mAutoKey || !instance || !mState->mActiveScene ) {
            return;
        }

        auto changed{ false };
        const auto start{ [&] {
            if ( !mBeforeAutoKey ) {
                mBeforeAutoKey = UndoState{ .mPath = mPath, .mDocument = mDocument };
            }

            changed = true;
        } };

        for ( usize index{}; index < mDocument.mTracks.size(); ++index ) {
            const auto type{ mDocument.mTracks[index].mType };
            const auto binding{ mDocument.mTracks[index].mBinding };
            auto *actor{ mDocument.mTracks[index].mMuted ? nullptr : FindActor( binding ) };

            if ( !actor ) {
                continue;
            }

            if ( type == SequenceTrackType::eTransform ) {
                const auto *shown{ instance->GetValues().FindTransform( GetId( *actor ) ) };

                if ( !shown ) {
                    continue;
                }

                const auto &transform{ actor->GetComponent<scene::TransformComponent>() };
                const TransformParts moved{
                    .mPosition = glm::distance( transform.GetTranslation(), shown->mPosition ) > kMovedDistance,
                    .mRotation = std::abs( glm::dot( transform.GetRotationQuat(), shown->mRotation ) ) < 1.0f - kMovedValue,
                    .mScale = glm::distance( transform.GetScale(), shown->mScale ) > kMovedValue,
                };

                if ( moved.IsAny() ) {
                    start();
                    KeyTransform( mDocument, binding, *actor, GetFrameTime(), moved );
                }
            }
            else if ( type == SequenceTrackType::eMorph ) {
                const auto target{ mDocument.mTracks[index].mProperty };
                const auto *morphed{ FindMorphed( *mState->mActiveScene, GetId( *actor ) ) };
                const auto *shown{ morphed ? instance->GetValues().FindMorph( GetId( *morphed ), target ) : nullptr };
                const auto *weight{ morphed ? morphed->GetComponent<scene::MorphTargetsComponent>().FindWeight( target ) : nullptr };

                if ( shown && weight && std::abs( *weight - *shown ) > kMovedValue ) {
                    start();
                    KeyMorph( mDocument, binding, *mState->mActiveScene, *morphed, target, GetFrameTime() );
                }
            }
            else if ( const auto *property{ type == SequenceTrackType::eProperty ? scripting::api::FindAnimatableProperty( mDocument.mTracks[index].mProperty ) : nullptr } ) {
                const auto *shown{ instance->GetValues().FindProperty( GetId( *actor ), *property ) };
                const scripting::ScriptContext::Scope scope{ *mState->mActiveScene };
                float4 value{};

                if ( shown && scripting::api::TryRead( *property, *actor, value ) && glm::distance( value, *shown ) > kMovedValue * glm::max( 1.0f, glm::length( *shown ) ) ) {
                    start();
                    ( void )KeyProperty( mDocument, binding, *mState->mActiveScene, *actor, *property, GetFrameTime() );
                }
            }
        }

        if ( changed ) {
            Changed();
        }
    }

    auto SequencerPanel::UpdateRecorder() -> void {
        auto *world{ mState->mActiveScene };

        if ( !mRecorder.IsRecording() || !world ) {
            return;
        }

        if ( world->IsPlaying() ) {
            mRecorder.Update( *world );
            return;
        }

        // The game has ended, and the scene that is edited is back.
        UndoState before{ .mPath = mPath, .mDocument = mDocument };

        try {
            mRecorder.Finish( mDocument, *world, GetFrameTime(), mPath );
        } catch ( const std::exception &exception ) {
            mMessage = exception.what();
        }

        Changed();
        PushUndo( eastl::move( before ), { .mPath = mPath, .mDocument = mDocument } );
    }

    auto SequencerPanel::UpdatePilot() -> void {
        const auto *instance{ mState->mSequencePreview.GetInstance() };
        const auto &cut{ instance ? instance->GetFrame().mCut : eastl::optional<scene::CameraCut>{} };
        const auto shown{ mLooksThrough && cut ? cut->mTo : u64{} };

        // Stopped from the viewport, it stays stopped.
        if ( mLooksThrough && mLookedThrough != 0 && mState->mCameraPilot.GetCamera() == 0 ) {
            mLooksThrough = false;
        }

        if ( !mLooksThrough ) {
            if ( eastl::exchange( mLookedThrough, 0 ) != 0 ) {
                mState->mCameraPilot.Stop( *mState );
            }

            return;
        }

        if ( const auto *camera{ shown != 0 && shown != mState->mCameraPilot.GetCamera() && mState->mActiveScene ? mState->mActiveScene->FindByID( shown ) : nullptr } ) {
            mState->mCameraPilot.Start( *mState, *camera );
            mLookedThrough = mState->mCameraPilot.GetCamera();
        }
    }

    // ---------------------------------------------------------------- Menus

    auto SequencerPanel::DrawAddMenu( const SequenceID binding ) -> void {
        const auto track{ [&]( const SequenceTrackType type ) {
            const auto name{ string::Format( "{}  {}", GetTrackIcon( type ), GetTrackLabel( { .mType = type } ) ) };

            if ( ImGui::MenuItem( name.c_str() ) ) {
                AddTrack( type, binding );
                Changed();
            }
        } };

        if ( binding == 0 ) {
            track( SequenceTrackType::eCamera );
            track( SequenceTrackType::eAudio );
            track( SequenceTrackType::eSubtitle );
            track( SequenceTrackType::eFade );
            track( SequenceTrackType::eSlowMotion );
            track( SequenceTrackType::eEvent );
            track( SequenceTrackType::eSequence );
            ImGui::Separator();

            if ( ImGui::MenuItem( Label( "seq_add_selected" ).c_str(), nullptr, false, mState->mSelectedEntityID != 0 ) ) {
                AddActor( mState->mSelectedEntityID );
                Changed();
            }

            if ( ImGui::MenuItem( Label( "seq_add_prefab" ).c_str() ) ) {
                if ( const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "seq_prefab" ).c_str(), "mktprefab" } } ) }; !path.IsEmpty() ) {
                    auto &made{ mDocument.AddBinding( path.GetStem() ) };
                    made.mPrefab = path;
                    Changed();
                }
            }

            return;
        }

        auto *actor{ FindActor( binding ) };
        const auto *animated{ actor ? FindAnimated( *mState->mActiveScene, GetId( *actor ) ) : nullptr };
        track( SequenceTrackType::eTransform );

        if ( animated ) {
            track( SequenceTrackType::eAnimation );
            track( SequenceTrackType::eGoal );
        }

        if ( const auto *morphed{ actor ? FindMorphed( *mState->mActiveScene, GetId( *actor ) ) : nullptr } ) {
            const auto name{ string::Format( "{}  {}", GetTrackIcon( SequenceTrackType::eMorph ), GetTrackLabel( { .mType = SequenceTrackType::eMorph } ) ) };

            if ( ImGui::BeginMenu( name.c_str() ) ) {
                const auto names{ scene::MorphSystem::GetNames( *mState->mActiveScene, *morphed ) };

                if ( const auto *target{ MorphInspector::DrawTargetList( { names.data(), names.size() } ) } ) {
                    KeyMorph( mDocument, binding, *mState->mActiveScene, *morphed, *target, GetFrameTime() );
                    Changed();
                    ImGui::CloseCurrentPopup();
                }

                ImGui::EndMenu();
            }
        }

        track( SequenceTrackType::eActive );
        track( SequenceTrackType::eAttach );
        track( SequenceTrackType::ePlay );
        track( SequenceTrackType::eAudio );
        track( SequenceTrackType::eEvent );

        if ( actor ) {
            ImGui::Separator();

            if ( const auto *property{ DrawAnimatablePropertyMenus( *actor ) }; property && KeyProperty( mDocument, binding, *mState->mActiveScene, *actor, *property, GetFrameTime() ) ) {
                Changed();
            }
        }
    }

    // ---------------------------------------------------------------- The window

    auto SequencerPanel::DrawToolbar() -> void {
        const ImVec2 size{ 0.0f, ImGui::GetFrameHeight() };

        if ( imgui::widget::IconLabelButton( "##New", ICON_MD_NOTE_ADD, MKT_LOC( "anim_new" ), false, size ) ) {
            New();
        }

        ImGui::SameLine();

        if ( imgui::widget::IconLabelButton( "##Open", ICON_MD_FOLDER_OPEN, MKT_LOC( "anim_open" ), false, size ) ) {
            if ( const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "seq_whole" ).c_str(), GetExtension() } } ) }; !path.IsEmpty() ) {
                RequestOpen( path );
            }
        }

        if ( !mPath.IsEmpty() ) {
            ImGui::SameLine();
            ImGui::BeginDisabled( !mUnsaved );

            if ( imgui::widget::IconLabelButton( "##Save", ICON_MD_SAVE, MKT_LOC( "anim_save" ), false, size ) ) {
                Save();
            }

            ImGui::EndDisabled();
            ImGui::SameLine();
            DrawTransport();
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s%s", eastl::string{ mPath.GetFilename() }.c_str(), mUnsaved ? " *" : "" );
        }

        if ( !mMessage.empty() ) {
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eError ), "%s", mMessage.c_str() );
        }

        ImGui::Separator();
    }

    auto SequencerPanel::DrawTransport() -> void {
        const ImVec2 size{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        const auto *running{ FindRunning() };
        const auto inGame{ mState->mActiveScene && mState->mActiveScene->IsPlaying() };
        const auto plays{ running ? running->IsPlaying() : mState->mSequencePreview.IsPlaying() };

        const auto button{ [size]( const cstr id, const cstr icon, const cstr help ) {
            const auto pressed{ imgui::widget::IconButton( id, icon, size ) };
            imgui::widget::ItemTooltip( "%s", MKT_LOC( help ).c_str() );
            ImGui::SameLine( 0.0f, 2.0f );
            return pressed;
        } };
        const auto toggle{ [size]( const cstr id, const cstr icon, bool &value, const cstr help ) {
            if ( imgui::widget::ToggleIconButton( id, icon, value, size ) ) {
                value = !value;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( help ).c_str() );
            ImGui::SameLine( 0.0f, 2.0f );
        } };

        if ( button( "##Start", ICON_MD_FIRST_PAGE, "seq_to_start" ) ) {
            SetTime( static_cast<f64>( mDocument.mRange.mStart ) );
        }

        if ( button( "##Previous", ICON_MD_SKIP_PREVIOUS, "seq_previous_key" ) ) {
            StepKey( -1 );
        }

        if ( button( "##Play", plays ? ICON_MD_PAUSE : ICON_MD_PLAY_ARROW, "seq_play" ) ) {
            TogglePlay();
        }

        if ( button( "##Next", ICON_MD_SKIP_NEXT, "seq_next_key" ) ) {
            StepKey( 1 );
        }

        if ( button( "##End", ICON_MD_LAST_PAGE, "seq_to_end" ) ) {
            SetTime( static_cast<f64>( mDocument.mRange.mEnd ) );
        }

        toggle( "##Loop", ICON_MD_REPEAT, mLoops, "seq_loop_help" );
        ImGui::SameLine();
        ImGui::BeginDisabled( inGame || mState->mSelectedEntityIDs.empty() );

        if ( button( "##KeySelected", ICON_MDI_RHOMBUS, "seq_key_selected" ) ) {
            KeySelected();
        }

        ImGui::EndDisabled();

        if ( mAutoKey ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) );
        }

        const auto red{ mAutoKey };
        toggle( "##AutoKey", ICON_MD_FIBER_MANUAL_RECORD, mAutoKey, "seq_auto_key_help" );

        if ( red ) {
            ImGui::PopStyleColor();
        }

        ImGui::BeginDisabled( inGame );
        toggle( "##LookThrough", ICON_MDI_VIDEO, mLooksThrough, "seq_look_through_help" );
        ImGui::EndDisabled();
        toggle( "##Curves", ICON_MDI_CHART_BELL_CURVE, mShowsCurves, "seq_curves_help" );

        if ( button( "##Fit", ICON_MD_FIT_SCREEN, "seq_fit_help" ) ) {
            mTimeline.Fit();
        }

        // What the selected actors do in the game becomes tracks when it ends.
        ImGui::BeginDisabled( !inGame || ( !mRecorder.IsRecording() && mState->mSelectedEntityIDs.empty() ) );

        if ( const auto records{ mRecorder.IsRecording() }; imgui::widget::ToggleIconButton( "##Record", ICON_MDI_RECORD_REC, records, size ) && !records ) {
            mRecorder.Start( *mState->mActiveScene, mState->mSelectedEntityIDs );
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_record_help" ).c_str() );
    }

    auto SequencerPanel::OnRender( const f32 timeStep ) -> void {
        auto &preview{ mState->mSequencePreview };

        if ( const auto requested{ mState->mOpen.mSequence.Take() } ) {
            mPanelIsVisible = true;
            RequestOpen( *requested );
        }

        mState->mTakesSequenceKeys = mPanelIsVisible && !mPath.IsEmpty();

        // Closed, the scene is itself again. A sequence that is being rendered goes on.
        if ( !mPanelIsVisible ) {
            if ( !mState->mSequenceStepping ) {
                preview.End();
            }

            mLooksThrough = false;
            UpdatePilot();
            return;
        }

        AnswerKeyRequest();
        UpdateAutoKeys();
        UpdateRecorder();

        if ( !mState->mSequenceStepping ) {
            preview.Update( timeStep );
        }

        if ( preview.IsShown() ) {
            mTime = preview.GetTime();
        }

        UpdatePilot();

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
        DrawDiscardPrompt();

        if ( mPath.IsEmpty() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "seq_help" ).c_str() );
            DrawToolbar();
            ImGui::End();
            return;
        }

        const auto capture = [this]() -> eastl::optional<UndoState> { return UndoState{ .mPath = mPath, .mDocument = mDocument }; };
        mUndoGesture.Begin( mState->mUndo, capture );
        DrawToolbar();

        if ( mPanelIsFocused && !ImGui::GetIO().WantTextInput ) {
            if ( ImGui::Shortcut( ImGuiKey_Space ) ) {
                TogglePlay();
            }

            if ( ImGui::Shortcut( ImGuiKey_K ) && !mState->mSelectedEntityIDs.empty() && !FindRunning() ) {
                KeySelected();
            }
        }

        const auto size{ ImGui::GetContentRegionAvail() };

        if ( ImGui::BeginTable( "Layout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, size ) ) {
            ImGui::TableSetupColumn( "Timeline", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Details", ImGuiTableColumnFlags_WidthFixed, mDetailsWidth );
            ImGui::TableNextRow( 0, size.y );
            ImGui::TableNextColumn();

            const SequenceTimeline::Actions actions{
                .mDrawAddMenu = [this]( const SequenceID binding ) { DrawAddMenu( binding ); },
                .mKeyTrack = [this]( SequenceTrack &track ) { KeyTrack( track ); },
                .mAddActor = [this]( const u64 actor ) { AddActor( actor ); },
            };
            auto changed{ false };

            // The table's cell grows with what is in it; the child holds its height.
            if ( ImGui::BeginChild( "Time", { 0.0f, size.y - ImGui::GetStyle().CellPadding.y * 2.0f }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
                const auto result{ mTimeline.Draw( mDocument, GetTime(), mShowsCurves, actions ) };
                changed |= result.mChanged;

                if ( result.mTime ) {
                    SetTime( glm::clamp( *result.mTime, static_cast<f64>( mDocument.mRange.mStart ), static_cast<f64>( mDocument.mRange.mEnd ) ) );
                }
            }

            ImGui::EndChild();
            changed |= TakeDrop();
            ImGui::TableNextColumn();

            if ( ImGui::BeginChild( "Details", { 0.0f, size.y - ImGui::GetStyle().CellPadding.y * 2.0f } ) ) {
                changed |= DrawSequenceDetails( *mState, mDocument, mTimeline.GetSelection() );
            }

            ImGui::EndChild();
            ImGui::EndTable();

            if ( changed ) {
                Changed();
            }
        }

        mUndoGesture.End( mState->mUndo, capture, [this]( UndoState before, UndoState after ) { PushUndo( eastl::move( before ), eastl::move( after ) ); } );
        ImGui::End();
    }

}// namespace mikoto::editor
