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


#include <cctype>
#include <exception>
#include <string>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <fmt/format.h>

#include <glm/gtc/quaternion.hpp>

#include <nlohmann/json.hpp>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Filesystem/Path.hh>

#include <Logging/Logger.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/Components/CoreComponents.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptableAssetFile.hh>

#include <Text/LocalizationService.hh>

#include <Application/BehaviourFieldsEditor.hh>
#include <Application/ShaderProperties.hh>
#include <Application/ModelImport.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/ScriptClassCatalog.hh>
#include <Panels/HierarchyPanel.hh>

namespace mikoto::editor {

    using scripting::BehaviourField;
    using scripting::BehaviourFieldType;

    static constexpr core::f32 kDragSpeed{ 0.05f };
    static constexpr core::f32 kIntegerDragSpeed{ 0.2f };
    static constexpr core::f32 kClearButtonWidth{ 24.0f };

    // The Content Browser payload that carries each asset kind ( ContentBrowserPanel.cc ).
    static auto GetAssetPayload( eastl::string_view kind ) -> const char * {
        const auto parsed{ scripting::ParseAssetKind( kind ) };

        if ( !parsed ) {
            return nullptr;
        }

        switch ( *parsed ) {
            case scripting::BehaviourAssetKind::eTexture: return "CONTENT_BROWSER_TEXT_IMAGE";
            case scripting::BehaviourAssetKind::eMaterial: return "CONTENT_BROWSER_TEXT_MATERIAL";
            case scripting::BehaviourAssetKind::eModel: return "CONTENT_BROWSER_TEXT_MODEL";
            case scripting::BehaviourAssetKind::ePrefab: return "CONTENT_BROWSER_TEXT_PREFAB";
            case scripting::BehaviourAssetKind::eScene: return "CONTENT_BROWSER_TEXT_SCENE";
            case scripting::BehaviourAssetKind::eAudioClip: return kAudioDragPayload;
            case scripting::BehaviourAssetKind::eVideo: return "CONTENT_BROWSER_VIDEO";
            case scripting::BehaviourAssetKind::eShader: return kShaderDragPayload;
        }

        return nullptr;
    }

    // A dropped file's path, as fields save it; empty when the payload is not a path.
    static auto ReadPathPayload( const ImGuiPayload &payload ) -> eastl::string {
        const auto *bytes{ static_cast<const char *>( payload.Data ) };

        if ( bytes == nullptr || payload.DataSize <= 1 || bytes[payload.DataSize - 1] != '\0' ) {
            return {};
        }

        filesystem::Path file{ bytes };

        if ( IsEditorPrefab( file ) ) {
            try {
                file = ImportEditorModel( file, scripting::ProjectScripts::GetAssetsDirectory() );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Cannot import the prefab: {}", error.what() );
                return {};
            }
        }

        return scripting::ProjectScripts::MakeRelative( file );
    }

    // Whether the scriptable asset file at @p path is of @p className ( C#: the full name, Lua: the file's stem ).
    static auto IsAssetOfClass( const eastl::string &path, eastl::string_view className ) -> bool {
        const auto file{ scripting::ScriptableAssetFile::Load( filesystem::Path{ path.c_str() } ) };

        if ( !file ) {
            return false;
        }

        return file->mClassName.empty() ? file->mSource.GetStem() == className : file->mClassName == className;
    }

    auto BehaviourFieldsEditor::MakeLabel( eastl::string_view name ) -> eastl::string {
        // Unity's ObjectNames.NicifyVariableName: drop an m_ / m / _ prefix, split words at capitals.
        if ( name.size() > 2 && name[0] == 'm' && name[1] == '_' ) {
            name.remove_prefix( 2 );
        }
        else if ( name.size() > 1 && name[0] == 'm' && std::isupper( static_cast<unsigned char>( name[1] ) ) ) {
            name.remove_prefix( 1 );
        }

        while ( !name.empty() && name.front() == '_' ) {
            name.remove_prefix( 1 );
        }

        eastl::string label{};

        for ( core::usize index{}; index < name.size(); ++index ) {
            const auto character{ static_cast<unsigned char>( name[index] ) };
            const bool wordStart{ index > 0 && std::isupper( character ) && !std::isupper( static_cast<unsigned char>( name[index - 1] ) ) };

            if ( wordStart ) {
                label.push_back( ' ' );
            }

            label.push_back( index == 0 ? static_cast<char>( std::toupper( character ) ) : static_cast<char>( character ) );
        }

        return label;
    }

