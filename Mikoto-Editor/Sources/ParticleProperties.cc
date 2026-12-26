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

#include <cfloat>

#include <cstdio>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Application/ParticleProperties.hh>
#include <Application/MaterialProperties.hh>
#include <Application/PropertyWidgets.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>

namespace mikoto::editor {

    MKT_NODISCARD auto BeginParticleSettingsRows( core::cstr id ) -> bool {
        if ( !ImGui::BeginTable( id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "##Label", ImGuiTableColumnFlags_WidthStretch, 2.0f );
        ImGui::TableSetupColumn( "##Value", ImGuiTableColumnFlags_WidthStretch, 3.0f );

        return true;
    }

    MKT_NODISCARD auto ParticleControlRow( core::cstr key ) -> eastl::string {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped( "%s", MKT_LOC( key ).c_str() );

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -FLT_MIN );

        return string::Format( "##{}", key );
    }

    // Labels come from the module library keys, so new modules need only localisation.
    static auto GetModuleLabel( const particles::ParticleModuleDescriptor &descriptor ) -> eastl::string {
        return MKT_LOC( string::Format( "particle_module_{}", descriptor.mKey ) );
    }

    using UserParameters = eastl::span<const particles::ParticleUserParameter>;

    static auto IsLinkTarget( const particles::ParticleUserParameter &candidate, const particles::ParticleParameterKind kind, const eastl::string_view name ) -> bool {
        return candidate.mKind == kind && candidate.mName == name;
    }

