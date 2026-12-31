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

#include <EASTL/algorithm.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>
#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/MaterialMerging.hh>
#include <Application/SceneUndo.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/RenderingComponents.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    static constexpr float kPromptWidth{ 480.0f };
    static constexpr float kPromptMargin{ 32.0f };

    // Every material in use, each with the one that replaces it ( itself when it comes first ).
    struct MaterialGroups {
        ankerl::unordered_dense::map<const material::IMaterial *, material::MaterialHandle> mReplacements{};
        MaterialCount mCount{};
    };

    // The roots and every actor below them, each once.
    static auto CollectActors( const scene::World &world, eastl::span<const core::u64> roots ) -> eastl::vector<core::u64> {
        ankerl::unordered_dense::set<core::u64> visited{};
        eastl::vector<core::u64> pending{ roots.begin(), roots.end() };
        eastl::vector<core::u64> actors{};

        while ( !pending.empty() ) {
            const auto id{ pending.back() };
            pending.pop_back();

            const auto *actor{ world.FindByID( id ) };

            if ( actor == nullptr || !visited.insert( id ).second ) {
                continue;
            }

            actors.push_back( id );

            for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
                pending.push_back( child );
            }
        }

        return actors;
    }

    // The first material seen with a sharing key represents it. Materials that can't be
    // compared ( an empty key ) count as distinct and keep themselves.
    static auto GroupMaterials( const scene::World &world, eastl::span<const core::u64> actors ) -> MaterialGroups {
        MKT_BEGIN_PROFILER();

        MaterialGroups groups{};
        ankerl::unordered_dense::map<eastl::string, material::MaterialHandle> representatives{};

        for ( const auto id: actors ) {
            const auto *actor{ world.FindByID( id ) };

            if ( actor == nullptr || !actor->HasComponent<scene::MaterialComponent>() ) {
                continue;
            }

            const auto &handle{ actor->GetComponent<scene::MaterialComponent>().GetMaterialReference() };

            if ( handle.IsEmpty() || groups.mReplacements.contains( handle.GetPtr() ) ) {
                continue;
            }

            ++groups.mCount.mMaterials;

            const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( handle.GetPtr() ) };
            auto key{ surface ? surface->GetSharingKey() : eastl::string{} };

            if ( key.empty() ) {
                ++groups.mCount.mDistinct;
                groups.mReplacements.emplace( handle.GetPtr(), handle );
                continue;
            }

            const auto [found, inserted]{ representatives.try_emplace( eastl::move( key ), handle ) };

            if ( inserted ) {
                ++groups.mCount.mDistinct;
            }

            groups.mReplacements.emplace( handle.GetPtr(), found->second );
        }

        return groups;
    }

    auto CountMaterials( const scene::World &world, eastl::span<const core::u64> roots ) -> MaterialCount {
        const auto actors{ CollectActors( world, roots ) };
        return GroupMaterials( world, actors ).mCount;
    }

    auto MergeIdenticalMaterials( EditorState &state, eastl::span<const core::u64> roots ) -> void {
        MKT_BEGIN_PROFILER();

        if ( state.mActiveScene == nullptr ) {
            return;
        }

        auto &world{ *state.mActiveScene };
        const auto actors{ CollectActors( world, roots ) };
        const auto groups{ GroupMaterials( world, actors ) };

        if ( groups.mCount.GetDuplicates() == 0 ) {
            return;
        }

        const ScopedActorEdit edit{ state, MKT_LOC( "undo_merge_materials" ), actors };

        for ( const auto id: actors ) {
            auto *actor{ world.FindByID( id ) };

            if ( actor == nullptr || !actor->HasComponent<scene::MaterialComponent>() ) {
                continue;
            }

            auto &component{ actor->GetComponent<scene::MaterialComponent>() };
            const auto found{ groups.mReplacements.find( component.GetMaterialReference().GetPtr() ) };

            if ( found != groups.mReplacements.end() && found->second.GetPtr() != found->first ) {
                component.SetMaterial( found->second );
            }
        }
    }

    auto MaterialMergePrompt::Watch( EditorState &state ) -> void {
        auto &placed{ state.mPlacedModels };

        // Play discards its changes, and a closed scene takes its models with it.
        if ( state.mRuntimeActive || state.mActiveScene == nullptr ) {
            placed.clear();
            return;
        }

        if ( placed.empty() || !mOffered.empty() ) {
            return;
        }

        const auto &world{ *state.mActiveScene };

        // A root exists from the frame after it is queued, and a model expands over several
        // frames: wait until every placed one has its meshes. A root gone once nothing is
        // queued was deleted.
        const bool queued{ world.HasPendingActorCommands() };
        const bool loading{ eastl::any_of( placed.begin(), placed.end(), [&world, queued]( const core::u64 id ) {
            return ( queued && world.FindByID( id ) == nullptr ) || world.GetModelCreationProgress( id ).has_value();
        } ) };

        if ( loading ) {
            return;
        }

        eastl::erase_if( placed, [&world]( const core::u64 id ) { return world.FindByID( id ) == nullptr; } );

        if ( placed.empty() ) {
            return;
        }

        const auto count{ CountMaterials( world, placed ) };

        if ( count.GetDuplicates() > 0 ) {
            mOffered = eastl::move( placed );
            mCount = count;
        }

        placed.clear();
    }

    auto MaterialMergePrompt::Draw( EditorState &state ) -> void {
        MKT_BEGIN_PROFILER();

        Watch( state );

        const auto title{ MKT_LOC( "material_merge_title" ) };

        if ( !mOffered.empty() && !ImGui::IsPopupOpen( title.c_str() ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        const float width{ eastl::min( kPromptWidth, eastl::max( 1.0f, viewport->WorkSize.x - kPromptMargin ) ) };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSizeConstraints( { width, 0.0f }, { width, eastl::max( 1.0f, viewport->WorkSize.y - kPromptMargin ) } );

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            return;
        }

        if ( mOffered.empty() ) {
            ImGui::CloseCurrentPopup();
            imgui::widget::EndDialog();
            return;
        }

        const auto message{ string::Format( fmt::runtime( MKT_LOC( "material_merge_message" ).c_str() ), mCount.mMaterials, mCount.mDistinct ) };
        ImGui::TextWrapped( "%s", message.c_str() );
        ImGui::Spacing();
        ImGui::TextWrapped( "%s", MKT_LOC( "material_merge_explanation" ).c_str() );
        ImGui::Spacing();
        ImGui::TextDisabled( "%s", MKT_LOC( "material_merge_note" ).c_str() );
        ImGui::Spacing();

        const float buttonWidth{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };
        bool close{};

        if ( imgui::widget::AccentButton( MKT_LOC( "material_merge_accept" ).c_str(), { buttonWidth, 0.0f } ) ) {
            MergeIdenticalMaterials( state, mOffered );
            close = true;
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "material_merge_decline" ).c_str(), { buttonWidth, 0.0f } ) ) {
            close = true;
        }

        if ( close ) {
            mOffered.clear();
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
    }
}// namespace mikoto::editor
