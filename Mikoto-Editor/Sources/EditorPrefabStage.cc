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

#include <exception>
#include <stdexcept>
#include <utility>

#include <EASTL/algorithm.h>

#include <Application/EditorState.hh>
#include <Application/RenderOutputViews.hh>

#include <Assets/Prefab.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Layers/EditorPrefabStage.hh>
#include <Layers/EditorWorkspace.hh>

#include <Panels/ViewportPanel.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/Component.hh>
#include <Scene/GameView.hh>
#include <Scene/PrefabLinks.hh>
#include <Scene/SceneCamera.hh>

#include <Text/LocalizationService.hh>

#include <Theme/PopupStyle.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // From above and the side, with a little room around it.
    static constexpr float3 kFrameDirection{ 0.55f, 0.4f, 1.0f };
    static constexpr f32 kFrameMargin{ 1.25f };
    static constexpr f32 kSmallestRadius{ 0.5f };
    static constexpr f64 kFrameSeconds{ 3.0 };

    static constexpr float3 kSunDirection{ -0.45f, -0.8f, -0.4f };
    static constexpr f32 kSunIlluminance{ 60000.0f };

    static constexpr f32 kQuestionWidth{ 420.0f };

    static auto GetGuid( const scene::Actor &actor ) -> u64 {
        return actor.GetComponent<scene::TagComponent>().GetGuid();
    }

    EditorPrefabStage::EditorPrefabStage( EditorContext &context )
        : mContext{ context } {
    }

    EditorPrefabStage::~EditorPrefabStage() = default;

    auto EditorPrefabStage::IsOpen() const -> bool {
        return !mStages.empty();
    }

    auto EditorPrefabStage::GetScene() const -> scene::World * {
        return mStages.empty() ? mContext.mEditorState->mActiveScene : mStages.front()->mWorldBefore;
    }

    auto EditorPrefabStage::GetSceneUndo() -> UndoHistory & {
        return mStages.empty() ? mContext.mEditorState->mUndo : mStages.front()->mUndoBefore;
    }

    auto EditorPrefabStage::GetView() const -> View {
        const auto &camera{ *mContext.mEditorCamera };
        const auto &view{ camera.GetViewMatrix() };

        return {
            .mPosition = mContext.mEditorState->mActiveScene->GetOrigin() + double3{ camera.GetPosition() },
            .mDirection = -glm::normalize( float3{ view[0][2], view[1][2], view[2][2] } ),
            .mFieldOfView = camera.GetFOV(),
            .mHeight = camera.GetOrthographicHeight(),
            .mProjection = camera.GetProjectionType(),
        };
    }

    auto EditorPrefabStage::SetView( const View &view ) -> void {
        auto &camera{ *mContext.mEditorCamera };

        // Another workspace may have been chosen meanwhile, which has a projection of its own.
        if ( camera.GetProjectionType() != view.mProjection ) {
            return;
        }

        camera.SetViewPose( float3{ view.mPosition - mContext.mEditorState->mActiveScene->GetOrigin() }, view.mDirection );

        if ( camera.IsOrthographic() ) {
            camera.SetOrthographicHeight( view.mHeight );
        }
        else {
            camera.SetFieldOfView( view.mFieldOfView );
        }
    }

    // As when another scene is opened, but the one from before goes on existing.
    auto EditorPrefabStage::Show( scene::World &world ) -> void {
        auto &state{ *mContext.mEditorState };
        mContext.mDevice->WaitIdle();
        mContext.mEditorRenderer->InvalidateSceneOutput();
        mContext.mGameRenderer->InvalidateSceneOutput();
        state.mFinalComposition.Reset();

        if ( auto *viewport{ mContext.mPanelRegistry.Get<ViewportPanel>() } ) {
            viewport->SetTexture( {} );
            viewport->SuspendInput();
        }

        state.mCameraPilot.Stop( state );
        state.SelectEntity( nullptr );
        state.mActiveScene->SetState( scene::WorldState::eIdle );
        state.mActiveScene = &world;
        mContext.mWorkspace->ApplySceneLook( world );
    }

    auto EditorPrefabStage::AddLight( scene::World &world ) -> void {
        auto *sun{ world.CreateActor( "Sun" ) };
        auto &light{ sun->AddComponent<scene::LightComponent>( renderer::LightType::eDirectional ).Get<renderer::DirectionalLight>() };
        light.SetDirection( kSunDirection );
        light.SetIntensity( kSunIlluminance );
        light.SetIsShadowCaster( true );
        sun->GetComponent<scene::TagComponent>().SetPickable( false );

        auto atmosphere{ world.GetAtmosphereSettings() };
        atmosphere.mUseDirectionalLight = true;
        world.SetAtmosphereSettings( atmosphere );

        auto *sky{ world.CreateActor( "Sky light" ) };
        sky->AddComponent<scene::SkyLightComponent>().SetSource( scene::SkyLightSource::eAtmosphere );
        sky->GetComponent<scene::TagComponent>().SetPickable( false );
    }

    auto EditorPrefabStage::Describe() -> void {
        auto &state{ *mContext.mEditorState };

        if ( mStages.empty() ) {
            state.mOpenPrefab = {};
            return;
        }

        const auto &stage{ *mStages.back() };
        const auto prefab{ scene::PrefabFiles::Get().Load( stage.mFile ) };
        state.mOpenPrefab.mRoot = prefab->mRootID;
        state.mOpenPrefab.mFile = stage.mFile;
        state.mOpenPrefab.mName = stage.mFile.GetStem();
        state.mOpenPrefab.mBack = mStages.size() > 1 ? eastl::string{ mStages[mStages.size() - 2]->mFile.GetStem() } : eastl::string{};
        state.mOpenPrefab.mSurroundings.clear();

        for ( const auto *actor: stage.mWorld->GetRootActors() ) {
            if ( GetGuid( *actor ) != prefab->mRootID ) {
                state.mOpenPrefab.mSurroundings.insert( GetGuid( *actor ) );
            }
        }
    }

    auto EditorPrefabStage::Open( const filesystem::Path &file ) -> void {
        MKT_BEGIN_PROFILER();
        auto &state{ *mContext.mEditorState };
        const auto source{ file.ToAbsolute() };
        const auto isOpen{ eastl::any_of( mStages.begin(), mStages.end(), [&source]( const auto &stage ) { return stage->mFile == source; } ) };

        if ( isOpen || !state.mActiveScene || !state.HasWorkspace() || state.mViewerMode || state.mRuntimeActive ) {
            return;
        }

        const auto prefab{ scene::PrefabFiles::Get().Load( source ) };
        auto stage{ eastl::make_unique<Stage>() };
        stage->mFile = source;
        stage->mFrameUntil = ImGui::GetTime() + kFrameSeconds;
        stage->mWorld = scene::WorldHandle::New( prefab->mName.c_str() );
        auto &world{ *stage->mWorld };
        world.SetSourcePath( source );
        world.SetPhysicsSettings( state.mActiveScene->GetPhysicsSettings() );
        world.SetAtmosphereSettings( state.mActiveScene->GetAtmosphereSettings() );
        world.SetToneMapping( state.mActiveScene->GetToneMapping() );
        world.SetCompressionEnabled( state.mSavedSceneCompression );

        // Its actors have the ids of the file here, so that saving changes none.
        scene::ActorArchive archive{};
        archive.mDocument.reset( scene::MakePrefabDocument( *prefab ) );
        archive.mSourcePath = source;
        ( void )world.LoadCell( archive );
        AddLight( world );

        // The view to come back to is the editor's own.
        state.mCameraPilot.Stop( state );
        stage->mWorldBefore = state.mActiveScene;
        stage->mViewBefore = GetView();
        stage->mSelectionBefore = state.mSelectedEntityIDs;
        Show( world );
        stage->mUndoBefore = eastl::move( state.mUndo );
        state.mUndo = UndoHistory{};
        mStages.push_back( eastl::move( stage ) );
        Describe();
        state.SelectEntity( world.FindByID( prefab->mRootID ) );
        Frame( *mStages.back() );
    }

    auto EditorPrefabStage::Frame( Stage &stage ) -> void {
        if ( stage.mFrameUntil == 0.0 ) {
            return;
        }

        const auto root{ mContext.mEditorState->mOpenPrefab.mRoot };
        const auto *actor{ stage.mWorld->FindByID( root ) };
        const auto bounds{ scene::GetActorBounds( *stage.mWorld, root ) };

        if ( !actor || ImGui::GetTime() > stage.mFrameUntil || ( bounds.mIsValid && ImGui::IsAnyMouseDown() ) ) {
            stage.mFrameUntil = 0.0;
            return;
        }

        const float3 center{ bounds.mIsValid ? ( bounds.mMinimum + bounds.mMaximum ) * 0.5f : float3{ actor->GetComponent<scene::TransformComponent>().GetWorldTransform()[3] } };
        const auto radius{ bounds.mIsValid ? glm::max( glm::length( bounds.mMaximum - bounds.mMinimum ) * 0.5f, kSmallestRadius ) : kSmallestRadius };
        auto &camera{ *mContext.mEditorCamera };

        if ( camera.IsOrthographic() ) {
            const auto view{ GetView() };
            const auto distance{ glm::max( radius * 2.0f, camera.GetFarPlane() * 0.25f ) };
            camera.SetViewPose( center - view.mDirection * distance, view.mDirection );
            camera.SetOrthographicHeight( radius * 2.0f * kFrameMargin );
        }
        else {
            const auto distance{ radius * kFrameMargin / glm::sin( glm::radians( camera.GetFOV() ) * 0.5f ) };
            camera.LookAt( center + glm::normalize( kFrameDirection ) * distance, center );
        }

        // Without a size yet it is looked at again.
        if ( bounds.mIsValid ) {
            stage.mFrameUntil = 0.0;
        }
    }

    // Whatever is made or dropped at the top belongs to the prefab.
    auto EditorPrefabStage::AdoptActors() -> void {
        const auto &state{ *mContext.mEditorState };
        auto &world{ *mStages.back()->mWorld };
        eastl::vector<u64> strays{};

        if ( !world.FindByID( state.mOpenPrefab.mRoot ) ) {
            return;
        }

        for ( const auto *actor: world.GetRootActors() ) {
            const auto id{ GetGuid( *actor ) };
            const bool isPart{ id != state.mOpenPrefab.mRoot && id != state.mDraggedActor && !state.mOpenPrefab.mSurroundings.contains( id ) };

            if ( isPart && !actor->HasComponent<scene::GroupComponent>() && world.GetActorGroup( id ) == 0 ) {
                strays.push_back( id );
            }
        }

        for ( const auto id: strays ) {
            ( void )world.ReparentActor( id, state.mOpenPrefab.mRoot );
        }

        if ( !strays.empty() ) {
            world.NotifyHierarchyChanged( true );
        }
    }

    auto EditorPrefabStage::Save() -> void {
        MKT_BEGIN_PROFILER();

        if ( mStages.empty() ) {
            return;
        }

        auto &state{ *mContext.mEditorState };
        const auto &stage{ *mStages.back() };
        const auto *root{ stage.mWorld->FindByID( state.mOpenPrefab.mRoot ) };

        if ( !root ) {
            throw std::runtime_error{ MKT_LOC( "prefab_stage_no_root" ).c_str() };
        }

        AdoptActors();

        // Read first, for what isn't about its actors: its name, and whether it is compressed.
        asset::Prefab prefab{};
        prefab.Deserialize( stage.mFile );
        prefab.SetContents( stage.mWorld->CaptureHierarchy( *root, true ) );

        for ( const auto &part: prefab.GetLinkedPrefabs() ) {
            if ( scene::PrefabFiles::Get().Contains( part, stage.mFile ) ) {
                throw std::runtime_error{ string::Format( fmt::runtime( MKT_LOC( "prefab_in_itself" ).c_str() ), part.GetStem() ).c_str() };
            }
        }

        prefab.Serialize( stage.mFile );
        state.mUndo.MarkSaved( { .mKind = UndoDocumentKind::eScene } );
    }

    auto EditorPrefabStage::GoBack() -> void {
        auto &state{ *mContext.mEditorState };
        const auto stage{ eastl::move( mStages.back() ) };
        mStages.pop_back();
        Show( *stage->mWorldBefore );
        state.mUndo = eastl::move( stage->mUndoBefore );
        SetView( stage->mViewBefore );
        Describe();
        state.SelectEntities( stage->mSelectionBefore );
    }

    auto EditorPrefabStage::Discard() -> void {
        while ( !mStages.empty() ) {
            GoBack();
        }
    }

    auto EditorPrefabStage::AskToGoBack( const bool isToScene, eastl::function<void()> then ) -> void {
        mGoesToScene = isToScene;
        mThen = eastl::move( then );

        if ( mContext.mEditorState->mUndo.IsUnsaved( { .mKind = UndoDocumentKind::eScene } ) ) {
            mIsAsking = true;
            return;
        }

        Back();
    }

    // One prefab back, and on until the next one with changes if it goes to the scene.
    auto EditorPrefabStage::Back() -> void {
        mIsAsking = false;

        if ( !mStages.empty() ) {
            GoBack();
        }

        if ( mGoesToScene && !mStages.empty() ) {
            AskToGoBack( true, eastl::move( mThen ) );
            return;
        }

        if ( const auto then{ eastl::exchange( mThen, {} ) } ) {
            then();
        }
    }

    auto EditorPrefabStage::Close( eastl::function<void()> then ) -> void {
        if ( mStages.empty() ) {
            then();
            return;
        }

        if ( !mIsAsking ) {
            AskToGoBack( true, eastl::move( then ) );
        }
    }

    auto EditorPrefabStage::Update() -> void {
        auto &state{ *mContext.mEditorState };

        try {
            if ( const auto file{ state.mOpen.mPrefab.Take() } ) {
                Open( *file );
            }

            if ( mStages.empty() ) {
                return;
            }

            if ( eastl::exchange( mLeaves, false ) ) {
                Back();
                return;
            }

            const bool wantsSave{ eastl::exchange( state.mOpenPrefab.mWantsSave, false ) };
            const bool wantsBack{ eastl::exchange( state.mOpenPrefab.mWantsBack, false ) };

            if ( wantsSave ) {
                Save();
            }

            if ( wantsBack && !mIsAsking ) {
                AskToGoBack( false, {} );
            }

            if ( !mStages.empty() ) {
                AdoptActors();
                Frame( *mStages.back() );
            }
        } catch ( const std::exception &error ) {
            mContext.mWorkflowError = error.what();
        }
    }

    auto EditorPrefabStage::Draw() -> void {
        if ( !mIsAsking || mStages.empty() ) {
            return;
        }

        const PopupStyle style{};
        const auto title{ string::Format( "{}###SavePrefab", MKT_LOC( "prefab_stage_question" ) ) };
        ImGui::OpenPopup( title.c_str() );

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            return;
        }

        ImGui::PushTextWrapPos( kQuestionWidth );
        ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( "prefab_stage_question_text" ).c_str() ), mContext.mEditorState->mOpenPrefab.mName ).c_str() );
        ImGui::PopTextWrapPos();
        ImGui::Spacing();

        bool goesBack{};

        if ( imgui::widget::AccentButton( MKT_LOC( "prefab_stage_save" ).c_str() ) ) {
            try {
                Save();
                goesBack = true;
            } catch ( const std::exception &error ) {
                mContext.mWorkflowError = error.what();
                mIsAsking = false;
                mThen = {};
            }
        }

        ImGui::SameLine();
        goesBack |= ImGui::Button( MKT_LOC( "prefab_stage_dont_save" ).c_str() );
        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "prefab_stage_cancel" ).c_str() ) ) {
            mIsAsking = false;
            mThen = {};
        }

        if ( goesBack || !mIsAsking ) {
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();

        // The next Update is between frames.
        if ( goesBack ) {
            mIsAsking = false;
            mLeaves = true;
        }
    }
}// namespace mikoto::editor
