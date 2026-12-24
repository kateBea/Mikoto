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

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Application/ExecutionOrderEditor.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    static constexpr core::f32 kOrderWidth{ 90.0f };
    static constexpr core::f32 kOrderDragSpeed{ 1.0f };

    // Unity's default step between classes added to the table.
    static constexpr core::i32 kOrderStep{ 100 };

    auto ExecutionOrderEditor::Draw( eastl::span<const scripting::ExecutionOrderEntry> entries, eastl::span<const ScriptClassEntry> classes, bool editable )
            -> eastl::optional<eastl::vector<scripting::ExecutionOrderEntry>> {
        eastl::vector<scripting::ExecutionOrderEntry> edited{ entries.begin(), entries.end() };
        eastl::optional<core::usize> removed{};
        bool changed{};

        ImGui::BeginDisabled( !editable );

        for ( core::usize index{}; index < edited.size(); ++index ) {
            auto &entry{ edited[index] };
            ImGui::PushID( static_cast<int>( index ) );
            ImGui::SetNextItemWidth( kOrderWidth );

            if ( ImGui::DragInt( "##order", &entry.mOrder, kOrderDragSpeed ) ) {
                changed = true;
            }

            ImGui::SameLine();
            ImGui::TextUnformatted( entry.mClass.c_str() );
            ImGui::SameLine();

            if ( ImGui::SmallButton( imgui::widget::LocalizedLabel( "preferences_execution_order_remove" ).c_str() ) ) {
                removed = index;
            }

            ImGui::PopID();
        }

        if ( removed ) {
            edited.erase( edited.begin() + *removed );
            changed = true;
        }

        if ( ImGui::BeginCombo( PropertyLabel( imgui::widget::LocalizedLabel( "preferences_execution_order_add" ) ).c_str(), "" ) ) {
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
