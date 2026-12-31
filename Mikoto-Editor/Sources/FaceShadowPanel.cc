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
#include <exception>
#include <filesystem>

#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>

#include <imgui.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Application/BackgroundTasks.hh>
#include <Application/EditorState.hh>
#include <Application/SettingsForm.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/TextureUploader.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/FaceShadowPanel.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    using material::MapType;
    using renderer::rhi::TextureHandle;

    static constexpr ImVec2 kFirstSize{ 1180.0f, 780.0f };
    static constexpr cstr kTaskKey{ "FaceShadow" };
    static constexpr cstr kFolder{ "Textures" };
    static constexpr cstr kFileEnd{ "_FaceShadow.png" };
    static constexpr cstr kTexturePayload{ "CONTENT_BROWSER_TEXT_IMAGE" };
    static constexpr cstr kUnsavedPopup{ "###FaceShadowUnsaved" };

    // In font sizes.
    static constexpr f32 kSettingsWidth{ 24.0f };
    static constexpr f32 kNarrowestStage{ 24.0f };
    static constexpr f32 kStripPadding{ 0.6f };
    static constexpr f32 kPagePadding{ 0.9f };
    static constexpr f32 kToolbarPadding{ 0.4f };
    static constexpr f32 kThumbnailHeight{ 6.0f };
    static constexpr f32 kThumbnailRounding{ 0.3f };
    static constexpr float2 kReferenceSize{ 11.0f, 13.0f };
    static constexpr f32 kReferenceShare{ 0.25f }; // of the picture's width, at most
    static constexpr f32 kDialRadius{ 3.0f };
    static constexpr f32 kDialMargin{ 1.6f };
    static constexpr f32 kAngleWidth{ 3.4f };
    static constexpr f32 kLeastHint{ 4.0f };

    // In pixels.
    static constexpr f32 kLine{ 1.0f };
    static constexpr f32 kPickedLine{ 2.0f };
    static constexpr f32 kSmallestBrush{ 2.0f };
    static constexpr f32 kLargestBrush{ 120.0f };
    static constexpr f32 kStandardBrush{ 22.0f };

    // The brush hangs on a string behind the mouse, which gets this long; so its way has no jitter.
    static constexpr f32 kStandardSteadiness{ 65.0f };
    static constexpr f32 kLongestString{ 40.0f };
    static constexpr f32 kPercent{ 100.0f };

    // The camera. Lengths in half widths of the face.
    static constexpr f32 kHeadHeight{ 3.3f };
    static constexpr float2 kHeadCenter{ 0.0f, 0.15f };
    static constexpr f32 kTurnSpeed{ 0.008f };
    static constexpr f32 kSteepest{ 1.4f };
    static constexpr f32 kZoomStep{ 1.15f };
    static constexpr float2 kZoomRange{ 0.3f, 12.0f };

    static constexpr f32 kLastAngle{ 180.0f };
    static constexpr f32 kPlaySpeed{ 36.0f }; // degrees a second

    static constexpr ImU32 kDialColor{ IM_COL32( 169, 176, 184, 255 ) };
    static constexpr ImU32 kHeadColor{ IM_COL32( 213, 218, 222, 255 ) };
    static constexpr ImU32 kSunColor{ IM_COL32( 255, 211, 122, 255 ) };
    static constexpr ImU32 kSlotColor{ IM_COL32( 38, 42, 46, 235 ) };
    static constexpr ImU32 kSlotTextColor{ IM_COL32( 196, 201, 206, 255 ) };
    static constexpr ImU32 kStageColor{ IM_COL32( 59, 65, 72, 255 ) };

    MKT_NODISCARD static auto ToFloat2( const ImVec2 &value ) -> float2 {
        return { value.x, value.y };
    }

    MKT_NODISCARD static auto ToImVec2( const float2 &value ) -> ImVec2 {
        return { value.x, value.y };
    }

    // A line below or beside the last item, which the next one follows without a gap.
    static auto DrawLineBelow() -> void {
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        ImGui::GetWindowDrawList()->AddRectFilled( { minimum.x, maximum.y }, { maximum.x, maximum.y + kLine }, ImGui::GetColorU32( ImGuiCol_Border ) );
        ImGui::SetCursorScreenPos( { minimum.x, maximum.y + kLine } );
    }

    template<usize kCount>
    MKT_NODISCARD static auto MakeSegments( const eastl::array<cstr, kCount> &keys ) -> eastl::array<imgui::widget::Segment, kCount> {
        eastl::array<imgui::widget::Segment, kCount> segments{};

        for ( usize index{}; index < kCount; ++index ) {
            segments[index].mName = MKT_LOC( keys[index] ).c_str();
        }

        return segments;
    }

    // Two or more names to choose from, by their keys.
    template<typename Enum, usize kCount>
    static auto DrawSwitch( const cstr id, const eastl::array<cstr, kCount> &keys, Enum &value ) -> bool {
        const auto segments{ MakeSegments( keys ) };
        auto selected{ static_cast<usize>( value ) };
        const bool hasChanged{ imgui::widget::SegmentedControl( id, segments, selected ) };
        value = static_cast<Enum>( selected );
        return hasChanged;
    }

    // The same as a row of settings.
    template<typename Enum, usize kCount>
    static auto DrawSwitchRow( SettingsForm &form, const cstr key, const eastl::array<cstr, kCount> &keys, Enum &value, const cstr helpKey ) -> void {
        const auto segments{ MakeSegments( keys ) };
        auto selected{ static_cast<usize>( value ) };

        if ( form.Segments( key, segments, selected, {}, helpKey ) ) {
            value = static_cast<Enum>( selected );
        }
    }

    // For texts, which show an angle such as 22.5 as 23.
    MKT_NODISCARD static auto RoundAngle( const f32 degrees ) -> f32 {
        return std::round( degrees );
    }

    MKT_NODISCARD static auto MakeTexture( const eastl::vector<glm::u8vec4> &pixels, const uint2 &size, const eastl::string_view name ) -> TextureHandle {
        auto &device{ *renderer::RenderSystem::Get()->GetGpuDevice() };
        auto texture{ device.CreateTexture(
            renderer::rhi::TextureCreateDescription{}
                .SetName( name )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest )
                .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) ) };

        asset::TextureUploader uploads{ device };
        uploads.Write( texture, pixels.data(), pixels.size() * sizeof( glm::u8vec4 ) );
        uploads.Submit();

        return texture;
    }

    FaceShadowPanel::FaceShadowPanel( const FaceShadowPanelCreateInfo &info )
        : Panel{ "Face shadow", "Panel", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mTasks{ info.mTasks },
          mBrushSize{ kStandardBrush },
          mSteadiness{ kStandardSteadiness } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_FACE, mPanelName );
        mPanelIsVisible = false;
        mCamera.mCenter = kHeadCenter;
    }

    // =================================================
    // Opening, saving and closing

    auto FaceShadowPanel::OpenActor( const u64 actor ) -> void {
        mPanelIsVisible = true;
        ImGui::SetWindowFocus( mPanelHeaderName.c_str() );

        if ( mDocument && mActor == actor ) {
            return;
        }

        mNextActor = actor;
    }

    auto FaceShadowPanel::OpenRequested() -> void {
        if ( !mNextActor || mIsLoading || IsUnsaved() ) {
            return;
        }

        auto *world{ mState->mActiveScene };
        auto *actor{ world ? world->FindByID( *mNextActor ) : nullptr };
        const u64 id{ *mNextActor };
        mNextActor.reset();
        Close();

        auto *surface{ actor && actor->HasComponent<scene::MaterialComponent>()
            ? dynamic_cast<material::SurfaceMaterial *>( actor->GetComponent<scene::MaterialComponent>().GetMaterial().GetPtr() )
            : nullptr };
        auto model{ surface ? CollectFaceShadowModel( *world, *actor ) : eastl::optional<FaceShadowModel>{} };

        if ( !model ) {
            mError = MKT_LOC( "face_shadow_no_mesh" );
            return;
        }

        // A map from here is changed in place, any other one stays as it is.
        const auto current{ surface->IsTextureUsed( MapType::eFaceShadow ) ? surface->GetTexturePath( MapType::eFaceShadow ) : filesystem::Path{} };
        const bool isOwn{ surface->GetAnime().mFaceMapHasBothSides && !current.IsEmpty() };
        const auto assets{ mState->mCommands.mGetProjectAssets ? mState->mCommands.mGetProjectAssets() : filesystem::Path{} };
        const auto name{ string::Format( "{}{}", surface->GetName(), kFileEnd ) };
        mFile = isOwn ? current : filesystem::Path{ assets.GetPathTyped<std::filesystem::path>() / kFolder / name.c_str() };
        mMaterial = material::SurfaceMaterialHandle{ surface };
        mActor = id;

        auto source{ eastl::make_shared<FaceShadowModel>( eastl::move( *model ) ) };
        mIsLoading = mTasks->Start( kTaskKey, MKT_LOC( "face_shadow_loading" ), [this, source, current, isOwn]( BackgroundTaskProgress & ) {
            LoadFaceShadowPictures( *source );
            auto document{ eastl::make_shared<FaceShadowDocument>( eastl::move( *source ) ) };
            eastl::string error{};

            try {
                if ( !current.IsEmpty() ) {
                    document->Open( current, isOwn );
                }
            } catch ( const std::exception &problem ) {
                error = problem.what();
            }

            return BackgroundTasks::Finisher{ [this, document, error] {
                mDocument = document;
                mError = error;
                mIsLoading = false;
                mIsViewCurrent = false;
                mThumbnails = {};
            } };
        } );
    }

    auto FaceShadowPanel::Close() -> void {
        mDocument.reset();
        mMaterial = {};
        mActor = 0;
        mUndo.Clear();
        mGesture.reset();
        mStage = {};
        mThumbnails = {};
        mError.clear();
        mIsPlaying = false;
        mCamera = { .mCenter = kHeadCenter };
        mZoom = 1.0f;
    }

    auto FaceShadowPanel::Save() -> void {
        try {
            mDocument->Save( mFile );
        } catch ( const std::exception &problem ) {
            mError = problem.what();
            return;
        }

        // The material reads the new file, and undo goes back to what it had before.
        auto &assets{ asset::AssetRegistryService::Get() };
        assets->ReloadTexture( mFile );
        const auto before{ mMaterial->CaptureSnapshot() };
        auto settings{ mMaterial->GetAnime() };
        settings.mFaceMapHasBothSides = true;
        mMaterial->SetAnime( settings );
        mMaterial->SetTexture( MapType::eFaceShadow, assets->LoadNow<asset::Texture>( mFile, material::GetTextureKind( MapType::eFaceShadow ) ) );
        mMaterial->UseTexture( MapType::eFaceShadow );

        if ( auto after{ mMaterial->CaptureSnapshot() }; after != before ) {
            const auto memory{ before.size() + after.size() };
            mState->mUndo.Push( *mState, MKT_LOC( "face_shadow_save" ), eastl::make_unique<UndoSnapshotCommand<eastl::string>>(
                UndoDocument{ .mKind = UndoDocumentKind::eAsset, .mName = mMaterial->GetName() }, before, eastl::move( after ),
                [material = mMaterial]( EditorState &, const eastl::string &snapshot ) {
                    // A captured handle is const; a copy reaches the shared material itself.
                    auto target{ material };
                    target->RestoreSnapshot( snapshot );
                }, memory ) );
        }

        mState->mHasUnsavedChanges = true;
        mUndo.MarkSaved( { .mKind = UndoDocumentKind::eAsset } );
        mError.clear();
    }

    auto FaceShadowPanel::IsUnsaved() const -> bool {
        return mDocument && mUndo.IsUnsaved( { .mKind = UndoDocumentKind::eAsset } );
    }

    auto FaceShadowPanel::DrawUnsaved() -> void {
        if ( mNextActor && !mIsLoading && IsUnsaved() ) {
            ImGui::OpenPopup( kUnsavedPopup );
        }

        const auto title{ MKT_LOC( "face_shadow_unsaved" ) + kUnsavedPopup };

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            return;
        }

        ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( "face_shadow_unsaved_help" ).c_str() ), mMaterial ? mMaterial->GetName() : eastl::string_view{} ).c_str() );
        ImGui::Spacing();
        bool isDone{};

        if ( imgui::widget::AccentButton( MKT_LOC( "face_shadow_save" ).c_str() ) ) {
            Save();
            isDone = true;
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "face_shadow_drop" ).c_str() ) ) {
            Close();
            isDone = true;
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "face_shadow_cancel" ).c_str() ) ) {
            mNextActor.reset();
            isDone = true;
        }

        if ( isDone ) {
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
    }

    // =================================================
    // Undo

    auto FaceShadowPanel::PushStep( const cstr labelKey, FaceShadowDocument::State before ) -> void {
        auto after{ mDocument->Capture() };

        if ( after == before ) {
            return;
        }

        const auto memory{ before.mMap.size() + after.mMap.size() };
        mUndo.Push( *mState, MKT_LOC( labelKey ), eastl::make_unique<UndoSnapshotCommand<FaceShadowDocument::State>>(
            UndoDocument{ .mKind = UndoDocumentKind::eAsset }, eastl::move( before ), eastl::move( after ),
            [this]( EditorState &, const FaceShadowDocument::State &state ) {
                if ( mDocument ) {
                    mDocument->Restore( state );
                    mArePlacesCurrent = false;
                }
            }, memory ) );
    }

    template<typename Change>
    auto FaceShadowPanel::Edit( const cstr labelKey, Change &&change ) -> void {
        auto before{ mDocument->Capture() };
        change();
        mArePlacesCurrent = false;
        PushStep( labelKey, eastl::move( before ) );
    }

    // =================================================
    // Angles

    auto FaceShadowPanel::GetAngleDegrees( const u32 index ) const -> f32 {
        return glm::degrees( FaceShadowMap::GetAngle( index, mDocument->GetMap().GetAngles() ) );
    }

    auto FaceShadowPanel::GetNearestAngle() const -> u32 {
        const auto angles{ mDocument->GetMap().GetAngles() };
        return glm::min( static_cast<u32>( std::lround( mAngle / kLastAngle * static_cast<f32>( angles ) ) ), angles - 1 );
    }

    auto FaceShadowPanel::SetAngle( const f32 degrees ) -> void {
        mAngle = glm::clamp( degrees, 0.0f, kLastAngle );
        mIsStageCurrent = false;
    }

    // =================================================
    // The window

    auto FaceShadowPanel::OnRender( const float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        if ( const auto actor{ mState->mOpen.mFaceShadow.Take() } ) {
            OpenActor( *actor );
        }

        if ( mState->mFocusedUndo == &mUndo ) {
            mState->mFocusedUndo = nullptr;
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        OpenRequested();
        mUndo.ApplyRequests( *mState );

        if ( mIsPlaying && mDocument ) {
            const f32 next{ mAngle + mPlayDirection * kPlaySpeed * timeStep };
            mPlayDirection = next >= kLastAngle ? -1.0f : next <= 0.0f ? 1.0f : mPlayDirection;
            SetAngle( next );
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        // The strips reach the window's edges, and each part has its own padding.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleVar();

        if ( !isOpen ) {
            ImGui::End();
            return;
        }

        if ( ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows ) ) {
            mState->mFocusedUndo = &mUndo;
        }

        const auto fontSize{ ImGui::GetFontSize() };

        if ( !mDocument ) {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * kPagePadding, fontSize * kPagePadding } };

            if ( ImGui::BeginChild( "Empty", {}, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                ImGui::TextWrapped( "%s", ( mIsLoading ? MKT_LOC( "face_shadow_loading" ) : mError.empty() ? MKT_LOC( "face_shadow_none" ) : mError ).c_str() );
            }

            ImGui::EndChild();
            ImGui::End();
            return;
        }

        const auto room{ ImGui::GetContentRegionAvail() };
        const f32 settingsWidth{ glm::min( fontSize * kSettingsWidth, glm::max( room.x - fontSize * kNarrowestStage, room.x * 0.4f ) ) };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, 0.0f } };

        if ( ImGui::BeginChild( "Stage", { room.x - settingsWidth - kLine, 0.0f }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            DrawHeader();
            DrawLineBelow();

            const f32 anglesHeight{ fontSize * ( kThumbnailHeight + kStripPadding * 3.0f ) + ImGui::GetTextLineHeightWithSpacing() + ImGui::GetFrameHeight() };
            const auto left{ ImGui::GetContentRegionAvail() };
            DrawStage( { glm::max( left.x, 1.0f ), glm::max( left.y - anglesHeight - kLine, 1.0f ) } );
            DrawLineBelow();
            DrawAngles();
        }

        ImGui::EndChild();
        const auto edge{ ImGui::GetItemRectMax() };
        ImGui::GetWindowDrawList()->AddRectFilled( { edge.x, ImGui::GetItemRectMin().y }, { edge.x + kLine, edge.y }, ImGui::GetColorU32( ImGuiCol_Border ) );
        ImGui::SameLine( 0.0f, kLine );
        ImGui::BeginGroup();
        const bool isCancelled{ DrawSettings() };
        ImGui::EndGroup();

        DrawUnsaved();
        ImGui::End();

        if ( isCancelled ) {
            Close();
            mPanelIsVisible = false;
        }
    }

    auto FaceShadowPanel::DrawHeader() -> void {
        static constexpr eastl::array<cstr, 3> kShows{ "face_shadow_paint", "face_shadow_finished", "face_shadow_map" };

        // In FaceLightSide order the right one is first; the switch shows them as they lie in the picture.
        static constexpr eastl::array<cstr, 2> kSides{ "face_shadow_left", "face_shadow_right" };

        const auto fontSize{ ImGui::GetFontSize() };

        if ( imgui::widget::BeginStrip( "Header", {}, { fontSize * kStripPadding, fontSize * kStripPadding }, ImGuiChildFlags_AutoResizeY ) ) {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

            if ( DrawSwitch( "Show", kShows, mShow ) ) {
                mIsStageCurrent = false;
                mGesture.reset();
            }

            // What to do here, in the room between the two switches.
            const bool isExact{ mAngle == GetAngleDegrees( GetNearestAngle() ) };
            const auto hint{ mShow == Show::eMap ? MKT_LOC( "face_shadow_hint_map" ) :
                             mShow == Show::eFinished ? MKT_LOC( "face_shadow_hint_finished" ) :
                             mDocument->GetTexels().mSharesHalves ? MKT_LOC( "face_shadow_shared_halves" ) :
                             mTool == Tool::eLasso ? MKT_LOC( "face_shadow_hint_lasso" ) :
                             string::Format( fmt::runtime( MKT_LOC( isExact ? "face_shadow_hint_paint" : "face_shadow_hint_between" ).c_str() ), RoundAngle( GetAngleDegrees( GetNearestAngle() ) ) ) };
            const auto &label{ MKT_LOC( "face_shadow_light_from" ) };
            const f32 labelWidth{ ImGui::CalcTextSize( label.c_str() ).x + ImGui::GetStyle().ItemSpacing.x };

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            const auto start{ ImGui::GetCursorPosX() };
            const f32 room{ ImGui::GetContentRegionMax().x - mSideWidth - start };
            const bool hasLabel{ room >= labelWidth };
            const f32 end{ start + glm::max( room - ( hasLabel ? labelWidth : 0.0f ), 0.0f ) };
            const f32 hintWidth{ end - start - ImGui::GetStyle().ItemSpacing.x };
            const bool hasHint{ hintWidth > fontSize * kLeastHint };

            if ( hasHint && ImGui::BeginChild( "Hint", { hintWidth, ImGui::GetFrameHeight() } ) ) {
                ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
                ImGui::AlignTextToFramePadding();
                imgui::widget::FittedText( hint.c_str() );
                ImGui::PopStyleColor();
            }

            if ( hasHint ) {
                ImGui::EndChild();
            }

            ImGui::SameLine( end );

            if ( hasLabel ) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled( "%s", label.c_str() );
                ImGui::SameLine();
            }

            u32 place{ mSide == FaceLightSide::eLeft ? 0u : 1u };

            if ( DrawSwitch( "Side", kSides, place ) ) {
                mSide = place == 0 ? FaceLightSide::eLeft : FaceLightSide::eRight;
                mIsStageCurrent = false;
                mArePlacesCurrent = false;
                mThumbnails.mRevision = 0;
            }

            mSideWidth = ImGui::GetItemRectSize().x;
        }

        ImGui::EndChild();
    }

    // =================================================
    // The picture

    auto FaceShadowPanel::GetCamera( const float2 &size ) const -> FaceShadowCamera {
        auto camera{ mCamera };
        camera.mScale = size.y / kHeadHeight * mZoom;
        return camera;
    }

    auto FaceShadowPanel::UpdateStagePicture( const float2 &size ) -> void {
        const uint2 pixels{ size };
        const auto &document{ *mDocument };

        if ( mShow == Show::eMap ) {
            if ( !mIsStageCurrent || mStage.mRevision != document.GetRevision() ) {
                const auto &values{ document.GetValues( mSide ) };
                mStage = {
                    .mTexture = MakeTexture( MakeMapPicture( document.GetTexels(), values, values, true ), uint2{ document.GetTexels().mSize }, "Face shadow map" ),
                    .mRevision = document.GetRevision(),
                };
                mIsStageCurrent = true;
            }

            return;
        }

        if ( !mIsViewCurrent || mView.GetSize() != pixels ) {
            mView.Render( document.GetModel(), GetCamera( size ), pixels, mShowsAll || mShow == Show::eFinished );
            mIsViewCurrent = true;
            mArePlacesCurrent = false;
            mIsStageCurrent = false;
        }

        if ( mIsStageCurrent && mStage.mRevision == document.GetRevision() ) {
            return;
        }

        const auto nearest{ GetNearestAngle() };
        const bool isPainted{ mShow == Show::ePaint && mAngle == GetAngleDegrees( nearest ) };
        const FaceShadowLight light{
            .mSide = mSide,
            .mAngle = glm::radians( mAngle ),
            .mPaintedAngle = isPainted ? eastl::optional<u32>{ nearest } : eastl::nullopt,
            .mShowsEdgeBefore = mShowsEdgeBefore && !mIsPlaying,
            .mIsFinished = mShow == Show::eFinished,
        };
        const auto values{ isPainted ? eastl::span<const f32>{} : eastl::span<const f32>{ document.GetValues( mSide ) } };
        mStage = {
            .mTexture = MakeTexture( mView.Shade( document.GetModel(), document.GetTexels(), document.GetMap(), values, light ), pixels, "Face shadow view" ),
            .mRevision = document.GetRevision(),
        };
        mIsStageCurrent = true;
    }

    auto FaceShadowPanel::DrawStage( const float2 &size ) -> void {
        const auto corner{ ToFloat2( ImGui::GetCursorScreenPos() ) };
        const auto fontSize{ ImGui::GetFontSize() };
        auto *draw{ ImGui::GetWindowDrawList() };
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "##Picture", ToImVec2( size ), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle );
        const auto itemMinimum{ ImGui::GetItemRectMin() };
        mIsHovered = ImGui::IsItemHovered();
        mHover = ToFloat2( ImGui::GetIO().MousePos ) - corner;

        if ( mShow != Show::eMap ) {
            MoveCamera( size );
        }

        UpdateStagePicture( size );

        if ( CanPaint() ) {
            UpdateStroke( mHover );
            UpdateStagePicture( size );
        }

        draw->PushClipRect( ToImVec2( corner ), ToImVec2( corner + size ), true );
        draw->AddRectFilled( ToImVec2( corner ), ToImVec2( corner + size ), kStageColor );

        // The map is a square in the middle; the character fills the room.
        const f32 side{ glm::min( size.x, size.y ) };
        const float2 shown{ mShow == Show::eMap ? float2{ side } : size };
        const float2 first{ corner + ( size - shown ) * 0.5f };
        draw->AddImage( imgui::ImGuiService::Get()->GetTextureID( mStage.mTexture ), ToImVec2( first ), ToImVec2( first + shown ) );

        if ( CanPaint() ) {
            DrawBrush( corner );
        }

        DrawReference( corner + fontSize * kPagePadding, size.x );

        if ( mShow != Show::eMap ) {
            DrawLightDial( corner + size - fontSize * ( kDialRadius + kDialMargin ), fontSize * kDialRadius );
        }

        if ( !mError.empty() ) {
            draw->AddText( { corner.x + fontSize * kPagePadding, corner.y + size.y - fontSize * 2.0f }, imgui::GetColorU32( imgui::ThemeColor::eError ), mError.c_str() );
        }

        draw->PopClipRect();

        // What follows lies below the picture.
        ImGui::SetCursorScreenPos( itemMinimum );
        ImGui::Dummy( ToImVec2( size ) );
    }

    auto FaceShadowPanel::MoveCamera( const float2 &size ) -> void {
        const auto &io{ ImGui::GetIO() };
        const auto before{ mCamera };
        const f32 zoomBefore{ mZoom };
        const f32 scale{ GetCamera( size ).mScale };
        const bool turnsWithLeft{ mShow == Show::eFinished && ImGui::IsMouseDragging( ImGuiMouseButton_Left, 0.0f ) };

        if ( ImGui::IsItemActive() && ( ImGui::IsMouseDragging( ImGuiMouseButton_Right, 0.0f ) || turnsWithLeft ) ) {
            mCamera.mYaw = std::remainder( mCamera.mYaw - io.MouseDelta.x * kTurnSpeed, glm::two_pi<f32>() );
            mCamera.mPitch = glm::clamp( mCamera.mPitch + io.MouseDelta.y * kTurnSpeed, -kSteepest, kSteepest );
        }

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Middle, 0.0f ) ) {
            mCamera.mCenter += float2{ -io.MouseDelta.x, io.MouseDelta.y } / scale;
        }

        // The spot under the mouse stays there.
        if ( mIsHovered && io.MouseWheel != 0.0f ) {
            const float2 fromMiddle{ mHover.x - size.x * 0.5f, size.y * 0.5f - mHover.y };
            mZoom = glm::clamp( mZoom * std::pow( kZoomStep, io.MouseWheel ), kZoomRange.x, kZoomRange.y );
            mCamera.mCenter += fromMiddle / scale - fromMiddle / GetCamera( size ).mScale;
        }

        if ( mCamera != before || mZoom != zoomBefore ) {
            mIsViewCurrent = false;
        }
    }

    auto FaceShadowPanel::DrawLightDial( const float2 &center, const f32 radius ) -> void {
        static constexpr f32 kHeadShare{ 0.36f };
        static constexpr f32 kNoseShare{ 0.55f };
        static constexpr f32 kSunShare{ 0.19f };
        auto *draw{ ImGui::GetWindowDrawList() };
        const f32 head{ radius * kHeadShare };

        // The head from above, looking down at the viewer.
        draw->AddCircle( ToImVec2( center ), radius, kDialColor, 0, 1.5f );
        draw->AddCircleFilled( ToImVec2( center ), head, kHeadColor );
        draw->AddTriangleFilled( { center.x - head * 0.4f, center.y + head * 0.8f }, { center.x, center.y + radius * kNoseShare }, { center.x + head * 0.4f, center.y + head * 0.8f }, kHeadColor );

        const f32 angle{ glm::radians( mAngle ) };
        const f32 side{ mSide == FaceLightSide::eRight ? 1.0f : -1.0f };
        const float2 sun{ center + float2{ side * std::sin( angle ), std::cos( angle ) } * radius };
        draw->AddCircleFilled( ToImVec2( sun ), radius * kSunShare, kSunColor );

        imgui::widget::PlacedButton( "##Sun", ToImVec2( center - radius * 1.2f ), ToImVec2( center + radius * 1.2f ) );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_dial_help" ).c_str() );

        if ( ImGui::IsItemActive() ) {
            const auto toMouse{ ToFloat2( ImGui::GetIO().MousePos ) - center };
            const auto picked{ toMouse.x >= 0.0f ? FaceLightSide::eRight : FaceLightSide::eLeft };

            if ( picked != mSide ) {
                mSide = picked;
                mArePlacesCurrent = false;
                mThumbnails.mRevision = 0;
            }

            mIsPlaying = false;
            SetAngle( glm::degrees( std::atan2( std::abs( toMouse.x ), toMouse.y ) ) );
        }
    }

    auto FaceShadowPanel::DrawReference( const float2 &corner, const f32 room ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const float2 size{ kReferenceSize * glm::min( fontSize, room * kReferenceShare / kReferenceSize.x ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( ToImVec2( corner ), ToImVec2( corner + size ), kSlotColor, fontSize * kThumbnailRounding );
        imgui::widget::PlacedButton( "##Reference", ToImVec2( corner ), ToImVec2( corner + size ) );
        const bool isClicked{ ImGui::IsItemClicked() };
        const bool isHovered{ ImGui::IsItemHovered() };
        filesystem::Path picked{};

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kTexturePayload ) } ) {
                picked = filesystem::Path{ static_cast<cstr>( payload->Data ) };
            }

            ImGui::EndDragDropTarget();
        }

        if ( isClicked ) {
            picked = filesystem::OpenFileDialog( { { "PNG, JPG, TGA, BMP", "png,jpg,jpeg,tga,bmp" } } );
        }

        if ( !picked.IsEmpty() ) {
            mReference = asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( picked, renderer::rhi::TextureDimension::eTexture2D );
        }

        const auto reference{ mReference.GetIfReady() };

        if ( !reference || !reference->GetResource() ) {
            const auto &text{ MKT_LOC( "face_shadow_reference" ) };
            const f32 width{ size.x - fontSize * 1.6f };
            const auto textSize{ ImGui::CalcTextSize( text.c_str(), nullptr, false, width ) };
            draw->AddRect( ToImVec2( corner ), ToImVec2( corner + size ), kDialColor, fontSize * kThumbnailRounding );
            draw->AddText( nullptr, 0.0f, ToImVec2( corner + ( size - ToFloat2( textSize ) ) * 0.5f ), kSlotTextColor, text.c_str(), nullptr, width );
            return;
        }

        const float2 picture{ reference->GetWidth(), reference->GetHeight() };
        const float2 shown{ picture * glm::min( size.x / picture.x, size.y / picture.y ) };
        const float2 first{ corner + ( size - shown ) * 0.5f };
        draw->AddImage( imgui::ImGuiService::Get()->GetTextureID( reference->GetResource() ), ToImVec2( first ), ToImVec2( first + shown ) );

        // A cross to take it away again.
        const f32 button{ ImGui::GetFrameHeight() };
        const float2 cross{ corner.x + size.x - button, corner.y };
        const bool isOverCross{ ImGui::IsMouseHoveringRect( ToImVec2( cross ), ToImVec2( cross + button ) ) };

        if ( isHovered || isOverCross ) {
            const auto cursor{ ImGui::GetCursorScreenPos() };
            ImGui::SetCursorScreenPos( ToImVec2( cross ) );

            if ( imgui::widget::IconButton( "RemoveReference", ICON_MD_CLOSE, { button, button } ) ) {
                mReference = {};
            }

            ImGui::SetCursorScreenPos( cursor );
        }
    }

    // =================================================
    // Painting

    auto FaceShadowPanel::CanPaint() const -> bool {
        return mShow == Show::ePaint && !mDocument->GetTexels().mSharesHalves;
    }

    auto FaceShadowPanel::PaintsReflected() const -> bool {
        return mSide == FaceLightSide::eLeft && !mDocument->GetMap().HasOwnSides();
    }

    auto FaceShadowPanel::GetStroke() const -> FaceShadowMap::Stroke {
        return {
            .mSide = PaintsReflected() ? FaceLightSide::eRight : mSide,
            .mAngle = GetNearestAngle(),
            .mIsLight = mPaintsLight,
            .mIsForAllAngles = mPaintsAllAngles,
        };
    }

    auto FaceShadowPanel::UpdateStroke( const float2 &mouse ) -> void {
        if ( mIsHovered && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && ImGui::IsItemActive() ) {
            // Between two angles, the nearer one is painted.
            mIsPlaying = false;
            SetAngle( GetAngleDegrees( GetNearestAngle() ) );
            mGesture = Gesture{
                .mBefore = mDocument->Capture(),
                .mBrush = mouse,
            };
            mGesture->mLasso.push_back( mouse );

            if ( mTool == Tool::eBrush ) {
                PaintAlong( mouse, mouse );
            }

            return;
        }

        if ( !mGesture ) {
            return;
        }

        const float2 way{ mouse - mGesture->mBrush };
        const f32 string{ mSteadiness / kPercent * kLongestString };

        if ( const f32 distance{ glm::length( way ) }; distance > glm::max( string, 0.5f ) ) {
            const float2 next{ mouse - way / distance * string };

            if ( mTool == Tool::eBrush ) {
                PaintAlong( mGesture->mBrush, next );
            }

            mGesture->mBrush = next;
            mGesture->mLasso.push_back( next );
        }

        if ( ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            return;
        }

        if ( mTool == Tool::eLasso ) {
            FillLasso();
        }

        PushStep( mPaintsLight ? "face_shadow_step_light" : "face_shadow_step_shadow", eastl::move( mGesture->mBefore ) );
        mGesture.reset();
    }

    auto FaceShadowPanel::PaintAlong( const float2 &from, const float2 &to ) -> void {
        if ( !mArePlacesCurrent ) {
            mView.PlaceTexels( mDocument->GetTexels(), PaintsReflected() );
            mArePlacesCurrent = true;
        }

        const float2 way{ to - from };
        const f32 length{ glm::max( glm::dot( way, way ), 1.0e-6f ) };
        const f32 reach{ mBrushSize * mBrushSize };

        // Hidden texels have no place, so nothing is near them.
        mDocument->Paint( GetStroke(), [&]( const usize texel ) {
            const float2 offset{ mView.GetTexelPlace( texel ) - from };
            const float2 left{ offset - way * glm::clamp( glm::dot( offset, way ) / length, 0.0f, 1.0f ) };
            return glm::dot( left, left ) <= reach;
        } );
    }

    auto FaceShadowPanel::FillLasso() -> void {
        const auto &points{ mGesture->mLasso };

        if ( points.size() < 3 ) {
            return;
        }

        if ( !mArePlacesCurrent ) {
            mView.PlaceTexels( mDocument->GetTexels(), PaintsReflected() );
            mArePlacesCurrent = true;
        }

        // A pixel is inside if a line from it to the right crosses the way an odd number of times.
        const auto &size{ mView.GetSize() };
        eastl::vector<ubyte> isInside( static_cast<usize>( size.x ) * size.y );

        RunRows( size.y, [&]( const u32 begin, const u32 end ) {
            for ( u32 row{ begin }; row < end; ++row ) {
                const f32 y{ static_cast<f32>( row ) + 0.5f };

                for ( usize index{}; index < points.size(); ++index ) {
                    const auto &a{ points[index] };
                    const auto &b{ points[( index + 1 ) % points.size()] };

                    if ( ( a.y <= y ) == ( b.y <= y ) ) {
                        continue;
                    }

                    const f32 crossing{ a.x + ( b.x - a.x ) * ( y - a.y ) / ( b.y - a.y ) };
                    const auto last{ static_cast<u32>( glm::clamp( crossing, 0.0f, static_cast<f32>( size.x ) ) ) };

                    for ( u32 column{}; column < last; ++column ) {
                        isInside[static_cast<usize>( row ) * size.x + column] ^= 1;
                    }
                }
            }
        } );

        mDocument->Paint( GetStroke(), [&]( const usize texel ) {
            const auto &place{ mView.GetTexelPlace( texel ) };
            return place.x >= 0.0f && isInside[static_cast<usize>( place.y ) * size.x + static_cast<usize>( place.x )] != 0;
        } );
    }

    auto FaceShadowPanel::DrawBrush( const float2 &corner ) const -> void {
        static constexpr ImU32 kBright{ IM_COL32( 255, 255, 255, 255 ) };
        static constexpr ImU32 kDark{ IM_COL32( 26, 26, 26, 255 ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        // Bright on dark, to be seen on anything.
        if ( mTool == Tool::eLasso && mGesture ) {
            eastl::vector<ImVec2> points{};

            for ( const auto &point: mGesture->mLasso ) {
                points.push_back( ToImVec2( corner + point ) );
            }

            draw->AddPolyline( points.data(), static_cast<int>( points.size() ), kDark, 3.5f );
            draw->AddPolyline( points.data(), static_cast<int>( points.size() ), kBright, 1.5f );
            return;
        }

        if ( mTool != Tool::eBrush || ( !mIsHovered && !mGesture ) || mIsPlaying ) {
            return;
        }

        const float2 brush{ corner + ( mGesture ? mGesture->mBrush : mHover ) };
        draw->AddCircle( ToImVec2( brush ), mBrushSize, kBright, 0, 3.0f );
        draw->AddCircle( ToImVec2( brush ), mBrushSize, kDark, 0, 1.2f );

        if ( mGesture ) {
            draw->AddLine( ToImVec2( brush ), ToImVec2( corner + mHover ), kDark, 1.2f );
        }
    }

    // =================================================
    // The angles

    auto FaceShadowPanel::UpdateThumbnails( const float2 &size ) -> void {
        const uint2 pixels{ size };
        const auto &document{ *mDocument };

        if ( mGesture || ( mThumbnails.mRevision == document.GetRevision() && mThumbnailView.GetSize() == pixels ) ) {
            return;
        }

        if ( mThumbnailView.GetSize() != pixels || !mThumbnails.mTexture ) {
            mThumbnailView.Render( document.GetModel(), { .mCenter = kHeadCenter, .mScale = size.y / kHeadHeight }, pixels, true );
        }

        // One below the other.
        const auto angles{ document.GetMap().GetAngles() };
        eastl::vector<glm::u8vec4> all{};

        for ( u32 index{}; index < angles; ++index ) {
            const auto picture{ mThumbnailView.Shade( document.GetModel(), document.GetTexels(), document.GetMap(), {}, { .mSide = mSide, .mPaintedAngle = index } ) };
            all.insert( all.end(), picture.begin(), picture.end() );
        }

        mThumbnails = {
            .mTexture = MakeTexture( all, { pixels.x, pixels.y * angles }, "Face shadow angles" ),
            .mRevision = document.GetRevision(),
        };
    }

    auto FaceShadowPanel::DrawAngles() -> void {
        const auto fontSize{ ImGui::GetFontSize() };

        if ( imgui::widget::BeginStrip( "Angles", {}, { fontSize * kStripPadding, fontSize * kStripPadding } ) ) {
            const auto angles{ mDocument->GetMap().GetAngles() };
            const f32 gap{ fontSize * kStripPadding };
            const float2 size{ glm::max( glm::floor( ( ImGui::GetContentRegionAvail().x - gap * static_cast<f32>( angles - 1 ) ) / static_cast<f32>( angles ) ), 8.0f ), glm::floor( fontSize * kThumbnailHeight ) };
            UpdateThumbnails( size );

            const auto nearest{ GetNearestAngle() };
            const bool isExact{ mAngle == GetAngleDegrees( nearest ) };
            const auto image{ imgui::ImGuiService::Get()->GetTextureID( mThumbnails.mTexture ) };
            auto *draw{ ImGui::GetWindowDrawList() };

            for ( u32 index{}; index < angles; ++index ) {
                const bool isPicked{ isExact && index == nearest };
                const f32 textHeight{ ImGui::GetTextLineHeightWithSpacing() };
                ImGui::PushID( static_cast<int>( index ) );

                if ( ImGui::InvisibleButton( "##Angle", { size.x, size.y + textHeight } ) ) {
                    mIsPlaying = false;
                    SetAngle( GetAngleDegrees( index ) );
                }

                ImGui::PopID();
                imgui::SetCursorHandOnLastItemHovered();
                const auto minimum{ ToFloat2( ImGui::GetItemRectMin() ) };
                const f32 share{ 1.0f / static_cast<f32>( angles ) };
                draw->AddImageRounded( image, ToImVec2( minimum ), ToImVec2( minimum + size ), { 0.0f, share * static_cast<f32>( index ) }, { 1.0f, share * static_cast<f32>( index + 1 ) },
                    IM_COL32_WHITE, fontSize * kThumbnailRounding );

                if ( isPicked ) {
                    draw->AddRect( ToImVec2( minimum ), ToImVec2( minimum + size ), imgui::GetColorU32( imgui::ThemeColor::eAccent ), fontSize * kThumbnailRounding, ImDrawFlags_None, kPickedLine );
                }

                const auto name{ string::Format( "{:.0f}°", RoundAngle( GetAngleDegrees( index ) ) ) };
                const auto nameSize{ ImGui::CalcTextSize( name.c_str() ) };
                draw->AddText( { minimum.x + ( size.x - nameSize.x ) * 0.5f, minimum.y + size.y + ( textHeight - nameSize.y ) * 0.5f },
                    ImGui::GetColorU32( isPicked ? ImGuiCol_Text : ImGuiCol_TextDisabled ), name.c_str() );

                if ( index + 1 < angles ) {
                    ImGui::SameLine( 0.0f, gap );
                }
            }

            ImGui::Dummy( { 0.0f, gap } );
            const auto &playText{ MKT_LOC( mIsPlaying ? "face_shadow_stop" : "face_shadow_play" ) };

            if ( ImGui::Button( string::Format( "{} {}###Play", mIsPlaying ? ICON_MD_STOP : ICON_MD_PLAY_ARROW, playText ).c_str() ) ) {
                mIsPlaying = !mIsPlaying;
                mIsStageCurrent = false;
            }

            ImGui::SameLine();
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - fontSize * kAngleWidth );
            f32 angle{ mAngle };

            if ( ImGui::SliderFloat( "##Light", &angle, 0.0f, kLastAngle, "", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput ) ) {
                mIsPlaying = false;
                SetAngle( std::round( angle ) );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_slider_help" ).c_str() );
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            imgui::widget::StrongText( string::Format( "{:.0f}°", RoundAngle( mAngle ) ).c_str() );
        }

        ImGui::EndChild();
    }

    // =================================================
    // The settings

    auto FaceShadowPanel::DrawSettings() -> bool {
        static constexpr eastl::array<cstr, 2> kTools{ "face_shadow_brush", "face_shadow_lasso" };
        static constexpr eastl::array<cstr, 2> kPaints{ "face_shadow_shade", "face_shadow_light" };

        const auto fontSize{ ImGui::GetFontSize() };
        const f32 footerHeight{ ImGui::GetFrameHeight() + fontSize * kStripPadding * 2.0f + kLine };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * kPagePadding, fontSize * kPagePadding } );
        const bool isVisible{ ImGui::BeginChild( "Settings", { 0.0f, ImGui::GetContentRegionAvail().y - footerHeight }, ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleVar();

        if ( isVisible ) {
            // The window's own rows lie closer together than these.
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, fontSize * kToolbarPadding } };
            const auto angle{ GetNearestAngle() };
            const bool isLast{ angle + 1 >= mDocument->GetMap().GetAngles() };
            SettingsForm form{};
            form.BeginPage( "face_shadow_title" );

            form.Heading( "face_shadow_brush" );
            DrawSwitchRow( form, "face_shadow_tool", kTools, mTool, "face_shadow_tool_help" );
            DrawSwitchRow( form, "face_shadow_paints", kPaints, mPaintsLight, "face_shadow_paints_help" );
            ( void )form.Slider( "face_shadow_size", mBrushSize, kStandardBrush, { .mMinimum = kSmallestBrush, .mMaximum = kLargestBrush, .mFormat = "%.0f px" } );
            ( void )form.Slider( "face_shadow_steady", mSteadiness, kStandardSteadiness, { .mMaximum = kPercent, .mFormat = "%.0f %%" }, "face_shadow_steady_help" );
            ( void )form.Switch( "face_shadow_all_angles", mPaintsAllAngles, false, "face_shadow_all_angles_help" );

            form.Heading( "face_shadow_this_angle" );

            if ( form.Switch( "face_shadow_edge_before", mShowsEdgeBefore, true, "face_shadow_edge_before_help" ) ) {
                mIsStageCurrent = false;
            }

            if ( form.Switch( "face_shadow_show_all", mShowsAll, true, "face_shadow_show_all_help" ) ) {
                mIsViewCurrent = false;
            }

            form.Block( [&] {
                const f32 width{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };
                const auto copy{ isLast ? MKT_LOC( "face_shadow_last_angle" ) : string::Format( fmt::runtime( MKT_LOC( "face_shadow_copy" ).c_str() ), RoundAngle( GetAngleDegrees( angle + 1 ) ) ) };
                ImGui::BeginDisabled( isLast );

                if ( ImGui::Button( ( copy + "###Copy" ).c_str(), { width, 0.0f } ) ) {
                    Edit( "face_shadow_step_copy", [&] { mDocument->CopyToNext( mSide, angle ); } );
                    mIsPlaying = false;
                    SetAngle( GetAngleDegrees( angle + 1 ) );
                }

                ImGui::EndDisabled();
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_copy_help" ).c_str() );
                ImGui::SameLine();

                if ( ImGui::Button( imgui::widget::LocalizedLabel( "face_shadow_ball" ).c_str(), { width, 0.0f } ) ) {
                    Edit( "face_shadow_ball", [&] { mDocument->ResetToBall( mSide, angle ); } );
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_ball_help" ).c_str() );
            } );

            DrawMapSettings( form );
        }

        ImGui::EndChild();
        DrawLineBelow();
        return DrawFooter();
    }

    auto FaceShadowPanel::DrawMapSettings( SettingsForm &form ) -> void {
        static constexpr eastl::array<SettingOption, 2> kSides{
            SettingOption{ .mKey = "face_shadow_mirrored", .mHelpKey = "face_shadow_mirrored_help" },
            SettingOption{ .mKey = "face_shadow_own_sides", .mHelpKey = "face_shadow_own_sides_help" },
        };

        // A dropdown of numbers. Another one than the usual can come from pictures.
        const auto drawNumbers{ []( const eastl::span<const u32> numbers, const cstr format, u32 &value ) {
            const auto name{ [&]( const u32 number ) { return string::Format( fmt::runtime( format ), number ); } };
            bool hasChanged{};

            if ( imgui::widget::BeginDropdown( "##Value", name( value ).c_str() ) ) {
                for ( const auto number: numbers ) {
                    if ( ImGui::Selectable( name( number ).c_str(), number == value ) && number != value ) {
                        value = number;
                        hasChanged = true;
                    }
                }

                ImGui::EndCombo();
            }

            return hasChanged;
        } };

        auto size{ mDocument->GetTexels().mSize };
        auto angles{ mDocument->GetMap().GetAngles() };
        bool hasOwnSides{ mDocument->GetMap().HasOwnSides() };
        form.Heading( "face_shadow_map" );

        if ( form.Row( "face_shadow_texture_size", size == FaceShadowDocument::kStandardSize, nullptr,
                 [&] { return drawNumbers( FaceShadowDocument::kSizes, "{0} x {0}", size ); }, [&] { size = FaceShadowDocument::kStandardSize; } ) ) {
            Edit( "face_shadow_texture_size", [&] { mDocument->SetSize( size ); } );
        }

        if ( form.Row( "face_shadow_angles", angles == FaceShadowDocument::kStandardAngles, "face_shadow_angles_help",
                 [&] { return drawNumbers( FaceShadowDocument::kAngleCounts, "{}", angles ); }, [&] { angles = FaceShadowDocument::kStandardAngles; } ) ) {
            Edit( "face_shadow_angles", [&] { mDocument->SetAngles( angles ); } );
            SetAngle( GetAngleDegrees( GetNearestAngle() ) );
        }

        if ( form.Choice( "face_shadow_other_side", hasOwnSides, false, kSides ) ) {
            Edit( "face_shadow_other_side", [&] { mDocument->SetHasOwnSides( hasOwnSides ); } );
        }

        form.Block( [&] {
            const auto open{ [&]( auto &&read ) {
                mError.clear();

                try {
                    Edit( "face_shadow_step_open", read );
                    SetAngle( GetAngleDegrees( GetNearestAngle() ) );
                } catch ( const std::exception &problem ) {
                    mError = problem.what();
                }
            } };
            const f32 width{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "face_shadow_open_map" ).c_str(), { width, 0.0f } ) ) {
                if ( const auto path{ filesystem::OpenFileDialog( { { "PNG, TGA, JPG", "png,tga,jpg,jpeg" } } ) }; !path.IsEmpty() ) {
                    const bool isOwn{ mMaterial->GetAnime().mFaceMapHasBothSides && path.GetAbsolute() == mFile.GetAbsolute() };
                    open( [&] { mDocument->Open( path, isOwn ); } );
                }
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_open_map_help" ).c_str() );
            ImGui::SameLine();

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "face_shadow_open_pictures" ).c_str(), { width, 0.0f } ) ) {
                if ( const auto folder{ filesystem::OpenFolderDialog() }; !folder.IsEmpty() ) {
                    open( [&] { mDocument->OpenPictures( folder ); } );
                }
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_open_pictures_help" ).c_str() );
        } );
        form.Note( MKT_LOC( "face_shadow_rule" ) );
    }

    auto FaceShadowPanel::DrawFooter() -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kStripPadding };
        bool isCancelled{};

        if ( imgui::widget::BeginStrip( "Footer", {}, { fontSize * kPagePadding, padding } ) ) {
            const auto &style{ ImGui::GetStyle() };
            const auto &cancel{ MKT_LOC( "face_shadow_cancel" ) };
            const auto &save{ MKT_LOC( "face_shadow_save" ) };
            const f32 buttons{ ImGui::CalcTextSize( cancel.c_str() ).x + ImGui::CalcTextSize( save.c_str() ).x + style.FramePadding.x * 4.0f + style.ItemSpacing.x };
            const f32 room{ ImGui::GetContentRegionAvail().x - buttons - style.ItemSpacing.x };
            const auto start{ ImGui::GetCursorPosX() };

            if ( room > fontSize && ImGui::BeginChild( "File", { room, ImGui::GetFrameHeight() } ) ) {
                ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
                ImGui::AlignTextToFramePadding();
                imgui::widget::FittedText( string::Format( "{}{}", mFile.GetFilename(), IsUnsaved() ? " *" : "" ).c_str() );
                ImGui::PopStyleColor();
            }

            if ( room > fontSize ) {
                ImGui::EndChild();
                imgui::widget::ItemTooltip( "%s", mFile.GetC_Str() );
            }

            ImGui::SameLine( start + glm::max( room, 0.0f ) + style.ItemSpacing.x );
            isCancelled = ImGui::Button( cancel.c_str() );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_cancel_help" ).c_str() );
            ImGui::SameLine();
            ImGui::BeginDisabled( mDocument->GetTexels().mSharesHalves );

            if ( imgui::widget::AccentButton( save.c_str() ) ) {
                Save();
            }

            ImGui::EndDisabled();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "face_shadow_save_help" ).c_str() );
        }

        ImGui::EndChild();
        return isCancelled;
    }
}// namespace mikoto::editor