    // The value one new list element starts at.
    static auto GetEmptyElement( const BehaviourField &field ) -> nlohmann::json {
        switch ( field.mType ) {
            case BehaviourFieldType::eBool: return false;
            case BehaviourFieldType::eInt: return 0;
            case BehaviourFieldType::eFloat: return 0.0;
            case BehaviourFieldType::eVector2: return nlohmann::json::array( { 0.0, 0.0 } );
            case BehaviourFieldType::eVector3: return nlohmann::json::array( { 0.0, 0.0, 0.0 } );
            case BehaviourFieldType::eVector4: return nlohmann::json::array( { 0.0, 0.0, 0.0, 0.0 } );
            case BehaviourFieldType::eQuaternion: return nlohmann::json::array( { 0.0, 0.0, 0.0, 1.0 } );
            case BehaviourFieldType::eColor: return nlohmann::json::array( { 1.0, 1.0, 1.0, 1.0 } );
            case BehaviourFieldType::eEnum: return field.mEnumNames.empty() ? std::string{} : std::string{ field.mEnumNames.front().c_str() };
            case BehaviourFieldType::eActor:
            case BehaviourFieldType::eComponent: return 0;
            default: return std::string{};
        }
    }

    static auto DrawNumbers( const char *label, nlohmann::json &value, core::i32 count, const BehaviourField &field ) -> bool {
        float numbers[4]{};

        for ( core::i32 index{}; index < count; ++index ) {
            const auto position{ static_cast<core::usize>( index ) };
            numbers[index] = value.is_array() && position < value.size() && value[position].is_number() ? value[position].get<float>() : 0.0f;
        }

        const auto minimum{ static_cast<float>( field.mMinimum.value_or( 0.0 ) ) };
        const auto maximum{ static_cast<float>( field.mMaximum.value_or( 0.0 ) ) };

        if ( !ImGui::DragScalarN( label, ImGuiDataType_Float, numbers, count, kDragSpeed, field.mMinimum ? &minimum : nullptr, field.mMaximum ? &maximum : nullptr, "%.3f" ) ) {
            return false;
        }

        value = nlohmann::json::array();

        for ( core::i32 index{}; index < count; ++index ) {
            value.push_back( numbers[index] );
        }

        return true;
    }

    // Quaternions edit as Euler angles in degrees, as Unity's Inspector shows them.
    static auto DrawQuaternion( const char *label, nlohmann::json &value ) -> bool {
        const auto read{ [&]( core::usize index, float fallback ) {
            return value.is_array() && index < value.size() && value[index].is_number() ? value[index].get<float>() : fallback;
        } };

        const glm::quat rotation{ read( 3, 1.0f ), read( 0, 0.0f ), read( 1, 0.0f ), read( 2, 0.0f ) };
        auto degrees{ glm::degrees( glm::eulerAngles( rotation ) ) };

        if ( !ImGui::DragFloat3( label, &degrees.x, kDragSpeed * 10.0f, 0.0f, 0.0f, "%.1f°" ) ) {
            return false;
        }

        const glm::quat edited{ glm::radians( degrees ) };
        value = nlohmann::json::array( { edited.x, edited.y, edited.z, edited.w } );
        return true;
    }

    // An actor or component reference: the actor's name, a drop target for Hierarchy rows, and a clear button.
    static auto DrawActorReference( const char *label, nlohmann::json &value, const BehaviourField &field, const scene::World *world ) -> bool {
        const auto id{ value.is_number_unsigned() ? value.get<core::u64>() : core::u64{} };
        const auto *actor{ world && id != 0 ? world->FindByID( id ) : nullptr };

        eastl::string text{ MKT_LOC( "behaviour_field_none" ) };

        if ( actor ) {
            text = actor->GetComponent<scene::TagComponent>().GetTag();
        }
        else if ( id != 0 ) {
            text = MKT_LOC( "behaviour_field_missing_actor" );
        }

        if ( field.mType == BehaviourFieldType::eComponent ) {
            text += fmt::format( " ({})", field.mReference.c_str() ).c_str();
        }

        bool changed{};
        ImGui::SetNextItemWidth( ImGui::CalcItemWidth() - kClearButtonWidth );
        ImGui::InputText( label, text.data(), text.size() + 1, ImGuiInputTextFlags_ReadOnly );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kEntityDragPayload ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                value = *static_cast<const core::u64 *>( payload->Data );
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine( 0.0f, 0.0f );

        if ( ImGui::Button( "x", ImVec2{ kClearButtonWidth, 0.0f } ) ) {
            value = 0;
            changed = true;
        }

        return changed;
    }

