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

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/TerrainPaths.hh>
#include <Application/TerrainTiles.hh>
#include <Application/TerrainTools.hh>

#include <Core/String.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // How often a held brush works, in seconds. Erosion simulates, so it takes larger steps.
    static constexpr f32 kBrushPeriod{ 1.0f / 30.0f };
    static constexpr f32 kErosionPeriod{ 1.0f / 15.0f };

    // The longest a brush works at once: a slow frame shouldn't dig a pit.
    static constexpr f32 kLongestStep{ 0.1f };

    // How long each mask of an alpha stroke works, in seconds, and the least distance between two in radii.
    static constexpr f32 kDabSeconds{ 0.25f };
    static constexpr f32 kSmallestSpacing{ 0.05f };

    // A dragged mask turns this many degrees a pixel, and its height changes by this share.
    static constexpr f32 kTurnPerPixel{ 0.5f };
    static constexpr f32 kHeightPerPixel{ 0.01f };

    static auto IsErosion( const renderer::TerrainTool tool ) -> bool {
        return tool == renderer::TerrainTool::eErosion || tool == renderer::TerrainTool::eHydro;
    }

    // Tools whose alpha strokes are rows of masks. The others keep working where the brush is.
    static auto WorksInDabs( const renderer::TerrainTool tool ) -> bool {
        return tool == renderer::TerrainTool::eSculpt || tool == renderer::TerrainTool::eNoise ||
               tool == renderer::TerrainTool::ePaint || tool == renderer::TerrainTool::eVisibility;
    }

    auto TerrainToolState::GetTool() const -> renderer::TerrainTool {
        return mMode == TerrainEditMode::ePaint ? renderer::TerrainTool::ePaint : mSculptTool;
    }

    auto TerrainToolState::PlacesMask() const -> bool {
        if ( GetTool() == renderer::TerrainTool::eCopy ) {
            return mClip.mMask != nullptr;
        }

        return GetTool() == renderer::TerrainTool::eSculpt && mIsStamping && mBrush.mShape == renderer::TerrainBrushShape::eAlpha && mBrush.mMask;
    }

    auto TerrainToolState::GetBrush() const -> renderer::TerrainBrush {
        auto brush{ mBrush };

        if ( GetTool() == renderer::TerrainTool::eCopy ) {
            brush.mShape = mClip.mMask ? renderer::TerrainBrushShape::eAlpha : renderer::TerrainBrushShape::eCircle;
            brush.mMask = mClip.mMask;
        }

        return brush;
    }

    auto CaptureTerrain( const scene::LandscapeComponent &landscape ) -> TerrainSnapshot {
        return {
            .mMaps = landscape.GetMaps(),
            .mMapsBelowLayers = landscape.GetMapsBelowLayers(),
            .mLayers = landscape.GetEditLayers(),
            .mSurface = landscape.GetSurfaceSettings(),
        };
    }

    auto CreateTerrain( EditorState &state, scene::Actor *parent ) -> scene::Actor * {
        if ( !state.mActiveScene ) {
            return nullptr;
        }

        auto *terrain{ state.mActiveScene->CreateActor( scene::ActorCreateInfo{
            .mRoot = parent,
            .mName = MKT_LOC( "hierarchy_terrain" ).c_str(),
            .mEntityType = scene::ActorType::eTerrain } ) };

        if ( terrain ) {
            RecordCreatedActor( state, *terrain );
            state.SelectEntity( terrain );
        }

        return terrain;
    }

    TerrainEditCommand::TerrainEditCommand( const u64 actor, TerrainSnapshot before, TerrainSnapshot after )
        : mActor{ actor }, mBefore{ eastl::move( before ) }, mAfter{ eastl::move( after ) } {
    }

    auto TerrainEditCommand::Apply( const EditorState &state, const TerrainSnapshot &snapshot ) const -> void {
        auto *actor{ state.mActiveScene ? state.mActiveScene->FindByID( mActor ) : nullptr };

        if ( !actor || !actor->HasComponent<scene::LandscapeComponent>() ) {
            return;
        }

        auto &landscape{ actor->GetComponent<scene::LandscapeComponent>() };
        landscape.SetEditLayers( snapshot.mLayers );
        landscape.SetMapsBelowLayers( snapshot.mMapsBelowLayers );
        landscape.SetMaps( snapshot.mMaps );
        landscape.SetSurfaceSettings( snapshot.mSurface );
    }

    auto TerrainEditCommand::Undo( EditorState &state ) -> void {
        Apply( state, mBefore );
    }

    auto TerrainEditCommand::Redo( EditorState &state ) -> void {
        Apply( state, mAfter );
    }

    auto TerrainEditCommand::GetMemorySize() const -> usize {
        // What only this step keeps alive: the maps it replaced.
        const auto measure{ []( const renderer::TerrainMaps &before, const renderer::TerrainMaps &after ) {
            usize bytes{};

            if ( before.mHeights && before.mHeights != after.mHeights ) {
                bytes += before.mHeights->GetData().size();
            }

            if ( before.mPaint && before.mPaint != after.mPaint ) {
                bytes += before.mPaint->mWeights.size() * sizeof( renderer::TerrainWeights );
            }

            if ( before.mHoles && before.mHoles != after.mHoles ) {
                bytes += before.mHoles->mBits.size() * sizeof( u32 );
            }

            return bytes;
        } };

        usize bytes{ sizeof( *this ) + measure( mBefore.mMaps, mAfter.mMaps ) + measure( mBefore.mMapsBelowLayers, mAfter.mMapsBelowLayers ) };

        for ( usize index{}; index < mBefore.mLayers.size(); ++index ) {
            const auto &before{ mBefore.mLayers[index] };
            const auto after{ index < mAfter.mLayers.size() ? mAfter.mLayers[index] : renderer::TerrainEditLayer{} };
            bytes += measure( { .mHeights = before.mHeights, .mPaint = before.mPaint }, { .mHeights = after.mHeights, .mPaint = after.mPaint } );
        }

        return bytes;
    }

    auto TerrainGesture::GetLandscape() -> scene::LandscapeComponent * {
        auto *actor{ mScene ? mScene->FindByID( mActor ) : nullptr };
        return actor && actor->HasComponent<scene::LandscapeComponent>() ? &actor->GetComponent<scene::LandscapeComponent>() : nullptr;
    }

    auto TerrainGesture::SetTarget( EditorState &state, scene::Actor *terrain ) -> void {
        auto *scene{ terrain ? state.mActiveScene : nullptr };
        const auto actor{ terrain ? static_cast<u64>( terrain->GetComponent<scene::TagComponent>().GetGuid() ) : 0 };

        if ( mScene.GetPtr() == scene && mActor == actor ) {
            return;
        }

        End( state );
        mScene = scene::WorldHandle{ scene };
        mActor = actor;
        mProblem.clear();
    }

    auto TerrainGesture::GetLayerProblem( const scene::LandscapeComponent &landscape, const TerrainToolState &tool ) -> eastl::string {
        // Holes belong to the terrain, not to a layer.
        if ( landscape.GetEditLayers().empty() || tool.GetTool() == renderer::TerrainTool::eVisibility ) {
            return {};
        }

        if ( tool.mEditLayer >= landscape.GetEditLayers().size() ) {
            return MKT_LOC( "terrain_problem_no_layer" );
        }

        const auto &layer{ landscape.GetEditLayers()[tool.mEditLayer] };

        if ( layer.mKind != renderer::TerrainEditLayerKind::eSculpt ) {
            return MKT_LOC( "terrain_problem_layer_kind" );
        }

        if ( layer.mIsLocked ) {
            return MKT_LOC( "terrain_problem_layer_locked" );
        }

        return layer.mIsVisible ? eastl::string{} : eastl::string{ MKT_LOC( "terrain_problem_layer_hidden" ) };
    }

    auto TerrainGesture::StartStroke( const EditorState &state ) -> bool {
        const auto *landscape{ GetLandscape() };

        if ( !landscape ) {
            return false;
        }

        // The ground isn't there before its noise is.
        if ( landscape->GetNoiseGeneration() && !landscape->GetHeightmap() ) {
            mProblem = MKT_LOC( "terrain_problem_noise" );
            return false;
        }

        mProblem = GetLayerProblem( *landscape, state.mTerrainTool );

        if ( !mProblem.empty() ) {
            return false;
        }

        mBefore = CaptureTerrain( *landscape );
        mStroke.emplace( landscape->GetWorldDescription(), landscape->GetSurfaceSettings(), mBefore.mMaps );
        mFitted = mStroke->GetMaps();

        // Painting starts from what height and slope show.
        if ( state.mTerrainTool.GetTool() == renderer::TerrainTool::ePaint ) {
            mFitted.mPaint = eastl::make_shared<renderer::TerrainPaintMap>( mStroke->GetPaint() );
        }

        mHasChanged = false;
        mPending = 0.0f;
        mPlaced.reset();
        mLastDab.reset();
        return true;
    }

    auto TerrainGesture::Begin( EditorState &state, const float2 position, const bool picksUp ) -> void {
        End( state );
        auto &tool{ state.mTerrainTool };

        if ( !StartStroke( state ) ) {
            return;
        }

        if ( tool.GetTool() == renderer::TerrainTool::eCopy && ( picksUp || !tool.mClip.mMask ) ) {
            tool.mClip = mStroke->Copy( position, tool.mBrush.mRadius );
            mStroke.reset();
            return;
        }

        mStart = position;
        mPosition = position;
        mStartHeight = mStroke->GetHeight( position );
        mPlacement = {
            .mTool = tool.GetTool(),
            .mPosition = position,
        };
        mPlacementHeight = tool.GetTool() == renderer::TerrainTool::eCopy ? tool.mClip.mHeight : tool.mSettings.mStampHeight;
    }

    auto TerrainGesture::Update( EditorState &state, const float2 position, const float2 mouseMove, const f32 seconds, const bool reverse ) -> void {
        if ( !mStroke ) {
            return;
        }

        const auto &tool{ state.mTerrainTool };
        mPosition = position;
        mPending += seconds;

        if ( tool.PlacesMask() ) {
            mPlacement.mReverse = reverse;
            mPlacement.mRotation += mouseMove.x * kTurnPerPixel;
            mPlacementHeight *= glm::max( 1.0f - mouseMove.y * kHeightPerPixel, 0.0f );
        }

        if ( mPending < ( IsErosion( tool.GetTool() ) ? kErosionPeriod : kBrushPeriod ) || tool.GetTool() == renderer::TerrainTool::eRamp ) {
            return;
        }

        Work( state, glm::min( mPending, kLongestStep ), reverse );
        mPending = 0.0f;
    }

    // Lets the tool work once where the mouse is, and shows the result.
    auto TerrainGesture::Work( const EditorState &state, const f32 seconds, const bool reverse ) -> void {
        const auto &tool{ state.mTerrainTool };
        const auto brush{ tool.GetBrush() };

        if ( tool.PlacesMask() ) {
            Place( state );
        }
        else if ( brush.mShape == renderer::TerrainBrushShape::eAlpha && brush.mMask && WorksInDabs( tool.GetTool() ) ) {
            PlaceDabs( state, mPosition, reverse );
        }
        else {
            const renderer::TerrainDab dab{
                .mTool = tool.GetTool(),
                .mPosition = mPosition,
                .mSeconds = seconds,
                .mReverse = reverse,
                .mHeight = mStartHeight,
            };

            if ( dab.mTool == renderer::TerrainTool::eErosion ) {
                const auto angle{ tool.mSettings.mErosion.mAngle };
                mProblem = mStroke->HasSlope( mPosition, brush.mRadius, angle ) ? eastl::string{} : eastl::string{ MKT_LOC( "terrain_problem_flat" ) };
            }

            mHasChanged |= mStroke->Apply( dab, brush, tool.mSettings );
        }

        if ( auto *landscape{ GetLandscape() }; landscape && mHasChanged ) {
            landscape->SetMaps( mStroke->GetMaps() );
        }
    }

    // Shows the mask as it's dragged: the last try is taken away exactly, then the new one is added.
    auto TerrainGesture::Place( const EditorState &state ) -> void {
        const auto brush{ state.mTerrainTool.GetBrush() };
        const auto height{ mPlacement.mReverse ? -mPlacementHeight : mPlacementHeight };

        if ( mPlaced && mPlaced->mRotation == mPlacement.mRotation && mPlacedHeight == height ) {
            return;
        }

        if ( mPlaced ) {
            mStroke->Stamp( *mPlaced, brush, -mPlacedHeight );
        }

        mPlaced = mPlacement;
        mPlacedHeight = height;
        mHasChanged |= mStroke->Stamp( mPlacement, brush, height );
    }

    auto TerrainGesture::PlaceDabs( const EditorState &state, const float2 position, const bool reverse ) -> void {
        const auto &tool{ state.mTerrainTool };
        const auto brush{ tool.GetBrush() };
        const auto spacing{ glm::max( brush.mSpacing, kSmallestSpacing ) * brush.mRadius };
        const auto random{ [this] { return static_cast<f32>( mRandom() ) / static_cast<f32>( std::minstd_rand::max() ); } };

        const auto place{ [&]( const float2 where, const f32 direction ) {
            const renderer::TerrainDab dab{
                .mTool = tool.GetTool(),
                .mPosition = where,
                .mSeconds = kDabSeconds,
                .mReverse = reverse,
                .mHeight = mStartHeight,
                .mRotation = ( brush.mFollowStroke ? direction : 0.0f ) + brush.mRotationJitter * 360.0f * random(),
                .mScale = 1.0f - brush.mScaleJitter * random(),
            };

            mHasChanged |= mStroke->Apply( dab, brush, tool.mSettings );
            mLastDab = where;
        } };

        if ( !mLastDab ) {
            // A stroke that turns its masks waits for a direction.
            if ( brush.mFollowStroke && position == mStart ) {
                return;
            }

            const auto way{ position - mStart };
            place( mStart, glm::degrees( std::atan2( way.y, way.x ) ) );
        }

        while ( glm::length( position - *mLastDab ) >= spacing ) {
            const auto way{ glm::normalize( position - *mLastDab ) };
            place( *mLastDab + way * spacing, glm::degrees( std::atan2( way.y, way.x ) ) );
        }
    }

    auto TerrainGesture::End( EditorState &state ) -> void {
        if ( !mStroke ) {
            return;
        }

        const auto &tool{ state.mTerrainTool };

        if ( tool.GetTool() == renderer::TerrainTool::eRamp ) {
            mHasChanged |= mStroke->Ramp( mStart, mPosition, tool.mSettings, tool.mBrush.mStrength );
        }
        else if ( tool.PlacesMask() ) {
            Place( state );
        }

        mStroke->Finish();
        Commit( state, mStroke->GetMaps() );
    }

    auto TerrainGesture::Mirror( EditorState &state, const u32 axis, const bool fromHigher ) -> void {
        End( state );

        if ( StartStroke( state ) ) {
            mHasChanged = mStroke->Mirror( axis, fromHigher );
            Commit( state, mStroke->GetMaps() );
        }
    }

    auto TerrainGesture::SetPaint( EditorState &state, const renderer::TerrainPaintMapHandle &paint ) -> void {
        End( state );

        if ( StartStroke( state ) ) {
            auto maps{ mStroke->GetMaps() };
            maps.mPaint = paint;
            mHasChanged = true;
            Commit( state, maps );
        }
    }

    // Leaves the finished stroke in the terrain, in its layer and in the undo history.
    auto TerrainGesture::Commit( EditorState &state, const renderer::TerrainMaps &finished ) -> void {
        // The stroke, which owns them, ends here.
        const auto maps{ finished };

        auto *landscape{ GetLandscape() };

        mStroke.reset();

        if ( !landscape || !mHasChanged ) {
            return;
        }

        landscape->SetMaps( maps );

        const auto tool{ state.mTerrainTool.GetTool() };
        const auto index{ state.mTerrainTool.mEditLayer };

        if ( auto layers{ landscape->GetEditLayers() }; index < layers.size() && tool != renderer::TerrainTool::eVisibility ) {
            renderer::AddToTerrainLayer( landscape->GetWorldDescription(), layers[index], mFitted, maps );
            const bool isCovered{ eastl::any_of( layers.begin() + index + 1, layers.end(), []( const auto &layer ) { return layer.mIsVisible; } ) };
            landscape->SetEditLayers( eastl::move( layers ) );

            if ( isCovered ) {
                ComposeTerrain( *mScene, *mScene->FindByID( mActor ) );
            }
        }

        const auto label{ MKT_LOC( tool == renderer::TerrainTool::ePaint ? "undo_terrain_paint" : "undo_terrain_sculpt" ) };
        state.mUndo.BeginTransaction( state, label );
        state.mUndo.Push( state, label, eastl::make_unique<TerrainEditCommand>( mActor, eastl::move( mBefore ), CaptureTerrain( *landscape ) ) );
        StitchTerrain( state, *mScene->FindByID( mActor ) );
        state.mUndo.EndTransaction( state );
        mBefore = {};
        mFitted = {};
    }

    auto TerrainGesture::IsActive() const -> bool {
        return mStroke.has_value();
    }

    auto TerrainGesture::GetStart() const -> float2 {
        return mStart;
    }

    auto TerrainGesture::GetPlacement() const -> const renderer::TerrainDab & {
        return mPlacement;
    }

    auto TerrainGesture::GetProblem() const -> const eastl::string & {
        return mProblem;
    }
}// namespace mikoto::editor