    // The choices of a link: a value of its own, or a user parameter of the same kind.
    static auto DrawLinkChoices( const particles::ParticleParameterKind kind, particles::ParticleParameter &parameter, const UserParameters userParameters ) -> bool {
        bool changed{};
        bool any{};

        if ( ImGui::Selectable( MKT_LOC( "particle_link_own_value" ).c_str(), parameter.mLink.empty() ) ) {
            changed = !parameter.mLink.empty();
            parameter.mLink.clear();
        }

        ImGui::Separator();

        for ( const auto &candidate: userParameters ) {
            if ( candidate.mKind != kind ) {
                continue;
            }

            any = true;

            if ( ImGui::Selectable( candidate.mName.c_str(), parameter.mLink == candidate.mName ) ) {
                changed = parameter.mLink != candidate.mName;
                parameter.mLink = candidate.mName;
            }
        }

        if ( !any ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "particle_link_none_of_kind" ).c_str() );
        }

        return changed;
    }

    // The row of a module value: a link button before the name when its kind can be linked.
    static auto DrawParameterRow( const particles::ParticleParameterDescriptor &descriptor, particles::ParticleParameter &parameter, const UserParameters userParameters, bool &changed ) -> eastl::string {
        const auto key{ string::Format( "particle_parameter_{}", descriptor.mKey ) };

        if ( !particles::IsUserParameterKind( descriptor.mKind ) || ( userParameters.empty() && parameter.mLink.empty() ) ) {
            return ParticleControlRow( key.c_str() );
        }

        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        const ImVec2 size{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };

        if ( imgui::widget::IconButton( "##Link", parameter.mLink.empty() ? ICON_MD_LINK_OFF : ICON_MD_LINK, size ) ) {
            ImGui::OpenPopup( "##LinkChoices" );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_link_tooltip" ).c_str() );

        if ( ImGui::BeginPopup( "##LinkChoices" ) ) {
            changed |= DrawLinkChoices( descriptor.mKind, parameter, userParameters );
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped( "%s", MKT_LOC( key.c_str() ).c_str() );

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -FLT_MIN );

        return string::Format( "##{}", key );
    }

    // Curve editor: keys drawn over age ( left to right, 0 to 1 ). Click a key to select it and
    // drag it; double-click to add a key; right-click a key to remove it. Scalar curves plot
    // the value; colour curves show the gradient as a strip with key markers. Keys only move
    // between their neighbours, so the curve stays sorted while dragging.
    static auto DrawParticleCurve( particles::ParticleCurve &curve, bool color, core::float2 bounds ) -> bool {
        static constexpr core::f32 kGraphHeight{ 110.0f };
        static constexpr core::f32 kStripHeight{ 26.0f };
        static constexpr core::f32 kKeyRadius{ 5.0f };
        static constexpr core::f32 kHitRadius{ 9.0f };
        static constexpr core::f32 kRangeMargin{ 0.1f };
        static constexpr core::f32 kMinimumRange{ 0.001f };
        static constexpr core::i32 kPlotSamples{ 64 };
        static constexpr core::f32 kNewKeyAge{ 0.5f };

        auto *storage{ ImGui::GetStateStorage() };
        const auto selectedID{ ImGui::GetID( "##CurveSelected" ) };
        const auto lowID{ ImGui::GetID( "##CurveLow" ) };
        const auto highID{ ImGui::GetID( "##CurveHigh" ) };
        const auto draggingID{ ImGui::GetID( "##CurveDragging" ) };

        bool changed{};

        // A curve always has a key; an empty one ( hand-edited file ) gets one at zero.
        if ( curve.mCount == 0 ) {
            curve.AddKey( 0.0f, core::float4{ 0.0f } );
            changed = true;
        }

        auto selected{ eastl::min( storage->GetInt( selectedID, 0 ), core::as<core::i32>( curve.mCount ) - 1 ) };
        bool dragging{ storage->GetBool( draggingID, false ) };

        // Scalar range: the keys plus a margin, frozen while dragging so the graph holds still.
        auto low{ storage->GetFloat( lowID, 0.0f ) };
        auto high{ storage->GetFloat( highID, 1.0f ) };

        if ( !color && !dragging ) {
            low = eastl::min( 0.0f, curve.mValues[0].x );
            high = curve.mValues[0].x;

            for ( core::u32 index{}; index < curve.mCount; ++index ) {
                low = eastl::min( low, curve.mValues[index].x );
                high = eastl::max( high, curve.mValues[index].x );
            }

            const auto margin{ eastl::max( ( high - low ) * kRangeMargin, kMinimumRange ) };
            low = eastl::max( low - margin, bounds.x );
            high = eastl::min( high + margin, bounds.y );
            high = eastl::max( high, low + kMinimumRange );
            storage->SetFloat( lowID, low );
            storage->SetFloat( highID, high );
        }

        const ImVec2 origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ eastl::max( ImGui::GetContentRegionAvail().x, 1.0f ), color ? kStripHeight : kGraphHeight };

        ImGui::InvisibleButton( "##Curve", size );

        const bool hovered{ ImGui::IsItemHovered() };
        const bool active{ ImGui::IsItemActive() };

        const auto toScreen{ [&]( core::f32 age, core::f32 value ) {
            const auto height{ color ? 0.5f : 1.0f - ( value - low ) / ( high - low ) };
            return ImVec2{ origin.x + age * size.x, origin.y + height * size.y };
        } };

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( origin, { origin.x + size.x, origin.y + size.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ) );

        if ( color ) {
            // The gradient: held colour before the first key and after the last, linear between.
            const auto toColor{ []( const core::float4 &value ) {
                return ImGui::ColorConvertFloat4ToU32( { value.x, value.y, value.z, value.w } );
            } };

            for ( core::i32 sample{}; sample < kPlotSamples; ++sample ) {
                const auto start{ core::as<core::f32>( sample ) / kPlotSamples };
                const auto end{ core::as<core::f32>( sample + 1 ) / kPlotSamples };
                const auto left{ toColor( curve.Evaluate( start ) ) };
                const auto right{ toColor( curve.Evaluate( end ) ) };

                draw->AddRectFilledMultiColor( { origin.x + start * size.x, origin.y }, { origin.x + end * size.x, origin.y + size.y }, left, right, right, left );
            }
        }
        else {
            eastl::array<ImVec2, kPlotSamples + 1> points{};

            for ( core::i32 sample{}; sample <= kPlotSamples; ++sample ) {
                const auto age{ core::as<core::f32>( sample ) / kPlotSamples };
                points[sample] = toScreen( age, curve.Evaluate( age ).x );
            }

            draw->AddPolyline( points.data(), core::as<core::i32>( points.size() ), ImGui::GetColorU32( ImGuiCol_PlotLines ), ImDrawFlags_None, 2.0f );
        }

        draw->AddRect( origin, { origin.x + size.x, origin.y + size.y }, ImGui::GetColorU32( ImGuiCol_Border ) );

        // Keys: circles on the plot, or markers along the middle of the strip.
        for ( core::u32 index{}; index < curve.mCount; ++index ) {
            const auto position{ toScreen( curve.mTimes[index], curve.mValues[index].x ) };
            const auto fill{ core::as<core::i32>( index ) == selected ? ImGui::GetColorU32( ImGuiCol_PlotLinesHovered ) : ImGui::GetColorU32( ImGuiCol_Text ) };

            draw->AddCircleFilled( position, kKeyRadius, fill );
            draw->AddCircle( position, kKeyRadius, ImGui::GetColorU32( ImGuiCol_Border ) );
        }

        const auto mouse{ ImGui::GetIO().MousePos };

        const auto findKey{ [&]() -> core::i32 {
            for ( core::u32 index{}; index < curve.mCount; ++index ) {
                const auto position{ toScreen( curve.mTimes[index], curve.mValues[index].x ) };
                const auto dx{ mouse.x - position.x };
                const auto dy{ color ? 0.0f : mouse.y - position.y };

                if ( dx * dx + dy * dy <= kHitRadius * kHitRadius ) {
                    return core::as<core::i32>( index );
                }
            }

            return -1;
        } };

        const auto mouseAge{ glm::clamp( ( mouse.x - origin.x ) / size.x, 0.0f, 1.0f ) };

        if ( hovered && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) && findKey() < 0 && curve.mCount < particles::ParticleCurve::kMaxKeys ) {
            curve.AddKey( mouseAge, curve.Evaluate( mouseAge ) );

            for ( core::u32 index{}; index < curve.mCount; ++index ) {
                if ( curve.mTimes[index] == mouseAge ) {
                    selected = core::as<core::i32>( index );
                }
            }

            changed = true;
        }
        else if ( hovered && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            if ( const auto key{ findKey() }; key >= 0 ) {
                selected = key;
                dragging = true;
            }
        }

        if ( hovered && ImGui::IsMouseClicked( ImGuiMouseButton_Right ) && curve.mCount > 1 ) {
            if ( const auto key{ findKey() }; key >= 0 ) {
                curve.RemoveKey( core::as<core::u32>( key ) );
                selected = eastl::min( selected, core::as<core::i32>( curve.mCount ) - 1 );
                changed = true;
            }
        }

        // Dragging moves the key between its neighbours; scalar keys also move in value.
        if ( dragging && active && selected >= 0 && ImGui::IsMouseDragging( ImGuiMouseButton_Left, 0.0f ) ) {
            const auto index{ core::as<core::u32>( selected ) };
            const auto previous{ index > 0 ? curve.mTimes[index - 1] : 0.0f };
            const auto next{ index + 1 < curve.mCount ? curve.mTimes[index + 1] : 1.0f };

            curve.mTimes[index] = glm::clamp( mouseAge, previous, next );

            if ( !color ) {
                const auto value{ high - ( mouse.y - origin.y ) / size.y * ( high - low ) };
                curve.mValues[index].x = glm::clamp( value, bounds.x, bounds.y );
            }

            changed = true;
        }

        if ( !active ) {
            dragging = false;
        }

        // The selected key, for exact values.
        if ( selected >= 0 && selected < core::as<core::i32>( curve.mCount ) ) {
            const auto index{ core::as<core::u32>( selected ) };
            const auto previous{ index > 0 ? curve.mTimes[index - 1] : 0.0f };
            const auto next{ index + 1 < curve.mCount ? curve.mTimes[index + 1] : 1.0f };

            ImGui::SetNextItemWidth( -FLT_MIN );
            changed |= ImGui::SliderFloat( "##KeyAge", &curve.mTimes[index], previous, next, MKT_LOC( "particle_curve_key_age" ).c_str(), ImGuiSliderFlags_AlwaysClamp );
            ImGui::SetNextItemWidth( -FLT_MIN );

            if ( color ) {
                changed |= ImGui::ColorEdit4( "##KeyValue", &curve.mValues[index].x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float );
            }
            else {
                changed |= ImGui::DragFloat( "##KeyValue", &curve.mValues[index].x, 0.01f, bounds.x, bounds.y, "%.3f", ImGuiSliderFlags_AlwaysClamp );
            }
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "particle_curve_help" ).c_str() );

        storage->SetInt( selectedID, selected );
        storage->SetBool( draggingID, dragging );

        if ( changed ) {
            curve.Sanitize();
        }

        return changed;
    }

    static auto DrawParticleParameter( const particles::ParticleParameterDescriptor &descriptor, particles::ParticleParameter &parameter, const UserParameters userParameters ) -> bool {
        using Kind = particles::ParticleParameterKind;

        bool linkChanged{};
        const auto label{ DrawParameterRow( descriptor, parameter, userParameters, linkChanged ) };

        // A linked value is edited where the parameter is: the row names it instead.
        if ( linkChanged || !parameter.mLink.empty() ) {
            const bool found{ eastl::any_of( userParameters.begin(), userParameters.end(), [&]( const auto &candidate ) {
                return IsLinkTarget( candidate, descriptor.mKind, parameter.mLink );
            } ) };

            if ( found || parameter.mLink.empty() ) {
                ImGui::TextDisabled( "%s", parameter.mLink.c_str() );
            }
            else {
                ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
                ImGui::TextWrapped( MKT_LOC( "particle_link_missing" ).c_str(), parameter.mLink.c_str() );
                ImGui::PopStyleColor();
            }

            return linkChanged;
        }

        const core::float2 bounds{ descriptor.mMin, descriptor.mMax };
        auto &value{ parameter.mValue };

        switch ( descriptor.mKind ) {
            case Kind::eFloat:
                return DrawFloatProperty( label, &value.x, bounds, "%.3f", true );

            case Kind::eInteger: {
                auto whole{ static_cast<core::i32>( value.x ) };
                const bool changed{ imgui::widget::CircleInt( label, &whole, static_cast<core::i32>( descriptor.mMin ), static_cast<core::i32>( descriptor.mMax ) ) };
                value.x = static_cast<core::f32>( whole );
                return changed;
            }

            case Kind::eFloat3:
                return DrawFloatVectorProperty( label, &value.x, 3, bounds, "%.3f", true );

            case Kind::eColor:
                return ImGui::ColorEdit4( PropertyLabel( label ).c_str(), &value.x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float );

            case Kind::eBool: {
                bool enabled{ value.x != 0.0f };
                const bool changed{ imgui::widget::ToggleSwitch( label, enabled ) };
                value.x = enabled ? 1.0f : 0.0f;
                return changed;
            }

            case Kind::eEnum: {
                const auto selected{ static_cast<core::usize>( value.x ) };
                const auto preview{ string::Format( "particle_option_{}", descriptor.mOptions[selected] ) };
                bool changed{};

                if ( ImGui::BeginCombo( PropertyLabel( label ).c_str(), MKT_LOC( preview ).c_str() ) ) {
                    for ( core::usize index{}; index < descriptor.mOptions.size(); ++index ) {
                        const auto option{ string::Format( "particle_option_{}", descriptor.mOptions[index] ) };

                        if ( ImGui::Selectable( MKT_LOC( option ).c_str(), index == selected ) ) {
                            value.x = static_cast<core::f32>( index );
                            changed = true;
                        }
                    }

                    ImGui::EndCombo();
                }

                return changed;
            }

            case Kind::eCurve:
            case Kind::eColorCurve:
                return DrawParticleCurve( parameter.mCurve, descriptor.mKind == Kind::eColorCurve, bounds );
        }

        return false;
    }

    // One stack: module headers with enable, reorder and remove, their parameters, and an add menu.
    static auto DrawParticleStack( particles::ParticleStage stage, eastl::vector<particles::ParticleModule> &stack, const UserParameters userParameters, const ParticleItem *focus ) -> bool {
        enum class Action {
            eNone,
            eMoveUp,
            eMoveDown,
            eRemove,
        };

        bool changed{};
        auto action{ Action::eNone };
        core::usize target{};

        for ( core::usize index{}; index < stack.size(); ++index ) {
            auto &module{ stack[index] };
            const auto &descriptor{ module.GetDescriptor() };

            ImGui::PushID( static_cast<core::i32>( index ) );

            changed |= imgui::widget::ToggleSwitch( "##Enabled", module.mEnabled );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_module_enabled" ).c_str() );
            ImGui::SameLine();

            // The reorder and remove buttons sit at the right end of the header row.
            const auto buttons{ 3.0f * ( ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x ) };
            const auto headerStart{ ImGui::GetCursorPosX() };
            const auto rowEnd{ headerStart + ImGui::GetContentRegionAvail().x };
            const bool focused{ focus && focus->mKind == ParticleItem::Kind::eModule && focus->mModule == index };

            if ( focused ) {
                ImGui::SetNextItemOpen( true );
            }

            const bool open{ ImGui::TreeNodeEx( "##Module", ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth, "%s", GetModuleLabel( descriptor ).c_str() ) };

            if ( focused ) {
                ImGui::SetScrollHereY( 0.0f );
            }

            ImGui::SameLine( eastl::max( headerStart, rowEnd - buttons ) );
            const ImVec2 size{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };

            ImGui::BeginDisabled( index == 0 );
            if ( imgui::widget::IconButton( "##Up", ICON_MD_ARROW_UPWARD, size ) ) {
                action = Action::eMoveUp;
                target = index;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();

            ImGui::BeginDisabled( index + 1 == stack.size() );
            if ( imgui::widget::IconButton( "##Down", ICON_MD_ARROW_DOWNWARD, size ) ) {
                action = Action::eMoveDown;
                target = index;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();

            if ( imgui::widget::IconButton( "##Remove", ICON_MD_DELETE, size ) ) {
                action = Action::eRemove;
                target = index;
            }
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_module_remove" ).c_str() );

            if ( open ) {
                ImGui::BeginDisabled( !module.mEnabled );

                if ( BeginParticleSettingsRows( "##Parameters" ) ) {
                    for ( core::usize parameter{}; parameter < descriptor.mParameters.size(); ++parameter ) {
                        ImGui::PushID( static_cast<core::i32>( parameter ) );
                        changed |= DrawParticleParameter( descriptor.mParameters[parameter], module.mParameters[parameter], userParameters );
                        ImGui::PopID();
                    }

                    ImGui::EndTable();
                }

                ImGui::EndDisabled();
                ImGui::TreePop();
            }

            ImGui::PopID();
        }

        switch ( action ) {
            case Action::eMoveUp:
                eastl::swap( stack[target], stack[target - 1] );
                break;

            case Action::eMoveDown:
                eastl::swap( stack[target], stack[target + 1] );
                break;

            case Action::eRemove:
                stack.erase( stack.begin() + target );
                break;

            case Action::eNone:
                break;
        }

        changed |= action != Action::eNone;

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_module_add", "AddModule" ).c_str(), { -1, 0 } ) ) {
            ImGui::OpenPopup( "##AddModule" );
        }

        if ( ImGui::BeginPopup( "##AddModule" ) ) {
            for ( const auto &descriptor: particles::GetParticleModuleDescriptors() ) {
                if ( descriptor.AllowsStage( stage ) && ImGui::Selectable( GetModuleLabel( descriptor ).c_str() ) ) {
                    stack.push_back( particles::ParticleModule::Create( descriptor.mType ) );
                    changed = true;
                }
            }

            ImGui::EndPopup();
        }

        return changed;
    }

    // A combo over an enumeration whose option labels are "<prefix><key>".
    template<typename Enum, core::usize Count>
    static auto DrawParticleEnum( core::cstr row, Enum &value, core::cstr prefix, const core::cstr ( &keys )[Count] ) -> bool {
        const auto selected{ static_cast<core::usize>( value ) };
        bool changed{};

        if ( ImGui::BeginCombo( ParticleControlRow( row ).c_str(), MKT_LOC( string::Format( "{}{}", prefix, keys[selected] ) ).c_str() ) ) {
            for ( core::usize index{}; index < Count; ++index ) {
                if ( ImGui::Selectable( MKT_LOC( string::Format( "{}{}", prefix, keys[index] ) ).c_str(), index == selected ) ) {
                    value = static_cast<Enum>( index );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    static auto DrawParticleSprite( particles::ParticleSpriteSettings &sprite ) -> bool {
        static constexpr core::cstr kFacing[]{ "camera", "velocity", "fixed_axis" };
        static constexpr core::cstr kBlend[]{ "alpha", "additive" };
        static constexpr core::cstr kFlipbookMode[]{ "by_age", "random" };
        static constexpr core::i32 kMaxFlipbookCells{ 64 };

        bool changed{};

        changed |= DrawParticleEnum( "particle_sprite_facing", sprite.mFacing, "particle_facing_", kFacing );
        changed |= DrawParticleEnum( "particle_sprite_blend", sprite.mBlend, "particle_blend_", kBlend );
        changed |= imgui::widget::ToggleSwitch( ParticleControlRow( "draw_after_depth_of_field" ).c_str(), sprite.mAfterDepthOfField );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_draw_after_depth_of_field_tooltip" ).c_str() );

        changed |= imgui::widget::ToggleSwitch( ParticleControlRow( "particle_six_way_light" ).c_str(), sprite.mSixWayLight );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_six_way_light_tooltip" ).c_str() );

        if ( sprite.mSixWayLight ) {
            changed |= DrawFloatProperty( ParticleControlRow( "particle_six_way_fire" ), &sprite.mFire, { 0.0f, 1'000'000.0f }, "%.0f", true );
        }

        if ( sprite.mFacing == particles::ParticleFacing::eFixedAxis ) {
            changed |= DrawFloatVectorProperty( ParticleControlRow( "particle_sprite_axis" ), &sprite.mAxis.x, 3, { -1, 1 }, "%.3f", true );
        }

        changed |= DrawFloatVectorProperty( ParticleControlRow( "particle_sprite_pivot" ), &sprite.mPivot.x, 2, { 0, 1 }, "%.3f", true );
        changed |= DrawFloatProperty( ParticleControlRow( "particle_sprite_aspect" ), &sprite.mAspect, { 0.01f, 100 }, "%.3f", true );
        changed |= DrawFloatProperty( ParticleControlRow( "particle_simulation_edge_softness" ), &sprite.mSoftness, { 0.01f, 1 }, "%.3f", true );

        auto columns{ core::as<core::i32>( sprite.mFlipbookColumns ) };
        auto rows{ core::as<core::i32>( sprite.mFlipbookRows ) };
        changed |= imgui::widget::CircleInt( ParticleControlRow( "particle_flipbook_columns" ), &columns, 1, kMaxFlipbookCells );
        changed |= imgui::widget::CircleInt( ParticleControlRow( "particle_flipbook_rows" ), &rows, 1, kMaxFlipbookCells );
        sprite.mFlipbookColumns = core::as<core::u32>( eastl::max( 1, columns ) );
        sprite.mFlipbookRows = core::as<core::u32>( eastl::max( 1, rows ) );

        if ( sprite.GetFlipbookCells() > 1 ) {
            changed |= DrawParticleEnum( "particle_flipbook_mode", sprite.mFlipbookMode, "particle_flipbook_", kFlipbookMode );

            if ( sprite.mFlipbookMode == particles::ParticleFlipbookMode::eByAge ) {
                changed |= DrawFloatProperty( ParticleControlRow( "particle_flipbook_cycles" ), &sprite.mFlipbookCycles, { 0.01f, 100 }, "%.2f", true );
            }
        }

        return changed;
    }

    // Opens the section header of the focused item; the caller scrolls to it.
    static auto FocusHeader( const ParticleItem *focus, ParticleItem::Kind kind ) -> bool {
        const bool focused{ focus && focus->mKind == kind };

        if ( focused ) {
            ImGui::SetNextItemOpen( true );
        }

        return focused;
    }

    // A user parameter's value, as its kind and range ask.
    static auto DrawUserValue( const eastl::string &label, const particles::ParticleUserParameter &parameter, core::float4 &value ) -> bool {
        using Kind = particles::ParticleParameterKind;
        static constexpr core::f32 kDragSpeed{ 0.05f };

        const core::float2 range{ parameter.mMin, parameter.mMax };

        switch ( parameter.mKind ) {
            case Kind::eFloat:
                return parameter.mHasRange ? DrawFloatProperty( label, &value.x, range, "%.3f", true ) : ImGui::DragFloat( PropertyLabel( label ).c_str(), &value.x, kDragSpeed, 0.0f, 0.0f, "%.3f" );

            case Kind::eInteger: {
                auto whole{ static_cast<core::i32>( value.x ) };
                const bool changed{ parameter.mHasRange
                                        ? ImGui::SliderInt( PropertyLabel( label ).c_str(), &whole, static_cast<core::i32>( range.x ), static_cast<core::i32>( range.y ), "%d", ImGuiSliderFlags_AlwaysClamp )
                                        : ImGui::DragInt( PropertyLabel( label ).c_str(), &whole ) };
                value.x = static_cast<core::f32>( whole );
                return changed;
            }

            case Kind::eFloat3:
                return ImGui::DragFloat3( PropertyLabel( label ).c_str(), &value.x, kDragSpeed, parameter.mHasRange ? range.x : 0.0f, parameter.mHasRange ? range.y : 0.0f, "%.3f" );

            case Kind::eColor:
                return ImGui::ColorEdit4( PropertyLabel( label ).c_str(), &value.x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float );

            case Kind::eBool: {
                bool enabled{ value.x != 0.0f };
                const bool changed{ imgui::widget::ToggleSwitch( label, enabled ) };
                value.x = enabled ? 1.0f : 0.0f;
                return changed;
            }

            default:
                return false;
        }
    }

    static auto GetKindLabel( const particles::ParticleParameterKind kind ) -> eastl::string {
        return MKT_LOC( string::Format( "particle_kind_{}", particles::GetUserParameterKindKey( kind ) ) );
    }

    static auto HasParameterNamed( const UserParameters parameters, const eastl::string_view name ) -> bool {
        return eastl::any_of( parameters.begin(), parameters.end(), [name]( const auto &parameter ) { return parameter.mName == name; } );
    }

    // "Parameter", then "Parameter 2", "Parameter 3"...
    static auto MakeParameterName( const UserParameters parameters ) -> eastl::string {
        const eastl::string base{ "Parameter" };
        auto name{ base };

        for ( core::u32 number{ 2 }; HasParameterNamed( parameters, name ); ++number ) {
            name = string::Format( "{} {}", base, number );
        }

        return name;
    }

    // The settings of one user parameter.
    static auto DrawUserParameter( particles::ParticleUserParameter &parameter, const UserParameters all, eastl::optional<ParticleParameterRename> &rename ) -> bool {
        using Kind = particles::ParticleParameterKind;
        static constexpr core::usize kMaxNameLength{ 64 };

        bool changed{};
        char name[kMaxNameLength]{};
        std::snprintf( name, sizeof( name ), "%s", parameter.mName.c_str() );

        ImGui::InputText( ParticleControlRow( "particle_user_parameter_name" ).c_str(), name, sizeof( name ) );

        // Taken once typing ends, so passing through another parameter's name does not join their links.
        if ( ImGui::IsItemDeactivatedAfterEdit() && name[0] != '\0' && !HasParameterNamed( all, name ) ) {
            rename = ParticleParameterRename{ .mFrom = parameter.mName, .mTo = name };
            parameter.mName = name;
            changed = true;
        }

        if ( ImGui::BeginCombo( ParticleControlRow( "particle_user_parameter_kind" ).c_str(), GetKindLabel( parameter.mKind ).c_str() ) ) {
            for ( const auto kind: particles::GetUserParameterKinds() ) {
                if ( ImGui::Selectable( GetKindLabel( kind ).c_str(), kind == parameter.mKind ) && kind != parameter.mKind ) {
                    parameter.mKind = kind;
                    parameter.mDefault = kind == Kind::eColor ? core::float4{ 1.0f } : core::float4{ 0.0f };
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        changed |= DrawUserValue( ParticleControlRow( "particle_user_parameter_default" ), parameter, parameter.mDefault );

        if ( parameter.mKind == Kind::eFloat || parameter.mKind == Kind::eInteger || parameter.mKind == Kind::eFloat3 ) {
            changed |= imgui::widget::ToggleSwitch( ParticleControlRow( "particle_user_parameter_limit" ), parameter.mHasRange );

            if ( parameter.mHasRange ) {
                ImGui::DragFloat2( ParticleControlRow( "particle_user_parameter_range" ).c_str(), &parameter.mMin, 0.05f, 0.0f, 0.0f, "%.3f" );

                // Clamped when the drag or the typing ends, not halfway through a number.
                changed |= ImGui::IsItemDeactivatedAfterEdit();
            }
        }

        return changed;
    }

    auto DrawParticleUserParameters( eastl::vector<particles::ParticleUserParameter> &parameters, eastl::optional<ParticleParameterRename> &rename ) -> bool {
        bool changed{};
        eastl::optional<core::usize> removed{};

        for ( core::usize index{}; index < parameters.size(); ++index ) {
            auto &parameter{ parameters[index] };
            ImGui::PushID( static_cast<core::i32>( index ) );

            const auto rowEnd{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
            const bool open{ ImGui::TreeNodeEx( "##Parameter", ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth, "%s", parameter.mName.c_str() ) };
            const auto buttonSize{ ImGui::GetFrameHeight() };

            ImGui::SameLine( rowEnd - buttonSize );

            if ( imgui::widget::IconButton( "##Remove", ICON_MD_DELETE, { buttonSize, buttonSize } ) ) {
                removed = index;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_user_parameter_remove" ).c_str() );

            if ( open ) {
                if ( BeginParticleSettingsRows( "##UserParameter" ) ) {
                    if ( DrawUserParameter( parameter, parameters, rename ) ) {
                        parameter.Sanitize();
                        changed = true;
                    }

                    ImGui::EndTable();
                }

                ImGui::TreePop();
            }

            ImGui::PopID();
        }

        if ( removed ) {
            rename = ParticleParameterRename{ .mFrom = parameters[*removed].mName };
            parameters.erase( parameters.begin() + *removed );
            changed = true;
        }

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_user_parameter_add", "AddUserParameter" ).c_str(), { -1, 0 } ) ) {
            parameters.push_back( { .mName = MakeParameterName( parameters ), .mDefault = { 1.0f, 0.0f, 0.0f, 0.0f } } );
            changed = true;
        }

        return changed;
    }

    auto DrawParticleOverrides( particles::ParticleSimulatorComponent &simulator ) -> void {
        const auto effect{ simulator.GetEffect() };

        if ( !effect || effect->GetParameters().empty() ) {
            return;
        }

        ImGui::SeparatorText( MKT_LOC( "particle_user_parameters" ).c_str() );

        if ( !BeginParticleSettingsRows( "##ParticleOverrides" ) ) {
            return;
        }

        const auto buttonSize{ ImGui::GetFrameHeight() };

        for ( const auto &parameter: effect->GetParameters() ) {
            const auto overrides{ simulator.GetOverrides() };
            const bool isOwn{ eastl::any_of( overrides.begin(), overrides.end(), [&]( const auto &entry ) { return entry.mName == parameter.mName; } ) };
            auto value{ simulator.GetParameter( parameter.mName ).value_or( parameter.mDefault ) };

            ImGui::PushID( parameter.mName.c_str() );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            ImGui::BeginDisabled( !isOwn );

            if ( imgui::widget::IconButton( "##Reset", ICON_MD_UNDO, { buttonSize, buttonSize } ) ) {
                simulator.ResetParameter( parameter.mName );
            }

            ImGui::EndDisabled();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_user_parameter_reset" ).c_str() );

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped( "%s", parameter.mName.c_str() );

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -FLT_MIN );

            if ( DrawUserValue( "##Value", parameter, value ) ) {
                ( void )simulator.SetParameter( parameter.mName, value );
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
    }

    auto RenameParticleLinks( particles::ParticleEmitterDescription &description, const ParticleParameterRename &rename ) -> bool {
        bool changed{};

        for ( auto &stack: description.mStacks ) {
            for ( auto &module: stack ) {
                for ( auto &parameter: module.mParameters ) {
                    if ( !parameter.mLink.empty() && parameter.mLink == rename.mFrom ) {
                        parameter.mLink = rename.mTo;
                        changed = true;
                    }
                }
            }
        }

        return changed;
    }

    auto DrawParticleEmitterDescription( particles::ParticleEmitterDescription &description, const UserParameters parameters, const ParticleItem *focus ) -> bool {
        using Kind = ParticleItem::Kind;
        bool changed{};

        if ( FocusHeader( focus, Kind::eEmitter ) ) {
            ImGui::SetScrollHereY( 0.0f );
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "particle_emitter_properties", "EmitterProperties" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) &&
             BeginParticleSettingsRows( "##EmitterProperties" ) ) {
            auto capacity{ core::as<core::i32>( description.mCapacity ) };
            changed |= imgui::widget::CircleInt( ParticleControlRow( "particle_simulation_capacity" ), &capacity, 1, particles::kMaxEmitterParticles );
            description.mCapacity = core::as<core::u32>( eastl::max( 1, capacity ) );

            changed |= imgui::widget::ToggleSwitch( ParticleControlRow( "particle_simulation_loop" ), description.mLooping );
            changed |= DrawFloatProperty( ParticleControlRow( "particle_simulation_duration" ), &description.mDuration, { 0.02f, 3600 }, "%.3f", true );
            changed |= ImGui::InputScalar( ParticleControlRow( "particle_simulation_seed" ).c_str(), ImGuiDataType_U32, &description.mSeed );

            ImGui::EndTable();
        }

        if ( FocusHeader( focus, Kind::eRenderer ) ) {
            ImGui::SetScrollHereY( 0.0f );
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "particle_sprite_renderer", "SpriteRenderer" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) &&
             BeginParticleSettingsRows( "##SpriteRenderer" ) ) {
            changed |= DrawParticleSprite( description.mSprite );
            ImGui::EndTable();
        }

        for ( core::u32 index{}; index < particles::kParticleStageCount; ++index ) {
            const auto stage{ static_cast<particles::ParticleStage>( index ) };
            const auto key{ string::Format( "particle_stage_{}", particles::GetParticleStageKey( stage ) ) };
            const auto header{ string::Format( "{}###{}", MKT_LOC( key ).c_str(), key.c_str() ) };

            // A module's stage opens with it.
            const bool inStage{ focus && ( focus->mKind == Kind::eStage || focus->mKind == Kind::eModule ) && focus->mStage == stage };

            if ( inStage ) {
                ImGui::SetNextItemOpen( true );
            }

            if ( inStage && focus->mKind == Kind::eStage ) {
                ImGui::SetScrollHereY( 0.0f );
            }

            if ( ImGui::CollapsingHeader( header.c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                ImGui::PushID( key.c_str() );
                changed |= DrawParticleStack( stage, description.GetStack( stage ), parameters, inStage ? focus : nullptr );
                ImGui::PopID();
            }
        }

        if ( changed ) {
            description.Sanitize();
        }

        return changed;
    }

    auto DrawParticleMaterial( particles::ParticleMaterial &material ) -> bool {
        auto gradient{ material.GetColorGradient() };
        bool changed{ DrawColorGradient( gradient, GradientDomain::eParticle ) };
        if ( changed ) {
            material.SetColorGradient( gradient );
        }

        if ( BeginParticleSettingsRows( "##ParticleMaterialProperties" ) ) {
            auto color{ material.GetColor() };

            if ( ImGui::ColorEdit4( ParticleControlRow( "material_editor_particle_tint" ).c_str(), &color.x ) ) {
                material.SetColor( color );
                changed = true;
            }

            bool bloom{ material.IsBloomEnabled() };
            if ( imgui::widget::ToggleSwitch( ParticleControlRow( "particle_material_bloom" ).c_str(), bloom ) ) {
                material.SetBloomEnabled( bloom );
                changed = true;
            }
            ImGui::BeginDisabled( !bloom );
            float intensity{ material.GetBloomIntensity() };
            if ( DrawFloatProperty( ParticleControlRow( "particle_material_bloom_intensity" ).c_str(), &intensity, { 0.0f, 64.0f }, "%.2f", false ) ) {
                material.SetBloomIntensity( intensity );
                changed = true;
            }
            ImGui::EndDisabled();
            ImGui::EndTable();
        }
        
        ImGui::TextUnformatted( MKT_LOC( "particle_effect_billboard_texture" ).c_str() );

        bool chooseTexture{};
        bool clearTexture{};
        filesystem::Path droppedPath{};

        const auto currentPath{ material.GetTexturePath() };
        const auto texture{ material.GetTexture() };
        const auto preview{ texture ? texture : asset::AssetRegistryService::Get()->GetDummyTexture() };

        // Both the thumbnail and filename accept the same content-browser texture payload.
        const auto acceptDrop{ [&]() {
            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                    droppedPath = filesystem::Path{ static_cast<core::cstr>( payload->Data ) };
                }

                ImGui::EndDragDropTarget();
            }
        } };

        const auto spacing{ ImGui::GetStyle().ItemSpacing.x };
        const auto previewSize{ ImGui::GetFrameHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.y };

        if ( BeginParticleSettingsRows( "##ParticleTextureSlot" ) ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            {
                const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 2, 2 } };
                chooseTexture = imgui::widget::PushImageButton( "##ParticleTexturePreview",
                    imgui::ImGuiService::Get()->GetTextureID( preview ), { previewSize - 4, previewSize - 4 } );
            }

            acceptDrop();

            ImGui::TableNextColumn();

            const auto caption{ currentPath.IsEmpty() ? MKT_LOC( "material_editor_choose_texture" ) : eastl::string{ currentPath.GetFilename() } };
            const auto clearWidth{ ImGui::GetFrameHeight() };
            const auto chooseWidth{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x - clearWidth - spacing ) };

            chooseTexture |= ImGui::Button( string::Format( "{}###ChooseParticleTexture", caption ).c_str(), { chooseWidth, 0 } );
            acceptDrop();

            if ( !currentPath.IsEmpty() ) {
                imgui::widget::ItemTooltip( "%s", currentPath.GetC_Str() );
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( currentPath.IsEmpty() );

            clearTexture = imgui::widget::IconButton( "##ClearParticleTexture", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_remove_texture" ).c_str() );

            ImGui::EndDisabled();
            ImGui::EndTable();
        }

        // Finish the ImGui table before asset loading can throw.
        if ( chooseTexture ) {
            droppedPath = filesystem::OpenFileDialog( { { MKT_LOC( "material_editor_texture" ).c_str(), "png,jpg,jpeg,tga,bmp,ktx2" } } );
        }

        if ( !droppedPath.IsEmpty() ) {
            auto loaded{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>(
                droppedPath, renderer::rhi::TextureDimension::eTexture2D ) };

            if ( !loaded.IsReady() ) {
                MKT_THROW_RUNTIME_ERROR( MKT_LOC( "material_editor_texture_could_not_be_loaded" ).c_str() );
            }

            material.SetTexture( eastl::move( loaded ) );
            changed = true;
        }

        if ( clearTexture ) {
            material.SetTexture( {} );
            changed = true;
        }

        return changed;
    }

    auto DrawParticleEmitterMaterial( particles::ParticleMaterialHandle &material, bool readOnly ) -> bool {
        bool hasChanged{};
        bool choose{};
        bool create{};
        bool clear{};

        filesystem::Path materialPath{};

        const auto acceptDrop{ [&]() {
            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                    if ( payload->DataSize > 0 && static_cast<core::cstr>( payload->Data )[payload->DataSize - 1] == '\0' ) {
                        materialPath = filesystem::Path{ static_cast<core::cstr>( payload->Data ) };
                    }
                }

                ImGui::EndDragDropTarget();
            }
        } };

        ImGui::SeparatorText( MKT_LOC( "material_editor_particle_material" ).c_str() );

        if ( BeginParticleSettingsRows( "##EmitterMaterialActions" ) ) {
            ( void )ParticleControlRow( "material_editor_name" );
            ImGui::TextWrapped( "%s", material ? material->GetName().c_str() : MKT_LOC( "texture_render_no_material" ).c_str() );
            acceptDrop();

            ( void )ParticleControlRow( "material_editor_material" );

            const auto clearWidth{ ImGui::GetFrameHeight() };
            const auto chooseWidth{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x - clearWidth - ImGui::GetStyle().ItemSpacing.x ) };

            // The material's internal name can be identical in several assets.
            // Show the assigned file while keeping this picker/drop target's ID stable.
            const auto source{ material ? material->GetSourcePath() : filesystem::Path{} };
            const auto label{ material
                                  ? source.IsEmpty() ? material->GetName() : eastl::string{ source.GetFilename() }
                                  : MKT_LOC( "volume_choose_material" ) };
            const auto buttonLabel{ string::Format( "{}###EmitterMaterial", label ) };

            choose = ImGui::Button( buttonLabel.c_str(), { chooseWidth, 0 } );
            if ( material ) {
                imgui::widget::ItemTooltip( "%s", source.IsEmpty() ? material->GetName().c_str() : source.GetC_Str() );
            }

            acceptDrop();
            ImGui::SameLine();
            ImGui::BeginDisabled( !material );

            clear = imgui::widget::IconButton( "##ClearEmitterMaterial", ICON_MD_CLOSE, { clearWidth, clearWidth } );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_clear" ).c_str() );
            ImGui::EndDisabled();

            ( void )ParticleControlRow( "particle_effect_create_material" );
            create = ImGui::Button( imgui::widget::LocalizedLabel( "material_editor_new", "New##EmitterMaterial" ).c_str(), { -1, 0 } );

            ImGui::EndTable();
        }

        // Finish the table before the shared picker/drop load can throw.
        if ( choose ) {
            materialPath = filesystem::OpenFileDialog( { { MKT_LOC( "material_editor_mikoto_material" ).c_str(), "mktmtl" } } );
        }

        if ( !materialPath.IsEmpty() ) {
            const auto asset{ asset::AssetRegistryService::Get()->LoadNow<asset::Material>( materialPath ).Get() };
            const auto loaded{ asset ? asset->GetResource() : material::MaterialHandle{} };

            if ( !dynamic_cast<const particles::ParticleMaterial *>( loaded.GetPtr() ) ) {
                MKT_THROW_RUNTIME_ERROR( MKT_LOC( "particle_effect_invalid_material" ).c_str() );
            }

            material = loaded.As<particles::ParticleMaterial>();
            hasChanged = true;
        }

        if ( create ) {
            material = particles::ParticleMaterialHandle::New( particles::ParticleMaterialDescription{} );
            hasChanged = true;
        }

        if ( clear ) {
            material = {};
            hasChanged = true;
        }

        if ( material ) {
            hasChanged |= DrawParticleMaterial( *material );

            bool save{};
            bool saveAs{};

            if ( BeginParticleSettingsRows( "##EmitterMaterialPersistence" ) ) {
                ImGui::BeginDisabled( readOnly );

                ( void )ParticleControlRow( "inspector_save_material" );
                save = ImGui::Button( imgui::widget::LocalizedLabel( "material_editor_save", "Save##EmitterMaterial" ).c_str(), { -1, 0 } );

                ( void )ParticleControlRow( "material_editor_save_as" );
                saveAs = ImGui::Button( imgui::widget::LocalizedLabel( "material_editor_save_as", "SaveAs##EmitterMaterial" ).c_str(), { -1, 0 } );

                ImGui::EndDisabled();
                ImGui::EndTable();
            }

            if ( save || saveAs ) {
                auto file{ material->GetSourcePath() };

                if ( saveAs || file.IsEmpty() ) {
                    file = filesystem::SaveFileDialog( "ParticleMaterial.mktmtl", { { MKT_LOC( "material_editor_mikoto_material" ).c_str(), "mktmtl" } } );
                }

                if ( !file.IsEmpty() ) {
                    material->Serialize( file );
                }
            }
        }

        return hasChanged;
    }
}// namespace mikoto::editor