    // An asset or scriptable asset reference: the file name, a Content Browser drop target, and a clear button.
    static auto DrawFileReference( const char *label, nlohmann::json &value, const BehaviourField &field ) -> bool {
        const eastl::string path{ value.is_string() ? value.get<std::string>().c_str() : "" };
        eastl::string text{ path.empty() ? MKT_LOC( "behaviour_field_none" ) : eastl::string{ filesystem::Path{ path.c_str() }.GetFilename() } };
        text += fmt::format( " ({})", field.mReference.c_str() ).c_str();

        bool changed{};
        ImGui::SetNextItemWidth( ImGui::CalcItemWidth() - kClearButtonWidth );
        ImGui::InputText( label, text.data(), text.size() + 1, ImGuiInputTextFlags_ReadOnly );

        if ( !path.empty() && ImGui::IsItemHovered() ) {
            ImGui::SetTooltip( "%s", path.c_str() );
        }

        const bool scriptable{ field.mType == BehaviourFieldType::eScriptableAsset };
        const auto *payloadType{ scriptable ? kScriptableAssetDragPayload : GetAssetPayload( field.mReference ) };

        if ( payloadType && ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( payloadType ) } ) {
                const auto dropped{ ReadPathPayload( *payload ) };

                // A scriptable asset field takes only files of its class.
                if ( !dropped.empty() && ( !scriptable || IsAssetOfClass( dropped, field.mReference ) ) ) {
                    value = std::string{ dropped.c_str() };
                    changed = true;
                }
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine( 0.0f, 0.0f );

        if ( ImGui::Button( "x", ImVec2{ kClearButtonWidth, 0.0f } ) ) {
            value = std::string{};
            changed = true;
        }

        return changed;
    }

    static auto DrawText( const char *label, nlohmann::json &value, const BehaviourField &field ) -> bool {
        std::string text{ value.is_string() ? value.get<std::string>() : std::string{} };
        bool changed{};

        if ( field.mLines > 0 ) {
            const ImVec2 size{ 0.0f, ImGui::GetTextLineHeight() * static_cast<core::f32>( field.mLines ) + ImGui::GetStyle().FramePadding.y * 2.0f };
            changed = ImGui::InputTextMultiline( label, &text, size );
        }
        else {
            changed = ImGui::InputText( label, &text );
        }

        if ( changed ) {
            value = text;
        }

        return changed;
    }

