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
#include <cstring>
#include <filesystem>

#include <EASTL/array.h>
#include <EASTL/algorithm.h>

#include <Core/LocalizationService.hh>

#include <Filesystem/Path.hh>

#include <Assets/AssetRegistryService.hh>
#include <Material/ColorGradient.hh>
#include <Material/ParticleMaterial.hh>
#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/ImGuiService.hh>

#include <Application/MaterialGraphEditor.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {
    using namespace core;
    using namespace material;
    namespace ed = ax::NodeEditor;

    static constexpr float kMaterialFeatureWidth{ 400.0f };

    static auto HeaderColor( material::MaterialNodeType type ) -> ImVec4 {
        if ( type == material::MaterialNodeType::eTexture2D ) {
            return { .30f, .20f, .40f, 1 };
        }

        if ( type == material::MaterialNodeType::eSurfaceOutput || type == material::MaterialNodeType::eParticleOutput || type == material::MaterialNodeType::ePostProcessOutput ) {
            return { .16f, .33f, .23f, 1 };
        }

        if ( type >= material::MaterialNodeType::eBool && type <= material::MaterialNodeType::eColor4 ) {
            return { .18f, .29f, .40f, 1 };
        }

        return { .22f, .28f, .30f, 1 };
    }

    static auto EditString( core::cstr label, eastl::string& value ) -> bool {
        // Fixed editor buffer; the stored string remains dynamically sized and untruncated unless edited.
        eastl::array<char, 2048> buffer{};
        std::memcpy( buffer.data(), value.data(), eastl::min( value.size(), buffer.size() - 1 ) );

        if ( ImGui::InputText( label, buffer.data(), buffer.size() ) ) {
            value = buffer.data();
            return true;
        }

        return false;
    }

    static auto PinColor( material::MaterialValueType type ) -> ImVec4 {
        using V = material::MaterialValueType;

        switch ( type ) {
            case V::eBool:
                return { .9f, .16f, .18f, 1 };
            case V::eInt:
                return { .22f, .8f, .68f, 1 };
            case V::eFloat:
                return { .55f, .86f, .2f, 1 };
            case V::eFloat2:
            case V::eFloat3:
            case V::eFloat4:
                return { .95f, .72f, .2f, 1 };
            case V::eColor3:
            case V::eColor4:
                return { .95f, .45f, .2f, 1 };
            case V::eTexture2D:
            case V::eTextureCube:
                return { .15f, .65f, .95f, 1 };
            case V::eSurface:
                return { .75f, .4f, .92f, 1 };
            default:
                return { .7f, .7f, .75f, 1 };
        }
    }

    // Display names are independent of the saved graph's socket names.
    static auto PinLabel( const material::MaterialPin& pin ) -> eastl::string {
        auto label{ pin.mName };
        bool capitalize{ true };

        for ( auto& character: label ) {
            if ( character == '_' ) {
                character = ' ';
            }

            if ( capitalize && character >= 'a' && character <= 'z' ) {
                character = static_cast<char>( character - 'a' + 'A' );
            }

            capitalize = character == ' ';
        }

        return label;
    }

    static auto ValueWidth( material::MaterialValueType type ) -> core::f32 {
        using V = material::MaterialValueType;
        const auto& style{ ImGui::GetStyle() };
        const core::f32 component{ ImGui::CalcTextSize( "-000.000" ).x + style.FramePadding.x * 2 };
        core::i32 count{ 1 };

        if ( type == V::eFloat2 ) {
            count = 2;
        }

        if ( type == V::eFloat3 || type == V::eColor3 ) {
            count = 3;
        }

        if ( type == V::eFloat4 || type == V::eColor4 ) {
            count = 4;
        }

        const bool color{ type == V::eColor3 || type == V::eColor4 };
        return component * count + style.ItemInnerSpacing.x * ( count - 1 ) +
               ( color ? ImGui::GetFrameHeight() + style.ItemInnerSpacing.x : 0.0f );
    }

    static auto Pin( const material::MaterialPin& pin, bool connected ) -> void {
        const bool input{ pin.mDirection == material::PinDirection::eInput };
        ed::BeginPin( pin.mID * 8 + 2, input ? ed::PinKind::Input : ed::PinKind::Output );

        if ( !input ) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( PinLabel( pin ).c_str() );
            ImGui::SameLine();
        }

        const auto shape{ pin.mType == material::MaterialValueType::eTexture2D || pin.mType == material::MaterialValueType::eTextureCube ? imgui::BlueprintPinShape::eObject : imgui::BlueprintPinShape::eData };
        imgui::DrawBlueprintPinIcon( shape, connected, PinColor( pin.mType ) );
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        const ImVec2 center{ ( minimum.x + maximum.x ) * .5f, ( minimum.y + maximum.y ) * .5f };
        ed::PinPivotRect( center, center );

        if ( input ) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( PinLabel( pin ).c_str() );
        }

        ed::EndPin();
    }

    static auto EditValue( core::cstr label, material::MaterialValueType type, core::float4& value, bool& openColor ) -> bool {
        using V = material::MaterialValueType;

        switch ( type ) {
            case V::eBool: {
                bool b{ value.x != 0 };

                if ( imgui::CheckBox( label, b ) ) {
                    value.x = b ? 1.0f : 0.0f;
                    return true;
                }

                return false;
            }

            case V::eInt:
            case V::eFloat:
                return ImGui::DragFloat( label, &value.x, type == V::eInt ? 1.0f : .01f );
            case V::eFloat2:
                return ImGui::DragFloat2( label, &value.x, .01f );
            case V::eFloat3:
                return ImGui::DragFloat3( label, &value.x, .01f );
            case V::eFloat4:
                return ImGui::DragFloat4( label, &value.x, .01f );
            case V::eColor3:
            case V::eColor4: {
                // Inline controls belong to the node; the picker popup must
                // run outside the node-editor canvas's input/coordinate scope.
                ImGui::PushID( label );
                const bool alpha{ type == V::eColor4 };
                const float swatch{ ImGui::GetFrameHeight() };
                const float width{ ImGui::CalcItemWidth() };
                ImGui::SetNextItemWidth( eastl::max( 1.0f, width - swatch - ImGui::GetStyle().ItemSpacing.x ) );
                const auto flags{ ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoPicker |
                                  ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_NoOptions };
                bool changed{ alpha ? ImGui::ColorEdit4( "##Components", &value.x, flags ) : ImGui::ColorEdit3( "##Components", &value.x, flags ) };
                ImGui::SameLine();
                // Native ColorButton tooltips and pickers inherit the canvas transform.
                // Defer the popup to the ordinary ImGui scope after ed::End().
                openColor = ImGui::ColorButton( "##Swatch",
                    ImVec4{ value.x, value.y, value.z, alpha ? value.w : 1.0f },
                    ImGuiColorEditFlags_NoTooltip | ( alpha ? ImGuiColorEditFlags_None : ImGuiColorEditFlags_NoAlpha ),
                    ImVec2{ swatch, swatch } );
                ImGui::PopID();
                return changed;
            }

            default:
                return false;
        }
    }


    auto MaterialGraphEditor::Reset() -> void {
        mFeatures.clear();
        mColorPropertyPath.clear();
        mContext.Reset();
        mRestoreLayout = true;
        mRenamingNode = {};
        mTextures.clear();
        mNodeSearch.Reset();
        mColorNode = material::kInvalidNodeID;
        mColorPin = material::kInvalidPinID;
        mOpenColorPopup = false;
    }

    auto MaterialGraphEditor::DrawColorPopup( material::MaterialGraph& graph ) -> bool {
        if ( mOpenColorPopup ) {
            ImGui::OpenPopup( "Material color" );
            mOpenColorPopup = false;
        }
        bool changed{};
        if ( ImGui::BeginPopup( "Material color" ) ) {
            auto* node{ graph.FindNode( mColorNode ) };
            auto* pin{ graph.FindPin( mColorPin ) };
            if ( !node || ( mColorPin != material::kInvalidPinID && !pin ) ) {
                ImGui::CloseCurrentPopup();
            }
            else if ( !mColorPropertyPath.empty() ) {
                const auto found{ mFeatures.find( node->mID ) };
                YAML::Node selected{};
                bool valid{ found != mFeatures.end() };
                if ( valid ) {
                    selected.reset( found->second.mValues );
                    for ( const auto& part: mColorPropertyPath ) {
                        if ( selected.IsSequence() ) {
                            const auto index{ std::stoull( part.c_str() ) };
                            if ( index >= selected.size() ) {
                                valid = false;
                                break;
                            }
                            selected.reset( selected[index] );
                        }
                        else if ( selected.IsMap() && selected[part.c_str()] ) {
                            selected.reset( selected[part.c_str()] );
                        }
                        else {
                            valid = false;
                            break;
                        }
                    }
                }
                if ( !valid || !selected.IsSequence() || ( selected.size() != 3 && selected.size() != 4 ) ) {
                    ImGui::CloseCurrentPopup();
                }
                else {
                    core::float4 color{};
                    for ( core::usize channel{}; channel < selected.size(); ++channel ) {
                        color[channel] = selected[channel].as<float>();
                    }
                    ImGui::SetNextItemWidth( 280.0f );
                    changed = selected.size() == 4 ?
                        ImGui::ColorPicker4( "##Color", &color.x, ImGuiColorEditFlags_Float ) :
                        ImGui::ColorPicker3( "##Color", &color.x, ImGuiColorEditFlags_Float );
                    if ( changed ) {
                        for ( core::usize channel{}; channel < selected.size(); ++channel ) {
                            selected[channel] = color[channel];
                        }
                        node->mProperties = YAML::Dump( found->second.mValues ).c_str();
                        found->second.mSource = node->mProperties;
                    }
                }
            }
            else {
                auto& value{ pin ? pin->mValue : node->mValue };
                const auto type{ pin ? pin->mType : node->mOutputs.front().mType };
                ImGui::SetNextItemWidth( 280.0f );
                changed = type == material::MaterialValueType::eColor4 ?
                    ImGui::ColorPicker4( "##Color", &value.x, ImGuiColorEditFlags_Float ) :
                    ImGui::ColorPicker3( "##Color", &value.x, ImGuiColorEditFlags_Float );
            }
            ImGui::EndPopup();
        }
        return changed;
    }

    auto MaterialGraphEditor::DrawNodeSearch( material::MaterialGraph& graph ) -> bool {
        if ( !mNodeSearch.Begin( "Material nodes" ) ) {
            return false;
        }
        // Match Blender/Blueprint wire-drop menus: enumerate compatible socket
        // signatures without mutating the live graph while browsing.
        // https://dev.epicgames.com/documentation/unreal-engine/nodes-in-unreal-engine
        using N = material::MaterialNodeType;
        using V = material::MaterialValueType;
        const auto originID{ mNodeSearch.GetOriginPin() };
        const auto* origin{ originID ? graph.FindPin( originID ) : nullptr };
        bool changed{};
        bool found{};
        const auto candidate{ [&]( N type, V valueType, core::cstr typeLabel, const material::MaterialNode* feature = nullptr ) {
            if ( changed ) {
                return;
            }
            eastl::unique_ptr<material::MaterialGraph> prototype{};
            switch ( graph.GetDomain() ) {
                case material::MaterialGraphDomain::eSurface:
                    prototype = eastl::make_unique<material::SurfaceMaterialGraph>();
                    break;
                case material::MaterialGraphDomain::eParticle:
                    prototype = eastl::make_unique<material::ParticleMaterialGraph>();
                    break;
                case material::MaterialGraphDomain::ePostProcess:
                    prototype = eastl::make_unique<material::PostprocessMaterialGraph>();
                    break;
                default:
                    prototype = eastl::make_unique<material::AppearanceMaterialGraph>( graph.GetDomain() );
                    break;
            }
            if ( type == graph.GetRules().mRequiredOutputNode && eastl::any_of( graph.GetNodes().begin(), graph.GetNodes().end(), [type]( const auto& node ) {
                return node.mType == type;
            } ) ) {
                return;
            }
            const auto prototypeID{ prototype->AddNode( type, valueType ) };
            const auto* node{ prototype->FindNode( prototypeID ) };
            if ( !node ) {
                return;
            }
            core::usize socket{};
            if ( origin ) {
                const auto& pins{ origin->mDirection == material::PinDirection::eOutput ? node->mInputs : node->mOutputs };
                const auto match{ eastl::find_if( pins.begin(), pins.end(), [&]( const auto& pin ) {
                    return origin->mDirection == material::PinDirection::eOutput ?
                        material::MaterialGraph::CanConnect( origin->mType, pin.mType ) :
                        material::MaterialGraph::CanConnect( pin.mType, origin->mType );
                } ) };
                if ( match == pins.end() ) {
                    return;
                }
                socket = core::as<core::usize>( match - pins.begin() );
            }
            const auto label{ feature ? feature->mName : typeLabel ? string::Format( "{} ({})", node->mName, typeLabel ) : node->mName };
            if ( !mNodeSearch.IsMatch( label.c_str() ) ) {
                return;
            }
            found = true;
            if ( ImGui::Selectable( label.c_str() ) ) {
                const eastl::string featureProperties{ feature ? feature->mProperties : "{}" };
                const auto id{ graph.AddNode( type, valueType ) };
                auto* added{ graph.FindNode( id ) };
                if ( !added ) {
                    return;
                }
                if ( type == N::eMaterialFeature || type == N::eBuiltInMaterial ) {
                    added->mName = label;
                    added->mProperties = featureProperties;
                }
                const auto position{ mNodeSearch.GetPosition() };
                added->mPosition = { position.x, position.y };
                ed::SetNodePosition( id * 8 + 1, position );
                // AddNode may reallocate nodes. Resolve the retained pin ID again.
                if ( const auto* source{ graph.FindPin( originID ) } ) {
                    const bool output{ source->mDirection == material::PinDirection::eOutput };
                    const auto target{ output ? added->mInputs[socket].mID : added->mOutputs[socket].mID };
                    graph.Connect( output ? originID : target, output ? target : originID );
                }
                changed = true;
                ImGui::CloseCurrentPopup();
            }
        } };
        material::AppearanceMaterialGraph catalogue{ graph.GetDomain() };
        for ( const auto& node: graph.GetNodes() ) {
            if ( node.mType == N::eBuiltInMaterial && !node.mProperties.empty() ) {
                const auto defaults{ YAML::Load( node.mProperties.c_str() ) };
                catalogue.InitializeFromMaterial( defaults, defaults, true );
                break;
            }
        }
        for ( const auto type: graph.GetRules().mAllowedNodes ) {
            if ( type == N::eMaterialFeature || type == N::eBuiltInMaterial ) {
                for ( const auto& feature: catalogue.GetNodes() ) {
                    if ( feature.mType == type ) {
                        candidate( type, V::eUnknown, nullptr, &feature );
                    }
                }
            }
            else if ( type == N::eReroute ) {
                candidate( type, origin ? origin->mType : V::eFloat, nullptr );
            }
            else if ( ( type >= N::eAdd && type <= N::eLerp ) || type == N::eTexture2D || type == N::eTextureCube ) {
                candidate( type, V::eFloat, "Float" );
                candidate( type, V::eFloat2, "Vector2" );
                candidate( type, V::eFloat3, "Vector3" );
                candidate( type, V::eFloat4, "Vector4" );
                candidate( type, V::eColor3, "Color" );
                candidate( type, V::eColor4, "Color / alpha" );
            }
            else {
                candidate( type, V::eUnknown, nullptr );
            }
            if ( changed ) {
                break;
            }
        }
        if ( !found ) {
            ImGui::TextDisabled( "No compatible nodes." );
        }
        mNodeSearch.End();
        return changed;
    }

    auto MaterialGraphEditor::DrawToolbar( material::MaterialGraph& graph ) -> bool {
        imgui::NodeEditorScope scope{ mContext };
        bool changed{};
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "material_graph_editor_add_node", "Add node" ).c_str() ) ) {
            mNodeSearch.Open( 0, ed::ScreenToCanvas( ImGui::GetMousePos() ) );
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "material_graph_editor_comment_group", "Comment / group" ).c_str() ) ) {
            auto point{ ed::ScreenToCanvas( ImGui::GetMousePos() ) };
            ImVec2 size{ 400, 240 };
            eastl::vector<ed::NodeId> selected( ed::GetSelectedObjectCount() );
            const auto count{ ed::GetSelectedNodes( selected.data(), static_cast<int>( selected.size() ) ) };

            if ( count > 0 ) {
                ImVec2 minimum{ FLT_MAX, FLT_MAX }, maximum{ -FLT_MAX, -FLT_MAX };

                for ( int i{}; i < count; ++i ) {
                    const auto position{ ed::GetNodePosition( selected[i] ) };
                    const auto extent{ ed::GetNodeSize( selected[i] ) };
                    minimum.x = eastl::min( minimum.x, position.x );
                    minimum.y = eastl::min( minimum.y, position.y );
                    maximum.x = eastl::max( maximum.x, position.x + extent.x );
                    maximum.y = eastl::max( maximum.y, position.y + extent.y );
                }

                point = { minimum.x - 30, minimum.y - 70 };
                size = { maximum.x - minimum.x + 60, maximum.y - minimum.y + 80 };
            }

            const auto id{ graph.AddComment( "Group", { point.x, point.y } ) };
            graph.GetComments().back().mSize = { size.x, size.y };
            ed::SetNodePosition( id * 8 + 1, point );
            ed::SetGroupSize( id * 8 + 1, size );
            changed = true;
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "material_graph_editor_frame_all", "Frame all" ).c_str() ) ) {
            ed::NavigateToContent();
        }

        return changed;
    }

    static auto PropertyLabel( const std::string& key ) -> eastl::string {
        if ( key == "Used" ) {
            return "Use texture";
        }
        if ( key == "TexturePath" ) {
            return "Image";
        }
        eastl::string label{};
        for ( core::usize index{}; index < key.size(); ++index ) {
            if ( index && key[index] >= 'A' && key[index] <= 'Z' && key[index - 1] >= 'a' && key[index - 1] <= 'z' ) {
                label += ' ';
            }
            label += key[index];
        }
        return label;
    }

    static auto IntegerProperty( const std::string& key ) -> bool {
        constexpr core::cstr names[]{ "Mode", "Type", "Map", "Face", "Source", "Operation", "Stage", "Category",
            "Workflow", "AlphaMode", "ShadingModel", "DensityModel", "CloudForm", "CloudSeed", "Seed", "Octaves",
            "CloudFormationCount", "Steps", "PressureIterations", "Resolution", "SampleCount", "Channel", "Space",
            "Interpolation", "StopCount", "Count", "CellBands", "Samples", "ModelVersion", "SliceLayout", "Distribution", "Model" };
        return key.ends_with( "TextureSet" ) || key.ends_with( "UVSet" ) || key.ends_with( "Set" ) ||
            eastl::any_of( std::begin( names ), std::end( names ), [&]( core::cstr name ) {
                return key == name;
            } );
    }

    static auto DrawNativeProperty( const std::string& key, YAML::Node value,
        eastl::vector<eastl::string>& colorRequest, const eastl::vector<eastl::string>& parentPath,
        bool showHeader = true, bool defaultOpen = true, bool* editingImage = nullptr ) -> bool {
        auto path{ parentPath };
        path.emplace_back( key.c_str() );
        bool changed{};
        const auto label{ PropertyLabel( key ) };
        ImGui::PushID( key.c_str() );
        if ( value.IsMap() ) {
            if ( !showHeader || ImGui::CollapsingHeader( label.c_str(), defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None ) ) {
                for ( auto property: value ) {
                    const auto name{ property.first.as<std::string>() };
                    if ( name == "Map" || name == "Face" || name == "ModelVersion" ||
                        ( name == "Present" && value["TexturePath"] ) ||
                        ( name == "Type" && value["Offset"] && value["Scale"] && value["Rotation"] ) ) {
                        continue;
                    }
                    const bool edited{ DrawNativeProperty( name, property.second, colorRequest, path, true, true, editingImage ) };
                    changed |= edited;
                    if ( edited && name == "TexturePath" && !property.second.as<std::string>().empty() && value["Present"] ) {
                        value["Present"] = true;
                        if ( value["Used"] ) {
                            value["Used"] = true;
                        }
                    }
                }
                if ( value["TexturePath"] && value["Present"].as<bool>( false ) && ImGui::SmallButton( "Clear image" ) ) {
                    value["TexturePath"] = "";
                    value["Present"] = false;
                    if ( value["Used"] ) {
                        value["Used"] = false;
                    }
                    changed = true;
                }
            }
        }
        else if ( value.IsSequence() ) {
            const bool vector{ value.size() >= 2 && value.size() <= 4 &&
                eastl::all_of( value.begin(), value.end(), []( const auto& item ) {
                    float number{};
                    return item.IsScalar() && YAML::convert<float>::decode( item, number );
                } ) };
            if ( vector ) {
                core::float4 components{};
                for ( core::usize index{}; index < value.size(); ++index ) {
                    components[index] = value[index].as<float>();
                }
                const bool color{ value.size() >= 3 && ( key.find( "Color" ) != std::string::npos ||
                    key == "Tint" || key == "EmissiveFactor" || key == "DiffuseFactor" ) };
                if ( color ) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted( label.c_str() );
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth( -1.0f );
                    bool openColor{};
                    changed = EditValue( "##Value", value.size() == 4 ? MaterialValueType::eColor4 : MaterialValueType::eColor3,
                        components, openColor );
                    if ( openColor ) {
                        colorRequest = path;
                    }
                }
                else {
                    changed = DrawFloatVectorProperty( label, &components.x, core::as<core::u32>( value.size() ) );
                }
                if ( changed ) {
                    for ( core::usize index{}; index < value.size(); ++index ) {
                        value[index] = components[index];
                    }
                }
            }
            else if ( !showHeader || ImGui::CollapsingHeader( label.c_str(), defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None ) ) {
                core::usize remove{ value.size() };
                for ( core::usize index{}; index < value.size(); ++index ) {
                    changed |= DrawNativeProperty( std::to_string( index ), value[index], colorRequest, path,
                        value.size() != 1, key != "TextureTransforms" && key != "Images", editingImage );
                    if ( key == "Stops" && value.size() > 2 ) {
                        ImGui::PushID( core::as<int>( index ) );
                        if ( ImGui::SmallButton( "Remove stop" ) ) {
                            remove = index;
                        }
                        ImGui::PopID();
                    }
                }
                if ( remove < value.size() ) {
                    value.remove( remove );
                    changed = true;
                }
                if ( key == "Stops" && value.size() < material::kColorGradientStops && ImGui::Button( "Add stop" ) ) {
                    value.push_back( YAML::Clone( value[value.size() - 1] ) );
                    changed = true;
                }
            }
        }
        else if ( value.IsScalar() ) {
            const auto text{ value.as<std::string>() };
            if ( text == "true" || text == "false" ) {
                bool enabled{ value.as<bool>() };
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( label.c_str() );
                ImGui::SameLine();
                changed = imgui::CheckBox( "##Value", enabled );
                if ( changed ) {
                    value = enabled;
                }
            }
            else if ( key == "DoubleSided" || key == "Bloom" ) {
                bool enabled{ value.as<core::i32>() != 0 };
                ImGui::TextUnformatted( label.c_str() );
                ImGui::SameLine();
                changed = imgui::CheckBox( "##Value", enabled );
                if ( changed ) {
                    value = enabled ? 1 : 0;
                }
            }
            else if ( IntegerProperty( key ) ) {
                // Native enum/count/seed fields remain integers, including all 32 seed bits.
                core::i64 number{ value.as<core::i64>() };
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( label.c_str() );
                ImGui::SameLine();
                ImGui::SetNextItemWidth( -1.0f );
                changed = ImGui::InputScalar( "##Value", ImGuiDataType_S64, &number );
                if ( changed ) {
                    value = number;
                }
            }
            else {
                float number{};
                if ( YAML::convert<float>::decode( value, number ) ) {
                    changed = DrawFloatProperty( label, &number );
                    if ( changed ) {
                        value = number;
                    }
                }
                else {
                    eastl::string edited{ text.c_str() };
                    ImGui::TextUnformatted( label.c_str() );
                    ImGui::SetNextItemWidth( -1 );
                    changed = EditString( "##Value", edited );
                    if ( editingImage && key == "TexturePath" && ImGui::IsItemActive() ) {
                        *editingImage = true;
                    }
                    if ( key == "TexturePath" || key == "Asset" ) {
                        if ( ImGui::Button( "Choose asset..." ) ) {
                            const auto path{ filesystem::OpenFileDialog( { { "Asset", "*" } } ) };
                            if ( !path.IsEmpty() ) {
                                edited = path.GetC_Str();
                                changed = true;
                            }
                        }
                    }
                    if ( changed ) {
                        value = edited.c_str();
                    }
                }
            }
        }
        ImGui::PopID();
        return changed;
    }

    static auto GetResidentPreviewImage( const material::IMaterial* owner, const YAML::Node& image,
        const filesystem::Path& path ) -> renderer::rhi::TextureHandle {
        filesystem::Path source{};
        renderer::rhi::TextureHandle texture{};
        if ( const auto* surface{ dynamic_cast<const material::SurfaceMaterial*>( owner ) }; surface && image["Map"] ) {
            const auto map{ image["Map"].as<core::i32>() };
            if ( map < 0 || map >= core::as<core::i32>( material::MapType::eCount ) ) {
                return {};
            }
            const auto type{ core::as<material::MapType>( map ) };
            source = surface->GetTexturePath( type );
            texture = surface->GetTexture( type );
        }
        else if ( const auto* particle{ dynamic_cast<const material::ParticleMaterial*>( owner ) } ) {
            source = particle->GetTexturePath();
            texture = particle->GetTexture();
        }
        else if ( const auto* sky{ dynamic_cast<const material::SkyboxMaterial*>( owner ) }; sky && image["Face"] ) {
            const auto face{ image["Face"].as<core::i32>() };
            if ( face < -1 || face >= 6 ) {
                return {};
            }
            const auto handle{ face == -1 ? sky->GetEquirectangularAsset() : sky->GetFaceAsset( core::as<material::SkyboxFace>( face ) ) };
            source = handle.GetRef().GetPath();
            texture = face == -1 ? sky->GetEquirectangular() : sky->GetFace( core::as<material::SkyboxFace>( face ) );
        }
        // A newly selected path may not have been applied to the material yet.
        // Never display the old binding as the preview of a different image.
        return source == path ? texture : renderer::rhi::TextureHandle{};
    }

    auto MaterialGraphEditor::DrawTexturePreview( material::NodeID node, eastl::string_view binding,
        const filesystem::Path& path, renderer::rhi::TextureHandle resident, bool committed ) -> void {
        const eastl::string key{ binding };
        if ( path.IsEmpty() && !resident ) {
            if ( const auto found{ mTextures.find( node ) }; found != mTextures.end() ) {
                found->second.erase( key );
            }
            return;
        }
        auto& previews{ mTextures[node] };
        auto [found, inserted]{ previews.try_emplace( key ) };
        auto& preview{ found->second };
        if ( inserted || preview.mPath != path ) {
            preview = TexturePreview{ .mPath = path };
        }
        if ( resident ) {
            // Embedded/imported images already belong to the material. The editor
            // borrows that resident resource rather than creating another upload.
            preview.mRequest = {};
            preview.mError.clear();
        }
        else if ( preview.mRequest && preview.mRequest.GetState() == asset::AssetState::eUnloaded ) {
            // A watcher can retire the registry entry while the path stays the same.
            preview.mRequest = {};
            preview.mError.clear();
        }
        if ( !resident && committed && !preview.mRequest && preview.mError.empty() ) {
            try {
                std::error_code error{};
                if ( !std::filesystem::is_regular_file( path.GetPathTyped<std::filesystem::path>(), error ) ) {
                    preview.mError = MKT_LOC( "material_graph_editor_select_an_existing_image_file" ).c_str();
                }
                else {
                    preview.mRequest = asset::AssetRegistryService::Get()->Request<asset::Texture>(
                        asset::TextureLoadDescription{ .mPath = path, .mPriority = asset::LoadPriority::eBackground } );
                }
            }
            catch ( const std::exception& error ) {
                preview.mError = error.what();
            }
        }
        if ( !resident ) {
            if ( const auto asset{ preview.mRequest.GetIfReady() } ) {
                resident = asset->GetResource();
            }
        }
        constexpr float previewExtent{ 150.0f };
        const float start{ ImGui::GetCursorPosY() };
        if ( resident && resident->GetDimension() == renderer::rhi::TextureDimension::eTexture2D ) {
            const float ratio{ core::as<float>( resident->GetWidth() ) / glm::max( 1u, resident->GetHeight() ) };
            const ImVec2 size{ ratio >= 1.0f ? previewExtent : previewExtent * ratio,
                ratio >= 1.0f ? previewExtent / ratio : previewExtent };
            ImGui::Image( imgui::ImGuiService::Get()->GetTextureID( resident ), size );
        }
        else {
            if ( preview.mError.empty() ) {
                preview.mError = preview.mRequest.GetError();
            }
            ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + ImGui::CalcItemWidth() );
            if ( resident ) {
                ImGui::TextDisabled( "Preview requires a 2D image." );
            }
            else if ( !committed ) {
                ImGui::TextDisabled( "Finish editing the image path to load its preview." );
            }
            else if ( preview.mError.empty() ) {
                ImGui::TextDisabled( MKT_LOC( "material_graph_editor_loading_image" ).c_str() );
            }
            else {
                ImGui::TextColored( { 1.0f, .4f, .36f, 1 }, "%s", MKT_LOC( "material_graph_editor_image_unavailable" ).c_str() );
                ImGui::TextWrapped( "%s", preview.mError.c_str() );
            }
            ImGui::PopTextWrapPos();
            if ( !preview.mError.empty() && ImGui::SmallButton( imgui::widget::LocalizedLabel( "material_graph_editor_retry_image", "Retry image" ).c_str() ) ) {
                preview.mRequest = {};
                preview.mError.clear();
            }
        }
        // Reserve the same space during async loading so a completed thumbnail
        // does not suddenly enlarge the node and overlap its neighbours.
        const float used{ ImGui::GetCursorPosY() - start };
        if ( used < previewExtent ) {
            ImGui::Dummy( { previewExtent, previewExtent - used } );
        }
    }

    auto MaterialGraphEditor::DrawFeatureTexturePreviews( material::NodeID node, const YAML::Node& values,
        const eastl::string& binding, const material::IMaterial* owner, bool committed ) -> void {
        if ( values.IsMap() ) {
            if ( const auto image{ values["TexturePath"] } ) {
                const filesystem::Path path{ image.as<std::string>().c_str() };
                const bool present{ values["Present"].as<bool>( !path.IsEmpty() ) };
                const auto resident{ present ? GetResidentPreviewImage( owner, values, path ) : renderer::rhi::TextureHandle{} };
                DrawTexturePreview( node, binding, present ? path : filesystem::Path{}, resident, committed );
                if ( present && path.IsEmpty() && !resident ) {
                    ImGui::TextDisabled( "Embedded image is not ready for preview." );
                }
                return;
            }
            for ( const auto& property: values ) {
                const auto name{ property.first.as<std::string>() };
                DrawFeatureTexturePreviews( node, property.second, binding + "/" + name.c_str(), owner, committed );
            }
        }
        else if ( values.IsSequence() ) {
            for ( core::usize index{}; index < values.size(); ++index ) {
                DrawFeatureTexturePreviews( node, values[index], string::Format( "{}/{}", binding, index ), owner, committed );
            }
        }
    }

    auto MaterialGraphEditor::DrawFeatureParameters( material::MaterialNode& node, const material::IMaterial* owner ) -> bool {
        auto& parameters{ mFeatures[node.mID] };
        if ( parameters.mSource != node.mProperties ) {
            parameters.mValues = YAML::Load( node.mProperties.c_str() );
            parameters.mSource = node.mProperties;
        }
        bool changed{};
        eastl::vector<eastl::string> colorRequest{};
        bool editingImage{};
        // A fixed-width table gives each inline property a local work rectangle.
        // Full-width headers and path inputs must not expand to the canvas edge.
        if ( ImGui::BeginTable( "##FeatureParameters", 1,
                 ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings, { kMaterialFeatureWidth, 0 } ) ) {
            ImGui::TableSetupColumn( "Parameters", ImGuiTableColumnFlags_WidthFixed, kMaterialFeatureWidth );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            for ( auto property: parameters.mValues ) {
                changed |= DrawNativeProperty( property.first.as<std::string>(), property.second, colorRequest, {}, false, true, &editingImage );
            }
            DrawFeatureTexturePreviews( node.mID, parameters.mValues, "feature", owner, !editingImage );
            ImGui::EndTable();
        }
        if ( changed ) {
            node.mProperties = YAML::Dump( parameters.mValues ).c_str();
            parameters.mSource = node.mProperties;
        }
        if ( !colorRequest.empty() ) {
            mColorNode = node.mID;
            mColorPin = material::kInvalidPinID;
            mColorPropertyPath = eastl::move( colorRequest );
            mOpenColorPopup = true;
        }
        return changed;
    }

    static auto HasGeneratedFeatureLayout( const material::MaterialGraph& graph ) -> bool {
        if ( !graph.GetComments().empty() ) {
            return false;
        }
        // Recognize only the old reconstruction grid. Do not rearrange a saved,
        // manually positioned graph when its inline controls become larger.
        constexpr core::usize rowsPerColumn{ 8 };
        constexpr float columnWidth{ 360.0f };
        constexpr float rowHeight{ 180.0f };
        core::usize features{};
        const material::MaterialNode* source{};
        const material::MaterialNode* output{};
        for ( const auto& node: graph.GetNodes() ) {
            if ( node.mType == material::MaterialNodeType::eMaterialFeature ) {
                const core::float2 expected{ core::as<float>( features / rowsPerColumn ) * columnWidth,
                    core::as<float>( features % rowsPerColumn ) * rowHeight };
                if ( node.mPosition != expected ) {
                    return false;
                }
                ++features;
            }
            else if ( node.mType == material::MaterialNodeType::eBuiltInMaterial && !source ) {
                source = &node;
            }
            else if ( node.mType == graph.GetRules().mRequiredOutputNode && !output ) {
                output = &node;
            }
            else {
                return false;
            }
        }
        const float sourceX{ core::as<float>( ( features + rowsPerColumn - 1 ) / rowsPerColumn ) * columnWidth };
        return features && source && output && source->mPosition == core::float2{ sourceX, 60.0f } &&
            output->mPosition == core::float2{ sourceX + columnWidth, 60.0f };
    }

    static auto ArrangeFeatureNodes( material::MaterialGraph& graph ) -> void {
        constexpr core::usize rowsPerColumn{ 8 };
        constexpr float nodeSpacing{ 48.0f };
        constexpr float columnSpacing{ 96.0f };
        core::usize count{};
        float x{};
        float y{};
        float columnWidth{};
        float maximumHeight{};
        const auto place{ [&]( material::MaterialNode& node, core::float2 position ) {
            node.mPosition = position;
            ed::SetNodePosition( node.mID * 8 + 1, { position.x, position.y } );
        } };
        for ( auto& node: graph.GetNodes() ) {
            if ( node.mType != material::MaterialNodeType::eMaterialFeature ) {
                continue;
            }
            if ( count && count % rowsPerColumn == 0 ) {
                x += columnWidth + columnSpacing;
                y = 0.0f;
                columnWidth = 0.0f;
            }
            const auto size{ ed::GetNodeSize( node.mID * 8 + 1 ) };
            place( node, { x, y } );
            y += size.y + nodeSpacing;
            columnWidth = glm::max( columnWidth, size.x );
            maximumHeight = glm::max( maximumHeight, y );
            ++count;
        }
        x += columnWidth + columnSpacing;
        const float sourceY{ maximumHeight * .5f };
        for ( auto& node: graph.GetNodes() ) {
            if ( node.mType == material::MaterialNodeType::eBuiltInMaterial ) {
                place( node, { x, sourceY } );
                x += ed::GetNodeSize( node.mID * 8 + 1 ).x + columnSpacing;
            }
        }
        for ( auto& node: graph.GetNodes() ) {
            if ( node.mType == graph.GetRules().mRequiredOutputNode ) {
                place( node, { x, sourceY } );
            }
        }
    }

    auto MaterialGraphEditor::Render( material::MaterialGraph& graph, core::cstr surfaceLabel, const material::IMaterial* owner ) -> bool {
        bool changed{};

        if ( graph.GetNodes().empty() ) {
            graph.InitializeDefault();
            changed = true;
        }

        const bool arrangeFeatures{ mRestoreLayout && HasGeneratedFeatureLayout( graph ) };
        imgui::NodeEditorScope scope{ mContext };
        const auto previousStyle{ ed::GetStyle() };
        imgui::ApplyBlueprintStyle();

        ImGui::TextDisabled( "Drag a pin into empty space to add a compatible node. Right-click for all nodes." );

        ed::Begin( "Material authoring" );

        for ( auto& comment: graph.GetComments() ) {
            const ed::NodeId id{ comment.mID * 8 + 1 };

            if ( mRestoreLayout ) {
                ed::SetNodePosition( id, { comment.mPosition.x, comment.mPosition.y } );
                ed::SetGroupSize( id, { comment.mSize.x, comment.mSize.y } );
            }

            ed::BeginNode( id );
            ImGui::PushID( static_cast<core::i32>( comment.mID ) );
            ImGui::SetNextItemWidth( 220 );
            changed |= EditString( "##Group name", comment.mName );
            ed::Group( { comment.mSize.x, comment.mSize.y } );
            const auto groupSize{ ImGui::GetItemRectSize() };
            const core::float2 storedSize{ groupSize.x, groupSize.y };
            changed |= !mRestoreLayout && comment.mSize != storedSize;
            comment.mSize = storedSize;
            ImGui::PopID();
            ed::EndNode();
            const auto position{ ed::GetNodePosition( id ) };

            if ( !mRestoreLayout && ( comment.mPosition.x != position.x || comment.mPosition.y != position.y ) ) {
                changed = true;
            }

            comment.mPosition = { position.x, position.y };
        }

        for ( auto& node: graph.GetNodes() ) {
            const ed::NodeId id{ node.mID * 8 + 1 };

            if ( mRestoreLayout ) {
                ed::SetNodePosition( id, { node.mPosition.x, node.mPosition.y } );
            }

            const auto previewState{ mTextures.find( node.mID ) };
            const bool hasError{ previewState != mTextures.end() &&
                eastl::any_of( previewState->second.begin(), previewState->second.end(), []( const auto& entry ) {
                    return !entry.second.mError.empty();
                } ) };
            ed::PushStyleColor( ed::StyleColor_NodeBg, { .20f, .20f, .21f, 1 } );
            ed::PushStyleColor( ed::StyleColor_NodeBorder, hasError ? ImVec4{ .85f, .25f, .23f, 1 } : ImVec4{ .30f, .32f, .35f, 1 } );
            ed::PushStyleVar( ed::StyleVar_NodeRounding, 10.0f );
            ed::PushStyleVar( ed::StyleVar_NodePadding, ImVec4{ 12, 8, 12, 10 } );
            ed::PushStyleVar( ed::StyleVar_NodeBorderWidth, hasError ? 2.0f : 1.0f );
            ed::BeginNode( id );
            ImGui::PushID( static_cast<core::i32>( node.mID ) );
            const float nodeWidth{ node.mType == material::MaterialNodeType::eMaterialFeature ? kMaterialFeatureWidth : 210.0f };
            ImGui::PushItemWidth( nodeWidth );
            const auto headerStart{ ImGui::GetCursorScreenPos() };
            const auto typeName{ material::MaterialGraph::GetNodeName( node.mType ) };
            const auto title{ node.mType == material::MaterialNodeType::eStandardSurface && surfaceLabel ? surfaceLabel : typeName };

            if ( mRenamingNode == node.mID ) {
                changed |= EditString( "##Node name", node.mName );

                if ( ImGui::IsItemDeactivated() || ImGui::IsKeyPressed( ImGuiKey_Enter ) ) {
                    mRenamingNode = {};
                }
            }
            else {
                ImGui::TextUnformatted( node.mName == typeName ? title : node.mName.c_str() );

                if ( ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                    mRenamingNode = node.mID;
                }
            }

            ImGui::Dummy( { nodeWidth, 6 } );

            if ( node.mType == material::MaterialNodeType::eMaterialFeature ) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( "Apply overrides" );
                ImGui::SameLine();
                changed |= imgui::CheckBox( "##Enabled", node.mBooleanValue );
                changed |= DrawFeatureParameters( node, owner );
            }
            else if ( node.mType == material::MaterialNodeType::eBuiltInMaterial ) {
                ImGui::TextDisabled( "Material settings" );
            }
            else if ( node.mType == material::MaterialNodeType::eInt ) {
                changed |= ImGui::InputInt( imgui::widget::LocalizedLabel( "material_graph_editor_value", "Value" ).c_str(), &node.mIntegerValue );
            }
            else if ( node.mType == material::MaterialNodeType::eBool ) {
                changed |= imgui::CheckBox( imgui::widget::LocalizedLabel( "material_graph_editor_value", "Value" ).c_str(), node.mBooleanValue );
            }
            else if ( node.mType >= material::MaterialNodeType::eFloat && node.mType <= material::MaterialNodeType::eColor4 ) {
                bool openColor{};
                changed |= EditValue( MKT_LOC( "material_graph_editor_value" ).c_str(), node.mOutputs.front().mType, node.mValue, openColor );
                if ( openColor ) {
                    mColorPropertyPath.clear();
                    mColorNode = node.mID;
                    mColorPin = material::kInvalidPinID;
                    mOpenColorPopup = true;
                }
            }

            if ( node.mType == material::MaterialNodeType::eTexture2D || node.mType == material::MaterialNodeType::eTextureCube ) {
                if ( EditString( MKT_LOC( "material_graph_editor_image_path" ).c_str(), node.mTexturePath ) ) {
                    mTextures.erase( node.mID );
                    changed = true;
                }

                const bool editingPath{ ImGui::IsItemActive() };
                if ( ImGui::BeginDragDropTarget() ) {
                    if ( const auto* payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                        if ( payload->DataSize > 0 && static_cast<const char*>( payload->Data )[payload->DataSize - 1] == '\0' ) {
                            node.mTexturePath = static_cast<const char*>( payload->Data );
                            mTextures.erase( node.mID );
                            changed = true;
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                if ( ImGui::SmallButton( "Choose image..." ) ) {
                    const auto path{ filesystem::OpenFileDialog( { { "Texture image", "png,jpg,jpeg,tga,bmp,hdr,exr,ktx,ktx2,dds" } } ) };
                    if ( !path.IsEmpty() ) {
                        node.mTexturePath = path.GetC_Str();
                        mTextures.erase( node.mID );
                        changed = true;
                    }
                }
                if ( node.mType == material::MaterialNodeType::eTextureCube ) {
                    ImGui::TextDisabled( "Samples a cubemap using the direction input." );
                }

                if ( node.mType == material::MaterialNodeType::eTexture2D ) {
                    DrawTexturePreview( node.mID, "image", filesystem::Path{ node.mTexturePath }, {}, !editingPath );
                }
            }
            // Measure once per node so every row uses the same label/value
            // columns. Reserve them even when a connection hides its editor.
            const auto& style{ ImGui::GetStyle() };
            const core::f32 iconWidth{ ImGui::GetTextLineHeight() + 4.0f };
            core::f32 labelWidth{};
            core::f32 valueWidth{};
            core::f32 outputWidth{};

            for ( const auto& pin: node.mInputs ) {
                labelWidth = eastl::max( labelWidth, ImGui::CalcTextSize( PinLabel( pin ).c_str() ).x );

                if ( !pin.mRequired && pin.mType != material::MaterialValueType::eSettings ) {
                    valueWidth = eastl::max( valueWidth, ValueWidth( pin.mType ) );
                }
            }

            for ( const auto& pin: node.mOutputs ) {
                outputWidth = eastl::max( outputWidth, ImGui::CalcTextSize( PinLabel( pin ).c_str() ).x + iconWidth + style.ItemSpacing.x );
            }

            const core::f32 inputX{ ImGui::GetCursorPosX() };
            const core::f32 valueX{ inputX + iconWidth + style.ItemSpacing.x + labelWidth + style.ItemSpacing.x };
            const core::f32 inputWidth{ node.mInputs.empty() ? 0.0f : valueX - inputX + valueWidth };
            ImGui::BeginGroup();

            for ( auto& pin: node.mInputs ) {
                const bool connected{ eastl::any_of( graph.GetLinks().begin(), graph.GetLinks().end(), [&]( const auto& l ) {
                    return l.mDestination == pin.mID;
                } ) };
                Pin( pin, connected );

                if ( !connected && !pin.mRequired && pin.mType != material::MaterialValueType::eSettings ) {
                    // SameLine offsets include the current group offset; valueX is
                    // already window-local. Set it explicitly to avoid movement-dependent widths.
                    ImGui::SameLine();
                    ImGui::SetCursorPosX( valueX );
                    ImGui::PushID( static_cast<core::i32>( pin.mID ) );
                    ImGui::PushItemWidth( ValueWidth( pin.mType ) );
                    bool openColor{};
                    changed |= EditValue( "##Default", pin.mType, pin.mValue, openColor );
                    if ( openColor ) {
                        mColorPropertyPath.clear();
                        mColorNode = node.mID;
                        mColorPin = pin.mID;
                        mOpenColorPopup = true;
                    }
                    ImGui::PopItemWidth();
                    ImGui::PopID();
                }
            }

            ImGui::EndGroup();

            if ( !node.mInputs.empty() && !node.mOutputs.empty() ) {
                ImGui::SameLine();
                ImGui::SetCursorPosX( inputX + inputWidth + ImGui::GetFontSize() * 1.5f );
            }

            ImGui::BeginGroup();
            const core::f32 outputX{ ImGui::GetCursorPosX() };

            for ( const auto& pin: node.mOutputs ) {
                const core::f32 width{ ImGui::CalcTextSize( PinLabel( pin ).c_str() ).x + iconWidth + style.ItemSpacing.x };
                ImGui::SetCursorPosX( outputX + outputWidth - width );
                const bool connected{ eastl::any_of( graph.GetLinks().begin(), graph.GetLinks().end(), [&]( const auto& l ) {
                    return l.mSource == pin.mID;
                } ) };
                Pin( pin, connected );
            }

            ImGui::EndGroup();
            ImGui::PopItemWidth();
            ImGui::PopID();
            ed::EndNode();
            imgui::DrawBlueprintHeader( id, headerStart, hasError ? ImVec4{ .55f, .18f, .18f, 1 } : HeaderColor( node.mType ) );
            ed::PopStyleVar( 3 );
            ed::PopStyleColor( 2 );
            const auto position{ ed::GetNodePosition( id ) };

            if ( !mRestoreLayout && ( node.mPosition.x != position.x || node.mPosition.y != position.y ) ) {
                changed = true;
            }

            node.mPosition = { position.x, position.y };
        }

        for ( const auto& link: graph.GetLinks() ) {
            const auto* source{ graph.FindPin( link.mSource ) };
            ed::Link( link.mID * 8 + 3, link.mSource * 8 + 2, link.mDestination * 8 + 2,
                source ? PinColor( source->mType ) : ImVec4{ 1, 1, 1, 1 }, 2.0f );
        }

        if ( ed::BeginCreate() ) {
            ed::PinId a{};
            ed::PinId b{};

            if ( ed::QueryNewLink( &a, &b ) && a && b ) {
                material::PinID source{ a.Get() / 8 }, destination{ b.Get() / 8 };

                if ( const auto* pin{ graph.FindPin( source ) }; pin && pin->mDirection == material::PinDirection::eInput ) {
                    eastl::swap( source, destination );
                }

                if ( graph.CanConnect( source, destination ) ) {
                    if ( ed::AcceptNewItem() ) {
                        graph.Connect( source, destination );
                        changed = true;
                    }
                }
                else {
                    ed::RejectNewItem( { 1, .2f, .2f, 1 } );
                }
            }
            ed::PinId origin{};
            if ( ed::QueryNewNode( &origin ) && origin && ed::AcceptNewItem() ) {
                mNodeSearch.Open( origin.Get() / 8, ImGui::GetMousePos() );
            }
        }

        ed::EndCreate();

        if ( ed::BeginDelete() ) {
            ed::LinkId link{};

            while ( ed::QueryDeletedLink( &link ) ) {
                if ( ed::AcceptDeletedItem() ) {
                    graph.Disconnect( link.Get() / 8 );
                    changed = true;
                }
            }

            ed::NodeId node{};

            while ( ed::QueryDeletedNode( &node ) ) {
                if ( ed::AcceptDeletedItem() ) {
                    const auto id{ node.Get() / 8 };
                    graph.RemoveNode( id );
                    graph.RemoveComment( id );
                    mTextures.erase( id );
                    mFeatures.erase( id );
                    changed = true;
                }
            }
        }

        ed::EndDelete();
        if ( ed::ShowBackgroundContextMenu() ) {
            mNodeSearch.Open( 0, ImGui::GetMousePos() );
        }
        ed::End();
        if ( arrangeFeatures ) {
            ArrangeFeatureNodes( graph );
            changed = true;
        }
        changed |= DrawNodeSearch( graph );
        changed |= DrawColorPopup( graph );

        ed::GetStyle() = previousStyle;

        if ( mRestoreLayout ) {
            ed::ClearSelection();
            ed::NavigateToContent();
            mRestoreLayout = false;
        }

        return changed;
    }
}// namespace mikoto::editor
