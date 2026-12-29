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


#include <imgui.h>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Application/ExecutionOrderEditor.hh>

namespace mikoto::editor {

    static constexpr core::f32 kOrderWidth{ 90.0f };
    static constexpr core::f32 kOrderDragSpeed{ 1.0f };
    static constexpr core::f32 kAddWidth{ 10.0f }; /**< in font sizes */

    // Unity's default step between classes added to the table.
    static constexpr core::i32 kOrderStep{ 100 };

    auto ExecutionOrderEditor::Draw( eastl::span<const scripting::ExecutionOrderEntry> entries, eastl::span<const ScriptClassEntry> classes, bool editable )
            -> eastl::optional<eastl::vector<scripting::ExecutionOrderEntry>> {
        eastl::vector<scripting::ExecutionOrderEntry> edited{ entries.begin(), entries.end() };
        eastl::optional<core::usize> removed{};
        bool changed{};

        const auto size{ ImGui::GetFrameHeight() };
        ImGui::BeginDisabled( !editable );

        // Up and down change places, and with them the numbers.
        const auto swapWith{ [&]( const core::usize index, const core::usize other ) {
            eastl::swap( edited[index].mOrder, edited[other].mOrder );
            eastl::swap( edited[index], edited[other] );
            changed = true;
        } };

        for ( core::usize index{}; index < edited.size(); ++index ) {
            auto &entry{ edited[index] };
            ImGui::PushID( static_cast<int>( index ) );
            ImGui::SetNextItemWidth( kOrderWidth );
            changed |= ImGui::DragInt( "##Order", &entry.mOrder, kOrderDragSpeed );
            ImGui::SameLine();
            ImGui::TextUnformatted( entry.mClass.c_str() );

            // At the right end.
            const auto spacing{ ImGui::GetStyle().ItemInnerSpacing.x };
            ImGui::SameLine( ImGui::GetContentRegionMax().x - size * 3.0f - spacing * 2.0f );
            ImGui::BeginDisabled( index == 0 );

            if ( imgui::widget::IconButton( "Earlier", ICON_MD_KEYBOARD_ARROW_UP, { size, size } ) ) {
                swapWith( index, index - 1 );
            }

            ImGui::EndDisabled();
            ImGui::SameLine( 0.0f, spacing );
            ImGui::BeginDisabled( index + 1 == edited.size() );

            if ( imgui::widget::IconButton( "Later", ICON_MD_KEYBOARD_ARROW_DOWN, { size, size } ) ) {
                swapWith( index, index + 1 );
            }

            ImGui::EndDisabled();
            ImGui::SameLine( 0.0f, spacing );

            if ( imgui::widget::IconButton( "Remove", ICON_MD_CLOSE, { size, size } ) ) {
                removed = index;
            }

            imgui::widget::TooltipText( MKT_LOC( "preferences_execution_order_remove" ) );
            ImGui::PopID();
        }

        if ( removed ) {
            edited.erase( edited.begin() + *removed );
            changed = true;
        }

        ImGui::SetNextItemWidth( ImGui::GetFontSize() * kAddWidth );

        if ( imgui::widget::BeginDropdown( "##Add", MKT_LOC( "preferences_execution_order_add" ).c_str() ) ) {
            for ( const auto &entry: classes ) {
                const auto &name{ entry.mSchema.mClassName };
                const bool listed{ eastl::any_of( edited.begin(), edited.end(), [&]( const auto &row ) { return row.mClass == name; } ) };

                if ( entry.mSchema.mKind != scripting::BehaviourClassKind::eBehaviour || listed ) {
                    continue;
                }

                if ( ImGui::Selectable( name.c_str() ) ) {
                    const auto last{ edited.empty() ? 0 : edited.back().mOrder };
                    edited.push_back( { .mClass = name, .mOrder = last + kOrderStep } );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::EndDisabled();

        if ( !changed ) {
            return eastl::nullopt;
        }

        // Shown and saved in running order.
        eastl::stable_sort( edited.begin(), edited.end(), []( const auto &a, const auto &b ) { return a.mOrder < b.mOrder; } );
        return edited;
    }

}// namespace mikoto::editor