    static auto DrawEnum( const char *label, nlohmann::json &value, const BehaviourField &field ) -> bool {
        const eastl::string current{ value.is_string() ? value.get<std::string>().c_str() : "" };
        bool changed{};

        if ( ImGui::BeginCombo( label, current.c_str() ) ) {
            for ( const auto &name: field.mEnumNames ) {
                if ( ImGui::Selectable( name.c_str(), name == current ) ) {
                    value = std::string{ name.c_str() };
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    static auto DrawNumber( const char *label, nlohmann::json &value, const BehaviourField &field ) -> bool {
        const bool integer{ field.mType == BehaviourFieldType::eInt };
        const bool slider{ field.mMinimum && field.mMaximum };

        if ( integer ) {
            auto number{ value.is_number() ? value.get<core::i64>() : core::i64{} };
            const auto minimum{ static_cast<core::i64>( field.mMinimum.value_or( 0.0 ) ) };
            const auto maximum{ static_cast<core::i64>( field.mMaximum.value_or( 0.0 ) ) };
            const bool changed{ slider ? ImGui::SliderScalar( label, ImGuiDataType_S64, &number, &minimum, &maximum )
                                       : ImGui::DragScalar( label, ImGuiDataType_S64, &number, kIntegerDragSpeed, field.mMinimum ? &minimum : nullptr, nullptr ) };

            if ( changed ) {
                value = number;
            }

            return changed;
        }

        auto number{ value.is_number() ? value.get<core::f64>() : 0.0 };
        const auto minimum{ field.mMinimum.value_or( 0.0 ) };
        const auto maximum{ field.mMaximum.value_or( 0.0 ) };
        const bool changed{ slider ? ImGui::SliderScalar( label, ImGuiDataType_Double, &number, &minimum, &maximum, "%.3f" )
                                   : ImGui::DragScalar( label, ImGuiDataType_Double, &number, kDragSpeed, field.mMinimum ? &minimum : nullptr, nullptr, "%.3f" ) };

        if ( changed ) {
            value = number;
        }

        return changed;
    }

    // The label is hidden: the caller has drawn the name and set the control's width.
    static auto DrawValue( const char *label, nlohmann::json &value, const BehaviourField &field, const scene::World *world ) -> bool {
        switch ( field.mType ) {
            case BehaviourFieldType::eBool: {
                bool flag{ value.is_boolean() && value.get<bool>() };

                if ( imgui::widget::ToggleSwitch( label, flag ) ) {
                    value = flag;
                    return true;
                }

                return false;
            }
            case BehaviourFieldType::eInt:
            case BehaviourFieldType::eFloat: return DrawNumber( label, value, field );
            case BehaviourFieldType::eString: return DrawText( label, value, field );
            case BehaviourFieldType::eVector2: return DrawNumbers( label, value, 2, field );
            case BehaviourFieldType::eVector3: return DrawNumbers( label, value, 3, field );
            case BehaviourFieldType::eVector4: return DrawNumbers( label, value, 4, field );
            case BehaviourFieldType::eQuaternion: return DrawQuaternion( label, value );
            case BehaviourFieldType::eColor: {
                float color[4]{ 1.0f, 1.0f, 1.0f, 1.0f };

                for ( core::usize index{}; value.is_array() && index < value.size() && index < 4; ++index ) {
                    color[index] = value[index].is_number() ? value[index].get<float>() : color[index];
                }

                if ( ImGui::ColorEdit4( label, color ) ) {
                    value = nlohmann::json::array( { color[0], color[1], color[2], color[3] } );
                    return true;
                }

                return false;
            }
            case BehaviourFieldType::eEnum: return DrawEnum( label, value, field );
            case BehaviourFieldType::eActor:
            case BehaviourFieldType::eComponent: return DrawActorReference( label, value, field, world );
            case BehaviourFieldType::eAsset:
            case BehaviourFieldType::eScriptableAsset: return DrawFileReference( label, value, field );
        }

        return false;
    }

    // A list: its elements in a tree node, each with a remove button, and an add button.
    static auto DrawList( const char *label, nlohmann::json &value, const BehaviourField &field, const scene::World *world ) -> bool {
        if ( !value.is_array() ) {
            value = nlohmann::json::array();
        }

        bool changed{};

        if ( !ImGui::TreeNode( label, "%s (%zu)", label, value.size() ) ) {
            return false;
        }

        eastl::optional<core::usize> removed{};

        for ( core::usize index{}; index < value.size(); ++index ) {
            ImGui::PushID( static_cast<int>( index ) );
            // A number before each element, and room for the button after it.
            const auto remove{ ImGui::CalcTextSize( "-" ).x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x };
            changed |= DrawValue( InlineLabel( fmt::format( "{}", index ).c_str(), -remove ).c_str(), value[index], field, world );
            ImGui::SameLine();

            if ( ImGui::SmallButton( "-" ) ) {
                removed = index;
            }

            ImGui::PopID();
        }

        if ( removed ) {
            value.erase( *removed );
            changed = true;
        }

        if ( ImGui::SmallButton( imgui::widget::LocalizedLabel( "behaviour_field_add" ).c_str() ) ) {
            value.push_back( GetEmptyElement( field ) );
            changed = true;
        }

        ImGui::TreePop();
        return changed;
    }

    auto BehaviourFieldsEditor::Draw( const scripting::BehaviourSchema &schema, eastl::string_view fields, const scene::World *world ) -> eastl::optional<eastl::string> {
        auto values{ nlohmann::json::parse( fields.begin(), fields.end(), nullptr, false ) };

        if ( !values.is_object() ) {
            values = nlohmann::json::object();
        }

        bool changed{};

        for ( const auto &field: schema.mFields ) {
            if ( field.mHidden ) {
                continue;
            }

            if ( !field.mHeader.empty() ) {
                ImGui::SeparatorText( field.mHeader.c_str() );
            }

            const std::string name{ field.mName.c_str() };
            auto value{ values.contains( name ) ? values[name] : nlohmann::json::parse( field.mDefault.c_str(), nullptr, false ) };
            auto label{ MakeLabel( field.mName ) };

            // It travels: what the server has, everybody has.
            if ( field.mIsReplicated ) {
                label = string::Format( "{} {}", label, field.mIsPredicted ? ICON_MD_SWAP_CALLS : ICON_MD_LAN );
            }

            ImGui::PushID( name.c_str() );
            const bool edited{ field.mList ? DrawList( label.c_str(), value, field, world )
                                           : DrawValue( PropertyLabel( label ).c_str(), value, field, world ) };

            if ( ( !field.mTooltip.empty() || field.mIsReplicated ) && ImGui::IsItemHovered( ImGuiHoveredFlags_DelayNormal ) ) {
                const auto network{ !field.mIsReplicated ? eastl::string{}
                                                         : MKT_LOC( field.mIsPredicted ? "network_field_predicted" : "network_field_replicated" ) };
                ImGui::SetTooltip( "%s%s%s", field.mTooltip.c_str(), field.mTooltip.empty() || network.empty() ? "" : "\n", network.c_str() );
            }

            ImGui::PopID();

            if ( edited ) {
                values[name] = value;
                changed = true;
            }
        }

        if ( !changed ) {
            return eastl::nullopt;
        }

        return eastl::string{ values.dump().c_str() };
    }

}// namespace mikoto::editor
