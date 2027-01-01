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


#include <algorithm>
#include <filesystem>
#include <iterator>
#include <string_view>
#include <system_error>

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <fmt/format.h>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptableAssetFile.hh>

#include <Text/LocalizationService.hh>

#include <Application/BehaviourFieldsEditor.hh>
#include <Application/BehaviourInspector.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/ScriptClassCatalog.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::editor {

    // Whether the actor has an engine component or a behaviour of this name.
    static auto HasRequiredComponent( scene::Actor &actor, const scene::BehaviourComponent &behaviours, eastl::string_view name ) -> bool {
        for ( core::usize index{}; index < eastl::size( scripting::abi::kComponentTypeNames ); ++index ) {
            if ( name == scripting::abi::kComponentTypeNames[index] ) {
                return scripting::api::HasComponentOf( actor, static_cast<scripting::api::ComponentType>( index ) );
            }
        }

        for ( const auto &slot: behaviours.GetSlots() ) {
            if ( scripting::GetBehaviourClassName( slot ) == name ) {
                return true;
            }
        }

        return false;
    }

    // The required components the actor lacks, as one line.
    static auto GetMissingComponents( scene::Actor &actor, const scene::BehaviourComponent &behaviours, const scripting::BehaviourSchema &schema ) -> eastl::string {
        eastl::string missing{};

        for ( const auto &name: schema.mRequiredComponents ) {
            if ( !HasRequiredComponent( actor, behaviours, name ) ) {
                missing += missing.empty() ? name : ", " + name;
            }
        }

        return missing;
    }

    // Where a script's switch starts: it and the remove button end at the panel's right edge.
    static auto GetSlotSwitchX() -> float {
        const float width{ imgui::widget::GetToggleSwitchWidth() + ImGui::GetStyle().ItemSpacing.x + ImGui::GetFrameHeight() };
        return ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width;
    }

    // A header that ends before @p endX, so a long name is cut there instead of running under the switch.
    static auto DrawSlotHeader( const core::cstr title, const float endX ) -> bool {
        const auto &style{ ImGui::GetStyle() };
        auto *window{ ImGui::GetCurrentWindow() };
        const float right{ window->WorkRect.Max.x };

        // Headers reach half the window's padding past the work area.
        window->WorkRect.Max.x = ImGui::GetCursorScreenPos().x + endX - ImGui::GetCursorPosX() - style.ItemSpacing.x - window->WindowPadding.x * 0.5f;
        const bool isOpen{ ImGui::CollapsingHeader( title, ImGuiTreeNodeFlags_DefaultOpen ) };
        window->WorkRect.Max.x = right;

        return isOpen;
    }

    auto BehaviourInspector::Draw( scene::Actor &actor, scene::World &world ) -> bool {
        auto &behaviours{ actor.GetComponent<scene::BehaviourComponent>() };
        auto &catalog{ ScriptClassCatalog::Get() };
        catalog.Refresh();

        const auto actorId{ actor.GetComponent<scene::TagComponent>().GetGuid() };
        auto *system{ scripting::BehaviourWorldSystem::Find( world ) };

        // Edits wait until the loop is done: they can reorder or remove slots.
        eastl::optional<core::u64> removed{};
        eastl::optional<eastl::pair<core::u64, core::usize>> moved{};
        bool changed{};

        const auto slots{ behaviours.GetSlots() };

        for ( core::usize index{}; index < slots.size(); ++index ) {
            const auto &slot{ slots[index] };
            const auto className{ scripting::GetBehaviourClassName( slot ) };
            const auto *entry{ catalog.Find( slot.mLanguage, slot.mSource, slot.mClassName ) };

            ImGui::PushID( static_cast<int>( slot.mId ) );
            const auto title{ fmt::format( "{} ({})###behaviour", BehaviourFieldsEditor::MakeLabel( className ).c_str(), scripting::GetScriptLanguageName( slot.mLanguage ).data() ) };
            const float switchX{ GetSlotSwitchX() };
            const bool open{ DrawSlotHeader( title.c_str(), switchX ) };

            if ( ImGui::BeginPopupContextItem() ) {
                if ( index > 0 && ImGui::MenuItem( MKT_LOC( "behaviour_move_up" ).c_str() ) ) {
                    moved = eastl::make_pair( slot.mId, index - 1 );
                }

                if ( index + 1 < slots.size() && ImGui::MenuItem( MKT_LOC( "behaviour_move_down" ).c_str() ) ) {
                    moved = eastl::make_pair( slot.mId, index + 1 );
                }

                if ( ImGui::MenuItem( MKT_LOC( "behaviour_remove" ).c_str() ) ) {
                    removed = slot.mId;
                }

                ImGui::EndPopup();
            }

            // On the right: whether it runs on this actor, and taking it off the actor.
            ImGui::SameLine();
            ImGui::SetCursorPosX( switchX );
            bool enabled{ slot.mEnabled };

            if ( imgui::widget::ToggleSwitch( "##enabled", enabled ) ) {
                behaviours.SetEnabled( slot.mId, enabled );

                // In Play, OnEnable or OnDisable runs now, as a script's Enabled setter does.
                if ( system ) {
                    system->RefreshSlot( actorId, slot.mId );
                }

                changed = true;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "behaviour_enabled_help" ).c_str() );
            ImGui::SameLine();

            if ( imgui::widget::IconButton( "##remove", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                removed = slot.mId;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "behaviour_remove_help" ).c_str() );

            if ( open ) {
                imgui::widget::ReadOnlyField( "##Source", slot.mSource.GetC_Str() );

                if ( !entry ) {
                    ImGui::TextWrapped( "%s", MKT_LOC( "behaviour_class_missing" ).c_str() );
                }
                else {
                    if ( const auto missing{ GetMissingComponents( actor, behaviours, entry->mSchema ) }; !missing.empty() ) {
                        ImGui::TextWrapped( "%s", fmt::format( fmt::runtime( MKT_LOC( "behaviour_requires" ).c_str() ), missing.c_str() ).c_str() );
                    }

                    const PropertyScope scope{ string::Format( "{}", slot.mId ) };

                    if ( auto fields{ BehaviourFieldsEditor::Draw( entry->mSchema, slot.mFields, &world ) } ) {
                        behaviours.SetFields( slot.mId, *fields );

                        // In Play the running behaviour takes the new values at once, as in Unity.
                        if ( system ) {
                            system->RefreshFields( actorId, slot.mId );
                        }

                        changed = true;
                    }
                }
            }

            ImGui::PopID();
        }

        if ( moved ) {
            changed |= behaviours.Move( moved->first, moved->second );
        }

        if ( removed ) {
            changed |= behaviours.Remove( *removed );
        }

        return changed;
    }

    auto BehaviourInspector::DrawAddMenu( scene::Actor &actor, const ImGuiTextFilter &filter ) -> const ScriptClassEntry * {
        auto &catalog{ ScriptClassCatalog::Get() };
        catalog.Refresh();

        const auto *behaviours{ actor.HasComponent<scene::BehaviourComponent>() ? &actor.GetComponent<scene::BehaviourComponent>() : nullptr };
        const ScriptClassEntry *picked{};

        for ( const auto &entry: catalog.GetClasses() ) {
            const auto &schema{ entry.mSchema };

            if ( schema.mKind != scripting::BehaviourClassKind::eBehaviour ) {
                continue;
            }

            // Unity's AddComponentMenu path, else the language and the class.
            const auto label{ schema.mMenu.empty() ? fmt::format( "{}/{}", scripting::GetScriptLanguageName( entry.mLanguage ).data(), schema.mClassName.c_str() )
                                                   : std::string{ schema.mMenu.c_str() } };

            if ( !filter.PassFilter( label.c_str() ) ) {
                continue;
            }

            const bool taken{ schema.mDisallowMultiple && behaviours && HasRequiredComponent( actor, *behaviours, schema.mClassName ) };

            if ( ImGui::MenuItem( label.c_str(), nullptr, false, !taken ) ) {
                picked = &entry;
            }
        }

        if ( catalog.GetClasses().empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "behaviour_no_classes" ).c_str() );
        }

        return picked;
    }

    // Where a class lives in its language's files: C# and C++ name the file after the class.
    static constexpr std::string_view kCSharpExtensions[]{ ".cs" };
    static constexpr std::string_view kNativeExtensions[]{ ".hh", ".h", ".hpp", ".cpp", ".cc" };
    static constexpr std::string_view kLuaExtensions[]{ ".lua", ".luau", ".mkscriptgraph" };

    template<std::size_t Count>
    static auto HasExtension( const std::filesystem::path &path, const std::string_view ( &extensions )[Count] ) -> bool {
        return std::find( std::begin( extensions ), std::end( extensions ), path.extension().string() ) != std::end( extensions );
    }

    // A C# class's short name: its full name past the namespace.
    static auto GetShortName( eastl::string_view className ) -> eastl::string_view {
        const auto dot{ className.rfind( '.' ) };
        return dot == eastl::string_view::npos ? className : className.substr( dot + 1 );
    }

    auto BehaviourInspector::AddScript( scene::Actor &actor, const filesystem::Path &script ) -> bool {
        const auto path{ script.GetPathTyped<std::filesystem::path>() };
        const auto stem{ path.stem().string() };
        const bool lua{ HasExtension( path, kLuaExtensions ) };
        const bool csharp{ HasExtension( path, kCSharpExtensions ) };
        const bool native{ HasExtension( path, kNativeExtensions ) };

        if ( !lua && !csharp && !native ) {
            return false;
        }

        const auto language{ lua ? scripting::ScriptLanguage::eLua : csharp ? scripting::ScriptLanguage::eCSharp : scripting::ScriptLanguage::eNative };
        const auto relative{ scripting::ProjectScripts::MakeRelative( script ) };

        auto &catalog{ ScriptClassCatalog::Get() };
        catalog.Refresh();

        for ( const auto &entry: catalog.GetClasses() ) {
            const bool sameFile{ lua && entry.mSource.GetPath() == relative };
            const bool sameClass{ !lua && GetShortName( entry.mSchema.mClassName ) == eastl::string_view{ stem.c_str() } };

            if ( entry.mLanguage == language && entry.mSchema.mKind == scripting::BehaviourClassKind::eBehaviour && ( sameFile || sameClass ) ) {
                AddBehaviour( actor, entry );
                return true;
            }
        }

        // Not built yet: the slot names the class its file is named after, which the next build has.
        const auto source{ lua ? script : csharp ? scripting::ProjectScripts::GetCSharpProject() : scripting::ProjectScripts::GetNativeScriptsDirectory() };
        auto &behaviours{ actor.HasComponent<scene::BehaviourComponent>() ? actor.GetComponent<scene::BehaviourComponent>() : actor.AddComponent<scene::BehaviourComponent>() };
        ( void )behaviours.Add( { .mLanguage = language, .mSource = filesystem::Path{ scripting::ProjectScripts::MakeRelative( source ).c_str() }, .mClassName = lua ? eastl::string{} : eastl::string{ stem.c_str() } } );
        return true;
    }

    auto BehaviourInspector::FindScriptFile( const scene::BehaviourSlot &slot ) -> filesystem::Path {
        if ( slot.mLanguage == scripting::ScriptLanguage::eLua ) {
            return scripting::ProjectScripts::Resolve( slot.mSource );
        }

        const bool csharp{ slot.mLanguage == scripting::ScriptLanguage::eCSharp };
        const auto folder{ ( csharp ? scripting::ProjectScripts::GetCSharpProject().GetDirectory() : scripting::ProjectScripts::GetNativeScriptsDirectory() ).GetPathTyped<std::filesystem::path>() };
        const auto name{ GetShortName( slot.mClassName ) };
        std::error_code error{};

        for ( auto entry{ std::filesystem::recursive_directory_iterator{ folder, error } }; !error && entry != std::filesystem::recursive_directory_iterator{}; entry.increment( error ) ) {
            const auto &path{ entry->path() };
            const bool script{ csharp ? HasExtension( path, kCSharpExtensions ) : HasExtension( path, kNativeExtensions ) };

            if ( entry->is_regular_file() && script && eastl::string_view{ path.stem().string().c_str() } == name ) {
                return filesystem::Path{ path };
            }
        }

        return {};
    }

    // The engine component a RequireComponent name stands for, added with its defaults.
    static auto AddEngineComponent( scene::Actor &actor, scripting::api::ComponentType type ) -> void {
        using Type = scripting::api::ComponentType;

        switch ( type ) {
            case Type::eRigidbody: ( void )actor.AddComponent<scene::RigidBodyComponent>(); break;
            case Type::eCollider: ( void )actor.AddComponent<scene::BoxColliderComponent>(); break;
            case Type::eLight: ( void )actor.AddComponent<scene::LightComponent>(); break;
            case Type::eCamera: ( void )actor.AddComponent<scene::CameraComponent>(); break;
            case Type::eAudioSource: ( void )actor.AddComponent<scene::AudioSourceComponent>(); break;
            case Type::eAnimator: ( void )actor.AddComponent<scene::AnimatorComponent>(); break;
            case Type::eCharacterController: ( void )actor.AddComponent<scene::CharacterControllerComponent>(); break;
            case Type::eVehicle: ( void )actor.AddComponent<scene::VehicleComponent>(); break;
            case Type::eCanvas: ( void )actor.AddComponent<scene::CanvasComponent>(); break;
            case Type::eParticleSystem: ( void )actor.AddComponent<particles::ParticleSimulatorComponent>(); break;
            default: break;
        }
    }

    auto BehaviourInspector::AddBehaviour( scene::Actor &actor, const ScriptClassEntry &entry ) -> void {
        auto &behaviours{ actor.HasComponent<scene::BehaviourComponent>() ? actor.GetComponent<scene::BehaviourComponent>() : actor.AddComponent<scene::BehaviourComponent>() };

        // Lua's class is its file; the slot names it by the file alone.
        const bool lua{ entry.mLanguage == scripting::ScriptLanguage::eLua };
        ( void )behaviours.Add( { .mLanguage = entry.mLanguage, .mSource = entry.mSource, .mClassName = lua ? eastl::string{} : entry.mSchema.mClassName } );

        for ( const auto &name: entry.mSchema.mRequiredComponents ) {
            if ( HasRequiredComponent( actor, behaviours, name ) ) {
                continue;
            }

            bool engine{};

            for ( core::usize index{}; index < eastl::size( scripting::abi::kComponentTypeNames ); ++index ) {
                if ( name == scripting::abi::kComponentTypeNames[index] ) {
                    AddEngineComponent( actor, static_cast<scripting::api::ComponentType>( index ) );
                    engine = true;
                }
            }

            // A required behaviour of the project comes along as well.
            for ( const auto &other: ScriptClassCatalog::Get().GetClasses() ) {
                if ( !engine && other.mSchema.mKind == scripting::BehaviourClassKind::eBehaviour && other.mSchema.mClassName == name ) {
                    AddBehaviour( actor, other );
                    break;
                }
            }
        }
    }

}// namespace mikoto::editor
