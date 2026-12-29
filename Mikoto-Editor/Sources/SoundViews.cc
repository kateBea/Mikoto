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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>

#include <Text/LocalizationService.hh>

#include <Threading/TaskService.hh>

#include <Application/AudioWidgets.hh>
#include <Application/PartColors.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SettingsForm.hh>
#include <Application/SoundViews.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kRounding{ 0.3f };
    static constexpr f32 kMarksHeight{ 1.3f };
    static constexpr f32 kMarkRoom{ 5.0f };
    static constexpr f32 kCurveHeight{ 11.0f };
    static constexpr f32 kSegmentPadding{ 1.8f }; /**< both sides of a name of a SegmentedControl */
    static constexpr f32 kScaleWidth{ 1.6f };
    static constexpr f32 kPointRadius{ 0.32f };
    static constexpr f32 kPointReach{ 0.8f };
    static constexpr f32 kDotRadius{ 0.35f };
    static constexpr f32 kLoudestRing{ 1.8f };
    static constexpr f32 kListenerSize{ 0.75f };

    // In pixels.
    static constexpr f32 kBarWidth{ 2.0f };
    static constexpr f32 kBarStep{ 3.0f };
    static constexpr f32 kLineWidth{ 2.0f };
    static constexpr f32 kCurveStep{ 2.0f };

    static constexpr SettingRange kFactorRange{ .mMaximum = 10.0f };
    static constexpr SettingRange kDopplerRange{ .mMaximum = 5.0f };

    // How far a source reaches, in meters.
    static constexpr f32 kNearest{ 0.01f };
    static constexpr f32 kFarthest{ 10000.0f };

    // Where the name of a curve stands along it.
    static constexpr f32 kCurveNamePlace{ 0.62f };

    // =================================================
    // Waveform

    // More than any view is wide, so it is read once for all sizes.
    static constexpr u32 kWaveformPieces{ 2048 };

    auto WaveformView::Reset() -> void {
        mPath = {};
        mLoad.reset();
        mWaveform = {};
        mError.clear();
    }

    auto WaveformView::GetWaveform() const -> const audio::Waveform & {
        return mWaveform;
    }

    auto WaveformView::GetError() const -> const eastl::string & {
        return mError;
    }

    auto WaveformView::Request() -> void {
        auto load{ eastl::make_shared<Load>() };
        mLoad = load;

        auto read{ [load, path = mPath] {
            audio::Waveform waveform{};
            eastl::string error{};

            try {
                waveform = audio::ReadWaveform( path, kWaveformPieces );
            } catch ( const std::exception &exception ) {
                error = exception.what();
            }

            const std::lock_guard lock{ load->mMutex };
            load->mWaveform = eastl::move( waveform );
            load->mError = eastl::move( error );
            load->mIsComplete = true;
        } };

        if ( auto *tasks{ threading::TaskService::GetPtr() }; tasks && tasks->IsInitialized() ) {
            tasks->ExecuteWorkerTask( eastl::move( read ) );
        }
        else {
            read();
        }
    }

    auto WaveformView::TakeResult() -> void {
        if ( !mLoad ) {
            return;
        }

        {
            const std::lock_guard lock{ mLoad->mMutex };

            if ( !mLoad->mIsComplete ) {
                return;
            }

            mWaveform = eastl::move( mLoad->mWaveform );
            mError = eastl::move( mLoad->mError );
        }

        mLoad.reset();
    }

    auto WaveformView::Draw( const cstr id, const filesystem::Path &path, const ImVec2 &size, audio::AudioSource *source, const WaveformDetail detail ) -> void {
        if ( path != mPath ) {
            Reset();
            mPath = path;

            if ( !path.IsEmpty() ) {
                Request();
            }
        }

        TakeResult();

        const auto fontSize{ ImGui::GetFontSize() };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };
        const auto middle{ ( minimum.y + maximum.y ) * 0.5f };
        const auto seconds{ source ? source->GetAudioDuration() : 0.0f };
        const auto marksHeight{ detail == WaveformDetail::eSidesAndTime ? fontSize * kMarksHeight : 0.0f };
        ImGui::InvisibleButton( id, size );

        if ( seconds > 0.0f ) {
            if ( ImGui::IsItemHovered() || ImGui::IsItemActive() ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
            }

            if ( ImGui::IsItemActive() ) {
                ( void )source->Seek( glm::clamp( ( ImGui::GetMousePos().x - minimum.x ) / size.x, 0.0f, 1.0f ) * seconds );
            }
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ), fontSize * kRounding );

        const auto share{ seconds > 0.0f ? glm::clamp( source->GetCurrentProgress() / seconds, 0.0f, 1.0f ) : 0.0f };
        const auto playedUntil{ minimum.x + share * size.x };
        const auto &ranges{ mWaveform.mRanges };

        if ( ranges.empty() ) {
            const auto &message{ !mError.empty() ? mError : MKT_LOC( mLoad ? "audio_panel_loading_waveform" : "inspector_no_audio_clip" ) };
            const auto textSize{ ImGui::CalcTextSize( message.c_str(), nullptr, false, size.x - fontSize ) };
            draw->AddText( ImGui::GetFont(), fontSize, { ( minimum.x + maximum.x - textSize.x ) * 0.5f, middle - textSize.y * 0.5f }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), message.c_str(), nullptr, size.x - fontSize );
            return;
        }

        if ( detail == WaveformDetail::ePicture || mWaveform.mSides.front().empty() ) {
            DrawWaveformBars( ranges, mWaveform.mPeak, minimum, { maximum.x, maximum.y - marksHeight }, share );
        }
        else {
            const auto sideMiddle{ ( minimum.y + maximum.y - marksHeight ) * 0.5f };
            DrawWaveformBars( mWaveform.mSides[0], mWaveform.mPeak, minimum, { maximum.x, sideMiddle }, share );
            DrawWaveformBars( mWaveform.mSides[1], mWaveform.mPeak, { minimum.x, sideMiddle }, { maximum.x, maximum.y - marksHeight }, share );
            draw->AddLine( { minimum.x, sideMiddle }, { maximum.x, sideMiddle }, imgui::GetColorU32( imgui::ThemeColor::eTimelineLine ) );

            // Over the bars, so they need ground of their own.
            const auto drawName{ [&]( const cstr nameKey, const f32 top ) {
                const auto &name{ MKT_LOC( nameKey ) };
                const ImVec2 start{ minimum.x + fontSize * 0.3f, top + fontSize * 0.2f };
                const auto textSize{ ImGui::CalcTextSize( name.c_str() ) };
                draw->AddRectFilled( start, { start.x + textSize.x + fontSize * 0.6f, start.y + textSize.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ), fontSize * kRounding );
                draw->AddText( { start.x + fontSize * 0.3f, start.y }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );
            } };
            drawName( "sound_left", minimum.y );
            drawName( "sound_right", sideMiddle );
        }

        if ( marksHeight > 0.0f ) {
            DrawTimeMarks( { minimum.x, maximum.y - marksHeight }, maximum );
        }

        if ( seconds > 0.0f ) {
            draw->AddLine( { playedUntil, minimum.y }, { playedUntil, maximum.y }, ImGui::GetColorU32( ImGuiCol_Text ), 1.0f );
        }
    }

    // Every bar holds all that sounds while it lasts.
    auto DrawWaveformBars( const eastl::span<const float2> ranges, const f32 peak, const ImVec2 &minimum, const ImVec2 &maximum, const f32 played ) -> void {
        const auto playedColor{ imgui::GetColorU32( imgui::ThemeColor::eAccent ) };
        const auto restColor{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        const auto width{ maximum.x - minimum.x };
        const auto playedUntil{ minimum.x + played * width };
        const auto middle{ ( minimum.y + maximum.y ) * 0.5f };
        const auto reach{ ( maximum.y - middle - ImGui::GetFontSize() * kPadding * 0.5f ) / glm::max( peak, 0.0001f ) };
        const auto findPiece{ [&]( const f32 x ) { return eastl::min( as<usize>( ( x - minimum.x ) / width * as<f32>( ranges.size() ) ), ranges.size() - 1 ); } };

        for ( auto x{ minimum.x + kBarStep }; x + kBarWidth < maximum.x; x += kBarStep ) {
            const auto last{ findPiece( x + kBarStep ) };
            float2 range{};

            for ( auto piece{ findPiece( x ) }; piece <= last; ++piece ) {
                range = { glm::min( range.x, ranges[piece].x ), glm::max( range.y, ranges[piece].y ) };
            }

            ImGui::GetWindowDrawList()->AddRectFilled( { x, glm::min( middle - range.y * reach, middle - 0.5f ) }, { x + kBarWidth, glm::max( middle - range.x * reach, middle + 0.5f ) }, x < playedUntil ? playedColor : restColor );
        }
    }

    // As many as have room, at round times.
    auto WaveformView::DrawTimeMarks( const ImVec2 &minimum, const ImVec2 &maximum ) const -> void {
        static constexpr eastl::array kSteps{ 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 30.0f, 60.0f, 120.0f, 300.0f };
        const auto width{ maximum.x - minimum.x };
        const auto room{ ImGui::GetFontSize() * kMarkRoom / width * mWaveform.mSeconds };
        const auto *step{ eastl::find_if( kSteps.begin(), kSteps.end(), [&]( const f32 seconds ) { return seconds >= room; } ) };
        const auto seconds{ step == kSteps.end() ? room : *step };
        const auto color{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        for ( u32 mark{}; as<f32>( mark ) * seconds < mWaveform.mSeconds; ++mark ) {
            const auto time{ as<f32>( mark ) * seconds };
            const auto x{ minimum.x + time / mWaveform.mSeconds * width };
            const auto text{ time < 60.0f ? string::Format( "{:g} s", std::round( time * 10.0f ) / 10.0f ) : string::Format( "{}:{:02}", as<u32>( time ) / 60, as<u32>( time ) % 60 ) };
            draw->AddLine( { x, minimum.y }, { x, minimum.y + ImGui::GetFontSize() * 0.4f }, color );
            draw->AddText( { x + 4.0f, minimum.y }, color, text.c_str() );
        }
    }

    auto FormatSoundTime( const f32 seconds ) -> eastl::string {
        const auto minutes{ as<u32>( seconds / 60.0f ) };
        return string::Format( "{}:{:05.2f}", minutes, seconds - as<f32>( minutes ) * 60.0f );
    }

    auto DescribeSound( const audio::Waveform &waveform ) -> eastl::string {
        const auto channels{ waveform.mChannels == 1 ? MKT_LOC( "sound_mono" ) : waveform.mChannels == 2 ? MKT_LOC( "sound_stereo" ) : string::Format( fmt::runtime( MKT_LOC( "sound_channels" ).c_str() ), waveform.mChannels ) };
        return string::Format( "{:.1f} s, {}, {:g} kHz", waveform.mSeconds, channels, as<f32>( waveform.mSampleRate ) / 1000.0f );
    }

    // =================================================
    // Curves over distance

    /** What a curve changes. They follow audio::DistanceParameter. */
    struct CurveKind {
        cstr mNameKey{};
        cstr mHelpKey{};
        float3 mColor{};
        f32 mStandard{}; /**< all along it */
    };

    static constexpr eastl::array kCurveKinds{
        CurveKind{ "audio_volume", "audio_volume_help", { 0.90f, 0.42f, 0.36f }, 1.0f },
        CurveKind{ "audio_blend", "audio_blend_help", { 0.33f, 0.75f, 0.46f }, 1.0f },
        CurveKind{ "audio_spread", "audio_spread_help", { 0.35f, 0.64f, 0.87f }, 0.0f },
        CurveKind{ "audio_lowpass", "audio_lowpass_help", { 0.75f, 0.44f, 0.83f }, 1.0f },
        CurveKind{ "audio_reverb", "audio_reverb_help", { 0.80f, 0.75f, 0.38f }, 0.0f },
    };

    // Points are dragged, added with a double click and removed with a right click. The first and the last one stay.
    static auto EditCurvePoints( audio::DistanceCurve &curve, const ImVec2 &start, const ImVec2 &extent ) -> bool {
        const auto mouse{ ImGui::GetMousePos() };
        const float2 value{ glm::clamp( ( mouse.x - start.x ) / extent.x, 0.0f, 1.0f ), glm::clamp( 1.0f - ( mouse.y - start.y ) / extent.y, 0.0f, 1.0f ) };
        auto best{ ImGui::GetFontSize() * kPointReach };
        int nearest{ -1 };

        for ( u32 index{}; index < curve.mCount; ++index ) {
            const auto &point{ curve.mPoints[index] };
            const auto distance{ std::hypot( start.x + point.x * extent.x - mouse.x, start.y + ( 1.0f - point.y ) * extent.y - mouse.y ) };

            if ( distance < best ) {
                best = distance;
                nearest = as<int>( index );
            }
        }

        const auto last{ as<int>( curve.mCount ) - 1 };
        const bool isHovered{ ImGui::IsItemHovered() };
        const auto heldKey{ ImGui::GetID( "HeldPoint" ) };
        auto *storage{ ImGui::GetStateStorage() };

        if ( isHovered && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            storage->SetInt( heldKey, nearest );
        }

        if ( isHovered && nearest < 0 && curve.mCount < audio::DistanceCurve::kMaxPoints && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            curve.mPoints[curve.mCount++] = value;
            curve.Sanitize();
            return true;
        }

        if ( isHovered && nearest > 0 && nearest < last && ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) {
            eastl::copy( curve.mPoints.begin() + nearest + 1, curve.mPoints.begin() + curve.mCount, curve.mPoints.begin() + nearest );
            --curve.mCount;
            return true;
        }

        const auto held{ storage->GetInt( heldKey, -1 ) };

        if ( !ImGui::IsItemActive() || !ImGui::IsMouseDragging( ImGuiMouseButton_Left, 0.0f ) || held < 0 || held > last ) {
            return false;
        }

        auto &point{ curve.mPoints[held] };
        const auto before{ point };
        point.y = value.y;

        if ( held > 0 && held < last ) {
            point.x = glm::clamp( value.x, curve.mPoints[held - 1].x, curve.mPoints[held + 1].x );
        }

        return point != before;
    }

    static auto DrawCurveGraph( audio::SourceSettings &settings, const usize selected, const f32 distance ) -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kPadding };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ glm::max( ImGui::GetContentRegionAvail().x, fontSize * kCurveHeight ), fontSize * kCurveHeight };
        const ImVec2 start{ minimum.x + fontSize * kScaleWidth, minimum.y + padding };
        const ImVec2 extent{ size.x - fontSize * kScaleWidth - padding, size.y - padding * 2.0f - fontSize };
        const auto place{ [&]( const float2 &point ) { return ImVec2{ start.x + point.x * extent.x, start.y + ( 1.0f - point.y ) * extent.y }; } };

        ImGui::InvisibleButton( "##Graph", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight );
        const bool isEdited{ EditCurvePoints( settings.mCurves[selected], start, extent ) };
        imgui::widget::TooltipText( MKT_LOC( "audio_graph_help" ) );

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto textColor{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        const auto lineColor{ imgui::GetColorU32( imgui::ThemeColor::eTimelineLine ) };
        draw->AddRectFilled( minimum, { minimum.x + size.x, minimum.y + size.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ), fontSize * kRounding );

        static constexpr int kParts{ 4 };

        for ( int part{}; part <= kParts; ++part ) {
            const auto share{ as<f32>( part ) / as<f32>( kParts ) };
            draw->AddLine( place( { share, 0.0f } ), place( { share, 1.0f } ), lineColor );
            draw->AddLine( place( { 0.0f, share } ), place( { 1.0f, share } ), lineColor );

            const auto text{ string::Format( "{:g} m", std::round( settings.mMaxDistance * share * 10.0f ) / 10.0f ) };
            const auto width{ ImGui::CalcTextSize( text.c_str() ).x };
            draw->AddText( { glm::min( start.x + extent.x * share - width * 0.5f, minimum.x + size.x - width - 2.0f ), start.y + extent.y + padding * 0.5f }, textColor, text.c_str() );
        }

        draw->AddText( { minimum.x + padding, start.y - fontSize * 0.25f }, textColor, "1" );
        draw->AddText( { minimum.x + padding, start.y + extent.y - fontSize }, textColor, "0" );

        // The picked one lies on top.
        const auto drawCurve{ [&]( const usize index ) {
            const auto &curve{ settings.mCurves[index] };
            const auto &color{ kCurveKinds[index].mColor };
            const auto packed{ curve.mEnabled ? ImGui::GetColorU32( { color.x, color.y, color.z, 1.0f } ) : textColor };
            const auto pieces{ glm::max( as<int>( extent.x / kCurveStep ), 1 ) };

            for ( int piece{}; piece <= pieces; ++piece ) {
                const auto along{ as<f32>( piece ) / as<f32>( pieces ) };
                draw->PathLineTo( place( { along, curve.Evaluate( along ) } ) );
            }

            draw->PathStroke( packed, kLineWidth );

            for ( u32 point{}; index == selected && point < curve.mCount; ++point ) {
                draw->AddCircleFilled( place( curve.mPoints[point] ), fontSize * kPointRadius, packed );
            }

            if ( index != selected ) {
                const auto beside{ place( { kCurveNamePlace, curve.Evaluate( kCurveNamePlace ) } ) };
                draw->AddText( { beside.x, glm::max( beside.y - fontSize * 1.8f, minimum.y ) }, packed, MKT_LOC( kCurveKinds[index].mNameKey ).c_str() );
            }
        } };

        for ( usize index{}; index < settings.mCurves.size(); ++index ) {
            if ( index != selected && settings.mCurves[index].mEnabled ) {
                drawCurve( index );
            }
        }

        if ( distance >= 0.0f ) {
            const auto along{ glm::min( distance / glm::max( settings.mMaxDistance, 0.001f ), 1.0f ) };
            draw->AddLine( place( { along, 0.0f } ), place( { along, 1.0f } ), ImGui::GetColorU32( ImGuiCol_Text ) );
        }

        drawCurve( selected );
        return isEdited;
    }

    // Side by side as long as the names fit, else as a list.
    static auto DrawCurveChoice( const eastl::span<const imgui::widget::Segment> segments, usize &selected ) -> bool {
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
        auto width{ as<f32>( segments.size() ) * ImGui::GetFontSize() * kSegmentPadding };

        for ( const auto &segment: segments ) {
            width += ImGui::CalcTextSize( segment.mName ).x;
        }

        if ( width <= ImGui::GetContentRegionAvail().x ) {
            return imgui::widget::SegmentedControl( "Curve", segments, selected );
        }

        const auto before{ selected };
        ImGui::SetNextItemWidth( -1.0f );

        if ( imgui::widget::BeginDropdown( "##Curve", segments[selected].mName ) ) {
            for ( usize index{}; index < segments.size(); ++index ) {
                if ( ImGui::Selectable( segments[index].mName, index == before ) ) {
                    selected = index;
                }

                imgui::widget::TooltipText( segments[index].mHelp );
            }

            ImGui::EndCombo();
        }

        return selected != before;
    }

    auto DrawDistanceCurves( audio::SourceSettings &settings, const f32 distance ) -> bool {
        ImGui::PushID( "DistanceCurves" );
        auto *storage{ ImGui::GetStateStorage() };
        const auto selectedKey{ ImGui::GetID( "Selected" ) };
        auto selected{ as<usize>( storage->GetInt( selectedKey ) ) };

        eastl::array<imgui::widget::Segment, kCurveKinds.size()> segments{};

        for ( usize index{}; index < segments.size(); ++index ) {
            segments[index].mName = MKT_LOC( kCurveKinds[index].mNameKey ).c_str();
            segments[index].mHelp = MKT_LOC( kCurveKinds[index].mHelpKey ).c_str();
        }

        if ( DrawCurveChoice( segments, selected ) ) {
            storage->SetInt( selectedKey, as<int>( selected ) );
        }

        const auto &kind{ kCurveKinds[selected] };
        bool isEdited{ DrawCurveGraph( settings, selected, distance ) };
        auto &curve{ settings.mCurves[selected] };

        // In one row while there is room.
        isEdited |= DrawInlineSwitch( MKT_LOC( "audio_enable_curve" ), curve.mEnabled );
        ImGui::SameLine( 0.0f, ImGui::GetFontSize() );
        bool isSmooth{ curve.mInterpolation == audio::CurveInterpolation::eSmooth };

        if ( DrawInlineSwitch( MKT_LOC( "audio_curve_smooth" ), isSmooth ) ) {
            curve.mInterpolation = isSmooth ? audio::CurveInterpolation::eSmooth : audio::CurveInterpolation::eLinear;
            isEdited = true;
        }

        const auto &reset{ MKT_LOC( "inspector_reset" ) };
        const auto resetWidth{ ImGui::CalcTextSize( reset.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
        ImGui::SameLine();
        ImGui::SetCursorPosX( glm::max( ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - resetWidth ) );

        if ( ImGui::Button( reset.c_str() ) ) {
            curve = {};
            curve.mPoints[0].y = kind.mStandard;
            curve.mPoints[1].y = kind.mStandard;
            isEdited = true;
        }

        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", MKT_LOC( kind.mHelpKey ).c_str() );
        ImGui::PopStyleColor();
        ImGui::PopID();
        return isEdited;
    }

    auto DrawSpaceSettings( audio::SourceSettings &settings ) -> bool {
        const audio::SourceSettings standard{};
        SettingsForm form{};
        form.BeginPage( "sound_in_space" );
        ( void )form.Switch( "sound_in_space_on", settings.mSpatialized, standard.mSpatialized, "inspector_steam_audio_hrtf_places_this_sound_around_the_listener_off" );

        {
            const SettingsForm::Enabled isSpatial{ form, settings.mSpatialized };
            const auto drawMeters{ []( f32 &value, const f32 lowest, const f32 highest ) {
                return ImGui::DragFloat( "##Value", &value, 0.1f, lowest, highest, "%.2f m", ImGuiSliderFlags_AlwaysClamp );
            } };
            ( void )form.List( "sound_falloff", settings.mAttenuation, standard.mAttenuation, "inspector_none_inverse_linear_exponential" );

            {
                // A curve drawn by hand takes the place of the model.
                const bool hasModel{ settings.mAttenuation != audio::Attenuation::eNone && !settings.mCurves[as<usize>( audio::DistanceParameter::eVolume )].mEnabled };
                const SettingsForm::Enabled usesModel{ form, settings.mSpatialized && hasModel };
                ( void )form.Row( "sound_full_until", settings.mMinDistance == standard.mMinDistance, "inspector_reference_distance_for_full_volume_playback",
                    [&] { return drawMeters( settings.mMinDistance, kNearest, settings.mMaxDistance - kNearest ); }, [&] { settings.mMinDistance = glm::min( standard.mMinDistance, settings.mMaxDistance ); } );
                ( void )form.Slider( "sound_strength", settings.mRolloff, standard.mRolloff, kFactorRange );
            }

            ( void )form.Row( "sound_falls_until", settings.mMaxDistance == standard.mMaxDistance, "inspector_upper_distance_used_by_attenuation_this_is_not_a_universal",
                [&] { return drawMeters( settings.mMaxDistance, settings.mMinDistance + kNearest, kFarthest ); }, [&] { settings.mMaxDistance = glm::max( standard.mMaxDistance, settings.mMinDistance + kNearest ); } );
            ( void )form.Slider( "inspector_doppler", settings.mDoppler, standard.mDoppler, kDopplerRange, "inspector_pitch_shift_from_relative_motion_zero_disables_doppler" );
        }

        form.Note( MKT_LOC( "inspector_hrtf_steam_audio_best_heard_on_headphones" ) );
        return form.HasChanged();
    }

    // =================================================
    // Map

    auto GetSoundColor( const usize index ) -> ImVec4 {
        static constexpr eastl::array kColors{ part_color::kBlue, part_color::kOrange, part_color::kAmber, part_color::kTeal, part_color::kViolet, part_color::kGreen, part_color::kPink };
        const auto &color{ kColors[index % kColors.size()] };
        return { color.x, color.y, color.z, 1.0f };
    }

    auto GetMapRadius( const f32 farthest ) -> f32 {
        static constexpr eastl::array kRadii{ 5.0f, 10.0f, 20.0f, 50.0f, 100.0f };
        const auto fitting{ eastl::find_if( kRadii.begin(), kRadii.end(), [&]( const f32 radius ) { return radius >= farthest; } ) };
        return fitting == kRadii.end() ? kRadii.back() : *fitting;
    }

    auto CollectMapSounds( const scene::World &world ) -> eastl::vector<MapSound> {
        eastl::vector<MapSound> sounds{};

        for ( const auto [entity, tag, voice]: world.GetRegistry().view<scene::TagComponent, scene::AudioVoice>().each() ) {
            const auto source{ voice.GetSource() };

            if ( source && source->IsReady() && source->IsSpatialized() ) {
                const auto levels{ source->GetLevels() };
                sounds.push_back( {
                    .mActorID = tag.GetGuid(),
                    .mName = tag.GetTag(),
                    .mPosition = source->GetPosition(),
                    .mLevel = source->IsPlaying() ? glm::max( levels.x, levels.y ) : 0.0f,
                } );
            }
        }

        eastl::sort( sounds.begin(), sounds.end(), []( const MapSound &left, const MapSound &right ) {
            return left.mName != right.mName ? left.mName < right.mName : left.mActorID < right.mActorID;
        } );

        for ( usize index{}; index < sounds.size(); ++index ) {
            sounds[index].mColor = GetSoundColor( index );
        }

        return sounds;
    }

    /** From meters to the screen and back. */
    struct MapPlane {
        ImVec2 mMiddle{};
        float3 mCenter{};
        f32 mScale{}; /**< pixels of a meter */

        MKT_NODISCARD auto ToScreen( const float3 &position ) const -> ImVec2 {
            return { mMiddle.x + ( position.x - mCenter.x ) * mScale, mMiddle.y + ( position.z - mCenter.z ) * mScale };
        }

        MKT_NODISCARD auto FromScreen( const ImVec2 &place, const f32 height ) const -> float3 {
            return { mCenter.x + ( place.x - mMiddle.x ) / mScale, height, mCenter.z + ( place.y - mMiddle.y ) / mScale };
        }
    };

    static auto DrawListenerArrow( const ImVec2 &place, const float3 &forward, const bool isHovered ) -> void {
        const auto size{ ImGui::GetFontSize() * kListenerSize };
        const auto length{ std::hypot( forward.x, forward.z ) };
        // One that looks straight up or down has no side to point to.
        const float2 ahead{ length > 0.001f ? float2{ forward.x, forward.z } / length : float2{ 0.0f, -1.0f } };
        const float2 aside{ -ahead.y, ahead.x };
        const auto corner{ [&]( const f32 along, const f32 across ) {
            return ImVec2{ place.x + ( ahead.x * along + aside.x * across ) * size, place.y + ( ahead.y * along + aside.y * across ) * size };
        } };

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto color{ isHovered ? imgui::GetColorU32( imgui::ThemeColor::eAccent ) : ImGui::GetColorU32( ImGuiCol_Text ) };
        draw->AddTriangleFilled( corner( 1.2f, 0.0f ), corner( -0.8f, 0.8f ), corner( -0.35f, 0.0f ), color );
        draw->AddTriangleFilled( corner( 1.2f, 0.0f ), corner( -0.35f, 0.0f ), corner( -0.8f, -0.8f ), color );
    }

    auto DrawSoundMap( const cstr id, const ImVec2 &size, const SoundMapInfo &info ) -> SoundMapAction {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };
        const auto edge{ fontSize * kPadding };
        const MapPlane plane{
            .mMiddle = { ( minimum.x + maximum.x ) * 0.5f, ( minimum.y + maximum.y ) * 0.5f },
            .mCenter = info.mCenter,
            .mScale = ( glm::min( size.x, size.y ) * 0.5f - edge ) / glm::max( info.mRadius, 0.001f ),
        };

        const auto findPlace{ [&]( const float3 &position ) {
            const auto place{ plane.ToScreen( position ) };
            return ImVec2{ glm::clamp( place.x, minimum.x + edge, maximum.x - edge ), glm::clamp( place.y, minimum.y + edge, maximum.y - edge ) };
        } };

        // 0 is none, 1 the listener, and the sounds follow. ImGui remembers the held one.
        const auto mouse{ ImGui::GetMousePos() };
        ImGui::InvisibleButton( id, size );
        const auto heldKey{ ImGui::GetItemID() };
        auto *storage{ ImGui::GetStateStorage() };
        auto best{ fontSize };
        int hovered{};

        if ( ImGui::IsItemHovered() ) {
            const auto consider{ [&]( const ImVec2 &place, const int part ) {
                const auto distance{ std::hypot( place.x - mouse.x, place.y - mouse.y ) };

                if ( distance < best ) {
                    best = distance;
                    hovered = part;
                }
            } };

            if ( info.mCanMove ) {
                consider( findPlace( info.mListener ), 1 );
            }

            for ( usize index{}; index < info.mSounds.size(); ++index ) {
                consider( findPlace( info.mSounds[index].mPosition ), as<int>( index ) + 2 );
            }
        }

        SoundMapAction action{};

        if ( ImGui::IsItemActivated() ) {
            storage->SetInt( heldKey, hovered );
        }

        if ( ImGui::IsItemActive() ) {
            hovered = storage->GetInt( heldKey );
        }

        if ( hovered > 0 ) {
            ImGui::SetMouseCursor( info.mCanMove ? ImGuiMouseCursor_ResizeAll : ImGuiMouseCursor_Hand );
        }

        if ( hovered > 0 && ImGui::IsItemActive() ) {
            action.mPart = hovered == 1 ? SoundMapPart::eListener : SoundMapPart::eSound;
            action.mSound = hovered == 1 ? 0 : as<usize>( hovered - 2 );

            if ( info.mCanMove && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
                const auto height{ hovered == 1 ? info.mListener.y : info.mSounds[action.mSound].mPosition.y };
                action.mMovedTo = plane.FromScreen( { glm::clamp( mouse.x, minimum.x + edge, maximum.x - edge ), glm::clamp( mouse.y, minimum.y + edge, maximum.y - edge ) }, height );
            }
            else if ( !ImGui::IsItemActivated() ) {
                action = {};
            }
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto textColor{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        const auto lineColor{ imgui::GetColorU32( imgui::ThemeColor::eTimelineLine ) };
        draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ), fontSize * kRounding );
        draw->PushClipRect( minimum, maximum, true );
        draw->AddLine( { minimum.x, plane.mMiddle.y }, { maximum.x, plane.mMiddle.y }, lineColor );
        draw->AddLine( { plane.mMiddle.x, minimum.y }, { plane.mMiddle.x, maximum.y }, lineColor );

        for ( const auto share: { 0.5f, 1.0f } ) {
            const auto radius{ info.mRadius * share * plane.mScale };
            const auto text{ string::Format( "{:g} m", info.mRadius * share ) };
            draw->AddCircle( plane.mMiddle, radius, lineColor );
            draw->AddText( { plane.mMiddle.x + 3.0f, plane.mMiddle.y + radius - fontSize * 1.1f }, textColor, text.c_str() );
        }

        for ( usize index{}; index < info.mSounds.size(); ++index ) {
            const auto &sound{ info.mSounds[index] };
            const auto place{ findPlace( sound.mPosition ) };
            const bool isMarked{ hovered == as<int>( index ) + 2 || ( info.mSelected != 0 && sound.mActorID == info.mSelected ) };
            const auto loudness{ glm::clamp( GetDecibels( sound.mLevel ) / kQuietestDecibels, 0.0f, 1.0f ) };
            const bool isHeard{ loudness < 1.0f };

            if ( isHeard ) {
                const auto ring{ fontSize * std::lerp( kLoudestRing, kDotRadius, loudness ) };
                draw->AddCircleFilled( place, ring, ImGui::GetColorU32( { sound.mColor.x, sound.mColor.y, sound.mColor.z, 0.25f } ) );
            }

            draw->AddCircleFilled( place, fontSize * kDotRadius, isHeard ? ImGui::GetColorU32( sound.mColor ) : textColor );

            if ( isMarked ) {
                draw->AddCircle( place, fontSize * kDotRadius + 2.0f, ImGui::GetColorU32( ImGuiCol_Text ), 0, 1.5f );
            }

            // Beside it, where there is room.
            const auto width{ ImGui::CalcTextSize( sound.mName.c_str() ).x };
            const auto gap{ fontSize * ( kDotRadius + 0.3f ) };
            const auto x{ place.x + gap + width < maximum.x ? place.x + gap : place.x - gap - width };
            draw->AddText( { x, place.y - fontSize * 0.5f }, ImGui::GetColorU32( isMarked ? ImGuiCol_Text : ImGuiCol_TextDisabled ), sound.mName.c_str() );
        }

        DrawListenerArrow( findPlace( info.mListener ), info.mForward, info.mCanMove && hovered == 1 );
        draw->PopClipRect();
        return action;
    }

    auto DrawSoundsAround( const cstr id, const ImVec2 &size, const audio::AudioListener &listener, const eastl::span<const MapSound> sounds, const u64 selected ) -> u64 {
        const auto &position{ listener.GetPosition() };
        f32 farthest{};

        for ( const auto &sound: sounds ) {
            farthest = glm::max( farthest, glm::distance( float2{ position.x, position.z }, float2{ sound.mPosition.x, sound.mPosition.z } ) );
        }

        const auto action{ DrawSoundMap( id, size,
            {
                .mCenter = position,
                .mRadius = GetMapRadius( farthest ),
                .mListener = position,
                .mForward = listener.GetForward(),
                .mSounds = sounds,
                .mSelected = selected,
            } ) };
        return action.mPart == SoundMapPart::eSound ? sounds[action.mSound].mActorID : 0;
    }

}// namespace mikoto::editor
