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
#include <limits>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Application/SequenceKeys.hh>
#include <Application/SequenceTimeline.hh>
#include <Core/String.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <Panels/HierarchyPanel.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::sequencer;

    static constexpr f32 kKeyRadius{ 5.0f };
    static constexpr f32 kEdgeGrip{ 5.0f };
    static constexpr f32 kSplitterWidth{ 5.0f };
    static constexpr f32 kNarrowestNames{ 140.0f };
    static constexpr f32 kDragThreshold{ 3.0f };
    static constexpr f32 kZoomStep{ 1.15f };
    static constexpr f32 kPanStep{ 60.0f };
    static constexpr f32 kTangentLength{ 44.0f };
    static constexpr f64 kClosest{ 0.5 };   // pixels in a tick
    static constexpr f64 kFarthest{ 1.0e-6 };
    static constexpr f32 kFitMargin{ 24.0f };
    // A ruler's labels stand at least this far apart.
    static constexpr f32 kLabelSpacing{ 80.0f };

    static constexpr eastl::array<cstr, static_cast<usize>( SequenceTrackType::eCount )> kTrackKeys{
        "seq_track_transform",
        "seq_track_property",
        "seq_track_active",
        "seq_track_attach",
        "seq_track_animation",
        "seq_track_goal",
        "seq_track_morph",
        "seq_track_play",
        "seq_track_audio",
        "seq_track_event",
        "seq_track_camera",
        "seq_track_fade",
        "seq_track_subtitle",
        "seq_track_slow_motion",
        "seq_track_sequence",
    };
    static constexpr eastl::array<cstr, static_cast<usize>( SequenceTrackType::eCount )> kTrackIcons{
        ICON_MDI_AXIS_ARROW,
        ICON_MDI_TUNE,
        ICON_MDI_EYE,
        ICON_MDI_LINK_VARIANT,
        ICON_MDI_RUN,
        ICON_MDI_TARGET,
        ICON_MDI_EMOTICON,
        ICON_MDI_PLAY_CIRCLE,
        ICON_MDI_VOLUME_HIGH,
        ICON_MDI_FLAG,
        ICON_MDI_VIDEO,
        ICON_MDI_GRADIENT_VERTICAL,
        ICON_MDI_SUBTITLES,
        ICON_MDI_SPEEDOMETER,
        ICON_MDI_FILMSTRIP,
    };
    static constexpr eastl::array<imgui::ThemeColor, static_cast<usize>( SequenceTrackType::eCount )> kTrackColors{
        imgui::ThemeColor::ePinVector,
        imgui::ThemeColor::ePinFloat,
        imgui::ThemeColor::ePinBool,
        imgui::ThemeColor::ePinInteger,
        imgui::ThemeColor::eGraphHeader,
        imgui::ThemeColor::ePinInteger,
        imgui::ThemeColor::ePinFloat,
        imgui::ThemeColor::ePinTexture,
        imgui::ThemeColor::eSuccess,
        imgui::ThemeColor::eWarning,
        imgui::ThemeColor::eInfo,
        imgui::ThemeColor::ePinAny,
        imgui::ThemeColor::ePinColor,
        imgui::ThemeColor::ePinClosure,
        imgui::ThemeColor::eGraphEventHeader,
    };

    static auto Color( const imgui::ThemeColor color, const f32 opacity = 1.0f ) -> ImU32 {
        auto value{ imgui::GetColor( color ) };
        value.w *= opacity;
        return ImGui::GetColorU32( value );
    }

    static auto GetChannelColor( const usize channel ) -> imgui::ThemeColor {
        static constexpr imgui::ThemeColor kAxes[]{ imgui::ThemeColor::eAxisX, imgui::ThemeColor::eAxisY, imgui::ThemeColor::eAxisZ };
        return kAxes[channel % std::size( kAxes )];
    }

    static auto Snap( const SequenceDocument &document, const f64 time ) -> Tick {
        const auto tick{ static_cast<Tick>( std::llround( time ) ) };
        // Alt goes between the frames.
        return ImGui::GetIO().KeyAlt ? tick : document.SnapToFrame( tick );
    }

    static auto IsNear( const ImVec2 a, const ImVec2 b, const f32 distance ) -> bool {
        return std::abs( a.x - b.x ) <= distance && std::abs( a.y - b.y ) <= distance;
    }

    static auto GetIconSize() -> ImVec2 {
        return { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
    }

    static auto GetRowHeight() -> f32 {
        return ImGui::GetFrameHeight() + 2.0f;
    }

    // ---------------------------------------------------------------- The selection and its keys

    auto SequenceSelection::HasKey( const SequenceKeyPlace &key ) const -> bool {
        return eastl::find( mKeys.begin(), mKeys.end(), key ) != mKeys.end();
    }

    auto SequenceSelection::Clear() -> void {
        *this = {};
    }

    auto EditKeys( SequenceDocument &document, SequenceSelection &selection, const eastl::function<void( CurveKey & )> &edit ) -> void {
        eastl::vector<SequenceKeyPlace> places{};

        for ( auto &track: document.mTracks ) {
            for ( auto &section: track.mSections ) {
                for ( usize channel{}; channel < section.mCurves.size(); ++channel ) {
                    auto &curve{ section.mCurves[channel] };
                    eastl::vector<CurveKey> keys{};
                    eastl::vector<CurveKey> edited{};

                    for ( auto key: curve.GetKeys() ) {
                        if ( !selection.HasKey( { section.mID, channel, key.mTime } ) ) {
                            keys.push_back( key );
                            continue;
                        }

                        edit( key );
                        edited.push_back( key );
                        places.push_back( { section.mID, channel, key.mTime } );
                    }

                    if ( edited.empty() ) {
                        continue;
                    }

                    // The edited ones come last: of two keys at a time the last one stays.
                    keys.insert( keys.end(), edited.begin(), edited.end() );
                    curve.SetKeys( eastl::move( keys ) );
                    section.mRange.mStart = eastl::min( section.mRange.mStart, curve.GetKeys().front().mTime );
                    section.mRange.mEnd = eastl::max( section.mRange.mEnd, curve.GetKeys().back().mTime );
                }
            }
        }

        selection.mKeys = eastl::move( places );
    }

    auto RemoveKeys( SequenceDocument &document, SequenceSelection &selection ) -> void {
        for ( auto &track: document.mTracks ) {
            for ( const auto &place: selection.mKeys ) {
                if ( auto *section{ track.FindSection( place.mSection ) }; section && place.mChannel < section->mCurves.size() ) {
                    section->mCurves[place.mChannel].RemoveKey( place.mTime );
                }
            }
        }

        selection.mKeys.clear();
    }

    auto SequenceTimeline::CopyKeys( const SequenceDocument &document ) -> void {
        mCopied.clear();

        for ( const auto &track: document.mTracks ) {
            for ( const auto &place: mSelection.mKeys ) {
                const auto *section{ track.FindSection( place.mSection ) };
                const auto *key{ section && place.mChannel < section->mCurves.size() ? section->mCurves[place.mChannel].FindKey( place.mTime ) : nullptr };

                if ( key ) {
                    mCopied.push_back( { .mTrack = track.mID, .mChannel = place.mChannel, .mKey = *key } );
                }
            }
        }
    }

    auto SequenceTimeline::PasteKeys( SequenceDocument &document, const Tick time ) -> void {
        auto first{ eastl::numeric_limits<Tick>::max() };

        for ( const auto &copied: mCopied ) {
            first = eastl::min( first, copied.mKey.mTime );
        }

        mSelection.mKeys.clear();

        for ( const auto &copied: mCopied ) {
            if ( auto *track{ document.FindTrack( copied.mTrack ) } ) {
                auto key{ copied.mKey };
                key.mTime += time - first;
                auto &section{ EnsureSection( document, *track, key.mTime ) };

                if ( copied.mChannel < section.mCurves.size() ) {
                    section.mCurves[copied.mChannel].SetKey( key );
                    mSelection.mKeys.push_back( { section.mID, copied.mChannel, key.mTime } );
                }
            }
        }
    }

    // ---------------------------------------------------------------- Time on the screen

    auto SequenceView::ToScreen( const f64 time ) const -> f32 {
        return mLeft + static_cast<f32>( ( time - mStart ) * mPixelsPerTick );
    }

    auto SequenceView::ToTime( const f32 x ) const -> f64 {
        return mStart + static_cast<f64>( x - mLeft ) / mPixelsPerTick;
    }

    auto SequenceView::Zoom( const f32 x, const f32 factor ) -> void {
        const auto time{ ToTime( x ) };
        mPixelsPerTick = glm::clamp( mPixelsPerTick * static_cast<f64>( factor ), kFarthest, kClosest );
        mStart = time - static_cast<f64>( x - mLeft ) / mPixelsPerTick;
    }

    auto SequenceView::Fit( const TickRange &range ) -> void {
        const auto width{ glm::max( mWidth - 2.0f * kFitMargin, 1.0f ) };
        mPixelsPerTick = glm::clamp( static_cast<f64>( width ) / static_cast<f64>( range.GetLength() ), kFarthest, kClosest );
        mStart = static_cast<f64>( range.mStart ) - static_cast<f64>( kFitMargin ) / mPixelsPerTick;
    }

    auto FormatTime( const SequenceDocument &document, const f64 time ) -> eastl::string {
        const auto ticks{ std::llround( time ) };
        const auto positive{ std::abs( ticks ) };
        const auto seconds{ positive / kTicksPerSecond };
        const auto frame{ ( positive % kTicksPerSecond ) / document.mFrameLength };

        return string::Format( "{}{}:{:02}:{:02}", ticks < 0 ? "-" : "", seconds / 60, seconds % 60, frame );
    }

    auto GetTrackLabel( const SequenceTrack &track ) -> eastl::string {
        if ( track.mType == SequenceTrackType::eMorph && !track.mProperty.empty() ) {
            return track.mProperty;
        }

        if ( track.mType != SequenceTrackType::eProperty ) {
            return MKT_LOC( kTrackKeys[static_cast<usize>( track.mType )] );
        }

        // A value the user has named goes by its own names.
        if ( const auto *property{ scripting::api::FindAnimatableProperty( track.mProperty ) } ) {
            return string::Format( "{} / {}", property->mComponent, property->mProperty );
        }

        auto label{ track.mProperty };

        if ( const auto dot{ label.find( '.' ) }; dot != eastl::string::npos ) {
            label.replace( dot, 1, " / " );
        }

        return label;
    }

    auto GetTrackIcon( const SequenceTrackType type ) -> cstr {
        return kTrackIcons[static_cast<usize>( type )];
    }

    auto HasClips( const SequenceTrackType type ) -> bool {
        return type == SequenceTrackType::eAnimation || type == SequenceTrackType::eAudio || type == SequenceTrackType::eSequence || type == SequenceTrackType::ePlay;
    }

    // ---------------------------------------------------------------- Rows

    auto SequenceTimeline::IsFolded( const SequenceID id ) const -> bool {
        return mClosed.contains( id );
    }

    auto SequenceTimeline::BuildRows( const SequenceDocument &document ) -> void {
        mRows.clear();
        auto top{ 0.0f };

        const auto add{ [&]( Row row ) {
            row.mTop = top;
            row.mHeight = GetRowHeight();
            top += row.mHeight;
            mRows.push_back( row );
        } };
        const auto addBinding{ [&]( const SequenceID binding ) {
            add( { .mBinding = binding } );

            if ( IsFolded( binding ) ) {
                return;
            }

            for ( const auto &track: document.mTracks ) {
                if ( track.mBinding != binding ) {
                    continue;
                }

                add( { .mBinding = binding, .mTrack = track.mID } );

                for ( usize channel{}; mOpened.contains( track.mID ) && channel < track.GetChannels().size(); ++channel ) {
                    add( { .mBinding = binding, .mTrack = track.mID, .mChannel = channel } );
                }
            }
        } };
        addBinding( 0 );

        for ( const auto &binding: document.mBindings ) {
            addBinding( binding.mID );
        }
    }

    auto SequenceTimeline::Fit() -> void {
        mFits = true;
        mFitsCurves = true;
    }

    auto SequenceTimeline::Reset() -> void {
        *this = SequenceTimeline{};
    }

    auto SequenceTimeline::GetSelection() -> SequenceSelection & {
        return mSelection;
    }

    auto SequenceTimeline::GetView() const -> const SequenceView & {
        return mView;
    }

    // ---------------------------------------------------------------- The whole

    auto SequenceTimeline::Draw( SequenceDocument &document, const f64 time, const bool showsCurves, const Actions &actions ) -> Result {
        Result result{};
        const auto size{ ImGui::GetContentRegionAvail() };
        const auto origin{ ImGui::GetCursorScreenPos() };
        const auto rulerHeight{ GetRowHeight() };

        if ( size.x < kNarrowestNames * 2.0f || size.y < rulerHeight * 2.0f ) {
            return result;
        }

        mNamesWidth = glm::clamp( mNamesWidth, kNarrowestNames, size.x * 0.6f );
        mView.mLeft = origin.x + mNamesWidth + kSplitterWidth;
        mView.mWidth = size.x - mNamesWidth - kSplitterWidth - ImGui::GetStyle().ScrollbarSize;

        if ( eastl::exchange( mFits, false ) ) {
            mView.Fit( document.mRange );
        }

        BuildRows( document );
        DrawRuler( document, time, result );

        // The line between the names and the rest can be dragged.
        ImGui::SetCursorScreenPos( { origin.x + mNamesWidth, origin.y } );
        ImGui::InvisibleButton( "##Splitter", { kSplitterWidth, size.y } );

        if ( ImGui::IsItemHovered() || ImGui::IsItemActive() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );
        }

        if ( ImGui::IsItemActive() ) {
            mNamesWidth += ImGui::GetIO().MouseDelta.x;
        }

        const ImVec2 rowsStart{ origin.x, origin.y + rulerHeight };
        const auto rowsHeight{ size.y - rulerHeight };
        const auto total{ mRows.empty() ? 0.0f : mRows.back().mTop + mRows.back().mHeight };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { 0.0f, 0.0f } );
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { ImGui::GetStyle().ItemSpacing.x, 0.0f } );
        ImGui::SetCursorScreenPos( rowsStart );

        // Names and lanes scroll together; beside the curves, which have a height of their own, only the names do.
        if ( ImGui::BeginChild( "Rows", { showsCurves ? mNamesWidth : size.x, rowsHeight } ) ) {
            mRowsTop = ImGui::GetCursorScreenPos().y;

            if ( !showsCurves ) {
                const ImVec2 min{ mView.mLeft, ImGui::GetWindowPos().y };
                const ImVec2 max{ mView.mLeft + mView.mWidth, min.y + rowsHeight };
                ImGui::SetCursorScreenPos( { mView.mLeft, mRowsTop } );
                ImGui::SetNextItemAllowOverlap();
                ImGui::InvisibleButton( "##Lanes", { mView.mWidth, glm::max( total, rowsHeight ) }, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle );
                DrawLanes( document, min, max );
                HandleLanes( document, time, result );
                DrawContextMenu( document, time, result );
            }

            DrawNames( document, actions, result );
            // Takes the rows' height, so they can be scrolled.
            ImGui::SetCursorScreenPos( { origin.x, mRowsTop + total } );
            ImGui::Dummy( { 1.0f, GetRowHeight() } );
        }

        ImGui::EndChild();

        if ( showsCurves ) {
            ImGui::SetCursorScreenPos( { mView.mLeft, rowsStart.y } );

            if ( ImGui::BeginChild( "Curves", { mView.mWidth, rowsHeight }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
                const auto min{ ImGui::GetWindowPos() };
                const ImVec2 max{ min.x + mView.mWidth, min.y + rowsHeight };
                mCurveMiddle = ( min.y + max.y ) * 0.5f;
                ImGui::InvisibleButton( "##CurveArea", { mView.mWidth, rowsHeight }, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle );
                DrawCurves( document, min, max );
                HandleCurves( document, min, max, result );
                DrawContextMenu( document, time, result );
            }

            ImGui::EndChild();
        }

        ImGui::PopStyleVar( 2 );
        HandleDrag( document, result );
        HandleKeyboard( document, time, result );

        // The time that is shown, over everything.
        if ( const auto x{ mView.ToScreen( time ) }; x >= mView.mLeft && x <= mView.mLeft + mView.mWidth ) {
            auto *list{ ImGui::GetWindowDrawList() };
            const auto color{ Color( imgui::ThemeColor::eTimelinePlayhead ) };
            const auto half{ rulerHeight * 0.3f };
            list->AddTriangleFilled( { x - half, origin.y }, { x + half, origin.y }, { x, origin.y + half * 1.6f }, color );
            ImGui::GetForegroundDrawList()->PushClipRect( { mView.mLeft, origin.y }, { mView.mLeft + mView.mWidth, origin.y + size.y } );
            ImGui::GetForegroundDrawList()->AddLine( { x, origin.y + half }, { x, origin.y + size.y }, color, 1.0f );
            ImGui::GetForegroundDrawList()->PopClipRect();
        }

        ImGui::SetCursorScreenPos( { origin.x, origin.y + size.y } );
        ImGui::Dummy( { 0.0f, 0.0f } );
        return result;
    }

    // ---------------------------------------------------------------- The ruler

    auto SequenceTimeline::DrawRuler( SequenceDocument &document, const f64 time, Result &result ) -> void {
        const auto origin{ ImGui::GetCursorScreenPos() };
        const auto height{ GetRowHeight() };
        const ImVec2 min{ mView.mLeft, origin.y };
        const ImVec2 max{ min.x + mView.mWidth, min.y + height };
        auto *list{ ImGui::GetWindowDrawList() };

        ImGui::SetCursorScreenPos( { origin.x + ImGui::GetStyle().FramePadding.x, origin.y } );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( FormatTime( document, time ).c_str() );
        ImGui::SameLine();
        ImGui::TextDisabled( "/ %s", FormatTime( document, static_cast<f64>( document.mRange.mEnd ) ).c_str() );

        list->PushClipRect( min, max, true );
        list->AddRectFilled( min, max, Color( imgui::ThemeColor::eTimelineRuler ) );

        // What plays is lighter.
        list->AddRectFilled( { mView.ToScreen( static_cast<f64>( document.mRange.mStart ) ), min.y }, { mView.ToScreen( static_cast<f64>( document.mRange.mEnd ) ), max.y },
            Color( imgui::ThemeColor::eTimelineSelectedRow ) );

        // Lines on frames while they stand apart, then on seconds, then on more of them.
        static constexpr Tick kSteps[]{ 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1200, 3600 };
        const auto isFrames{ static_cast<f64>( document.mFrameLength ) * mView.mPixelsPerTick * 5.0 >= static_cast<f64>( kLabelSpacing ) };
        const auto unit{ isFrames ? document.mFrameLength : kTicksPerSecond };
        auto step{ unit * kSteps[std::size( kSteps ) - 1] };

        for ( const auto candidate: kSteps ) {
            if ( static_cast<f64>( unit * candidate ) * mView.mPixelsPerTick >= static_cast<f64>( kLabelSpacing ) ) {
                step = unit * candidate;
                break;
            }
        }

        const auto first{ static_cast<Tick>( std::floor( mView.mStart / static_cast<f64>( step ) ) ) };
        const auto last{ static_cast<Tick>( std::ceil( mView.ToTime( max.x ) / static_cast<f64>( step ) ) ) };

        for ( auto index{ first }; index <= last; ++index ) {
            const auto x{ mView.ToScreen( static_cast<f64>( index * step ) ) };
            list->AddLine( { x, min.y + height * 0.5f }, { x, max.y }, Color( imgui::ThemeColor::eTimelineLine ) );
            list->AddText( { x + 3.0f, min.y + 1.0f }, Color( imgui::ThemeColor::eTimelineText ), FormatTime( document, static_cast<f64>( index * step ) ).c_str() );
        }

        ImGui::SetCursorScreenPos( min );
        ImGui::InvisibleButton( "##Ruler", { mView.mWidth, height } );
        const auto mouse{ ImGui::GetIO().MousePos };
        const auto pressed{ ImGui::IsItemActivated() };
        auto drag{ Drag::eTime };

        for ( usize index{}; index < document.mMarkers.size(); ++index ) {
            const auto &marker{ document.mMarkers[index] };
            const auto x{ mView.ToScreen( static_cast<f64>( marker.mTime ) ) };
            const auto selected{ mSelection.mMarker == index };
            const auto width{ ImGui::CalcTextSize( marker.mName.c_str() ).x + 8.0f };
            const auto color{ selected ? imgui::ThemeColor::eTimelineSelectedKey : imgui::ThemeColor::eTimelineKey };
            list->AddLine( { x, min.y }, { x, max.y }, Color( color ), 2.0f );
            list->AddRectFilled( { x, max.y - height * 0.5f }, { x + width, max.y }, Color( color, 0.35f ) );
            list->AddText( { x + 4.0f, max.y - height * 0.5f }, Color( imgui::ThemeColor::eTimelineText ), marker.mName.c_str() );

            if ( pressed && mouse.y > max.y - height * 0.5f && mouse.x >= x - kEdgeGrip && mouse.x <= x + width ) {
                mSelection.Clear();
                mSelection.mMarker = index;
                drag = Drag::eMarker;
            }
        }

        for ( const auto &[edge, kind]: { eastl::pair{ document.mRange.mStart, Drag::eRangeStart }, eastl::pair{ document.mRange.mEnd, Drag::eRangeEnd } } ) {
            const auto x{ mView.ToScreen( static_cast<f64>( edge ) ) };
            list->AddRectFilled( { x - 2.0f, min.y }, { x + 2.0f, max.y }, Color( imgui::ThemeColor::eAccent ) );

            if ( ImGui::IsItemHovered() && std::abs( mouse.x - x ) <= kEdgeGrip ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );

                if ( pressed && drag == Drag::eTime ) {
                    drag = kind;
                }
            }
        }

        list->PopClipRect();

        if ( pressed ) {
            StartDrag( document, drag );
        }

        if ( ImGui::IsItemActive() && mDrag == Drag::eTime ) {
            result.mTime = static_cast<f64>( Snap( document, mView.ToTime( mouse.x ) ) );
        }

        ImGui::SetCursorScreenPos( { origin.x, origin.y + height } );
    }

    // ---------------------------------------------------------------- The names

    auto SequenceTimeline::DrawNames( SequenceDocument &document, const Actions &actions, Result &result ) -> void {
        const auto left{ ImGui::GetWindowPos().x };
        const auto top{ ImGui::GetWindowPos().y };
        ImGui::PushClipRect( { left, top }, { left + mNamesWidth, top + ImGui::GetWindowHeight() }, true );

        // Copied: a button can take a row away.
        for ( const auto rows{ mRows }; const auto &row: rows ) {
            ImGui::PushID( static_cast<i32>( row.mBinding ) );
            ImGui::PushID( static_cast<i32>( row.mTrack ) );
            ImGui::PushID( row.mChannel ? static_cast<i32>( *row.mChannel ) + 1 : 0 );
            ImGui::SetCursorScreenPos( { left, mRowsTop + row.mTop } );

            if ( row.mTrack != 0 ) {
                DrawTrackName( document, row, actions, result );
            }
            else {
                DrawBindingName( document, row, actions, result );
            }

            ImGui::PopID();
            ImGui::PopID();
            ImGui::PopID();
        }

        ImGui::PopClipRect();
        const auto below{ mRows.empty() ? 0.0f : mRows.back().mTop + mRows.back().mHeight };
        ImGui::SetCursorScreenPos( { left, mRowsTop + below } );
        ImGui::InvisibleButton( "##Drop", { mNamesWidth, glm::max( GetRowHeight() * 2.0f, ImGui::GetWindowHeight() - below ) } );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kEntityDragPayload ) }; payload && payload->DataSize == sizeof( u64 ) ) {
                actions.mAddActor( *static_cast<const u64 *>( payload->Data ) );
                result.mChanged = true;
            }

            ImGui::EndDragDropTarget();
        }
    }

    auto SequenceTimeline::DrawBindingName( SequenceDocument &document, const Row &row, const Actions &actions, Result &result ) -> void {
        ( void )result;
        const auto *binding{ document.FindBinding( row.mBinding ) };
        const auto folded{ IsFolded( row.mBinding ) };
        const auto icon{ GetIconSize() };

        if ( imgui::widget::IconButton( "##Fold", folded ? ICON_MD_CHEVRON_RIGHT : ICON_MD_EXPAND_MORE, icon ) ) {
            if ( folded ) {
                mClosed.erase( row.mBinding );
            }
            else {
                mClosed.insert( row.mBinding );
            }
        }

        ImGui::SameLine( 0.0f, 0.0f );
        const auto name{ string::Format( "{}  {}", binding ? ( binding->IsSpawned() ? ICON_MDI_CUBE_OUTLINE : ICON_MDI_CUBE ) : ICON_MDI_FILMSTRIP,
            binding ? binding->mName : MKT_LOC( "seq_whole" ) ) };
        const auto selected{ binding && mSelection.mBinding == row.mBinding && mSelection.mTrack == 0 };
        ImGui::AlignTextToFramePadding();

        if ( ImGui::Selectable( name.c_str(), selected, ImGuiSelectableFlags_AllowOverlap, { mNamesWidth - 2.0f * icon.x - 4.0f, icon.y } ) ) {
            mSelection.Clear();
            mSelection.mBinding = row.mBinding;
        }

        ImGui::SameLine( mNamesWidth - icon.x - 2.0f );

        if ( imgui::widget::IconButton( "##Add", ICON_MD_ADD, icon ) ) {
            ImGui::OpenPopup( "AddTrack" );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_add_track" ).c_str() );

        if ( ImGui::BeginPopup( "AddTrack" ) ) {
            actions.mDrawAddMenu( row.mBinding );
            ImGui::EndPopup();
        }
    }

    auto SequenceTimeline::DrawTrackName( SequenceDocument &document, const Row &row, const Actions &actions, Result &result ) -> void {
        auto *track{ document.FindTrack( row.mTrack ) };

        if ( !track ) {
            return;
        }

        const auto icon{ GetIconSize() };
        const auto channels{ track->GetChannels() };

        if ( row.mChannel ) {
            ImGui::Dummy( { icon.x * 2.4f, icon.y } );
            ImGui::SameLine( 0.0f, 0.0f );
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored( imgui::GetColor( GetChannelColor( *row.mChannel ) ), "%s", channels[*row.mChannel].mName );
            return;
        }

        ImGui::Dummy( { icon.x * 0.7f, icon.y } );
        ImGui::SameLine( 0.0f, 0.0f );

        if ( channels.empty() ) {
            ImGui::Dummy( icon );
        }
        else if ( const auto open{ mOpened.contains( track->mID ) }; imgui::widget::IconButton( "##Open", open ? ICON_MD_EXPAND_MORE : ICON_MD_CHEVRON_RIGHT, icon ) ) {
            if ( open ) {
                mOpened.erase( track->mID );
            }
            else {
                mOpened.insert( track->mID );
            }
        }

        ImGui::SameLine( 0.0f, 0.0f );
        const auto name{ string::Format( "{}  {}", GetTrackIcon( track->mType ), GetTrackLabel( *track ) ) };
        ImGui::AlignTextToFramePadding();

        if ( track->mMuted ) {
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        }

        if ( ImGui::Selectable( name.c_str(), mSelection.mTrack == track->mID, ImGuiSelectableFlags_AllowOverlap, { mNamesWidth - 3.7f * icon.x - 6.0f, icon.y } ) ) {
            mSelection.Clear();
            mSelection.mBinding = track->mBinding;
            mSelection.mTrack = track->mID;
            mFitsCurves = true;
        }

        if ( track->mMuted ) {
            ImGui::PopStyleColor();
        }

        ImGui::SameLine( mNamesWidth - 2.0f * icon.x - 2.0f );

        // The diamond keys what the actor is like; the plus lays another section, or an event.
        const auto keys{ track->mType == SequenceTrackType::eTransform || track->mType == SequenceTrackType::eProperty || track->mType == SequenceTrackType::eMorph };

        if ( imgui::widget::IconButton( "##Key", keys ? ICON_MDI_RHOMBUS : ICON_MD_ADD, icon ) ) {
            actions.mKeyTrack( *track );
            result.mChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( keys ? "seq_key_now" : track->mType == SequenceTrackType::eEvent ? "seq_add_event" : "seq_add_section" ).c_str() );
        ImGui::SameLine( 0.0f, 0.0f );

        if ( imgui::widget::ToggleIconButton( "##Mute", track->mMuted ? ICON_MD_VISIBILITY_OFF : ICON_MD_VISIBILITY, track->mMuted, icon ) ) {
            track->mMuted = !track->mMuted;
            result.mChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_mute" ).c_str() );
    }

    // ---------------------------------------------------------------- The lanes

    auto SequenceTimeline::DrawLanes( SequenceDocument &document, const ImVec2 min, const ImVec2 max ) -> void {
        auto *list{ ImGui::GetWindowDrawList() };
        mKeyMarks.clear();
        mSectionMarks.clear();
        mEventMarks.clear();
        list->PushClipRect( min, max, true );
        list->AddRectFilled( min, max, Color( imgui::ThemeColor::eTimelineBackground ) );

        for ( const auto &row: mRows ) {
            const auto top{ mRowsTop + row.mTop };

            if ( top > max.y || top + row.mHeight < min.y ) {
                continue;
            }

            if ( row.mTrack != 0 && row.mTrack == mSelection.mTrack ) {
                list->AddRectFilled( { min.x, top }, { max.x, top + row.mHeight }, Color( imgui::ThemeColor::eTimelineSelectedRow, 0.5f ) );
            }

            list->AddLine( { min.x, top + row.mHeight }, { max.x, top + row.mHeight }, Color( imgui::ThemeColor::eTimelineLine, 0.5f ) );

            if ( const auto *track{ document.FindTrack( row.mTrack ) } ) {
                DrawSections( *track, row, top );
                DrawKeys( *track, row, top );
            }
        }

        // Outside the sequence it is darker.
        const auto start{ mView.ToScreen( static_cast<f64>( document.mRange.mStart ) ) };
        const auto end{ mView.ToScreen( static_cast<f64>( document.mRange.mEnd ) ) };
        const auto shade{ IM_COL32( 0, 0, 0, 90 ) };

        if ( start > min.x ) {
            list->AddRectFilled( min, { glm::min( start, max.x ), max.y }, shade );
        }

        if ( end < max.x ) {
            list->AddRectFilled( { glm::max( end, min.x ), min.y }, max, shade );
        }

        if ( mDrag == Drag::eBox ) {
            const auto mouse{ ImGui::GetIO().MousePos };
            list->AddRectFilled( mDragStart, mouse, Color( imgui::ThemeColor::eAccent, 0.2f ) );
            list->AddRect( mDragStart, mouse, Color( imgui::ThemeColor::eAccent ) );
        }

        list->PopClipRect();
    }

    auto SequenceTimeline::DrawSections( const SequenceTrack &track, const Row &row, const f32 top ) -> void {
        auto *list{ ImGui::GetWindowDrawList() };
        const auto color{ kTrackColors[static_cast<usize>( track.mType )] };
        const auto opacity{ ( row.mChannel ? 0.12f : 0.4f ) * ( track.mMuted ? 0.4f : 1.0f ) };

        for ( const auto &section: track.mSections ) {
            const ImVec2 min{ mView.ToScreen( static_cast<f64>( section.mRange.mStart ) ), top + 2.0f };
            const ImVec2 max{ glm::max( mView.ToScreen( static_cast<f64>( section.mRange.mEnd ) ), min.x + 2.0f ), top + row.mHeight - 2.0f };
            list->AddRectFilled( min, max, Color( color, opacity ), 3.0f );

            if ( row.mChannel ) {
                continue;
            }

            mSectionMarks.push_back( { .mMin = min, .mMax = max, .mTrack = track.mID, .mSection = section.mID } );
            const auto selected{ mSelection.mSection == section.mID };
            list->AddRect( min, max, selected ? Color( imgui::ThemeColor::eTimelineSelectedKey ) : Color( color, 0.8f ), 3.0f, ImDrawFlags_None, selected ? 2.0f : 1.0f );

            // How it comes in and goes out.
            if ( section.mEaseIn > 0 ) {
                const auto x{ mView.ToScreen( static_cast<f64>( section.mRange.mStart + section.mEaseIn ) ) };
                list->AddLine( { min.x, max.y }, { x, min.y }, Color( imgui::ThemeColor::eTimelineText, 0.6f ) );
            }

            if ( section.mEaseOut > 0 ) {
                const auto x{ mView.ToScreen( static_cast<f64>( section.mRange.mEnd - section.mEaseOut ) ) };
                list->AddLine( { x, min.y }, { max.x, max.y }, Color( imgui::ThemeColor::eTimelineText, 0.6f ) );
            }

            const auto text{ !section.mName.empty() ? section.mName : section.mPath.IsEmpty() ? eastl::string{} : eastl::string{ section.mPath.GetFilename() } };

            if ( !text.empty() ) {
                list->PushClipRect( min, max, true );
                list->AddText( { glm::max( min.x, mView.mLeft ) + 6.0f, top + ( row.mHeight - ImGui::GetTextLineHeight() ) * 0.5f }, Color( imgui::ThemeColor::eTimelineText ), text.c_str() );
                list->PopClipRect();
            }
        }
    }

    auto SequenceTimeline::DrawKeys( const SequenceTrack &track, const Row &row, const f32 top ) -> void {
        auto *list{ ImGui::GetWindowDrawList() };
        const auto y{ top + row.mHeight * 0.5f };
        const auto draw{ [list]( const ImVec2 place, const bool selected ) {
            const auto color{ Color( selected ? imgui::ThemeColor::eTimelineSelectedKey : imgui::ThemeColor::eTimelineKey ) };
            list->AddQuadFilled( { place.x, place.y - kKeyRadius }, { place.x + kKeyRadius, place.y }, { place.x, place.y + kKeyRadius }, { place.x - kKeyRadius, place.y }, color );
        } };

        const auto first{ mKeyMarks.size() };

        for ( const auto &section: track.mSections ) {
            for ( usize channel{}; channel < section.mCurves.size(); ++channel ) {
                if ( row.mChannel && *row.mChannel != channel ) {
                    continue;
                }

                for ( const auto &key: section.mCurves[channel].GetKeys() ) {
                    const ImVec2 place{ mView.ToScreen( static_cast<f64>( key.mTime ) ), y };
                    const auto mark{ eastl::find_if( mKeyMarks.begin() + static_cast<ptrdiff_t>( first ), mKeyMarks.end(), [&place]( const KeyMark &other ) { return other.mPlace.x == place.x; } ) };
                    const SequenceKeyPlace id{ section.mID, channel, key.mTime };

                    if ( mark != mKeyMarks.end() ) {
                        mark->mKeys.push_back( id );
                    }
                    else {
                        mKeyMarks.push_back( { .mPlace = place, .mKeys = { id } } );
                    }
                }
            }
        }

        for ( auto index{ first }; index < mKeyMarks.size(); ++index ) {
            const auto &mark{ mKeyMarks[index] };
            draw( mark.mPlace, eastl::any_of( mark.mKeys.begin(), mark.mKeys.end(), [this]( const SequenceKeyPlace &key ) { return mSelection.HasKey( key ); } ) );
        }

        for ( usize index{}; !row.mChannel && index < track.mEvents.size(); ++index ) {
            const auto &event{ track.mEvents[index] };
            const ImVec2 place{ mView.ToScreen( static_cast<f64>( event.mTime ) ), y };
            const auto selected{ mSelection.mTrack == track.mID && mSelection.mEvent == index };
            draw( place, selected );
            list->AddText( { place.x + kKeyRadius + 3.0f, y - ImGui::GetTextLineHeight() * 0.5f }, Color( imgui::ThemeColor::eTimelineText ), event.mName.c_str() );
            mEventMarks.push_back( { .mPlace = place, .mTrack = track.mID, .mEvent = index } );
        }
    }

    // ---------------------------------------------------------------- The mouse

    auto SequenceTimeline::StartDrag( const SequenceDocument &document, const Drag drag ) -> void {
        mDrag = drag;
        mDragStart = ImGui::GetIO().MousePos;
        mOriginal = document;
        mOriginalSelection = mSelection;
    }

    auto SequenceTimeline::HandleLanes( SequenceDocument &document, const f64 time, Result &result ) -> void {
        ( void )time;
        ( void )result;
        const auto &io{ ImGui::GetIO() };
        const auto mouse{ io.MousePos };

        if ( !ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenBlockedByActiveItem ) ) {
            return;
        }

        if ( io.KeyCtrl || io.KeyShift ) {
            ImGui::SetItemKeyOwner( ImGuiKey_MouseWheelY );

            if ( io.MouseWheel != 0.0f && io.KeyCtrl ) {
                mView.Zoom( mouse.x, std::pow( kZoomStep, io.MouseWheel ) );
            }
            else if ( io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f ) {
                mView.mStart -= static_cast<f64>( ( io.MouseWheel + io.MouseWheelH ) * kPanStep ) / mView.mPixelsPerTick;
            }
        }

        // The mark under the mouse: keys lie over sections.
        const auto key{ eastl::find_if( mKeyMarks.rbegin(), mKeyMarks.rend(), [&mouse]( const KeyMark &mark ) { return IsNear( mark.mPlace, mouse, kKeyRadius + 1.0f ); } ) };
        const auto event{ eastl::find_if( mEventMarks.begin(), mEventMarks.end(), [&mouse]( const EventMark &mark ) { return IsNear( mark.mPlace, mouse, kKeyRadius + 1.0f ); } ) };
        const auto section{ eastl::find_if( mSectionMarks.rbegin(), mSectionMarks.rend(), [&mouse]( const SectionMark &mark ) {
            return mouse.x >= mark.mMin.x - 2.0f && mouse.x <= mark.mMax.x + 2.0f && mouse.y >= mark.mMin.y && mouse.y <= mark.mMax.y;
        } ) };

        // Near an edge the section is trimmed; at an upper corner, it is eased.
        auto part{ Drag::eSection };

        if ( section != mSectionMarks.rend() ) {
            const auto *track{ document.FindTrack( section->mTrack ) };
            const auto *shown{ track ? track->FindSection( section->mSection ) : nullptr };
            const auto upper{ mouse.y < section->mMin.y + ( section->mMax.y - section->mMin.y ) * 0.4f };
            const auto easeIn{ shown ? mView.ToScreen( static_cast<f64>( shown->mRange.mStart + shown->mEaseIn ) ) : 0.0f };
            const auto easeOut{ shown ? mView.ToScreen( static_cast<f64>( shown->mRange.mEnd - shown->mEaseOut ) ) : 0.0f };

            if ( upper && std::abs( mouse.x - easeIn ) <= kEdgeGrip ) {
                part = Drag::eEaseIn;
            }
            else if ( upper && std::abs( mouse.x - easeOut ) <= kEdgeGrip ) {
                part = Drag::eEaseOut;
            }
            else if ( mouse.x <= section->mMin.x + kEdgeGrip ) {
                part = Drag::eSectionStart;
            }
            else if ( mouse.x >= section->mMax.x - kEdgeGrip ) {
                part = Drag::eSectionEnd;
            }

            if ( part != Drag::eSection && key == mKeyMarks.rend() && mDrag == Drag::eNone ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );
            }
        }

        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Middle ) ) {
            StartDrag( document, Drag::ePan );
            return;
        }

        const auto left{ ImGui::IsMouseClicked( ImGuiMouseButton_Left ) };
        const auto right{ ImGui::IsMouseClicked( ImGuiMouseButton_Right ) };

        if ( !left && !right ) {
            return;
        }

        auto drag{ Drag::eBox };

        if ( key != mKeyMarks.rend() ) {
            const auto selected{ mSelection.HasKey( key->mKeys.front() ) };

            if ( !selected && !io.KeyCtrl ) {
                mSelection.mKeys.clear();
            }

            if ( selected && io.KeyCtrl ) {
                eastl::erase_if( mSelection.mKeys, [&key]( const SequenceKeyPlace &place ) { return eastl::find( key->mKeys.begin(), key->mKeys.end(), place ) != key->mKeys.end(); } );
            }
            else if ( !selected ) {
                mSelection.mKeys.insert( mSelection.mKeys.end(), key->mKeys.begin(), key->mKeys.end() );
            }

            for ( const auto &track: document.mTracks ) {
                if ( track.FindSection( key->mKeys.front().mSection ) ) {
                    mSelection.mTrack = track.mID;
                    mSelection.mBinding = track.mBinding;
                    mSelection.mSection = key->mKeys.front().mSection;
                }
            }

            mSelection.mEvent.reset();
            mSelection.mMarker.reset();
            drag = Drag::eKeys;
        }
        else if ( event != mEventMarks.end() ) {
            mSelection.Clear();
            mSelection.mTrack = event->mTrack;
            mSelection.mEvent = event->mEvent;
            drag = Drag::eEvent;
        }
        else if ( section != mSectionMarks.rend() ) {
            const auto *track{ document.FindTrack( section->mTrack ) };
            mSelection.Clear();
            mSelection.mBinding = track ? track->mBinding : 0;
            mSelection.mTrack = section->mTrack;
            mSelection.mSection = section->mSection;
            drag = part;
        }
        else {
            if ( !io.KeyCtrl ) {
                mSelection.Clear();
            }

            for ( const auto &row: mRows ) {
                if ( mouse.y >= mRowsTop + row.mTop && mouse.y < mRowsTop + row.mTop + row.mHeight ) {
                    mSelection.mBinding = row.mBinding;
                    mSelection.mTrack = row.mTrack;
                }
            }
        }

        if ( left ) {
            StartDrag( document, drag );
        }
        else {
            mMenuTime = mView.ToTime( mouse.x );
            ImGui::OpenPopup( "TimelineMenu" );
        }
    }

    auto SequenceTimeline::HandleDrag( SequenceDocument &document, Result &result ) -> void {
        if ( mDrag == Drag::eNone ) {
            return;
        }

        const auto &io{ ImGui::GetIO() };
        const auto mouse{ io.MousePos };
        const auto held{ ImGui::IsMouseDown( mDrag == Drag::ePan ? ImGuiMouseButton_Middle : ImGuiMouseButton_Left ) };

        if ( mDrag == Drag::ePan ) {
            mView.mStart -= static_cast<f64>( io.MouseDelta.x ) / mView.mPixelsPerTick;
            mCurveCenter += static_cast<f64>( io.MouseDelta.y ) * mValuePerPixel;
        }

        if ( !held ) {
            if ( mDrag == Drag::eBox ) {
                const ImVec2 min{ glm::min( mDragStart.x, mouse.x ), glm::min( mDragStart.y, mouse.y ) };
                const ImVec2 max{ glm::max( mDragStart.x, mouse.x ), glm::max( mDragStart.y, mouse.y ) };

                for ( const auto &mark: mKeyMarks ) {
                    if ( mark.mPlace.x >= min.x && mark.mPlace.x <= max.x && mark.mPlace.y >= min.y && mark.mPlace.y <= max.y ) {
                        for ( const auto &key: mark.mKeys ) {
                            if ( !mSelection.HasKey( key ) ) {
                                mSelection.mKeys.push_back( key );
                            }
                        }
                    }
                }
            }

            mDrag = Drag::eNone;
            return;
        }

        if ( mDrag == Drag::ePan || mDrag == Drag::eBox || mDrag == Drag::eTime ) {
            return;
        }

        const auto moved{ IsNear( mDragStart, mouse, kDragThreshold ) };

        if ( moved && mOriginal == document ) {
            return;
        }

        // Always from how it was, so nothing is lost on the way.
        const auto offset{ static_cast<f64>( mouse.x - mDragStart.x ) / mView.mPixelsPerTick };
        const auto place{ [&]( const Tick time ) { return Snap( document, static_cast<f64>( time ) + offset ); } };
        document = mOriginal;
        mSelection = mOriginalSelection;
        result.mChanged = true;

        switch ( mDrag ) {
            case Drag::eRangeStart: document.mRange.mStart = eastl::min( place( mOriginal.mRange.mStart ), document.mRange.mEnd - document.mFrameLength ); return;
            case Drag::eRangeEnd: document.mRange.mEnd = eastl::max( place( mOriginal.mRange.mEnd ), document.mRange.mStart + document.mFrameLength ); return;
            case Drag::eMarker: {
                if ( auto &marker{ document.mMarkers[*mSelection.mMarker] }; true ) {
                    marker.mTime = place( marker.mTime );
                }

                return;
            }
            case Drag::eKeys:
            case Drag::eCurveKeys: {
                Tick first{ eastl::numeric_limits<Tick>::max() };

                for ( const auto &key: mSelection.mKeys ) {
                    first = eastl::min( first, key.mTime );
                }

                const auto step{ mSelection.mKeys.empty() ? 0 : place( first ) - first };
                const auto rise{ mDrag == Drag::eCurveKeys ? static_cast<f64>( mDragStart.y - mouse.y ) * mValuePerPixel : 0.0 };
                EditKeys( document, mSelection, [step, rise]( CurveKey &key ) {
                    key.mTime += step;
                    key.mValue += rise;
                } );
                return;
            }
            case Drag::eTangent: {
                EditKeys( document, mSelection, [&]( CurveKey &key ) {
                    const auto across{ ToSeconds( mView.ToTime( mouse.x ) - static_cast<f64>( key.mTime ) ) };
                    const auto up{ static_cast<f64>( mCurveMiddle - mouse.y ) * mValuePerPixel + mCurveCenter - key.mValue };
                    static constexpr f64 kSteepest{ 1.0e-4 };
                    const auto slope{ up / ( mDragsArrival ? glm::min( across, -kSteepest ) : glm::max( across, kSteepest ) ) };
                    key.mTangent = key.mTangent == CurveTangent::eBroken || ImGui::GetIO().KeyShift ? CurveTangent::eBroken : CurveTangent::eFree;

                    if ( mDragsArrival || key.mTangent == CurveTangent::eFree ) {
                        key.mArrive = slope;
                    }

                    if ( !mDragsArrival || key.mTangent == CurveTangent::eFree ) {
                        key.mLeave = slope;
                    }
                } );
                return;
            }
            default: break;
        }

        auto *track{ document.FindTrack( mSelection.mTrack ) };

        if ( !track ) {
            return;
        }

        if ( mDrag == Drag::eEvent && mSelection.mEvent && *mSelection.mEvent < track->mEvents.size() ) {
            auto &event{ track->mEvents[*mSelection.mEvent] };
            event.mTime = place( event.mTime );
            return;
        }

        auto *section{ track->FindSection( mSelection.mSection ) };

        if ( !section ) {
            return;
        }

        auto &range{ section->mRange };

        switch ( mDrag ) {
            case Drag::eSection: {
                const auto step{ place( range.mStart ) - range.mStart };
                range = { range.mStart + step, range.mEnd + step };

                for ( auto &curve: section->mCurves ) {
                    curve.Move( step );
                }

                break;
            }
            case Drag::eSectionStart: {
                const auto start{ eastl::min( place( range.mStart ), range.mEnd - document.mFrameLength ) };

                // A clip stays where it is and is seen from later on.
                if ( HasClips( track->mType ) ) {
                    section->mOffset = eastl::max<Tick>( section->mOffset + std::llround( static_cast<f64>( start - range.mStart ) * static_cast<f64>( section->mSpeed ) ), 0 );
                }

                range.mStart = start;
                break;
            }
            case Drag::eSectionEnd: range.mEnd = eastl::max( place( range.mEnd ), range.mStart + document.mFrameLength ); break;
            case Drag::eEaseIn: section->mEaseIn = eastl::clamp<Tick>( place( range.mStart + section->mEaseIn ) - range.mStart, 0, range.GetLength() ); return;
            case Drag::eEaseOut: section->mEaseOut = eastl::clamp<Tick>( range.mEnd - place( range.mEnd - section->mEaseOut ), 0, range.GetLength() ); return;
            default: break;
        }

        ArrangeSections( *track );
    }

    auto SequenceTimeline::HandleKeyboard( SequenceDocument &document, const f64 time, Result &result ) -> void {
        if ( !ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows ) || ImGui::GetIO().WantTextInput || mDrag != Drag::eNone ) {
            return;
        }

        if ( ImGui::Shortcut( ImGuiKey_F ) ) {
            Fit();
        }

        if ( ImGui::Shortcut( ImGuiMod_Ctrl | ImGuiKey_C ) && !mSelection.mKeys.empty() ) {
            CopyKeys( document );
        }

        if ( ImGui::Shortcut( ImGuiMod_Ctrl | ImGuiKey_V ) && !mCopied.empty() ) {
            PasteKeys( document, Snap( document, time ) );
            result.mChanged = true;
        }

        if ( !ImGui::Shortcut( ImGuiKey_Delete ) ) {
            return;
        }

        // The smallest thing that is selected goes.
        result.mChanged = true;

        if ( !mSelection.mKeys.empty() ) {
            RemoveKeys( document, mSelection );
            return;
        }

        if ( mSelection.mMarker && *mSelection.mMarker < document.mMarkers.size() ) {
            document.mMarkers.erase( document.mMarkers.begin() + static_cast<ptrdiff_t>( *mSelection.mMarker ) );
        }
        else if ( auto *track{ document.FindTrack( mSelection.mTrack ) }; track && mSelection.mEvent && *mSelection.mEvent < track->mEvents.size() ) {
            track->mEvents.erase( track->mEvents.begin() + static_cast<ptrdiff_t>( *mSelection.mEvent ) );
        }
        else if ( mSelection.mSection != 0 ) {
            document.RemoveSection( mSelection.mSection );
        }
        else if ( mSelection.mTrack != 0 ) {
            document.RemoveTrack( mSelection.mTrack );
        }
        else if ( mSelection.mBinding != 0 ) {
            document.RemoveBinding( mSelection.mBinding );
        }
        else {
            result.mChanged = false;
        }

        mSelection.Clear();
    }

    auto SequenceTimeline::DrawContextMenu( SequenceDocument &document, const f64 time, Result &result ) -> void {
        // The lanes have no padding; the menu has the usual one.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { 8.0f, 8.0f } );
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 8.0f, 4.0f } );

        if ( ImGui::BeginPopup( "TimelineMenu" ) ) {
            const auto item{ []( const cstr key ) { return ImGui::MenuItem( imgui::widget::LocalizedLabel( key ).c_str() ); } };
            auto *track{ document.FindTrack( mSelection.mTrack ) };
            auto *section{ track ? track->FindSection( mSelection.mSection ) : nullptr };

            if ( !mSelection.mKeys.empty() ) {
                static constexpr eastl::pair<cstr, CurveInterpolation> kWays[]{
                    { "seq_cubic", CurveInterpolation::eCubic },
                    { "seq_linear", CurveInterpolation::eLinear },
                    { "seq_constant", CurveInterpolation::eConstant },
                };

                for ( const auto &[key, way]: kWays ) {
                    if ( item( key ) ) {
                        EditKeys( document, mSelection, [way]( CurveKey &edited ) {
                            edited.mInterpolation = way;
                            edited.mTangent = CurveTangent::eAuto;
                        } );
                        result.mChanged = true;
                    }
                }

                ImGui::Separator();

                if ( item( "seq_delete_keys" ) ) {
                    RemoveKeys( document, mSelection );
                    result.mChanged = true;
                }
            }
            else if ( section ) {
                const auto cut{ Snap( document, time ) };

                if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "seq_split" ).c_str(), nullptr, false, section->mRange.Contains( cut ) && cut > section->mRange.mStart ) ) {
                    // The later half goes on where the first one stops.
                    auto later{ *section };
                    later.mID = document.NewID();
                    later.mOffset = std::llround( section->GetInnerTime( static_cast<f64>( cut ) ) );
                    later.mRange.mStart = cut;
                    later.mEaseIn = 0;
                    section->mRange.mEnd = cut;
                    section->mEaseOut = 0;
                    track->mSections.push_back( eastl::move( later ) );
                    ArrangeSections( *track );
                    result.mChanged = true;
                }
                else if ( item( "seq_duplicate" ) ) {
                    auto copy{ *section };
                    const auto length{ section->mRange.GetLength() };
                    copy.mID = document.NewID();
                    copy.mRange = { section->mRange.mEnd, section->mRange.mEnd + length };

                    for ( auto &curve: copy.mCurves ) {
                        curve.Move( length );
                    }

                    track->mSections.push_back( eastl::move( copy ) );
                    ArrangeSections( *track );
                    result.mChanged = true;
                }
                else if ( item( "seq_delete_section" ) ) {
                    document.RemoveSection( mSelection.mSection );
                    mSelection.Clear();
                    result.mChanged = true;
                }
            }
            else {
                if ( item( "seq_add_marker" ) ) {
                    document.mMarkers.push_back( { .mTime = Snap( document, mMenuTime ), .mName = string::Format( "{} {}", MKT_LOC( "seq_marker" ), document.mMarkers.size() + 1 ) } );
                    mSelection.Clear();
                    mSelection.mMarker = document.mMarkers.size() - 1;
                    result.mChanged = true;
                }

                if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "seq_paste" ).c_str(), nullptr, false, !mCopied.empty() ) ) {
                    PasteKeys( document, Snap( document, mMenuTime ) );
                    result.mChanged = true;
                }

                if ( track && item( "seq_delete_track" ) ) {
                    document.RemoveTrack( track->mID );
                    mSelection.Clear();
                    result.mChanged = true;
                }
            }

            ImGui::EndPopup();
        }

        ImGui::PopStyleVar( 2 );
    }

    // ---------------------------------------------------------------- Curves

    auto SequenceTimeline::GetValueY( const f64 value ) const -> f32 {
        return mCurveMiddle - static_cast<f32>( ( value - mCurveCenter ) / mValuePerPixel );
    }

    auto SequenceTimeline::GetCurveTracks( const SequenceDocument &document ) const -> eastl::vector<const SequenceTrack *> {
        eastl::vector<const SequenceTrack *> tracks{};

        for ( const auto &track: document.mTracks ) {
            // The selected track, or all of the selected actor.
            if ( mSelection.mTrack != 0 ? track.mID == mSelection.mTrack : track.mBinding == mSelection.mBinding ) {
                tracks.push_back( &track );
            }
        }

        return tracks;
    }

    auto SequenceTimeline::FitCurves( const SequenceDocument &document ) -> void {
        auto lowest{ std::numeric_limits<f64>::max() };
        auto highest{ std::numeric_limits<f64>::lowest() };

        for ( const auto *track: GetCurveTracks( document ) ) {
            for ( const auto &section: track->mSections ) {
                for ( const auto &curve: section.mCurves ) {
                    for ( const auto &key: curve.GetKeys() ) {
                        lowest = glm::min( lowest, key.mValue );
                        highest = glm::max( highest, key.mValue );
                    }
                }
            }
        }

        if ( lowest > highest ) {
            return;
        }

        static constexpr f64 kLeastSpan{ 0.1 };
        const auto height{ static_cast<f64>( glm::max( ImGui::GetWindowHeight() - 2.0f * kFitMargin, 1.0f ) ) };
        mCurveCenter = ( lowest + highest ) * 0.5;
        mValuePerPixel = glm::max( highest - lowest, kLeastSpan ) / height;
    }

    auto SequenceTimeline::DrawCurves( const SequenceDocument &document, const ImVec2 min, const ImVec2 max ) -> void {
        static constexpr f32 kPixelStep{ 3.0f };
        auto *list{ ImGui::GetWindowDrawList() };
        const auto tracks{ GetCurveTracks( document ) };
        eastl::vector<SequenceID> shown{};

        for ( const auto *track: tracks ) {
            shown.push_back( track->mID );
        }

        if ( shown != mCurveTracks || mFitsCurves ) {
            mCurveTracks = shown;
            mFitsCurves = false;
            FitCurves( document );
        }

        mKeyMarks.clear();
        list->AddRectFilled( min, max, Color( imgui::ThemeColor::eTimelineBackground ) );

        // Lines at round values, about sixty pixels apart.
        const auto rough{ mValuePerPixel * 60.0 };
        const auto power{ std::pow( 10.0, std::floor( std::log10( rough ) ) ) };
        const auto step{ rough / power < 2.0 ? 2.0 * power : rough / power < 5.0 ? 5.0 * power : 10.0 * power };
        const auto lowest{ mCurveCenter - static_cast<f64>( max.y - mCurveMiddle ) * mValuePerPixel };
        const auto highest{ mCurveCenter + static_cast<f64>( mCurveMiddle - min.y ) * mValuePerPixel };

        for ( auto value{ std::ceil( lowest / step ) * step }; value <= highest; value += step ) {
            const auto y{ GetValueY( value ) };
            list->AddLine( { min.x, y }, { max.x, y }, Color( imgui::ThemeColor::eTimelineLine, 0.5f ) );
            list->AddText( { min.x + 4.0f, y - ImGui::GetTextLineHeight() }, Color( imgui::ThemeColor::eTimelineText, 0.7f ), string::Format( "{:.6g}", std::abs( value ) < step * 0.5 ? 0.0 : value ).c_str() );
        }

        for ( const auto *track: tracks ) {
            for ( const auto &section: track->mSections ) {
                for ( usize channel{}; channel < section.mCurves.size(); ++channel ) {
                    const auto &curve{ section.mCurves[channel] };

                    if ( curve.IsEmpty() ) {
                        continue;
                    }

                    const auto color{ Color( GetChannelColor( channel ), track->mMuted ? 0.4f : 1.0f ) };
                    const auto from{ glm::max( min.x, mView.ToScreen( static_cast<f64>( section.mRange.mStart ) ) ) };
                    const auto to{ glm::min( max.x, mView.ToScreen( static_cast<f64>( section.mRange.mEnd ) ) ) };

                    for ( auto x{ from }; x <= to; x += kPixelStep ) {
                        list->PathLineTo( { x, GetValueY( curve.Evaluate( mView.ToTime( x ) ) ) } );
                    }

                    list->PathStroke( color, 1.5f );

                    for ( const auto &key: curve.GetKeys() ) {
                        const ImVec2 place{ mView.ToScreen( static_cast<f64>( key.mTime ) ), GetValueY( key.mValue ) };
                        const SequenceKeyPlace id{ section.mID, channel, key.mTime };
                        const auto selected{ mSelection.HasKey( id ) };
                        mKeyMarks.push_back( { .mPlace = place, .mKeys = { id } } );

                        // Its tangents, as handles of one length.
                        if ( selected && key.mInterpolation == CurveInterpolation::eCubic ) {
                            for ( const auto side: { -1.0f, 1.0f } ) {
                                const auto slope{ side < 0.0f ? key.mArrive : key.mLeave };
                                const auto way{ glm::normalize( glm::dvec2{ static_cast<f64>( kTicksPerSecond ) * mView.mPixelsPerTick, -slope / mValuePerPixel } ) * static_cast<f64>( kTangentLength * side ) };
                                const ImVec2 handle{ place.x + static_cast<f32>( way.x ), place.y + static_cast<f32>( way.y ) };
                                list->AddLine( place, handle, Color( imgui::ThemeColor::eTimelineSelectedKey, 0.7f ) );
                                list->AddCircleFilled( handle, 3.5f, Color( imgui::ThemeColor::eTimelineSelectedKey ) );
                            }
                        }

                        list->AddCircleFilled( place, kKeyRadius - 1.0f, selected ? Color( imgui::ThemeColor::eTimelineSelectedKey ) : color );
                    }
                }
            }
        }

        if ( mDrag == Drag::eBox ) {
            const auto mouse{ ImGui::GetIO().MousePos };
            list->AddRectFilled( mDragStart, mouse, Color( imgui::ThemeColor::eAccent, 0.2f ) );
            list->AddRect( mDragStart, mouse, Color( imgui::ThemeColor::eAccent ) );
        }

        if ( tracks.empty() ) {
            const auto text{ MKT_LOC( "seq_curves_empty" ) };
            const auto size{ ImGui::CalcTextSize( text.c_str() ) };
            list->AddText( { ( min.x + max.x - size.x ) * 0.5f, ( min.y + max.y - size.y ) * 0.5f }, Color( imgui::ThemeColor::eTimelineText, 0.7f ), text.c_str() );
        }
    }

    auto SequenceTimeline::HandleCurves( SequenceDocument &document, const ImVec2 min, const ImVec2 max, Result &result ) -> void {
        ( void )min;
        ( void )max;
        const auto &io{ ImGui::GetIO() };
        const auto mouse{ io.MousePos };

        if ( !ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenBlockedByActiveItem ) ) {
            return;
        }

        if ( io.MouseWheel != 0.0f ) {
            const auto factor{ std::pow( kZoomStep, io.MouseWheel ) };

            // The wheel zooms both ways; Ctrl only time, Shift only values.
            if ( !io.KeyShift ) {
                mView.Zoom( mouse.x, factor );
            }

            if ( !io.KeyCtrl ) {
                const auto value{ mCurveCenter + static_cast<f64>( mCurveMiddle - mouse.y ) * mValuePerPixel };
                mValuePerPixel = glm::clamp( mValuePerPixel / static_cast<f64>( factor ), 1.0e-7, 1.0e5 );
                mCurveCenter = value - static_cast<f64>( mCurveMiddle - mouse.y ) * mValuePerPixel;
            }
        }

        if ( ImGui::IsMouseClicked( ImGuiMouseButton_Middle ) ) {
            StartDrag( document, Drag::ePan );
            return;
        }

        const auto left{ ImGui::IsMouseClicked( ImGuiMouseButton_Left ) };

        if ( !left && !ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) {
            return;
        }

        const auto key{ eastl::find_if( mKeyMarks.rbegin(), mKeyMarks.rend(), [&mouse]( const KeyMark &mark ) { return IsNear( mark.mPlace, mouse, kKeyRadius + 1.0f ); } ) };

        // A handle of a selected key.
        for ( const auto &track: document.mTracks ) {
            for ( const auto &place: mSelection.mKeys ) {
                const auto *section{ left && key == mKeyMarks.rend() ? track.FindSection( place.mSection ) : nullptr };
                const auto *shown{ section ? section->mCurves[place.mChannel].FindKey( place.mTime ) : nullptr };

                if ( !shown || shown->mInterpolation != CurveInterpolation::eCubic ) {
                    continue;
                }

                for ( const auto side: { -1.0f, 1.0f } ) {
                    const auto slope{ side < 0.0f ? shown->mArrive : shown->mLeave };
                    const auto way{ glm::normalize( glm::dvec2{ static_cast<f64>( kTicksPerSecond ) * mView.mPixelsPerTick, -slope / mValuePerPixel } ) * static_cast<f64>( kTangentLength * side ) };
                    const ImVec2 handle{ mView.ToScreen( static_cast<f64>( shown->mTime ) ) + static_cast<f32>( way.x ), GetValueY( shown->mValue ) + static_cast<f32>( way.y ) };

                    if ( IsNear( handle, mouse, kKeyRadius + 1.0f ) ) {
                        const auto only{ place };
                        mSelection.mKeys = { only };
                        mDragsArrival = side < 0.0f;
                        StartDrag( document, Drag::eTangent );
                        return;
                    }
                }
            }
        }

        if ( key != mKeyMarks.rend() ) {
            const auto selected{ mSelection.HasKey( key->mKeys.front() ) };

            if ( !selected && !io.KeyCtrl ) {
                mSelection.mKeys.clear();
            }

            if ( !selected ) {
                mSelection.mKeys.push_back( key->mKeys.front() );
            }

            mSelection.mSection = key->mKeys.front().mSection;
        }
        else if ( left && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            // On a curve, a double click sets a key that changes nothing.
            const auto time{ Snap( document, mView.ToTime( mouse.x ) ) };

            for ( const auto id: mCurveTracks ) {
                for ( auto &section: document.FindTrack( id )->mSections ) {
                    for ( auto &curve: section.mCurves ) {
                        const auto value{ curve.Evaluate( static_cast<f64>( time ) ) };

                        if ( !curve.IsEmpty() && section.mRange.Contains( time ) && std::abs( GetValueY( value ) - mouse.y ) <= kKeyRadius + 2.0f ) {
                            curve.SetValue( time, value );
                            result.mChanged = true;
                        }
                    }
                }
            }

            return;
        }
        else if ( !io.KeyCtrl ) {
            mSelection.mKeys.clear();
        }

        if ( left ) {
            StartDrag( document, key != mKeyMarks.rend() ? Drag::eCurveKeys : Drag::eBox );
        }
        else if ( !mSelection.mKeys.empty() ) {
            mMenuTime = mView.ToTime( mouse.x );
            ImGui::OpenPopup( "TimelineMenu" );
        }
    }

}// namespace mikoto::editor
