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


#include <filesystem>

#include <imgui.h>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Application/BackgroundTasks.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>

#include <Logging/Logger.hh>

#include <Panels/FracturePanel.hh>

#include <Scene/Component.hh>
#include <Scene/Components/DestructibleComponent.hh>
#include <Scene/DebugDraw.hh>
#include <Scene/Systems/DestructibleSystem.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr ImVec2 kFirstSize{ 460.0f, 720.0f };
    static constexpr ImVec4 kWarningColor{ 1.0f, 0.72f, 0.3f, 1.0f };
    static constexpr cstr kTaskKey{ "Fracture" };
    static constexpr cstr kFolder{ "Fractures" };
    static constexpr cstr kMaterialPayload{ "CONTENT_BROWSER_TEXT_MATERIAL" };

    static constexpr f32 kMaxMetres{ 1'000.0f };
    static constexpr f32 kMillimetre{ 0.001f };
    static constexpr f32 kLitre{ 0.001f };
    static constexpr int kMostPieces{ 2'000 };

    // Neighbouring numbers get colors far apart: the golden ratio around the circle of hues.
    static constexpr f32 kGoldenShare{ 0.618034f };
    static constexpr float4 kStrongBond{ 0.35f, 0.9f, 0.45f, 1.0f };
    static constexpr float4 kWeakBond{ 1.0f, 0.4f, 0.3f, 1.0f };
    static constexpr float4 kMarkColor{ 1.0f, 0.75f, 0.2f, 1.0f };

    static constexpr eastl::array<cstr, static_cast<usize>( FracturePattern::eCount )> kPatternKeys{
        "fracture_even",
        "fracture_clusters",
        "fracture_line",
        "fracture_impact",
        "fracture_slices",
        "fracture_bricks",
        "fracture_picture",
    };

    static auto GetActorID( const scene::Actor &actor ) -> u64 {
        return actor.GetComponent<scene::TagComponent>().GetGuid();
    }

    static auto Help( const cstr key ) -> void {
        imgui::widget::ItemTooltip( "%s", MKT_LOC( string::Format( "{}_help", key ) ).c_str() );
    }

    static auto DrawFloat( const cstr key, f32 &value, const float2 &bounds, const cstr format ) -> void {
        DrawFloatProperty( MKT_LOC( key ), &value, bounds, format, true );
        Help( key );
    }

    // A small length or volume in a unit that reads well.
    static auto DrawScaled( const cstr key, f32 &value, const f32 unit, const float2 &bounds, const cstr format ) -> void {
        f32 shown{ value / unit };

        if ( DrawFloatProperty( MKT_LOC( key ), &shown, bounds, format, true ) ) {
            value = shown * unit;
        }

        Help( key );
    }

    static auto DrawCount( const cstr key, u32 &value, const int smallest, const int largest ) -> void {
        int count{ static_cast<int>( value ) };

        if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( key ) ).c_str(), &count, smallest, largest, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
            value = static_cast<u32>( count );
        }

        Help( key );
    }

    static auto DrawVector( const cstr key, float3 &value, const float2 &bounds, const cstr format ) -> void {
        DrawFloatVectorProperty( MKT_LOC( key ), &value.x, 3, bounds, format, true );
        Help( key );
    }

    static auto DrawPicture( FractureCut &cut ) -> void {
        const eastl::string caption{ cut.mPicture.IsEmpty() ? MKT_LOC( "fracture_choose_picture" ) : eastl::string{ cut.mPicture.GetFilename() } };

        if ( ImGui::Button( string::Format( "{}{}", caption, PropertyLabel( MKT_LOC( "fracture_picture_file" ) ) ).c_str() ) ) {
            const auto selected{ filesystem::OpenFileDialog( { { "PNG, JPG, TGA, BMP", "png,jpg,jpeg,tga,bmp" } } ) };
            cut.mPicture = selected.IsEmpty() ? cut.mPicture : selected;
        }

        Help( "fracture_picture_file" );
        DrawFloat( "fracture_picture_size", cut.mPictureSize, { 0.0f, kMaxMetres }, "%.2f m" );
    }

    static auto DrawPattern( FractureCut &cut ) -> void {
        static constexpr float2 kPlaces{ -kMaxMetres, kMaxMetres };
        static constexpr float2 kUnitRange{ -1.0f, 1.0f };

        switch ( cut.mPattern ) {
            case FracturePattern::eEven:
                DrawCount( "fracture_pieces", cut.mPieces, 2, kMostPieces );
                DrawVector( "fracture_stretch", cut.mStretch, { 0.01f, 100.0f }, "%.2f" );
                break;
            case FracturePattern::eClusters:
                DrawCount( "fracture_cluster_count", cut.mClusters, 1, 200 );
                DrawCount( "fracture_cluster_pieces", cut.mPieces, 1, 500 );
                DrawFloat( "fracture_cluster_radius", cut.mRadius, { 0.001f, kMaxMetres }, "%.3f m" );
                break;
            case FracturePattern::eLine:
                DrawVector( "fracture_line_start", cut.mPoint, kPlaces, "%.2f m" );
                DrawVector( "fracture_line_end", cut.mEnd, kPlaces, "%.2f m" );
                DrawCount( "fracture_line_pieces", cut.mPieces, 1, kMostPieces );
                DrawFloat( "fracture_line_radius", cut.mRadius, { 0.001f, kMaxMetres }, "%.3f m" );
                break;
            case FracturePattern::eImpact:
                DrawVector( "fracture_impact_point", cut.mPoint, kPlaces, "%.2f m" );
                DrawVector( "fracture_impact_normal", cut.mNormal, kUnitRange, "%.2f" );
                DrawFloat( "fracture_impact_radius", cut.mRadius, { 0.001f, kMaxMetres }, "%.3f m" );
                DrawCount( "fracture_rings", cut.mRings, 1, 50 );
                DrawCount( "fracture_spokes", cut.mSpokes, 2, 100 );
                DrawFloat( "fracture_unevenness", cut.mUnevenness, { 0.0f, 1.0f }, "%.2f" );
                break;
            case FracturePattern::eSlices: {
                int slices[3]{ static_cast<int>( cut.mSlices.x ), static_cast<int>( cut.mSlices.y ), static_cast<int>( cut.mSlices.z ) };

                if ( ImGui::SliderInt3( PropertyLabel( MKT_LOC( "fracture_slice_counts" ) ).c_str(), slices, 0, 50, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                    cut.mSlices = { static_cast<u32>( slices[0] ), static_cast<u32>( slices[1] ), static_cast<u32>( slices[2] ) };
                }

                Help( "fracture_slice_counts" );
                DrawFloat( "fracture_unevenness", cut.mUnevenness, { 0.0f, 1.0f }, "%.2f" );
                break;
            }
            case FracturePattern::eBricks:
                DrawVector( "fracture_brick_size", cut.mBrick, { 0.005f, 100.0f }, "%.3f m" );
                DrawFloat( "fracture_unevenness", cut.mUnevenness, { 0.0f, 1.0f }, "%.2f" );
                break;
            default:
                DrawPicture( cut );
                DrawVector( "fracture_picture_normal", cut.mNormal, kUnitRange, "%.2f" );

                if ( cut.mPictureSize > 0.0f ) {
                    DrawVector( "fracture_picture_place", cut.mPoint, kPlaces, "%.2f m" );
                }

                break;
        }
    }

    // Which pieces of the round before are cut again.
    static auto DrawLimits( FractureCut &cut ) -> void {
        DrawScaled( "fracture_only_larger", cut.mSmallest, kLitre, { 0.0f, 1.0e6f }, "%.2f l" );
        DrawFloat( "fracture_only_near", cut.mReach, { 0.0f, kMaxMetres }, "%.2f m" );

        if ( cut.mReach > 0.0f ) {
            DrawVector( "fracture_near_center", cut.mCenter, { -kMaxMetres, kMaxMetres }, "%.2f m" );
        }
    }

    FracturePanel::FracturePanel( const FracturePanelCreateInfo &info )
        : Panel{ "Fracture", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState },
          mTasks{ info.mTasks } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MDI_BOX_CUTTER, mPanelName );
        mPanelIsVisible = false;
    }

    auto FracturePanel::EndPreview() -> void {
        auto *world{ mEditorState->mActiveScene };
        auto *actor{ world && world == mWorld ? world->FindByID( mActor ) : nullptr };

        if ( actor && actor->HasComponent<scene::DestructibleComponent>() ) {
            actor->GetComponent<scene::DestructibleComponent>().mSpread = 0.0f;
        }
    }

    auto FracturePanel::UpdateActor( scene::World &world ) -> scene::Actor * {
        auto *selected{ mEditorState->mSelectedEntity };
        auto *actor{ selected && selected->HasComponent<scene::DestructibleComponent>() ? selected : nullptr };
        const u64 id{ actor ? GetActorID( *actor ) : 0 };

        if ( mActor != id || mWorld != &world ) {
            EndPreview();
            mActor = id;
            mWorld = &world;
            mFracture.reset();
            mEdges.clear();
            mUndoGesture = {};
            mRecipe = MakeFractureRecipe( BreakableMaterial::eConcrete, float3{ 1.0f } );
        }

        // The file remembers how it was cut.
        if ( const auto fracture{ actor ? actor->GetComponent<scene::DestructibleComponent>().GetFracture() : nullptr }; fracture != mFracture ) {
            mFracture = fracture;
            mEdges = fracture ? FindFractureEdges( *fracture ) : eastl::vector<FractureEdge>{};

            if ( fracture && !fracture->mRecipe.empty() ) {
                mRecipe = FractureRecipe::FromText( fracture->mRecipe );
            }
        }

        return actor;
    }

    auto FracturePanel::DrawStart( scene::Actor *selected ) -> void {
        ImGui::TextWrapped( "%s", MKT_LOC( "fracture_none" ).c_str() );

        if ( !selected ) {
            return;
        }

        const auto meshes{ scene::DestructibleSystem::CollectMeshes( *mEditorState->mActiveScene, selected->Get(), true ) };
        ImGui::BeginDisabled( meshes.empty() );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_ADD, MKT_LOC( "fracture_make_breakable" ) ).c_str() ) ) {
            const u64 id{ GetActorID( *selected ) };
            const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "fracture_make_breakable" ), eastl::span<const u64>{ &id, 1 } };
            auto &component{ selected->AddComponent<scene::DestructibleComponent>() };

            // Its own mesh, or else those of the actors under it.
            component.mIncludesChildren = !selected->HasComponent<scene::MeshComponent>();
            ApplyBreakableMaterial( component, BreakableMaterial::eConcrete );
            mEditorState->mHasUnsavedChanges = true;
        }

        ImGui::EndDisabled();
    }

    auto FracturePanel::DrawCuts() -> void {
        ImGui::SeparatorText( MKT_LOC( "fracture_cuts" ).c_str() );
        usize removed{ mRecipe.mCuts.size() };

        eastl::string patterns{};

        for ( const auto key: kPatternKeys ) {
            patterns += MKT_LOC( key );
            patterns.push_back( '\0' );
        }

        for ( usize index{}; index < mRecipe.mCuts.size(); ++index ) {
            auto &cut{ mRecipe.mCuts[index] };
            ImGui::PushID( static_cast<int>( index ) );

            const bool isOpen{ ImGui::TreeNodeEx( "##cut", ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen, "%s",
                string::Format( "{} {}", MKT_LOC( "fracture_cut" ), index + 1 ).c_str() ) };
            ImGui::SameLine( ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight() );

            if ( imgui::widget::IconButton( "##remove", ICON_MD_DELETE, ImVec2{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                removed = index;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "fracture_cut_remove" ).c_str() );

            if ( isOpen ) {
                int pattern{ static_cast<int>( cut.mPattern ) };

                if ( DrawComboProperty( MKT_LOC( "fracture_pattern" ), &pattern, patterns.c_str() ) ) {
                    cut.mPattern = static_cast<FracturePattern>( pattern );
                }

                Help( "fracture_pattern" );
                DrawPattern( cut );

                if ( index != 0 ) {
                    DrawLimits( cut );
                }

                ImGui::TreePop();
            }

            ImGui::PopID();
        }

        if ( removed < mRecipe.mCuts.size() ) {
            mRecipe.mCuts.erase( mRecipe.mCuts.begin() + static_cast<std::ptrdiff_t>( removed ) );
        }

        ImGui::BeginDisabled( mRecipe.mCuts.size() + ( mRecipe.mIsByPart ? 1 : 0 ) >= asset::kMaxFractureLevels );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_ADD, MKT_LOC( "fracture_cut_add" ) ).c_str() ) ) {
            static constexpr u32 kNextPieces{ 6 };
            mRecipe.mCuts.push_back( FractureCut{ .mPieces = kNextPieces } );
        }

        ImGui::EndDisabled();
        Help( "fracture_cut_add" );
    }

    auto FracturePanel::DrawFaces( scene::DestructibleComponent &component ) -> void {
        ImGui::SeparatorText( MKT_LOC( "fracture_faces" ).c_str() );
        DrawPathProperty( MKT_LOC( "destructible_inside_material" ).c_str(), component.mInsideMaterial, kMaterialPayload, "destructible_inside_material_help" );
        DrawFloat( "fracture_inside_scale", mRecipe.mInsideScale, { 0.01f, 100.0f }, "%.2f /m" );
        DrawScaled( "fracture_roughness", mRecipe.mRoughness, kMillimetre, { 0.0f, 1'000.0f }, "%.1f mm" );

        if ( mRecipe.mRoughness > 0.0f ) {
            DrawScaled( "fracture_roughness_size", mRecipe.mRoughnessSize, kMillimetre, { 1.0f, 10'000.0f }, "%.0f mm" );
        }

        ImGui::SeparatorText( MKT_LOC( "fracture_mesh" ).c_str() );
        DrawSwitchProperty( MKT_LOC( "fracture_children" ), component.mIncludesChildren );
        Help( "fracture_children" );
        DrawSwitchProperty( MKT_LOC( "fracture_by_part" ), mRecipe.mIsByPart );
        Help( "fracture_by_part" );
        DrawScaled( "fracture_thickness", mRecipe.mThickness, kMillimetre, { 0.0f, 10'000.0f }, "%.1f mm" );
        DrawScaled( "fracture_merge", mRecipe.mMergeBelow, kLitre, { 0.0f, 1.0e6f }, "%.3f l" );
        DrawCount( "fracture_hulls", mRecipe.mMostHulls, 1, 16 );
    }

    auto FracturePanel::DrawRecipe( scene::DestructibleComponent &component, const scene::Actor &actor ) -> void {
        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "destructible_material" ) ).c_str(), MKT_LOC( "fog_preset_choose" ).c_str() ) ) {
            for ( usize index{}; index < kBreakableMaterialKeys.size(); ++index ) {
                if ( !ImGui::Selectable( MKT_LOC( kBreakableMaterialKeys[index] ).c_str() ) ) {
                    continue;
                }

                // Its size decides which way glass and planks lie.
                const auto material{ static_cast<BreakableMaterial>( index ) };
                const auto scale{ glm::abs( actor.GetComponent<scene::TransformComponent>().GetScale() ) };
                float3 lowest{ eastl::numeric_limits<f32>::max() };
                float3 highest{ -eastl::numeric_limits<f32>::max() };

                for ( const auto &source: CollectFractureSources( *mWorld, actor, component.mIncludesChildren ) ) {
                    for ( const auto &vertex: source.mVertices ) {
                        lowest = glm::min( lowest, vertex.mPosition );
                        highest = glm::max( highest, vertex.mPosition );
                    }
                }

                ApplyBreakableMaterial( component, material );
                mRecipe = MakeFractureRecipe( material, glm::max( highest - lowest, float3{ 0.0f } ) * float3{ scale } );

                for ( auto &cut: mRecipe.mCuts ) {
                    cut.mPoint = ( lowest + highest ) * 0.5f * float3{ scale };
                }
            }

            ImGui::EndCombo();
        }

        Help( "destructible_material" );
        DrawCuts();
        DrawFaces( component );
        int seed{ static_cast<int>( mRecipe.mSeed ) };
        ImGui::SeparatorText( MKT_LOC( "fracture_result" ).c_str() );

        if ( ImGui::InputInt( PropertyLabel( MKT_LOC( "fracture_seed" ) ).c_str(), &seed ) ) {
            mRecipe.mSeed = static_cast<u32>( glm::max( seed, 1 ) );
        }

        Help( "fracture_seed" );
    }

    auto FracturePanel::DrawResult( const scene::DestructibleComponent &component ) -> void {
        const auto warn{ []( const eastl::string &text ) {
            ImGui::PushStyleColor( ImGuiCol_Text, kWarningColor );
            ImGui::TextWrapped( "%s", string::Format( "{} {}", ICON_MD_WARNING, text ).c_str() );
            ImGui::PopStyleColor();
        } };

        if ( mReport.mActor == mActor ) {
            if ( !mReport.mError.empty() ) {
                warn( mReport.mError );
            }

            if ( mReport.mWasOpen ) {
                warn( MKT_LOC( "fracture_open_mesh" ) );
            }

            if ( mReport.mFailures != 0 ) {
                warn( string::Format( fmt::runtime( MKT_LOC( "fracture_failures" ).c_str() ), mReport.mFailures ) );
            }
        }

        if ( mFracture ) {
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "fracture_counts" ).c_str() ), mFracture->mPieces.size(), mFracture->mBonds.size(),
                mFracture->mLevelCount, mFracture->mIndices.size() / 3 ).c_str() );
        }
        else if ( !component.mFracture.IsEmpty() ) {
            warn( MKT_LOC( "destructible_unreadable" ) );
        }
    }

    auto FracturePanel::StartCutting( const scene::World &world, const scene::Actor &actor ) -> void {
        const auto &component{ actor.GetComponent<scene::DestructibleComponent>() };
        const u64 id{ GetActorID( actor ) };
        mReport = { .mActor = id };

        const auto assets{ mEditorState->mCommands.mGetProjectAssets ? mEditorState->mCommands.mGetProjectAssets() : filesystem::Path{} };

        if ( component.mFracture.IsEmpty() && assets.IsEmpty() ) {
            mReport.mError = MKT_LOC( "fracture_needs_project" );
            return;
        }

        auto input{ eastl::make_shared<FractureInput>( FractureInput{
            .mSources = CollectFractureSources( world, actor, component.mIncludesChildren ),
            .mScale = glm::abs( float3{ actor.GetComponent<scene::TransformComponent>().GetScale() } ),
            .mRecipe = mRecipe,
        } ) };

        if ( input->mSources.empty() ) {
            mReport.mError = MKT_LOC( "fracture_no_mesh" );
            return;
        }

        // Copies of an actor share the file, so cutting one cuts them all.
        auto file{ component.mFracture };

        if ( file.IsEmpty() ) {
            const auto name{ string::Format( "Pieces_{:x}{}", id, asset::Fracture::kExtension ) };
            file = filesystem::Path{ assets.GetPathTyped<std::filesystem::path>() / kFolder / name.c_str() };
        }

        const auto *owner{ &world };
        const bool isStarted{ mTasks->Start( kTaskKey, MKT_LOC( "fracture_running" ), [this, owner, id, file, input]( BackgroundTaskProgress & ) {
            Report report{ .mActor = id };

            try {
                for ( const auto &cut: input->mRecipe.mCuts ) {
                    input->mPictures.push_back( cut.mPattern == FracturePattern::ePicture ? LoadFracturePicture( cut.mPicture ) : FracturePicture{} );
                }

                auto output{ FractureMeshes( *input ) };
                report.mWasOpen = output.mWasOpen;
                report.mFailures = output.mFailures;

                if ( output.mFracture.mPieces.empty() ) {
                    report.mError = MKT_LOC( "fracture_nothing" );
                }
                else {
                    std::error_code error{};
                    std::filesystem::create_directories( file.GetPathTyped<std::filesystem::path>().parent_path(), error );
                    output.mFracture.mRecipe = input->mRecipe.ToText();
                    output.mFracture.Save( file );
                }
            } catch ( const std::exception &error ) {
                report.mError = error.what();
                MKT_CORE_LOGGER_ERROR( "Cutting failed: {}", error.what() );
            }

            // Back on the main thread; the scene may be another one by now, or the actor gone.
            return BackgroundTasks::Finisher{ [this, owner, id, file, report]() {
                auto *current{ mEditorState->mActiveScene == owner ? mEditorState->mActiveScene : nullptr };
                auto *cutActor{ current ? current->FindByID( id ) : nullptr };
                mReport = report;

                if ( !cutActor || !cutActor->HasComponent<scene::DestructibleComponent>() || !report.mError.empty() ) {
                    return;
                }

                if ( auto &component{ cutActor->GetComponent<scene::DestructibleComponent>() }; component.mFracture != file ) {
                    const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_fracture" ), eastl::span<const u64>{ &id, 1 } };
                    component.mFracture = file;
                    mEditorState->mHasUnsavedChanges = true;
                }

                for ( const auto [entity, other]: current->GetRegistry().view<scene::DestructibleComponent>().each() ) {
                    if ( other.mFracture == file ) {
                        other.Repair();
                        other.ReloadFracture();
                    }
                }
            } };
        } ) };

        if ( !isStarted ) {
            mReport.mError = MKT_LOC( "fracture_running" );
        }
    }

    auto FracturePanel::DrawPreview( scene::World &world, scene::Actor &actor ) -> void {
        auto &component{ actor.GetComponent<scene::DestructibleComponent>() };
        const bool isShown{ mFracture && !world.IsPlaying() && !component.mState.mIsBroken };
        component.mSpread = isShown ? mSpread : 0.0f;

        if ( !mFracture ) {
            return;
        }

        ImGui::SeparatorText( MKT_LOC( "fracture_preview" ).c_str() );
        DrawFloat( "fracture_spread", mSpread, { 0.0f, 2.0f }, "%.2f" );
        DrawSwitchProperty( MKT_LOC( "fracture_show_edges" ), mShowsEdges );
        Help( "fracture_show_edges" );
        const int levels{ static_cast<int>( mFracture->mLevelCount ) };
        mColorLevel = glm::clamp( mColorLevel, 0, glm::max( levels - 1, 0 ) );

        if ( mShowsEdges && levels > 1 ) {
            int shown{ mColorLevel + 1 };

            if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "fracture_level" ) ).c_str(), &shown, 1, levels, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                mColorLevel = shown - 1;
            }

            Help( "fracture_level" );
        }

        DrawSwitchProperty( MKT_LOC( "fracture_show_bonds" ), mShowsBonds );
        Help( "fracture_show_bonds" );

        if ( !isShown ) {
            return;
        }

        // The same places as DestructibleSystem puts the pieces apart.
        float3 lowest{ eastl::numeric_limits<f32>::max() };
        float3 highest{ -eastl::numeric_limits<f32>::max() };

        for ( const auto &piece: mFracture->mPieces ) {
            lowest = glm::min( lowest, piece.mCenter );
            highest = glm::max( highest, piece.mCenter );
        }

        const auto middle{ ( lowest + highest ) * 0.5f };
        const auto &toWorld{ actor.GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto place{ [&]( const float3 &position, const u32 piece ) {
            return float3{ toWorld * float4{ position + ( mFracture->mPieces[piece].mCenter - middle ) * mSpread, 1.0f } };
        } };

        // Lines last one frame, and this panel may be drawn before the world counts the next one.
        const auto &time{ world.GetTime() };
        const auto draw{ [&]( const float3 &from, const float3 &to, const float4 &color ) {
            world.GetDebugDraw().AddLine( from, to, color, 0.0f, time.mSimulationTime, time.mFrame + 1 );
        } };

        if ( mShowsEdges ) {
            for ( const auto &edge: mEdges ) {
                const auto cluster{ mFracture->mPieces[edge.mPiece].mClusters[static_cast<usize>( mColorLevel )] };
                float4 color{ 1.0f };
                ImGui::ColorConvertHSVtoRGB( glm::fract( static_cast<f32>( cluster ) * kGoldenShare ), 0.65f, 1.0f, color.x, color.y, color.z );
                draw( place( edge.mFrom, edge.mPiece ), place( edge.mTo, edge.mPiece ), color );
            }
        }

        if ( mShowsBonds ) {
            f32 largest{};

            for ( const auto &bond: mFracture->mBonds ) {
                largest = glm::max( largest, bond.mArea );
            }

            for ( const auto &bond: mFracture->mBonds ) {
                const auto share{ largest > 0.0f ? glm::sqrt( bond.mArea / largest ) : 0.0f };
                const auto &pieces{ mFracture->mPieces };
                draw( place( pieces[bond.mPieces.x].mCenter, bond.mPieces.x ), place( pieces[bond.mPieces.y].mCenter, bond.mPieces.y ), glm::mix( kWeakBond, kStrongBond, share ) );
            }
        }

        // Where lines, impacts and pictures are.
        const float3x3 turned{ glm::normalize( float3{ toWorld[0] } ), glm::normalize( float3{ toWorld[1] } ), glm::normalize( float3{ toWorld[2] } ) };
        const float3 origin{ toWorld[3] };

        for ( const auto &cut: mRecipe.mCuts ) {
            const auto point{ origin + turned * cut.mPoint };

            if ( cut.mPattern == FracturePattern::eLine ) {
                draw( point, origin + turned * cut.mEnd, kMarkColor );
            }
            else if ( cut.mPattern == FracturePattern::eImpact && glm::length( cut.mNormal ) > 0.0f ) {
                draw( point, point + turned * glm::normalize( cut.mNormal ) * cut.mRadius, kMarkColor );
            }
        }
    }

    auto FracturePanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER();

        auto *world{ mEditorState->mActiveScene };

        if ( const auto requested{ mEditorState->mOpen.mFracture.Take() } ) {
            SetVisible( true );
            ImGui::SetNextWindowFocus();

            if ( auto *actor{ world ? world->FindByID( *requested ) : nullptr } ) {
                mEditorState->SelectEntity( actor );
            }
        }

        if ( !mPanelIsVisible ) {
            EndPreview();
            return;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) || !world ) {
            EndPreview();
            ImGui::End();
            return;
        }

        auto *actor{ UpdateActor( *world ) };

        if ( !actor ) {
            DrawStart( mEditorState->mSelectedEntity );
            ImGui::End();
            return;
        }

        // One undo step for each finished edit of the actor; the recipe belongs to the file.
        const auto capture{ [&]() -> eastl::optional<ActorSnapshot> {
            return world->FindByID( mActor ) ? eastl::optional{ CaptureActors( *world, eastl::span<const u64>{ &mActor, 1 } ) } : eastl::nullopt;
        } };
        auto &component{ actor->GetComponent<scene::DestructibleComponent>() };
        const auto before{ component };

        ImGui::TextUnformatted( actor->GetComponent<scene::TagComponent>().GetTag().c_str() );
        mUndoGesture.Begin( mEditorState->mUndo, capture );
        DrawRecipe( component, *actor );

        const bool isCutting{ mTasks->IsRunning( kTaskKey ) };
        ImGui::BeginDisabled( isCutting || world->IsPlaying() );

        if ( imgui::widget::IconLabelButton( "##cut", ICON_MDI_BOX_CUTTER, MKT_LOC( isCutting ? "fracture_running" : "fracture_start" ), false,
                 { ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() } ) ) {
            StartCutting( *world, *actor );
        }

        ImGui::EndDisabled();
        DrawResult( component );
        DrawPreview( *world, *actor );

        if ( !component.HasSameSettings( before ) ) {
            component.Sanitize();
            mEditorState->mHasUnsavedChanges = true;
        }

        mUndoGesture.End( mEditorState->mUndo, capture, [&]( ActorSnapshot from, ActorSnapshot to ) {
            mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "undo_fracture" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( from ), eastl::move( to ) ) );
        } );
        ImGui::End();
    }
}// namespace mikoto::editor
