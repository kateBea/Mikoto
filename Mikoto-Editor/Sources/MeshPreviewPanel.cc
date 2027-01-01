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

#include <cstring>
#include <exception>
#include <initializer_list>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/numeric.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>

#include <Application/LodInspector.hh>
#include <Application/PreviewImage.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererRows.hh>
#include <Application/TextureTooltip.hh>

#include <Assets/AssetModel.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Panels/MeshPreviewPanel.hh>

#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/VirtualGeometry/VirtualMesh.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using imgui::ThemeColor;

    static constexpr ImVec2 kFirstSize{ 1200.0f, 820.0f };

    // In font sizes.
    static constexpr f32 kSideWidth{ 20.0f };
    static constexpr f32 kInset{ 0.7f };
    static constexpr f32 kToolWidth{ 2.0f };
    static constexpr f32 kClipWidth{ 11.0f };
    static constexpr f32 kPictureSide{ 5.0f };
    static constexpr f32 kCardGap{ 0.6f };
    static constexpr f32 kBarHeight{ 1.8f };

    static constexpr f32 kActionExtraHeight{ 8.0f }; // In pixels, as on "Add component".
    static constexpr f32 kLargestSideShare{ 0.5f }; // Of the window, when it is narrow.
    static constexpr f32 kTurnSpeed{ 20.0f }; // Degrees per second.
    static constexpr f32 kSkeletonShade{ 0.55f };
    static constexpr f32 kHiddenOpacity{ 0.45f };

    static constexpr f32 kPercent{ 100.0f };
    static constexpr f32 kCentimeters{ 100.0f };

    static constexpr f64 kKilobyte{ 1024.0 };
    static constexpr f64 kMegabyte{ kKilobyte * 1024.0 };

    template<typename Choice, usize kCount>
    static auto MakeNames( const eastl::array<cstr, kCount> &keys ) -> eastl::array<cstr, kCount> {
        static_assert( kCount == static_cast<usize>( Choice::eCount ) );
        eastl::array<cstr, kCount> names{};
        eastl::transform( keys.begin(), keys.end(), names.begin(), []( const cstr key ) { return MKT_LOC( key ).c_str(); } );
        return names;
    }

    static auto GetKind( const filesystem::Path &model ) -> eastl::string {
        const auto extension{ model.GetNormalizedExtension() };
        return extension == "glb" ? MKT_LOC( "mesh_preview_kind_binary" ) : extension == "gltf" ? MKT_LOC( "mesh_preview_kind_text" ) : extension == "obj" ? "Wavefront OBJ" : "FBX";
    }

    static auto FormatBytes( const u64 bytes ) -> eastl::string {
        const auto size{ static_cast<f64>( bytes ) };
        return size >= kMegabyte ? string::Format( "{:.1f} MB", size / kMegabyte ) : string::Format( "{:.0f} KB", glm::max( size / kKilobyte, 1.0 ) );
    }

    static auto CountTriangles( const renderer::MeshRenderData &mesh, const usize level ) -> u64 {
        static constexpr u64 kCorners{ 3 };

        // What stands in for a large mesh is only a coarse version of it.
        if ( level == 0 && mesh.IsStandIn() ) {
            return mesh.GetVirtualMesh()->GetDescription().mTriangleCount;
        }

        const auto lods{ mesh.GetLods() };
        return ( level == 0 || lods.empty() ? mesh.GetIndices().size() : lods[eastl::min( level, lods.size() - 1 )].mIndexCount ) / kCorners;
    }

    /** What a mesh takes on the GPU Device, without the clusters of virtual geometry. */
    static auto GetMemory( const renderer::MeshRenderData &mesh ) -> u64 {
        return mesh.GetAttributes().size_bytes() + mesh.GetIndices().size_bytes() + mesh.GetLodIndices().size_bytes() + mesh.GetMeshletData().size_bytes();
    }

    static auto CountBonesPerVertex( const asset::MeshNode &mesh ) -> u32 {
        static constexpr u32 kSet{ 4 };
        const auto &vertices{ mesh.GetSkinningVertices() };
        const bool hasSecondSet{ std::any_of( vertices.begin(), vertices.end(), []( const animation::SkinningVertex &vertex ) { return vertex.mWeights1 != float4{ 0.0f }; } ) };
        return vertices.empty() ? 0 : hasSecondSet ? kSet * 2 : kSet;
    }

    static auto ValueRow( const cstr nameKey, const eastl::string &value ) -> void {
        NextProperty( MKT_LOC( nameKey ) );
        ImGui::AlignTextToFramePadding();
        imgui::widget::FittedText( value.c_str() );
    }

    MeshPreviewPanel::MeshPreviewPanel( const MeshPreviewPanelCreateInfo &info )
        : Panel{ "Mesh Preview", "Mesh Preview", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_VIEW_IN_AR, mPanelName );
    }

    auto MeshPreviewPanel::Open( const filesystem::Path &model ) -> void {
        mModel = model;
        mImportRevision = mState->mImportSettingsRevision;
        mFacts = {};
        mFactsRevision = 0;
        mClip.clear();
        mTime = 0.0;
        mLook.mLod.reset();
        mView = mView == View::eSkeleton ? View::eLit : mView;

        const auto file{ model.GetPathTyped<std::filesystem::path>() };
        std::error_code error{};
        mBytes = std::filesystem::file_size( file, error );
        mBytes = error ? 0 : mBytes;

        ReadImportSettings();

        const auto assets{ mState->mCommands.mGetProjectAssets ? mState->mCommands.mGetProjectAssets() : filesystem::Path{} };
        const auto inside{ assets.IsEmpty() ? std::filesystem::path{} : file.lexically_relative( assets.GetPathTyped<std::filesystem::path>() ) };
        mIsInProject = !inside.empty() && *inside.begin() != "..";
        mShownPath = ( mIsInProject ? filesystem::Path{ inside } : model ).GetC_Str();
        Focus();
    }

    auto MeshPreviewPanel::ReadImportSettings() -> void {
        try {
            mImport = asset::ImportConfiguration::Load( mModel );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_WARN( "Import settings of {}: {}", mModel.GetC_Str(), error.what() );
            mImport = {};
        }
    }

    auto MeshPreviewPanel::MakeTitle() const -> eastl::string {
        return mModel.IsEmpty() ? eastl::string{ GetHeaderName() } : string::Format( "{} {}###{}", ICON_MD_VIEW_IN_AR, mModel.GetFilename(), mPanelHeaderName );
    }

    auto MeshPreviewPanel::FormatSize() const -> eastl::string {
        const auto bounds{ mPreview.GetBounds() };
        const auto size{ bounds.mIsValid ? bounds.mMaximum - bounds.mMinimum : float3{ 0.0f } };
        return string::Format( "{:.2f} x {:.2f} x {:.2f} m", size.x, size.y, size.z );
    }

    // Parts come one after the other while the model loads.
    auto MeshPreviewPanel::UpdateFacts() -> void {
        auto *world{ mPreview.GetWorld() };

        if ( !world || world->GetHierarchyRevision() == mFactsRevision ) {
            return;
        }

        mFactsRevision = world->GetHierarchyRevision();
        mFacts = {};
        asset::ModelHandle model{};
        ankerl::unordered_dense::set<const renderer::MeshRenderData *> known{};

        for ( const auto [entity, component, tag]: world->GetRegistry().view<scene::MeshComponent, scene::TagComponent>().each() ) {
            const auto *mesh{ component.GetMesh() };

            if ( !mesh || !mesh->GetRenderData() ) {
                continue;
            }

            const auto &data{ *mesh->GetRenderData() };
            mFacts.mParts.push_back( { .mEntity = entity, .mName = eastl::string{ tag.GetTag() }, .mTriangles = CountTriangles( data, 0 ) } );
            mFacts.mTriangles += mFacts.mParts.back().mTriangles;
            mFacts.mVertices += data.GetVertexCount();
            mFacts.mMeshBytes += known.insert( &data ).second ? GetMemory( data ) : 0;
            mFacts.mLevels.resize( eastl::max( mFacts.mLevels.size(), eastl::max<usize>( data.GetLods().size(), 1 ) ) );
            mFacts.mBonesPerVertex = eastl::max( mFacts.mBonesPerVertex, CountBonesPerVertex( *mesh ) );
            model = component.GetModel();
        }

        // Only now it is known how many levels there are; a mesh with fewer stays at its last.
        for ( const auto &part: mFacts.mParts ) {
            const auto &data{ *world->GetRegistry().get<scene::MeshComponent>( part.mEntity ).GetMesh()->GetRenderData() };

            for ( usize level{}; level < mFacts.mLevels.size(); ++level ) {
                mFacts.mLevels[level].mTriangles += CountTriangles( data, level );
            }
        }

        UpdateBorders();

        // In the order they were made in.
        eastl::sort( mFacts.mParts.begin(), mFacts.mParts.end(), []( const Part &left, const Part &right ) { return left.mEntity < right.mEntity; } );

        for ( u32 rig{}; model && rig < model->GetRigs().size(); ++rig ) {
            const auto *skeleton{ model->GetSkeleton( rig ) };
            mFacts.mBones += skeleton ? static_cast<u32>( skeleton->GetJointCount() ) : 0;
        }
    }

    // Every part has its own levels; those of the largest one stand for the model.
    auto MeshPreviewPanel::UpdateBorders() -> void {
        const auto *largest{ eastl::max_element( mFacts.mParts.begin(), mFacts.mParts.end(), []( const Part &left, const Part &right ) { return left.mTriangles < right.mTriangles; } ) };

        if ( largest == mFacts.mParts.end() || !mState->mEditorRenderer ) {
            return;
        }

        const auto &mesh{ *mPreview.GetWorld()->GetRegistry().get<scene::MeshComponent>( largest->mEntity ).GetMesh()->GetRenderData() };
        const auto levels{ mesh.GetLods() };
        const auto heights{ GetLevelHeights( mesh, mImport.mLods, mState->mEditorRenderer->GetSettings() ) };

        for ( usize level{}; level < eastl::min( mFacts.mLevels.size(), levels.size() ); ++level ) {
            mFacts.mLevels[level].mError = levels[level].mError;
            mFacts.mLevels[level].mHeight = heights[level];
        }
    }

    auto MeshPreviewPanel::UpdateAnimation( const f32 seconds ) -> void {
        auto *animator{ mPreview.GetAnimator() };

        if ( !animator || animator->GetAnimationList().empty() ) {
            return;
        }

        const auto &clips{ animator->GetAnimationList() };

        if ( clips.find( mClip ) == clips.end() ) {
            mClip = eastl::min_element( clips.begin(), clips.end(), []( const auto &left, const auto &right ) { return left.first < right.first; } )->first;
            mTime = 0.0;
        }

        const auto *current{ animator->GetCurrentAnimation() };

        if ( !current || current->GetName() != mClip ) {
            animator->SetCurrentAnimation( mClip );
            current = animator->GetCurrentAnimation();
        }

        if ( current && current->GetDuration() > 0.0f ) {
            mTime = mPlays ? glm::mod( mTime + seconds, static_cast<f64>( current->GetDuration() ) ) : mTime;
            animator->SetAnimationTime( static_cast<f32>( mTime ) );
            animator->EvaluatePose();
        }
    }

    auto MeshPreviewPanel::OnRender( const f32 timeStep ) -> void {
        if ( const auto model{ mState->mOpen.mModel.Take() } ) {
            Open( *model );
        }

        if ( !mPanelIsVisible ) {
            mPreview.SetModel( {} );
            return;
        }

        const auto center{ ImGui::GetMainViewport()->GetWorkCenter() };
        ImGui::SetNextWindowPos( center, ImGuiCond_FirstUseEver, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        // Its parts reach the window's edges. The lists that open from them keep the usual room.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( MakeTitle().c_str(), &mPanelIsVisible, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );

            // Imported again with other settings.
            if ( mImportRevision != mState->mImportSettingsRevision ) {
                mImportRevision = mState->mImportSettingsRevision;
                mPreview.Reload();
                ReadImportSettings();
            }

            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.0f, 0.0f } };
            const auto room{ ImGui::GetContentRegionAvail() };
            const auto sideWidth{ mModel.IsEmpty() ? 0.0f : glm::min( kSideWidth * ImGui::GetFontSize(), room.x * kLargestSideShare ) };
            DrawPicture( { room.x - sideWidth, room.y }, timeStep );

            if ( sideWidth > 0.0f ) {
                ImGui::SameLine();
                DrawSide( room.y );
            }
        }

        ImGui::End();
    }

    // ---------------------------------------------------------------- The picture

    auto MeshPreviewPanel::DrawPicture( const ImVec2 &size, const f32 seconds ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto *animator{ mPreview.GetAnimator() };
        const bool hasClips{ animator && !animator->GetAnimationList().empty() };
        const auto barHeight{ hasClips ? ImGui::GetFrameHeight() + 2.0f * kInset * unit : 0.0f };
        const ImVec2 pictureSize{ size.x, size.y - barHeight };

        ImGui::BeginChild( "Picture", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
        const auto origin{ ImGui::GetCursorScreenPos() };

        mPreview.SetModel( mModel );
        mLook.mImage = mView == View::eNormals ? renderer::FinalImageType::eGBuffer_Normals : renderer::FinalImageType::eTonemap_Output;
        mLook.mHasWireframe = mView == View::eWireframe;
        mLook.mHasCheckers = mView == View::eTextureCoordinates;
        mPreview.SetLook( mLook );
        mLook.mHighlighted = 0; // The list of parts sets it again while the mouse is on one.

        UpdateAnimation( seconds );
        mPreview.Turn( mTurns && !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ? kTurnSpeed * seconds : 0.0f );
        mPreview.Draw( pictureSize, seconds );
        const auto after{ ImGui::GetCursorScreenPos() };
        UpdateFacts();

        if ( !mModel.IsEmpty() ) {
            if ( mView == View::eSkeleton ) {
                DrawSkeleton( origin, pictureSize );
            }

            if ( mShowsBox ) {
                mPreview.DrawBox( imgui::GetColorU32( ThemeColor::eGizmoActive ) );
            }

            // What it is, in the corner below.
            const auto facts{ string::Format( fmt::runtime( MKT_LOC( "mesh_preview_triangles_of" ).c_str() ), FormatCount( mLook.mLod && *mLook.mLod < mFacts.mLevels.size() ? mFacts.mLevels[*mLook.mLod].mTriangles : mFacts.mTriangles ) ) + "\n" + FormatSize() };
            const ImVec2 place{ origin.x + kInset * unit, origin.y + pictureSize.y - kInset * unit - ImGui::CalcTextSize( facts.c_str() ).y };
            auto *draw{ ImGui::GetWindowDrawList() };
            draw->AddText( { place.x + 1.0f, place.y + 1.0f }, imgui::GetColorU32( ThemeColor::eOverlayOutline ), facts.c_str() );
            draw->AddText( place, imgui::GetColorU32( ThemeColor::eOverlayText ), facts.c_str() );

            DrawViews( origin, pictureSize.x );
        }

        ImGui::SetCursorScreenPos( after );
        ImGui::Dummy( { 0.0f, 0.0f } );

        if ( hasClips ) {
            DrawAnimationBar();
        }

        ImGui::EndChild();
    }

    auto MeshPreviewPanel::DrawViews( const ImVec2 &origin, const f32 width ) -> void {
        struct Tool {
            cstr mIcon{};
            cstr mNameKey{};
            bool *mIsOn{};
        };

        static constexpr eastl::array<cstr, 5> kViewKeys{ "mesh_preview_lit", "mesh_preview_wireframe", "mesh_preview_normals", "mesh_preview_uvs", "mesh_preview_skeleton" };
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        const auto names{ MakeNames<View>( kViewKeys ) };
        eastl::array<imgui::widget::Segment, kViewKeys.size()> segments{};

        for ( usize index{}; index < names.size(); ++index ) {
            segments[index].mName = names[index];
        }

        segments[static_cast<usize>( View::eSkeleton )].mIsAvailable = mPreview.GetAnimator() != nullptr;

        const eastl::array<Tool, 4> tools{ {
            { ICON_MD_GRID_ON, "mesh_preview_grid", &mLook.mHasGrid },
            { ICON_MD_CROP_FREE, "mesh_preview_box", &mShowsBox },
            { ICON_MD_AUTORENEW, "mesh_preview_turn", &mTurns },
            { ICON_MD_LIGHTBULB, "mesh_preview_studio", &mLook.mHasFillLights },
        } };
        const auto height{ unit + imgui::widget::GetToolbarPadding().y * 2.0f };
        const auto toolsWidth{ static_cast<f32>( tools.size() ) * kToolWidth * unit };

        // As wide as the room beside the tools, which stand below where there is none.
        const auto viewsWidth{ width - toolsWidth - inset * 3.0f };
        const bool isNarrow{ viewsWidth < kSideWidth * unit };
        ImGui::SetCursorScreenPos( { origin.x + inset, origin.y + inset } );
        ImGui::SetNextItemAllowOverlap();

        if ( ImGui::BeginChild( "Views", { isNarrow ? width - inset * 2.0f : viewsWidth, height }, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar ) ) {
            auto view{ static_cast<usize>( mView ) };

            if ( imgui::widget::SegmentedControl( "View", segments, view ) ) {
                mView = static_cast<View>( view );
            }
        }

        ImGui::EndChild();

        const ImVec2 corner{ origin.x + width - inset - toolsWidth, origin.y + inset + ( isNarrow ? height + inset * 0.5f : 0.0f ) };
        ImGui::GetWindowDrawList()->AddRectFilled( corner, { corner.x + toolsWidth, corner.y + height }, imgui::GetColorU32( ThemeColor::eOverlayBackground ), ImGui::GetStyle().FrameRounding );
        ImGui::SetCursorScreenPos( corner );
        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f } );

        for ( const auto &tool: tools ) {
            if ( imgui::widget::ToggleIconButton( tool.mNameKey, tool.mIcon, *tool.mIsOn, { kToolWidth * unit, height } ) ) {
                *tool.mIsOn = !*tool.mIsOn;
            }

            imgui::widget::TooltipText( MKT_LOC( tool.mNameKey ) );
            ImGui::SameLine();
        }

        ImGui::PopStyleColor();
        ImGui::NewLine();
    }

    auto MeshPreviewPanel::DrawSkeleton( const ImVec2 &origin, const ImVec2 &size ) const -> void {
        ImGui::GetWindowDrawList()->AddRectFilled( origin, { origin.x + size.x, origin.y + size.y }, ImGui::GetColorU32( ImVec4{ 0.0f, 0.0f, 0.0f, kSkeletonShade } ) );
        const auto bone{ mPreview.FindBoneUnderPointer() };
        mPreview.DrawBones( bone );

        if ( const auto *animator{ mPreview.GetAnimator() }; animator && bone >= 0 ) {
            const auto name{ animator->GetModel()->GetSkeleton()->GetJointLabel( bone ) };
            ImGui::SetTooltip( "%.*s", static_cast<int>( name.size() ), name.data() );
        }
    }

    auto MeshPreviewPanel::DrawAnimationBar() -> void {
        const auto *animator{ mPreview.GetAnimator() };
        const auto unit{ ImGui::GetFontSize() };

        if ( imgui::widget::BeginStrip( "Animation", { 0.0f, 0.0f }, { kInset * unit, kInset * unit } ) && animator ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ kInset * unit, kInset * unit * 0.5f } };
            const auto side{ ImGui::GetFrameHeight() };

            if ( imgui::widget::IconButton( "Play", mPlays ? ICON_MD_PAUSE : ICON_MD_PLAY_ARROW, { side * 1.3f, side } ) ) {
                mPlays = !mPlays;
            }

            imgui::widget::TooltipText( MKT_LOC( mPlays ? "anim_pause" : "anim_play" ) );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( kClipWidth * unit );

            if ( imgui::widget::BeginDropdown( "##Clip", mClip.c_str() ) ) {
                eastl::vector<eastl::string_view> names{};

                for ( const auto &[name, clip]: animator->GetAnimationList() ) {
                    names.push_back( name );
                }

                eastl::sort( names.begin(), names.end() );

                for ( const auto name: names ) {
                    if ( ImGui::Selectable( name.data(), name == mClip ) ) {
                        mClip = name;
                        mTime = 0.0;
                    }
                }

                ImGui::EndCombo();
            }

            const auto *current{ animator->GetCurrentAnimation() };
            const auto duration{ current ? static_cast<f64>( current->GetDuration() ) : 0.0 };
            const auto time{ string::Format( "{:.2f} / {:.2f} s", mTime, duration ) };
            auto place{ static_cast<f32>( mTime ) };
            ImGui::SameLine();
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize( time.c_str() ).x - kInset * unit );

            if ( ImGui::SliderFloat( "##Time", &place, 0.0f, static_cast<f32>( duration ), "", ImGuiSliderFlags_NoInput ) ) {
                mTime = place;
                mPlays = false;
            }

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( time.c_str() );
        }

        ImGui::EndChild();
    }

    // ---------------------------------------------------------------- Beside it

    auto MeshPreviewPanel::DrawSide( const f32 height ) -> void {
        static constexpr eastl::array<cstr, 3> kTabKeys{ "mesh_preview_model", "mesh_preview_parts", "mesh_preview_materials" };
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        const auto buttons{ glm::ceil( ( ImGui::GetFrameHeight() + kActionExtraHeight ) * 2.0f + inset * 3.0f ) };

        ImGui::BeginChild( "Side", { 0.0f, height }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
        const auto names{ MakeNames<Tab>( kTabKeys ) };
        auto tab{ static_cast<usize>( mTab ) };

        if ( imgui::widget::TabStrip( "Tabs", names, tab ) ) {
            mTab = static_cast<Tab>( tab );
        }

        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, inset } };
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ inset * 0.5f, inset * 0.5f } };

            if ( ImGui::BeginChild( "Page", { 0.0f, ImGui::GetContentRegionAvail().y - buttons }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                switch ( mTab ) {
                    case Tab::eParts:
                        DrawPartsPage();
                        break;
                    case Tab::eMaterials:
                        DrawMaterialsPage();
                        break;
                    default:
                        DrawModelPage();
                        break;
                }
            }

            ImGui::EndChild();
        }

        if ( imgui::widget::BeginStrip( "Actions", { 0.0f, 0.0f }, { inset, inset } ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ inset * 0.5f, inset * 0.5f } };
            DrawActions();
        }

        ImGui::EndChild();
        ImGui::EndChild();
    }

    auto MeshPreviewPanel::DrawModelPage() -> void {
        if ( imgui::widget::Section( "mesh_preview_shape", true ) && BeginPropertyTable( "Shape" ) ) {
            ValueRow( "mesh_preview_triangles", FormatCount( mFacts.mTriangles ) );
            ValueRow( "mesh_preview_vertices", FormatCount( mFacts.mVertices ) );
            ValueRow( "mesh_preview_parts", FormatCount( mFacts.mParts.size() ) );
            ValueRow( "mesh_preview_materials", FormatCount( CollectMaterials().size() ) );
            ValueRow( "mesh_preview_size", FormatSize() );
            ImGui::EndTable();
        }

        if ( mFacts.mBones > 0 && imgui::widget::Section( "mesh_preview_skeleton", true ) && BeginPropertyTable( "Skeleton" ) ) {
            const auto *animator{ mPreview.GetAnimator() };
            ValueRow( "mesh_preview_bones", FormatCount( mFacts.mBones ) );
            ValueRow( "mesh_preview_bones_per_vertex", string::Format( fmt::runtime( MKT_LOC( "mesh_preview_up_to" ).c_str() ), mFacts.mBonesPerVertex ) );
            ValueRow( "mesh_preview_clips", FormatCount( animator ? animator->GetAnimationList().size() : 0 ) );
            ImGui::EndTable();
        }

        if ( mFacts.mLevels.size() > 1 && imgui::widget::Section( "lod_title", true ) ) {
            DrawDetail();
        }

        if ( imgui::widget::Section( "mesh_preview_memory", true ) && BeginPropertyTable( "Memory" ) ) {
            const auto [count, bytes]{ MeasureTextures() };
            ValueRow( "mesh_preview_on_disk", FormatBytes( mBytes ) );
            ValueRow( "mesh_preview_meshes", FormatBytes( mFacts.mMeshBytes ) );
            ValueRow( "mesh_preview_textures", count > 0 ? string::Format( "{} ({})", FormatBytes( bytes ), count ) : eastl::string{ "-" } );
            ImGui::EndTable();
        }

        if ( imgui::widget::Section( "mesh_preview_import", true ) ) {
            DrawImport();
        }
    }

    // How far away each level is drawn, and what is left of the triangles. A click on a level shows it.
    auto MeshPreviewPanel::DrawDetail() -> void {
        const auto accent{ imgui::GetColor( ThemeColor::eAccent ) };
        const ImVec2 bar{ ImGui::GetContentRegionAvail().x, ImGui::GetTextLineHeight() * kBarHeight };
        eastl::vector<f32> heights{};

        for ( const auto &level: mFacts.mLevels ) {
            heights.push_back( level.mHeight );
        }

        DrawLevelBar( ImGui::GetCursorScreenPos(), bar, heights );
        ImGui::Dummy( bar );
        imgui::widget::TooltipText( MKT_LOC( "mesh_preview_levels_help" ) );

        if ( !ImGui::BeginTable( "Levels", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        for ( const auto *key: { "lod_level", "lod_triangles", "mesh_preview_share", "lod_error", "lod_from" } ) {
            ImGui::TableSetupColumn( MKT_LOC( key ).c_str() );
        }

        ImGui::TableHeadersRow();

        const auto drawRow{ [&]( const eastl::optional<u32> level, const std::initializer_list<eastl::string> &cells ) {
            const bool isPicked{ mLook.mLod == level };
            const imgui::ImGuiScopedColor text{ ImGuiCol_Text, isPicked ? accent : ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
            ImGui::PushID( level ? static_cast<int>( *level ) : -1 );
            ImGui::TableNextRow();

            for ( const auto &cell: cells ) {
                ImGui::TableNextColumn();

                if ( &cell != cells.begin() ) {
                    ImGui::TextUnformatted( cell.c_str() );
                }
                else if ( ImGui::Selectable( cell.c_str(), isPicked, ImGuiSelectableFlags_SpanAllColumns ) ) {
                    mLook.mLod = level;
                }
            }

            ImGui::PopID();
        } };

        drawRow( {}, { MKT_LOC( "mesh_preview_auto" ) } );

        for ( usize index{}; index < mFacts.mLevels.size(); ++index ) {
            const auto &level{ mFacts.mLevels[index] };
            const auto share{ static_cast<f32>( level.mTriangles ) / static_cast<f32>( eastl::max<u64>( mFacts.mLevels.front().mTriangles, 1 ) ) };
            drawRow( static_cast<u32>( index ), {
                string::Format( "{}", index ),
                FormatCount( level.mTriangles ),
                string::Format( "{:.0f} %", share * kPercent ),
                index == 0 ? eastl::string{ "-" } : string::Format( "{:.2f} cm", level.mError * kCentimeters ),
                index == 0 ? eastl::string{ "-" } : string::Format( "{:.1f} %", level.mHeight * kPercent ),
            } );
        }

        ImGui::EndTable();
    }

    // The file, and what was chosen for it. Changed with Import again.
    auto MeshPreviewPanel::DrawImport() const -> void {
        if ( !BeginPropertyTable( "Import" ) ) {
            return;
        }

        const auto &modes{ MKT_LOC( "asset_import_missing_normals_modes" ) };
        const auto *mode{ modes.c_str() };

        // The names follow each other, each with a zero at its end.
        for ( auto skipped{ static_cast<u32>( mImport.mMissingNormals.mMode ) }; skipped > 0; --skipped ) {
            mode += std::strlen( mode ) + 1;
        }

        const auto answer{ []( const bool isOn ) { return MKT_LOC( isOn ? "inspector_mesh_yes" : "inspector_mesh_no" ); } };
        ValueRow( "mesh_preview_kind", GetKind( mModel ) );
        ValueRow( mIsInProject ? "mesh_preview_in_project" : "mesh_preview_path", mShownPath );
        ValueRow( "asset_import_missing_normals", mode );
        ValueRow( "asset_import_combine_meshes", answer( mImport.mCombineMeshes ) );
        ValueRow( "asset_import_virtual_geometry", answer( mImport.mVirtualGeometry ) );

        if ( mImport.mVirtualGeometry ) {
            ValueRow( "asset_import_keep_full_mesh", answer( !mImport.mStandIn.mIsUsed ) );
        }

        if ( mImport.mAnimeMaterials ) {
            ValueRow( "asset_import_anime", answer( true ) );
        }

        ImGui::EndTable();
    }

    // The textures of all its materials, each once.
    auto MeshPreviewPanel::MeasureTextures() const -> eastl::pair<u32, u64> {
        ankerl::unordered_dense::set<const renderer::rhi::ITexture *> known{};
        u64 bytes{};

        for ( const auto &material: CollectMaterials() ) {
            const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( material.GetPtr() ) };

            for ( u32 type{}; surface && type < static_cast<u32>( material::MapType::eCount ); ++type ) {
                if ( const auto texture{ surface->GetTexture( static_cast<material::MapType>( type ) ) }; texture && known.insert( texture.GetPtr() ).second ) {
                    bytes += texture->GetStorageSizeBytes();
                }
            }
        }

        return { static_cast<u32>( known.size() ), bytes };
    }

    auto MeshPreviewPanel::DrawPartsPage() -> void {
        auto *world{ mPreview.GetWorld() };

        if ( !world || mFacts.mParts.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "mesh_preview_no_parts" ).c_str() );
            return;
        }

        auto &registry{ world->GetRegistry() };
        const auto unit{ ImGui::GetFontSize() };
        const auto side{ ImGui::GetFrameHeight() };
        const bool hasHidden{ eastl::any_of( mFacts.mParts.begin(), mFacts.mParts.end(), [&]( const Part &part ) { return registry.valid( part.mEntity ) && !registry.get<scene::TagComponent>( part.mEntity ).IsActive(); } ) };

        if ( hasHidden && ImGui::Button( MKT_LOC( "mesh_preview_show_all" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            for ( const auto &part: mFacts.mParts ) {
                registry.get<scene::TagComponent>( part.mEntity ).SetActive( true );
            }
        }

        ImGuiListClipper clipper{};
        const auto rowHeight{ ImGui::GetTextLineHeight() * 2.0f + kInset * unit };
        clipper.Begin( static_cast<int>( mFacts.mParts.size() ), rowHeight + ImGui::GetStyle().ItemSpacing.y );

        while ( clipper.Step() ) {
            for ( auto index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                const auto &part{ mFacts.mParts[static_cast<usize>( index )] };

                if ( !registry.valid( part.mEntity ) ) {
                    continue;
                }

                auto &tag{ registry.get<scene::TagComponent>( part.mEntity ) };
                const auto start{ ImGui::GetCursorPos() };
                const auto origin{ ImGui::GetCursorScreenPos() };
                const auto width{ ImGui::GetContentRegionAvail().x };
                const auto padding{ kInset * unit * 0.5f };
                ImGui::PushID( index );
                ImGui::GetWindowDrawList()->AddRectFilled( origin, { origin.x + width, origin.y + rowHeight }, ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );

                if ( ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect( origin, { origin.x + width, origin.y + rowHeight } ) ) {
                    mLook.mHighlighted = tag.IsActive() ? static_cast<u32>( part.mEntity ) : 0;
                }

                // Two lines of text, and the eye at the end.
                ImGui::PushStyleVar( ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ( tag.IsActive() ? 1.0f : kHiddenOpacity ) );
                ImGui::PushClipRect( origin, { origin.x + width - side * 1.5f, origin.y + rowHeight }, true );
                ImGui::SetCursorPos( { start.x + padding * 2.0f, start.y + padding } );
                ImGui::TextUnformatted( part.mName.c_str() );
                ImGui::SetCursorPos( { start.x + padding * 2.0f, start.y + padding + ImGui::GetTextLineHeight() } );
                ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "mesh_preview_triangles_of" ).c_str() ), FormatCount( part.mTriangles ) ).c_str() );
                ImGui::PopClipRect();
                ImGui::PopStyleVar();

                ImGui::SetCursorPos( { start.x + width - side - padding, start.y + ( rowHeight - side ) * 0.5f } );

                if ( imgui::widget::IconButton( "Eye", tag.IsActiveSelf() ? ICON_MD_VISIBILITY : ICON_MD_VISIBILITY_OFF, { side, side } ) ) {
                    tag.SetActive( !tag.IsActiveSelf() );
                }

                imgui::widget::TooltipText( MKT_LOC( tag.IsActiveSelf() ? "mesh_preview_hide" : "mesh_preview_show" ) );
                ImGui::SetCursorPos( start );
                ImGui::Dummy( { width, rowHeight } );
                ImGui::PopID();
            }
        }
    }

    auto MeshPreviewPanel::CollectMaterials() const -> eastl::vector<material::MaterialHandle> {
        eastl::vector<material::MaterialHandle> materials{};
        ankerl::unordered_dense::set<const material::IMaterial *> known{};

        for ( const auto &part: mFacts.mParts ) {
            if ( auto material{ mPreview.GetMaterial( part.mEntity ) }; material && known.insert( material.GetPtr() ).second ) {
                materials.push_back( eastl::move( material ) );
            }
        }

        return materials;
    }

    auto MeshPreviewPanel::DrawMaterialsPage() -> void {
        const auto materials{ CollectMaterials() };

        if ( materials.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "mesh_preview_no_materials" ).c_str() );
        }

        const auto inset{ kInset * ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar gap{ ImGuiStyleVar_ItemSpacing, ImVec2{ inset, kCardGap * ImGui::GetFontSize() } };

        for ( const auto &material: materials ) {
            ImGui::PushID( material.GetPtr() );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{ inset, inset } );
            const auto isVisible{ ImGui::BeginChild( "Material", { 0.0f, 0.0f }, ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY ) };
            ImGui::PopStyleVar();

            if ( isVisible ) {
                DrawMaterial( material );
            }

            ImGui::EndChild();
            ImGui::PopID();
        }
    }

    auto MeshPreviewPanel::DrawMaterial( const material::MaterialHandle &material ) const -> void {
        const auto side{ kPictureSide * ImGui::GetFontSize() };

        if ( const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( material.GetPtr() ) } ) {
            const auto &parameters{ surface->GetOpenPbr() };
            const auto texture{ surface->GetTexture( material::MapType::eBaseColor ) };
            const auto origin{ ImGui::GetCursorScreenPos() };
            const ImVec2 end{ origin.x + side, origin.y + side };
            const auto rounding{ ImGui::GetStyle().FrameRounding };
            ImGui::Dummy( { side, side } );

            if ( texture ) {
                ShowTextureHoverTooltip( texture );
                DrawPreviewImage( ImGui::GetWindowDrawList(), origin, end, texture, rounding );
            }
            else {
                const auto &color{ parameters.mBase.mColor };
                ImGui::GetWindowDrawList()->AddRectFilled( origin, end, ImGui::ColorConvertFloat4ToU32( { color.x, color.y, color.z, 1.0f } ), rounding );
            }

            ImGui::SameLine();
            ImGui::BeginGroup();
            imgui::widget::StrongText( material->GetName().c_str() );

            if ( const auto path{ surface->GetTexturePath( material::MapType::eBaseColor ) }; !path.IsEmpty() ) {
                ImGui::TextDisabled( "%s", eastl::string{ path.GetFilename() }.c_str() );
            }

            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "mesh_preview_roughness" ).c_str() ), parameters.mSpecular.mRoughness ).c_str() );
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "mesh_preview_metal" ).c_str() ), parameters.mBase.mMetalness ).c_str() );
            ImGui::EndGroup();
        }
        else {
            imgui::widget::StrongText( material->GetName().c_str() );
        }

        if ( ImGui::Button( MKT_LOC( "mesh_preview_open_material" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            mState->mOpen.mMaterial.Request( core::Ref<asset::Material>::New( material ) );
        }

        imgui::widget::TooltipText( MKT_LOC( "mesh_preview_open_material_help" ) );
    }

    auto MeshPreviewPanel::DrawActions() const -> void {
        const bool canPlace{ mState->mActiveScene && !mState->mRuntimeActive && !mState->mViewerMode };
        const auto half{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };
        const auto height{ ImGui::GetFrameHeight() + kActionExtraHeight };
        ImGui::BeginDisabled( !canPlace );

        if ( imgui::widget::AccentButton( MKT_LOC( "mesh_preview_place" ).c_str(), { -FLT_MIN, height } ) ) {
            mState->mCommands.mPlaceAssetInView( mModel );
        }

        ImGui::EndDisabled();
        ImGui::BeginDisabled( mState->mViewerMode );

        if ( ImGui::Button( MKT_LOC( "mesh_preview_import_again" ).c_str(), { half, height } ) ) {
            mState->mCommands.mImportAgain( mModel );
        }

        ImGui::EndDisabled();
        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "content_browser_show_in_explorer" ).c_str(), { half, height } ) ) {
            filesystem::OpenInExplorer( mModel );
        }
    }
}// namespace mikoto::editor
