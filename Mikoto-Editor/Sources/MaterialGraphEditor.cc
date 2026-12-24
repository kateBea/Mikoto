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
#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Text/LocalizationService.hh>

#include <Filesystem/Path.hh>

#include <Assets/AssetRegistryService.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Material/Graph/MaterialCodegen.hh>
#include <Material/Graph/MaterialCompiler.hh>
#include <Material/Graph/MaterialParameterCollection.hh>

#include <Application/MaterialGraphEditor.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {
    using namespace core;
    using namespace material::graph;
    namespace ed = ax::NodeEditor;

    // Canvas ids: nodes and frames share the document's id space ( * 8 + 1 ), pins encode
    // their node, side and index ( * 8 + 2 ), and a link is named by the input it feeds ( * 8 + 3 ).
    static constexpr core::u64 kIdStride{ 8 };
    static constexpr core::u64 kNodeTag{ 1 };
    static constexpr core::u64 kPinTag{ 2 };
    static constexpr core::u64 kLinkTag{ 3 };
    static constexpr core::u64 kPinIndexBits{ 6 };
    static constexpr core::u64 kPinIndexMask{ ( 1u << kPinIndexBits ) - 1 };
    static constexpr core::u64 kPinOutputBit{ 1u << kPinIndexBits };
    static constexpr core::u64 kPinNodeShift{ kPinIndexBits + 1 };

    static constexpr core::f32 kNodeWidth{ 210.0f };
    static constexpr core::f32 kPreviewExtent{ 150.0f };
    static constexpr core::f32 kColorPickerWidth{ 280.0f };
    static constexpr core::f32 kFrameNameWidth{ 220.0f };
    static constexpr core::f32 kFramePadding{ 30.0f };
    static constexpr core::f32 kFrameHeaderSpace{ 70.0f };
    static constexpr core::f32 kLinkThickness{ 2.0f };
    static constexpr ImVec2 kDefaultFrameSize{ 400.0f, 240.0f };
    static constexpr ImVec4 kNodeBackground{ .20f, .20f, .21f, 1 };
    static constexpr ImVec4 kNodeBorder{ .30f, .32f, .35f, 1 };
    static constexpr ImVec4 kErrorColor{ .85f, .25f, .23f, 1 };
    static constexpr ImVec4 kErrorHeader{ .55f, .18f, .18f, 1 };
    static constexpr ImVec4 kRejectColor{ 1, .2f, .2f, 1 };

    static constexpr core::cstr kImageFilter{ "png,jpg,jpeg,tga,bmp,hdr,exr,ktx,ktx2,dds" };
    static constexpr core::cstr kImagePayload{ "CONTENT_BROWSER_TEXT_IMAGE" };
    static constexpr core::cstr kChoicePopup{ "Node option" };

    // Vector.Transform packs its source space above its destination space.
    static constexpr core::u32 kTransformFromShift{ 8 };
    static constexpr core::u32 kTransformSpaceMask{ 0xFF };
    static constexpr core::cstr kNoCollectionEntry{ "(none)" };

    static const eastl::vector<eastl::string> kUvSets{ "UV0", "UV1" };
    static const eastl::vector<eastl::string> kTransformSpaces{ "Tangent", "World", "View" };
    // Shading language picker, in MaterialGraphEditor::ShadingLanguage order.
    static constexpr core::cstr kShadingLanguageNames[]{ "Slang", "HLSL", "GLSL" };
    static constexpr core::f32 kShadingLanguageComboWidth{ 90.0f };

    // Combo boxes inside a node's settings, which share the node's width.
    static constexpr core::f32 kSettingsComboWidth{ 110.0f };
    static constexpr ImVec4 kNoticeColor{ .95f, .75f, .30f, 1 };

    MKT_NODISCARD static auto HeaderColor( NodeCategory category ) -> ImVec4 {
        switch ( category ) {
            case NodeCategory::eInput: return { .45f, .22f, .22f, 1 };
            case NodeCategory::eConstant:
            case NodeCategory::eParameter: return { .18f, .29f, .40f, 1 };
            case NodeCategory::eTexture: return { .30f, .20f, .40f, 1 };
            case NodeCategory::eShader: return { .22f, .38f, .26f, 1 };
            case NodeCategory::eOutput: return { .16f, .33f, .23f, 1 };
            case NodeCategory::eFunction: return { .38f, .30f, .14f, 1 };
            default: return { .22f, .28f, .30f, 1 };
        }
    }

    MKT_NODISCARD static auto PinColor( ValueType type ) -> ImVec4 {
        switch ( type ) {
            case ValueType::eBool: return imgui::GetColor( imgui::ThemeColor::ePinBool );
            case ValueType::eInt: return imgui::GetColor( imgui::ThemeColor::ePinInteger );
            case ValueType::eFloat: return imgui::GetColor( imgui::ThemeColor::ePinFloat );
            case ValueType::eFloat2:
            case ValueType::eFloat3:
            case ValueType::eFloat4: return imgui::GetColor( imgui::ThemeColor::ePinVector );
            case ValueType::eColor: return imgui::GetColor( imgui::ThemeColor::ePinColor );
            case ValueType::eTexture2D:
            case ValueType::eTextureCube: return imgui::GetColor( imgui::ThemeColor::ePinTexture );
            case ValueType::eClosure: return imgui::GetColor( imgui::ThemeColor::ePinClosure );
            default: return imgui::GetColor( imgui::ThemeColor::ePinAny );// Any number.
        }
    }

    static auto EditString( core::cstr label, eastl::string &value ) -> bool {
        // A fixed editing buffer; the stored string keeps any length until edited.
        eastl::array<char, 2048> buffer{};
        std::memcpy( buffer.data(), value.data(), eastl::min( value.size(), buffer.size() - 1 ) );

        if ( ImGui::InputText( InlineLabel( label, ImGui::CalcItemWidth() ).c_str(), buffer.data(), buffer.size() ) ) {
            value = buffer.data();
            return true;
        }

        return false;
    }

    MKT_NODISCARD static auto ValueWidth( ValueType type ) -> core::f32 {
        const auto &style{ ImGui::GetStyle() };
        const core::f32 component{ ImGui::CalcTextSize( "-000.000" ).x + style.FramePadding.x * 2 };
        const auto count{ eastl::max<core::u32>( 1, GetComponentCount( type ) ) };
        const bool color{ type == ValueType::eColor };

        if ( IsTexture( type ) ) {
            return kNodeWidth;
        }

        return component * core::as<core::f32>( count ) + style.ItemInnerSpacing.x * core::as<core::f32>( count - 1 ) +
               ( color ? ImGui::GetFrameHeight() + style.ItemInnerSpacing.x : 0.0f );
    }

    // Numbers, vectors and colors; a color reports a swatch click so the picker can open
    // outside the canvas ( pickers inherit the canvas transform otherwise ).
    static auto EditValue( core::cstr label, Value &value, bool &openColor ) -> bool {
        if ( value.mType == ValueType::eBool ) {
            return DrawInlineSwitch( label, value.mBoolean );
        }

        const auto id{ InlineLabel( label, ImGui::CalcItemWidth() ) };

        switch ( value.mType ) {
            case ValueType::eInt:
                return ImGui::DragInt( id.c_str(), &value.mInteger );
            case ValueType::eFloat:
                return ImGui::DragFloat( id.c_str(), &value.mNumber.x, .01f );
            case ValueType::eFloat2:
                return ImGui::DragFloat2( id.c_str(), &value.mNumber.x, .01f );
            case ValueType::eFloat3:
                return ImGui::DragFloat3( id.c_str(), &value.mNumber.x, .01f );
            case ValueType::eFloat4:
                return ImGui::DragFloat4( id.c_str(), &value.mNumber.x, .01f );
            case ValueType::eColor: {
                ImGui::PushID( id.c_str() );
                const float swatch{ ImGui::GetFrameHeight() };
                ImGui::SetNextItemWidth( eastl::max( 1.0f, ImGui::CalcItemWidth() - swatch - ImGui::GetStyle().ItemSpacing.x ) );
                const auto flags{ ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_NoOptions };
                const bool changed{ ImGui::ColorEdit4( "##Components", &value.mNumber.x, flags ) };
                ImGui::SameLine();
                openColor = ImGui::ColorButton( "##Swatch", ImVec4{ value.mNumber.x, value.mNumber.y, value.mNumber.z, value.mNumber.w },
                    ImGuiColorEditFlags_NoTooltip, ImVec2{ swatch, swatch } );
                ImGui::PopID();
                return changed;
            }
            default:
                return false;
        }
    }

    // A texture asset path: typed, dropped from the content browser or chosen in a dialog.
    static auto EditTexturePath( core::cstr label, Value &value, bool &editing ) -> bool {
        eastl::string path{ value.mTexture.GetPath() };
        bool changed{ EditString( label, path ) };
        editing = ImGui::IsItemActive();

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kImagePayload ) } ) {
                if ( payload->DataSize > 0 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == '\0' ) {
                    path = static_cast<const char *>( payload->Data );
                    changed = true;
                }
            }

            ImGui::EndDragDropTarget();
        }

        if ( ImGui::SmallButton( "Choose image..." ) ) {
            if ( const auto chosen{ filesystem::OpenFileDialog( { { "Texture image", kImageFilter } } ) }; !chosen.IsEmpty() ) {
                path = chosen.GetC_Str();
                changed = true;
            }
        }

        if ( changed ) {
            value.mTexture = filesystem::Path{ path };
        }

        return changed;
    }

    // Stops of a Color Ramp: a preview bar, then position and color per stop.
    static auto EditColorRamp( eastl::vector<ColorStop> &stops ) -> bool {
        constexpr core::f32 kBarHeight{ 14.0f };
        constexpr core::f32 kPositionWidth{ 60.0f };
        bool changed{};

        if ( stops.empty() ) {
            stops = { { 0.0f, { 0.0f, 0.0f, 0.0f, 1.0f } }, { 1.0f, core::float4{ 1.0f } } };
            changed = true;
        }

        const auto origin{ ImGui::GetCursorScreenPos() };
        const auto width{ kNodeWidth };
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto color{ []( const core::float4 &c ) { return ImGui::GetColorU32( ImVec4{ c.x, c.y, c.z, c.w } ); } };

        draw->AddRectFilled( origin, { origin.x + stops.front().mPosition * width, origin.y + kBarHeight }, color( stops.front().mColor ) );

        for ( core::usize i{ 1 }; i < stops.size(); ++i ) {
            const auto left{ origin.x + glm::clamp( stops[i - 1].mPosition, 0.0f, 1.0f ) * width };
            const auto right{ origin.x + glm::clamp( stops[i].mPosition, 0.0f, 1.0f ) * width };
            draw->AddRectFilledMultiColor( { left, origin.y }, { right, origin.y + kBarHeight },
                color( stops[i - 1].mColor ), color( stops[i].mColor ), color( stops[i].mColor ), color( stops[i - 1].mColor ) );
        }

        draw->AddRectFilled( { origin.x + stops.back().mPosition * width, origin.y }, { origin.x + width, origin.y + kBarHeight }, color( stops.back().mColor ) );
        ImGui::Dummy( { width, kBarHeight } );

        eastl::optional<core::usize> removed{};

        for ( core::usize i{}; i < stops.size(); ++i ) {
            ImGui::PushID( static_cast<core::i32>( i ) );
            ImGui::SetNextItemWidth( kPositionWidth );
            changed |= ImGui::DragFloat( "##Position", &stops[i].mPosition, .005f, 0.0f, 1.0f );
            ImGui::SameLine();
            changed |= ImGui::ColorEdit4( "##Color", &stops[i].mColor.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoInputs );
            ImGui::SameLine();

            if ( stops.size() > 1 && ImGui::SmallButton( "x" ) ) {
                removed = i;
            }

            ImGui::PopID();
        }

        if ( removed ) {
            stops.erase( stops.begin() + *removed );
            changed = true;
        }

        if ( ImGui::SmallButton( "Add stop" ) ) {
            stops.push_back( { 1.0f, stops.back().mColor } );
            changed = true;
        }

        if ( changed ) {
            eastl::sort( stops.begin(), stops.end(), []( const ColorStop &a, const ColorStop &b ) { return a.mPosition < b.mPosition; } );
        }

        return changed;
    }

    // A collection node's file and entry; only entries of the node's type are offered.
    static auto DrawPin( core::u64 id, const PinInfo &pin, bool output, bool connected ) -> void {
        ed::BeginPin( id, output ? ed::PinKind::Output : ed::PinKind::Input );

        if ( output ) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( pin.mName.data(), pin.mName.data() + pin.mName.size() );
            ImGui::SameLine();
        }

        const auto shape{ IsTexture( pin.mType ) || pin.mType == ValueType::eClosure ? imgui::BlueprintPinShape::eObject : imgui::BlueprintPinShape::eData };
        imgui::DrawBlueprintPinIcon( shape, connected, PinColor( pin.mType ) );
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        const ImVec2 center{ ( minimum.x + maximum.x ) * .5f, ( minimum.y + maximum.y ) * .5f };
        ed::PinPivotRect( center, center );

        if ( !output ) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( pin.mName.data(), pin.mName.data() + pin.mName.size() );
        }

        ed::EndPin();
    }

    MKT_NODISCARD static auto FindIndex( const eastl::vector<PinInfo> &pins, eastl::string_view name ) -> core::u32 {
        const auto found{ eastl::find_if( pins.begin(), pins.end(), [name]( const PinInfo &pin ) { return pin.mName == name; } ) };
        return core::as<core::u32>( found - pins.begin() );
    }

    // Whether a node type has a pin that can link with a pin of @p type on the other side.
    MKT_NODISCARD static auto FindCompatiblePin( const PinList &pins, ValueType type ) -> eastl::optional<core::usize> {
        for ( core::usize i{}; i < pins.size(); ++i ) {
            const auto other{ pins[i].mType };
            const bool compatible{ other == ValueType::eNone || type == ValueType::eNone ?
                                       IsNumeric( other == ValueType::eNone ? type : other ) || other == type :
                                       CanConvert( type, other ) || CanConvert( other, type ) };

            if ( compatible ) {
                return i;
            }
        }

        return eastl::nullopt;
    }

    auto MaterialGraphEditor::GetPinID( NodeID node, core::u32 index, bool output ) -> core::u64 {
        return ( ( node << kPinNodeShift ) | ( output ? kPinOutputBit : 0u ) | index ) * kIdStride + kPinTag;
    }

    auto MaterialGraphEditor::DecodePin( core::u64 id ) -> PinAddress {
        const auto value{ id / kIdStride };
        return PinAddress{ .mNode = value >> kPinNodeShift, .mIndex = core::as<core::u32>( value & kPinIndexMask ), .mOutput = ( value & kPinOutputBit ) != 0 };
    }

    auto MaterialGraphEditor::Reset() -> void {
        mContext.Reset();
        mNodeSearch.Reset();
        mTextures.clear();
        mColorTarget = {};
        mOpenColorPopup = false;
        mRestoreLayout = true;
        mRenamingNode = kInvalidNodeID;
    }

    // Types a function pin may have, in menu order.
    static constexpr eastl::array kInterfaceTypes{
        ValueType::eFloat, ValueType::eFloat2, ValueType::eFloat3, ValueType::eFloat4, ValueType::eColor,
        ValueType::eInt, ValueType::eBool, ValueType::eTexture2D, ValueType::eTextureCube, ValueType::eClosure,
    };

    MKT_NODISCARD static auto DefaultValue( ValueType type ) -> Value {
        switch ( type ) {
            case ValueType::eBool: return Value::Bool( false );
            case ValueType::eInt: return Value::Int( 0 );
            case ValueType::eColor: return Value::Color( core::float4{ 1.0f } );
            case ValueType::eTexture2D:
            case ValueType::eTextureCube: return Value::Texture( type, {} );
            case ValueType::eClosure: return Value{ .mType = type };
            default: return Value::Vector( GetComponentCount( type ), {} );
        }
    }

    // The Add button under each side of an interface, as the inspector's Add component button:
    // full width, a little taller than a frame, opening a menu of pin types.
    static constexpr core::f32 kAddButtonExtraHeight{ 8.0f };
    static constexpr core::f32 kAddPopupBorder{ 1.0f };
    static constexpr ImVec2 kAddPopupSpacing{ 11.0f, 11.0f };
    static constexpr ImVec2 kAddPopupPadding{ 12.0f, 12.0f };

    // One side of an interface; returns true when a pin changed.
    static auto EditPins( core::cstr label, core::cstr addLabel, eastl::vector<InterfacePin> &pins, bool defaults ) -> bool {
        constexpr core::f32 kTypeWidth{ 90.0f };
        bool changed{};
        eastl::optional<core::usize> removed{};
        eastl::optional<core::usize> raised{};

        ImGui::SeparatorText( label );
        ImGui::PushID( label );

        for ( core::usize i{}; i < pins.size(); ++i ) {
            auto &pin{ pins[i] };
            ImGui::PushID( static_cast<core::i32>( i ) );

            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - kTypeWidth - 3 * ImGui::GetFrameHeightWithSpacing() );
            changed |= EditString( "##Name", pin.mName );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( kTypeWidth );

            if ( ImGui::BeginCombo( "##Type", GetTypeName( pin.mType ).data() ) ) {
                for ( const auto type: kInterfaceTypes ) {
                    if ( ImGui::Selectable( GetTypeName( type ).data(), type == pin.mType ) && type != pin.mType ) {
                        pin.mType = type;
                        pin.mDefault = DefaultValue( type );
                        changed = true;
                    }
                }

                ImGui::EndCombo();
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( i == 0 );

            if ( ImGui::ArrowButton( "##Up", ImGuiDir_Up ) ) {
                raised = i;
            }

            ImGui::EndDisabled();
            ImGui::SameLine();

            if ( ImGui::Button( "x" ) ) {
                removed = i;
            }

            if ( defaults && pin.mType != ValueType::eClosure ) {
                ImGui::Indent();

                if ( IsTexture( pin.mType ) ) {
                    bool editing{};
                    changed |= EditTexturePath( "##Default", pin.mDefault, editing );
                }
                else if ( pin.mType == ValueType::eColor ) {
                    changed |= ImGui::ColorEdit4( PropertyLabel( "Default" ).c_str(), &pin.mDefault.mNumber.x, ImGuiColorEditFlags_Float );
                }
                else {
                    bool openColor{};
                    changed |= EditValue( PropertyLabel( "Default" ).c_str(), pin.mDefault, openColor );
                }

                ImGui::Unindent();
            }

            ImGui::PopID();
        }

        if ( raised ) {
            eastl::swap( pins[*raised], pins[*raised - 1] );
            changed = true;
        }

        if ( removed ) {
            pins.erase( pins.begin() + *removed );
            changed = true;
        }

        eastl::optional<ValueType> added{};

        {
            imgui::ImGuiScopedStyleVar popupBorder{ ImGuiStyleVar_PopupBorderSize, kAddPopupBorder };
            imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, kAddPopupSpacing };
            imgui::ImGuiScopedStyleVar windowPadding{ ImGuiStyleVar_WindowPadding, kAddPopupPadding };

            if ( ImGui::Button( addLabel, ImVec2{ ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + kAddButtonExtraHeight } ) ) {
                ImGui::OpenPopup( "AddPinPopup" );
            }

            if ( ImGui::BeginPopup( "AddPinPopup" ) ) {
                for ( const auto type: kInterfaceTypes ) {
                    if ( ImGui::MenuItem( GetTypeName( type ).data() ) ) {
                        added = type;
                    }
                }

                ImGui::EndPopup();
            }
        }

        if ( added ) {
            // Unique default names keep links unambiguous.
            eastl::string name{};

            for ( core::usize n{ pins.size() + 1 }; name.empty(); ++n ) {
                auto candidate{ eastl::string{ "Pin " } + std::to_string( n ).c_str() };
                const bool taken{ eastl::any_of( pins.begin(), pins.end(), [&]( const InterfacePin &pin ) { return pin.mName == candidate; } ) };

                if ( !taken ) {
                    name = eastl::move( candidate );
                }
            }

            pins.push_back( { .mName = eastl::move( name ), .mType = *added, .mDefault = DefaultValue( *added ) } );
            changed = true;
        }

        ImGui::PopID();
        return changed;
    }

    auto MaterialGraphEditor::DrawInterface( MaterialGraphState &graph ) -> bool {
        auto &document{ graph.EditDocument() };

        if ( !document.IsFunction() ) {
            return false;
        }

        bool changed{};
        const auto domain{ document.GetDomain() };

        if ( ImGui::BeginCombo( PropertyLabel( "Check as" ).c_str(), GetDomainName( domain ).data() ) ) {
            for ( core::u32 i{}; i < static_cast<core::u32>( MaterialDomain::eCount ); ++i ) {
                const auto option{ static_cast<MaterialDomain>( i ) };

                if ( ImGui::Selectable( GetDomainName( option ).data(), option == domain ) && option != domain ) {
                    document.SetCheckDomain( option );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::SetItemTooltip( "Calls use the caller's domain; this only picks which nodes the editor accepts." );

        auto pins{ document.GetInterface() };
        bool pinsChanged{ EditPins( "Inputs", "Add input", pins.mInputs, true ) };
        pinsChanged |= EditPins( "Outputs", "Add output", pins.mOutputs, false );

        if ( pinsChanged ) {
            document.SetInterface( eastl::move( pins ) );
            changed = true;
        }

        return changed;
    }

    // Static switches by name, with this material's choice over the node's default.
    // Returns { changed, any switches }.
    static auto DrawStaticSwitches( MaterialGraphState &graph ) -> eastl::pair<bool, bool> {
        eastl::vector<eastl::pair<eastl::string, bool>> switches{};

        for ( const auto &node: graph.GetDocument().GetNodes() ) {
            const auto &name{ node.mSettings.mName };
            const bool listed{ eastl::any_of( switches.begin(), switches.end(), [&]( const auto &entry ) { return entry.first == name; } ) };

            if ( node.mType == kStaticSwitchNode && !name.empty() && !listed ) {
                switches.emplace_back( name, node.mSettings.mValue.mBoolean );
            }
        }

        if ( switches.empty() ) {
            return { false, false };
        }

        ImGui::SeparatorText( "Static switches" );
        bool changed{};

        for ( const auto &[name, fallback]: switches ) {
            ImGui::PushID( name.c_str() );
            const auto stored{ graph.GetStaticSwitch( name ) };
            bool enabled{ stored.value_or( fallback ) };

            if ( DrawSwitchProperty( name, enabled ) ) {
                graph.SetStaticSwitch( name, enabled );
                changed = true;
            }

            if ( stored ) {
                ImGui::SameLine();

                if ( ImGui::SmallButton( "Reset" ) ) {
                    graph.ClearStaticSwitch( name );
                    changed = true;
                }
            }

            ImGui::PopID();
        }

        // Switches pick branches at compile time.
        if ( changed ) {
            ( void )graph.Apply();
        }

        return { changed, true };
    }

    auto MaterialGraphEditor::DrawParameters( MaterialGraphState &graph ) -> bool {
        const auto &parameters{ graph.GetParameters() };
        const auto changed{ DrawStaticSwitches( graph ) };
        const bool anyParameter{ eastl::any_of( parameters.begin(), parameters.end(), []( const IRParameter &parameter ) {
            return parameter.mCollection.empty();
        } ) };

        if ( !anyParameter ) {
            if ( !changed.second ) {
                ImGui::TextDisabled( "The graph has no parameters." );
            }

            return changed.first;
        }

        // Groups in order of first appearance; ungrouped parameters first.
        eastl::vector<eastl::string_view> groups{ "" };

        for ( const auto &parameter: parameters ) {
            if ( parameter.mCollection.empty() && eastl::find( groups.begin(), groups.end(), parameter.mGroup ) == groups.end() ) {
                groups.push_back( parameter.mGroup );
            }
        }

        bool edited{ changed.first };

        for ( const auto group: groups ) {
            if ( !group.empty() ) {
                ImGui::SeparatorText( eastl::string{ group }.c_str() );
            }

            for ( const auto &parameter: parameters ) {
                // Collection entries are set on the collection, for every material at once.
                if ( parameter.mGroup != group || !parameter.mCollection.empty() ) {
                    continue;
                }

                ImGui::PushID( parameter.mName.c_str() );
                const auto stored{ graph.GetParameterValue( parameter.mName ) };
                auto value{ stored.value_or( parameter.mDefault ) };
                bool valueEdited{};

                if ( IsTexture( value.mType ) ) {
                    bool editing{};
                    ImGui::TextUnformatted( parameter.mName.c_str() );
                    valueEdited = EditTexturePath( "##Texture", value, editing );
                }
                else if ( value.mType == ValueType::eColor ) {
                    valueEdited = ImGui::ColorEdit4( PropertyLabel( parameter.mName ).c_str(), &value.mNumber.x, ImGuiColorEditFlags_Float );
                }
                else {
                    bool openColor{};
                    valueEdited = EditValue( PropertyLabel( parameter.mName ).c_str(), value, openColor );
                }

                if ( valueEdited ) {
                    edited |= graph.SetParameterValue( parameter.mName, value );
                }

                if ( stored ) {
                    ImGui::SameLine();

                    if ( ImGui::SmallButton( "Reset" ) ) {
                        edited |= graph.ClearParameterValue( parameter.mName );
                    }

                    ImGui::SetItemTooltip( "Use the graph's default" );
                }

                ImGui::PopID();
            }
        }

        return edited;
    }

    auto MaterialGraphEditor::DrawToolbar( MaterialGraphState &graph ) -> bool {
        imgui::NodeEditorScope scope{ mContext };
        bool changed{};

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "material_graph_editor_add_node", "Add node" ).c_str() ) ) {
            mNodeSearch.Open( 0, ed::ScreenToCanvas( ImGui::GetMousePos() ) );
        }

        ImGui::SameLine();

        // A frame around the selection, or a default one at the cursor.
        if ( ImGui::Button( imgui::widget::LocalizedLabel( "material_graph_editor_comment_group", "Comment / group" ).c_str() ) ) {
            auto point{ ed::ScreenToCanvas( ImGui::GetMousePos() ) };
            auto size{ kDefaultFrameSize };
            eastl::vector<ed::NodeId> selected( ed::GetSelectedObjectCount() );
            const auto count{ ed::GetSelectedNodes( selected.data(), static_cast<int>( selected.size() ) ) };

            if ( count > 0 ) {
                ImVec2 minimum{ FLT_MAX, FLT_MAX };
                ImVec2 maximum{ -FLT_MAX, -FLT_MAX };

                for ( int i{}; i < count; ++i ) {
                    const auto position{ ed::GetNodePosition( selected[i] ) };
                    const auto extent{ ed::GetNodeSize( selected[i] ) };
                    minimum = { eastl::min( minimum.x, position.x ), eastl::min( minimum.y, position.y ) };
                    maximum = { eastl::max( maximum.x, position.x + extent.x ), eastl::max( maximum.y, position.y + extent.y ) };
                }

                point = { minimum.x - kFramePadding, minimum.y - kFrameHeaderSpace };
                size = { maximum.x - minimum.x + 2 * kFramePadding, maximum.y - minimum.y + kFrameHeaderSpace + kFramePadding };
            }

            auto &document{ graph.EditDocument() };
            const auto id{ document.AddFrame( "Frame", { point.x, point.y } ) };
            document.GetFrames().back().mSize = { size.x, size.y };
            ed::SetNodePosition( id * kIdStride + kNodeTag, point );
            ed::SetGroupSize( id * kIdStride + kNodeTag, size );
            changed = true;
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "material_graph_editor_frame_all", "Frame all" ).c_str() ) ) {
            ed::NavigateToContent();
        }

        ImGui::SameLine();

        // Compiled materials also run as generated shader code once the renderer rebuilds.
        if ( bool compiled{ graph.GetDocument().IsCompiled() }; DrawInlineSwitch( "Compiled", compiled ) ) {
            graph.EditDocument().SetCompiled( compiled );
            ( void )graph.Apply();
            changed = true;
        }

        ImGui::SetItemTooltip( "Run this material as generated shader code instead of the interpreter" );
        ImGui::SameLine();

        // The language generated code is shown in. Slang is the only generator so far.
        const auto languageIndex{ static_cast<core::usize>( mShadingLanguage ) };
        const auto *languageName{ kShadingLanguageNames[languageIndex] };
        ImGui::SetNextItemWidth( kShadingLanguageComboWidth );

        if ( ImGui::BeginCombo( "##ShadingLanguage", languageName ) ) {
            for ( core::usize index{}; index < static_cast<core::usize>( ShadingLanguage::eCount ); ++index ) {
                if ( ImGui::Selectable( kShadingLanguageNames[index], index == languageIndex ) ) {
                    mShadingLanguage = static_cast<ShadingLanguage>( index );
                }
            }

            ImGui::EndCombo();
        }

        ImGui::SetItemTooltip( "Shading language of the generated code" );
        ImGui::SameLine();

        // What a compiled material would run ( its generated code ), beside the canvas.
        DrawInlineSwitch( "Code", mShowCode );
        ImGui::SetItemTooltip( "Show the code a compiled version of this material runs" );

        if ( mShadingLanguage != ShadingLanguage::eSlang ) {
            ImGui::SameLine();
            ImGui::TextColored( kNoticeColor, "%s is not supported yet", languageName );
        }

        return changed;
    }

    auto MaterialGraphEditor::DrawCode( const MaterialGraphState &graph, eastl::string_view functionName ) -> void {
        const auto *languageName{ kShadingLanguageNames[static_cast<core::usize>( mShadingLanguage )] };
        const bool supported{ mShadingLanguage == ShadingLanguage::eSlang };
        const auto &document{ graph.GetDocument() };
        const bool function{ document.IsFunction() };
        const bool stale{ function ? mFunctionCodeStale : graph.GetRevision() != mCodeRevision };

        if ( supported && ( stale || mCodeLanguage != mShadingLanguage ) ) {
            eastl::string text{};

            if ( function ) {
                // A function has no program of its own ( materials inline it ): its body is
                // compiled on its own here, with its inputs as parameters.
                const auto compiled{ CompileFunction( document, { .mFunctions = MaterialGraphState::ResolveFunction } ) };
                mCodeReady = compiled.Succeeded() && !compiled.mIR.mOutputs.empty();
                text = mCodeReady ? GenerateFunctionSlang( functionName, document.GetInterface(), compiled.mIR ) : eastl::string{};
                mFunctionCodeStale = false;
            }
            else {
                const auto &program{ graph.GetProgram() };
                mCodeReady = !program.mInstructions.empty();
                text = mCodeReady ? GenerateMaterialSlang( program ) : eastl::string{};
                mCodeRevision = graph.GetRevision();
            }

            // Slang shares HLSL's syntax closely enough for its highlighting.
            mCodeView.SetLanguage( imgui::TextLanguage::eHlsl );
            mCodeView.SetReadOnly( true );
            mCodeView.SetShowWhitespaces( false );
            mCodeView.SetText( text );
            mCodeLanguage = mShadingLanguage;
        }

        const bool ready{ supported && mCodeReady };

        ImGui::TextDisabled( "Generated %s (read only)", languageName );
        ImGui::SameLine();
        ImGui::BeginDisabled( !ready );

        if ( ImGui::SmallButton( "Copy" ) ) {
            ImGui::SetClipboardText( mCodeView.GetText().c_str() );
        }

        ImGui::EndDisabled();

        if ( !supported ) {
            ImGui::TextColored( kNoticeColor, "%s output is not supported yet. Select Slang to see the generated code.", languageName );
            return;
        }

        if ( !ready ) {
            if ( function ) {
                ImGui::TextWrapped( "Generated code appears once the function compiles and its Group Output has a linked pin." );
            }
            else if ( !graph.GetDiagnostics().empty() ) {
                ImGui::TextWrapped( "The graph doesn't compile: its errors are shown on the nodes. Generated code appears once they're fixed." );
            }
            else {
                // An empty program: nothing is linked into the output, so the graph adds no code.
                ImGui::TextWrapped( "No generated code: nothing is linked into Surface Output. This material shades from its "
                                    "Details settings through the standard surface shader; link a node into Surface Output and "
                                    "the graph's code appears here." );
            }

            return;
        }

        mCodeView.Draw( "##GeneratedMaterialCode", ImGui::GetContentRegionAvail() );
    }

    auto MaterialGraphEditor::ChoiceButton( core::cstr label, NodeID node, ChoiceField field,
        eastl::vector<eastl::string> options, eastl::string_view selected ) -> void {
        ImGui::PushID( label );

        if ( ImGui::Button( eastl::string{ selected }.c_str(), { kNodeWidth * 0.5f, 0.0f } ) ) {
            mChoice = CanvasChoice{
                .mNode = node,
                .mField = field,
                .mOptions = eastl::move( options ),
                .mSelected = eastl::string{ selected },
            };
            mOpenChoicePopup = true;
        }

        ImGui::SameLine();
        ImGui::TextUnformatted( label );
        ImGui::PopID();
    }

    auto MaterialGraphEditor::DrawChoicePopup( MaterialDocument &document ) -> bool {
        if ( mOpenChoicePopup ) {
            ImGui::OpenPopup( kChoicePopup );
            mOpenChoicePopup = false;
        }

        if ( !ImGui::BeginPopup( kChoicePopup ) ) {
            return false;
        }

        auto *node{ document.FindNode( mChoice.mNode ) };
        bool changed{};

        if ( !node ) {
            ImGui::CloseCurrentPopup();
        }

        for ( core::u32 index{}; node && index < mChoice.mOptions.size(); ++index ) {
            const auto &option{ mChoice.mOptions[index] };

            if ( !ImGui::Selectable( option.c_str(), option == mChoice.mSelected ) ) {
                continue;
            }

            auto &settings{ node->mSettings };

            switch ( mChoice.mField ) {
                case ChoiceField::eUvSet: {
                    settings.mOption = index;
                    break;
                }
                case ChoiceField::eTransformFrom: {
                    settings.mOption = ( index << kTransformFromShift ) | ( settings.mOption & kTransformSpaceMask );
                    break;
                }
                case ChoiceField::eTransformTo: {
                    settings.mOption = ( settings.mOption & ~kTransformSpaceMask ) | index;
                    break;
                }
                case ChoiceField::eCollectionEntry: {
                    settings.mEntry = option;
                    break;
                }
            }

            changed = true;
        }

        ImGui::EndPopup();
        return changed;
    }

    auto MaterialGraphEditor::EditCollectionEntry( GraphNode &node, ValueType type ) -> bool {
        auto &settings{ node.mSettings };
        const auto extension{ eastl::string{ filesystem::kMikotoParameterCollectionExtension } };
        bool changed{ EditString( "Collection", settings.mName ) };

        if ( ImGui::SmallButton( "Choose collection..." ) ) {
            if ( const auto chosen{ filesystem::OpenFileDialog( { { "Parameter collection", extension.c_str() } } ) }; !chosen.IsEmpty() ) {
                settings.mName = chosen.GetC_Str();
                changed = true;
            }
        }

        const auto *collection{ ResolveCollection( settings.mName ) };

        if ( !collection ) {
            ImGui::TextDisabled( settings.mName.empty() ? "No collection chosen." : "Cannot load the collection." );
            return changed;
        }

        eastl::vector<eastl::string> entries{};

        for ( const auto &entry: collection->mEntries ) {
            if ( entry.mValue.mType == type ) {
                entries.push_back( entry.mName );
            }
        }

        ChoiceButton( "Entry", node.mID, ChoiceField::eCollectionEntry, eastl::move( entries ),
            settings.mEntry.empty() ? eastl::string_view{ kNoCollectionEntry } : eastl::string_view{ settings.mEntry } );

        const auto *entry{ collection->Find( settings.mEntry ) };

        if ( !settings.mEntry.empty() && ( !entry || entry->mValue.mType != type ) ) {
            ImGui::TextDisabled( "The collection has no %s entry of this name; it reads zero.", GetTypeName( type ).data() );
        }

        return changed;
    }

    auto MaterialGraphEditor::DrawFrames( MaterialDocument &document ) -> bool {
        bool changed{};

        for ( auto &frame: document.GetFrames() ) {
            const ed::NodeId id{ frame.mID * kIdStride + kNodeTag };

            if ( mRestoreLayout ) {
                ed::SetNodePosition( id, { frame.mPosition.x, frame.mPosition.y } );
                ed::SetGroupSize( id, { frame.mSize.x, frame.mSize.y } );
            }

            ed::BeginNode( id );
            ImGui::PushID( static_cast<core::i32>( frame.mID ) );
            ImGui::SetNextItemWidth( kFrameNameWidth );
            changed |= EditString( "##Frame name", frame.mName );
            ed::Group( { frame.mSize.x, frame.mSize.y } );
            const auto size{ ImGui::GetItemRectSize() };
            ImGui::PopID();
            ed::EndNode();

            const auto position{ ed::GetNodePosition( id ) };
            const core::float2 storedSize{ size.x, size.y };
            const core::float2 storedPosition{ position.x, position.y };

            changed |= !mRestoreLayout && ( frame.mSize != storedSize || frame.mPosition != storedPosition );
            frame.mSize = storedSize;
            frame.mPosition = storedPosition;
        }

        return changed;
    }

    auto MaterialGraphEditor::DrawSettings( MaterialDocument &document, GraphNode &node ) -> bool {
        auto &settings{ node.mSettings };
        const auto *descriptor{ NodeLibrary::Get().Find( node.mType ) };
        bool changed{};
        const eastl::string_view type{ node.mType };

        if ( !descriptor ) {
            ImGui::TextColored( kErrorColor, "Unknown node type" );
            return false;
        }

        // Constants and parameter defaults keep the output's type.
        if ( descriptor->mCategory == NodeCategory::eConstant || descriptor->mCategory == NodeCategory::eParameter ) {
            const auto outputType{ descriptor->mOutputs.empty() ? ValueType::eBool : descriptor->mOutputs.front().mType };

            if ( settings.mValue.mType != outputType ) {
                settings.mValue = IsTexture( outputType ) ? Value::Texture( outputType, {} ) : Value::Float( 0.0f ).Convert( outputType );
            }
        }

        if ( descriptor->mCategory == NodeCategory::eParameter ) {
            changed |= EditString( "Name", settings.mName );
            changed |= EditString( "Group", settings.mGroup );
        }

        if ( descriptor->mCategory == NodeCategory::eConstant || descriptor->mCategory == NodeCategory::eParameter ) {
            const auto label{ descriptor->mCategory == NodeCategory::eParameter ? "Default" : MKT_LOC( "material_graph_editor_value" ).c_str() };

            if ( IsTexture( settings.mValue.mType ) ) {
                bool editing{};

                if ( EditTexturePath( label, settings.mValue, editing ) ) {
                    mTextures.erase( node.mID );
                    changed = true;
                }

                if ( settings.mValue.mType == ValueType::eTexture2D ) {
                    DrawTexturePreview( node.mID, settings.mValue.mTexture, !editing );
                }
            }
            else {
                bool openColor{};
                changed |= EditValue( label, settings.mValue, openColor );

                if ( openColor ) {
                    mColorTarget = { node.mID, {} };
                    mOpenColorPopup = true;
                }
            }
        }
        else if ( type == "Input.UV" ) {
            const auto set{ glm::min( settings.mOption, core::as<core::u32>( kUvSets.size() - 1 ) ) };
            ChoiceButton( "Set", node.mID, ChoiceField::eUvSet, kUvSets, kUvSets[set] );
        }
        else if ( type == "Vector.Swizzle" ) {
            if ( settings.mName.empty() ) {
                settings.mName = "xyz";
            }

            changed |= EditString( "Mask", settings.mName );
        }
        else if ( type == "Vector.Transform" ) {
            const auto last{ core::as<core::u32>( kTransformSpaces.size() - 1 ) };
            const auto from{ glm::min( settings.mOption >> kTransformFromShift, last ) };
            const auto to{ glm::min( settings.mOption & kTransformSpaceMask, last ) };

            ChoiceButton( "From", node.mID, ChoiceField::eTransformFrom, kTransformSpaces, kTransformSpaces[from] );
            ChoiceButton( "To", node.mID, ChoiceField::eTransformTo, kTransformSpaces, kTransformSpaces[to] );
        }
        else if ( type == "Procedural.ColorRamp" ) {
            changed |= EditColorRamp( settings.mRamp );
        }
        else if ( type == "Texture.Sample2D" ) {
            // Data textures ( roughness, masks, linear colour ) skip the sRGB decode.
            bool linear{ ( settings.mOption & kSampleLinearBit ) != 0 };

            if ( DrawInlineSwitch( "Linear data", linear ) ) {
                settings.mOption = linear ? settings.mOption | kSampleLinearBit : settings.mOption & ~kSampleLinearBit;
                changed = true;
            }

            // MaterialX's address modes per axis and its nearest filter.
            static constexpr core::cstr kAddressModes{ "Periodic\0Clamp\0Mirror\0Constant\0" };

            for ( const auto &[label, shift]: { std::pair{ "U address", kSampleAddressUShift }, std::pair{ "V address", kSampleAddressVShift } } ) {
                auto mode{ static_cast<core::i32>( GetSampleAddress( settings.mOption, shift ) ) };

                if ( ImGui::Combo( InlineLabel( label, kSettingsComboWidth ).c_str(), &mode, kAddressModes ) ) {
                    settings.mOption = ( settings.mOption & ~( kSampleAddressMask << shift ) ) | static_cast<core::u32>( mode ) << shift;
                    changed = true;
                }
            }

            bool closest{ ( settings.mOption & kSampleClosest ) != 0 };

            if ( DrawInlineSwitch( "Closest texel", closest ) ) {
                settings.mOption = closest ? settings.mOption | kSampleClosest : settings.mOption & ~kSampleClosest;
                changed = true;
            }
        }
        else if ( type == "Procedural.PerlinNoise" || type == "Procedural.FractalNoise" || type == "Procedural.CellNoise" || type == "Procedural.WorleyNoise" ) {
            // MaterialX's 2D nodes read texture coordinates: Position.xy here.
            bool planar{ ( settings.mOption & kNoisePlanarBit ) != 0 };

            if ( DrawInlineSwitch( "2D ( Position.xy )", planar ) ) {
                settings.mOption = planar ? settings.mOption | kNoisePlanarBit : settings.mOption & ~kNoisePlanarBit;
                changed = true;
            }

            if ( type == "Procedural.FractalNoise" ) {
                int octaves{ core::as<int>( GetNoiseOctaves( settings.mOption ) ) };

                if ( ImGui::SliderInt( InlineLabel( "Octaves", kSettingsComboWidth ).c_str(), &octaves, 1, core::as<int>( kNoiseMaxOctaves ) ) ) {
                    settings.mOption = ( settings.mOption & ~( kNoiseOctavesMask << kNoiseOctavesShift ) ) | ( core::as<core::u32>( octaves ) << kNoiseOctavesShift );
                    changed = true;
                }
            }

            if ( type == "Procedural.WorleyNoise" ) {
                bool solid{ ( settings.mOption & kNoiseSolidCellsBit ) != 0 };

                if ( DrawInlineSwitch( "Solid cells", solid ) ) {
                    settings.mOption = solid ? settings.mOption | kNoiseSolidCellsBit : settings.mOption & ~kNoiseSolidCellsBit;
                    changed = true;
                }
            }
        }
        else if ( type == kStaticSwitchNode ) {
            changed |= EditString( "Name", settings.mName );
            settings.mValue.mType = ValueType::eBool;
            changed |= DrawInlineSwitch( "Enabled", settings.mValue.mBoolean );
        }
        else if ( type == kCollectionScalarNode || type == kCollectionVectorNode ) {
            changed |= EditCollectionEntry( node, type == kCollectionScalarNode ? ValueType::eFloat : ValueType::eFloat4 );
        }
        else if ( type == kFunctionCallNode ) {
            eastl::string path{ settings.mName };
            const bool edited{ EditString( "Function", path ) };

            if ( ImGui::SmallButton( "Choose function..." ) ) {
                if ( const auto chosen{ filesystem::OpenFileDialog( { { "Material function", "mfunc" } } ) }; !chosen.IsEmpty() ) {
                    path = chosen.GetC_Str();
                }
            }

            ImGui::SameLine();
            const bool refresh{ ImGui::SmallButton( "Refresh" ) };

            if ( mOpenFunction && !settings.mName.empty() ) {
                ImGui::SameLine();

                if ( ImGui::SmallButton( "Open" ) ) {
                    mOpenFunction( filesystem::Path{ settings.mName.c_str() } );
                }
            }

            // The call takes its pins from the function's interface.
            if ( edited || refresh || path != settings.mName ) {
                const auto *function{ MaterialGraphState::ResolveFunction( path ) };
                document.SetCall( node.mID, path, function ? function->GetInterface() : MaterialInterface{} );
                changed = true;
            }
        }

        return changed;
    }

    auto MaterialGraphEditor::DrawInputValue( MaterialDocument &document, GraphNode &node, const PinInfo &pin ) -> bool {
        auto value{ document.GetInputValue( node, pin ) };
        bool changed{};

        if ( IsTexture( pin.mType ) ) {
            bool editing{};

            if ( EditTexturePath( "##Texture", value, editing ) ) {
                value.mType = pin.mType;
                mTextures.erase( node.mID );
                changed = document.SetInputValue( node.mID, pin.mName, value );
            }

            if ( pin.mType == ValueType::eTexture2D ) {
                DrawTexturePreview( node.mID, value.mTexture, !editing );
            }

            return changed;
        }

        bool openColor{};

        if ( EditValue( "##Value", value, openColor ) ) {
            changed = document.SetInputValue( node.mID, pin.mName, value );
        }

        if ( openColor ) {
            mColorTarget = { node.mID, eastl::string{ pin.mName } };
            mOpenColorPopup = true;
        }

        return changed;
    }

    auto MaterialGraphEditor::DrawNode( MaterialDocument &document, GraphNode &node, core::cstr surfaceLabel, const eastl::string *error ) -> bool {
        const ed::NodeId id{ node.mID * kIdStride + kNodeTag };
        const auto *descriptor{ NodeLibrary::Get().Find( node.mType ) };
        const auto category{ descriptor ? descriptor->mCategory : NodeCategory::eUtility };
        bool changed{};

        if ( mRestoreLayout ) {
            ed::SetNodePosition( id, { node.mPosition.x, node.mPosition.y } );
        }

        ed::PushStyleColor( ed::StyleColor_NodeBg, kNodeBackground );
        ed::PushStyleColor( ed::StyleColor_NodeBorder, error ? kErrorColor : kNodeBorder );
        ed::PushStyleVar( ed::StyleVar_NodeRounding, 10.0f );
        ed::PushStyleVar( ed::StyleVar_NodePadding, ImVec4{ 12, 8, 12, 10 } );
        ed::PushStyleVar( ed::StyleVar_NodeBorderWidth, error ? 2.0f : 1.0f );
        ed::BeginNode( id );
        ImGui::PushID( static_cast<core::i32>( node.mID ) );
        ImGui::PushItemWidth( kNodeWidth );
        const auto headerStart{ ImGui::GetCursorScreenPos() };

        // Title: the node's own label, else the shading model for the surface, else the type.
        const eastl::string typeLabel{ descriptor ? descriptor->mLabel : eastl::string_view{ node.mType } };
        const eastl::string title{ !node.mLabel.empty() ? node.mLabel :
                                   node.mType == material::graph::kOpenPbrSurfaceNode && surfaceLabel ? eastl::string{ surfaceLabel } : typeLabel };

        if ( mRenamingNode == node.mID ) {
            changed |= EditString( "##Node name", node.mLabel );

            if ( ImGui::IsItemDeactivated() || ImGui::IsKeyPressed( ImGuiKey_Enter ) ) {
                mRenamingNode = kInvalidNodeID;
            }
        }
        else {
            ImGui::TextUnformatted( title.c_str() );

            if ( ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                mRenamingNode = node.mID;
            }
        }

        if ( error && ImGui::IsItemHovered() ) {
            mCanvasTooltip = *error;
        }

        ImGui::Dummy( { kNodeWidth, 6 } );
        changed |= DrawSettings( document, node );

        if ( error ) {
            ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + kNodeWidth );
            ImGui::TextColored( kErrorColor, "%s", error->c_str() );
            ImGui::PopTextWrapPos();
        }

        // One label column and one value column for every input row, reserved even when a
        // link hides the value.
        const auto inputs{ document.GetInputs( node ) };
        const auto outputs{ document.GetOutputs( node ) };
        const auto &style{ ImGui::GetStyle() };
        const core::f32 iconWidth{ ImGui::GetTextLineHeight() + 4.0f };
        core::f32 labelWidth{};
        core::f32 valueWidth{};
        core::f32 outputWidth{};

        for ( const auto &pin: inputs ) {
            labelWidth = eastl::max( labelWidth, ImGui::CalcTextSize( pin.mName.data(), pin.mName.data() + pin.mName.size() ).x );

            if ( pin.mType != ValueType::eClosure && !pin.mDefaultInput ) {
                valueWidth = eastl::max( valueWidth, ValueWidth( pin.mType == ValueType::eNone ? pin.mDefault.mType : pin.mType ) );
            }
        }

        for ( const auto &pin: outputs ) {
            outputWidth = eastl::max( outputWidth, ImGui::CalcTextSize( pin.mName.data(), pin.mName.data() + pin.mName.size() ).x + iconWidth + style.ItemSpacing.x );
        }

        const core::f32 inputX{ ImGui::GetCursorPosX() };
        const core::f32 valueX{ inputX + iconWidth + style.ItemSpacing.x + labelWidth + style.ItemSpacing.x };
        const core::f32 inputWidth{ inputs.empty() ? 0.0f : valueX - inputX + valueWidth };

        ImGui::BeginGroup();

        for ( core::u32 index{}; index < inputs.size(); ++index ) {
            const auto &pin{ inputs[index] };
            const bool connected{ document.FindLinkTo( node.mID, pin.mName ) != nullptr };
            DrawPin( GetPinID( node.mID, index, false ), pin, false, connected );

            // Unlinked pins edit their value; pins defaulting to a built-in input show it.
            if ( !connected && pin.mType != ValueType::eClosure ) {
                ImGui::SameLine();
                ImGui::SetCursorPosX( valueX );
                ImGui::PushID( static_cast<core::i32>( index ) );

                if ( pin.mDefaultInput ) {
                    ImGui::TextDisabled( "( default )" );
                }
                else {
                    ImGui::PushItemWidth( ValueWidth( pin.mType == ValueType::eNone ? pin.mDefault.mType : pin.mType ) );
                    changed |= DrawInputValue( document, node, pin );
                    ImGui::PopItemWidth();
                }

                ImGui::PopID();
            }
        }

        ImGui::EndGroup();

        if ( !inputs.empty() && !outputs.empty() ) {
            ImGui::SameLine();
            ImGui::SetCursorPosX( inputX + inputWidth + ImGui::GetFontSize() * 1.5f );
        }

        ImGui::BeginGroup();
        const core::f32 outputX{ ImGui::GetCursorPosX() };

        for ( core::u32 index{}; index < outputs.size(); ++index ) {
            const auto &pin{ outputs[index] };
            const core::f32 width{ ImGui::CalcTextSize( pin.mName.data(), pin.mName.data() + pin.mName.size() ).x + iconWidth + style.ItemSpacing.x };
            const bool connected{ eastl::any_of( document.GetLinks().begin(), document.GetLinks().end(), [&]( const GraphLink &link ) {
                return link.mFromNode == node.mID && link.mFromPin == pin.mName;
            } ) };

            ImGui::SetCursorPosX( outputX + outputWidth - width );
            DrawPin( GetPinID( node.mID, index, true ), pin, true, connected );
        }

        ImGui::EndGroup();
        ImGui::PopItemWidth();
        ImGui::PopID();
        ed::EndNode();
        imgui::DrawBlueprintHeader( id, headerStart, error ? kErrorHeader : HeaderColor( category ) );
        ed::PopStyleVar( 3 );
        ed::PopStyleColor( 2 );

        const auto position{ ed::GetNodePosition( id ) };
        const core::float2 stored{ position.x, position.y };
        changed |= !mRestoreLayout && node.mPosition != stored;
        node.mPosition = stored;

        return changed;
    }

    auto MaterialGraphEditor::EditLinks( MaterialDocument &document ) -> bool {
        bool changed{};

        for ( const auto &link: document.GetLinks() ) {
            const auto *from{ document.FindNode( link.mFromNode ) };
            const auto *to{ document.FindNode( link.mToNode ) };

            if ( !from || !to ) {
                continue;
            }

            const auto outputs{ document.GetOutputs( *from ) };
            const auto inputs{ document.GetInputs( *to ) };
            const auto fromIndex{ FindIndex( outputs, link.mFromPin ) };
            const auto toIndex{ FindIndex( inputs, link.mToPin ) };
            const auto type{ fromIndex < outputs.size() ? outputs[fromIndex].mType : ValueType::eNone };

            ed::Link( ( ( link.mToNode << kPinNodeShift ) | toIndex ) * kIdStride + kLinkTag, GetPinID( link.mFromNode, fromIndex, true ),
                GetPinID( link.mToNode, toIndex, false ), PinColor( type ), kLinkThickness );
        }

        const auto pinName{ [&document]( const PinAddress &address ) -> eastl::string {
            const auto *node{ document.FindNode( address.mNode ) };
            const auto pins{ node ? ( address.mOutput ? document.GetOutputs( *node ) : document.GetInputs( *node ) ) : eastl::vector<PinInfo>{} };
            return address.mIndex < pins.size() ? eastl::string{ pins[address.mIndex].mName } : eastl::string{};
        } };

        if ( ed::BeginCreate() ) {
            ed::PinId a{};
            ed::PinId b{};

            if ( ed::QueryNewLink( &a, &b ) && a && b ) {
                auto source{ DecodePin( a.Get() ) };
                auto destination{ DecodePin( b.Get() ) };

                if ( !source.mOutput ) {
                    eastl::swap( source, destination );
                }

                // Try the link on a copy: the document validates types and cycles.
                auto trial{ document };
                const auto sourcePin{ pinName( source ) };
                const auto destinationPin{ pinName( destination ) };

                if ( source.mOutput && !destination.mOutput && trial.Connect( source.mNode, sourcePin, destination.mNode, destinationPin ) ) {
                    if ( ed::AcceptNewItem() ) {
                        changed |= document.Connect( source.mNode, sourcePin, destination.mNode, destinationPin );
                    }
                }
                else {
                    ed::RejectNewItem( kRejectColor );
                }
            }

            ed::PinId origin{};

            if ( ed::QueryNewNode( &origin ) && origin && ed::AcceptNewItem() ) {
                mNodeSearch.Open( origin.Get(), ImGui::GetMousePos() );
            }
        }

        ed::EndCreate();

        if ( ed::BeginDelete() ) {
            ed::LinkId link{};

            while ( ed::QueryDeletedLink( &link ) ) {
                if ( ed::AcceptDeletedItem() ) {
                    const auto value{ link.Get() / kIdStride };
                    const auto node{ value >> kPinNodeShift };
                    const auto *target{ document.FindNode( node ) };

                    if ( target ) {
                        const auto inputs{ document.GetInputs( *target ) };
                        const auto index{ value & kPinIndexMask };

                        if ( index < inputs.size() ) {
                            document.Disconnect( node, inputs[index].mName );
                            changed = true;
                        }
                    }
                }
            }

            ed::NodeId node{};

            while ( ed::QueryDeletedNode( &node ) ) {
                if ( ed::AcceptDeletedItem() ) {
                    const auto id{ node.Get() / kIdStride };
                    document.RemoveNode( id );
                    document.RemoveFrame( id );
                    mTextures.erase( id );
                    changed = true;
                }
            }
        }

        ed::EndDelete();
        return changed;
    }

    auto MaterialGraphEditor::DrawNodeSearch( MaterialDocument &document ) -> bool {
        if ( !mNodeSearch.Begin( "Material nodes" ) ) {
            return false;
        }

        // Like Blender's and Blueprint's wire-drop menus: only nodes with a pin that fits the
        // dragged one, connected to it when chosen.
        // https://dev.epicgames.com/documentation/unreal-engine/nodes-in-unreal-engine
        const auto originID{ mNodeSearch.GetOriginPin() };
        const auto origin{ originID ? eastl::optional<PinAddress>{ DecodePin( originID ) } : eastl::nullopt };
        const auto *originNode{ origin ? document.FindNode( origin->mNode ) : nullptr };
        const auto originPins{ originNode ? ( origin->mOutput ? document.GetOutputs( *originNode ) : document.GetInputs( *originNode ) ) : eastl::vector<PinInfo>{} };
        const auto *originPin{ origin && origin->mIndex < originPins.size() ? &originPins[origin->mIndex] : nullptr };
        bool changed{};
        bool found{};

        for ( const auto &descriptor: NodeLibrary::Get().GetNodes() ) {
            const bool groupNode{ descriptor.mType == kGroupInputNode || descriptor.mType == kGroupOutputNode };

            if ( changed || ( groupNode && !document.IsFunction() ) ||
                 ( !document.IsFunction() && !( descriptor.mDomains & DomainBit( document.GetDomain() ) ) ) ) {
                continue;
            }

            eastl::optional<core::usize> socket{};

            if ( originPin ) {
                socket = FindCompatiblePin( origin->mOutput ? descriptor.mInputs : descriptor.mOutputs, originPin->mType );

                if ( !socket ) {
                    continue;
                }
            }

            const auto label{ string::Format( "{} / {}", GetCategoryName( descriptor.mCategory ), descriptor.mLabel ) };

            if ( !mNodeSearch.IsMatch( label.c_str() ) ) {
                continue;
            }

            found = true;

            if ( !ImGui::Selectable( label.c_str() ) ) {
                continue;
            }

            const auto position{ mNodeSearch.GetPosition() };
            const auto id{ document.AddNode( descriptor.mType, { position.x, position.y } ) };

            if ( id != kInvalidNodeID ) {
                ed::SetNodePosition( id * kIdStride + kNodeTag, position );

                if ( originPin && socket ) {
                    const auto &pins{ origin->mOutput ? descriptor.mInputs : descriptor.mOutputs };
                    const auto target{ pins[*socket].mName };

                    if ( origin->mOutput ) {
                        document.Connect( origin->mNode, originPin->mName, id, target );
                    }
                    else {
                        document.Connect( id, target, origin->mNode, originPin->mName );
                    }
                }

                changed = true;
            }

            ImGui::CloseCurrentPopup();
        }

        if ( !found ) {
            ImGui::TextDisabled( "No compatible nodes." );
        }

        mNodeSearch.End();
        return changed;
    }

    auto MaterialGraphEditor::DrawColorPopup( MaterialDocument &document ) -> bool {
        if ( mOpenColorPopup ) {
            ImGui::OpenPopup( "Material color" );
            mOpenColorPopup = false;
        }

        bool changed{};

        if ( !ImGui::BeginPopup( "Material color" ) ) {
            return false;
        }

        auto *node{ document.FindNode( mColorTarget.mNode ) };

        if ( !node ) {
            ImGui::CloseCurrentPopup();
        }
        else if ( mColorTarget.mPin.empty() ) {
            ImGui::SetNextItemWidth( kColorPickerWidth );
            changed = ImGui::ColorPicker4( "##Color", &node->mSettings.mValue.mNumber.x, ImGuiColorEditFlags_Float );
        }
        else {
            const auto inputs{ document.GetInputs( *node ) };
            const auto pin{ eastl::find_if( inputs.begin(), inputs.end(), [this]( const PinInfo &info ) { return info.mName == mColorTarget.mPin; } ) };

            if ( pin == inputs.end() ) {
                ImGui::CloseCurrentPopup();
            }
            else {
                auto value{ document.GetInputValue( *node, *pin ) };
                ImGui::SetNextItemWidth( kColorPickerWidth );

                if ( ImGui::ColorPicker4( "##Color", &value.mNumber.x, ImGuiColorEditFlags_Float ) ) {
                    changed = document.SetInputValue( node->mID, pin->mName, value );
                }
            }
        }

        ImGui::EndPopup();
        return changed;
    }

    auto MaterialGraphEditor::DrawTexturePreview( NodeID node, const filesystem::Path &path, bool committed ) -> void {
        if ( path.IsEmpty() ) {
            mTextures.erase( node );
            return;
        }

        auto &preview{ mTextures[node] };

        if ( !( preview.mPath == path ) ) {
            preview = TexturePreview{ .mPath = path };
        }

        // A watcher can retire the registry entry while the path stays the same.
        if ( preview.mRequest && preview.mRequest.GetState() == asset::AssetState::eUnloaded ) {
            preview.mRequest = {};
            preview.mError.clear();
        }

        if ( committed && !preview.mRequest && preview.mError.empty() ) {
            try {
                std::error_code error{};

                if ( !std::filesystem::is_regular_file( path.GetPathTyped<std::filesystem::path>(), error ) ) {
                    preview.mError = MKT_LOC( "material_graph_editor_select_an_existing_image_file" ).c_str();
                }
                else {
                    preview.mRequest = asset::AssetRegistryService::Get()->Load<asset::Texture>(
                        asset::TextureLoadDescription{ .mPath = path, .mPriority = asset::LoadPriority::eBackground } );
                }
            }
            catch ( const std::exception &error ) {
                preview.mError = error.what();
            }
        }

        const float start{ ImGui::GetCursorPosY() };
        const auto asset{ preview.mRequest.GetIfReady() };
        const auto resident{ asset ? asset->GetResource() : renderer::rhi::TextureHandle{} };

        if ( resident && resident->GetDimension() == renderer::rhi::TextureDimension::eTexture2D ) {
            const float ratio{ core::as<float>( resident->GetWidth() ) / glm::max( 1u, resident->GetHeight() ) };
            const ImVec2 size{ ratio >= 1.0f ? kPreviewExtent : kPreviewExtent * ratio, ratio >= 1.0f ? kPreviewExtent / ratio : kPreviewExtent };
            imgui::widget::Image( resident, size );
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
                ImGui::TextColored( kErrorColor, "%s", MKT_LOC( "material_graph_editor_image_unavailable" ).c_str() );
                ImGui::TextWrapped( "%s", preview.mError.c_str() );
            }

            ImGui::PopTextWrapPos();

            if ( !preview.mError.empty() && ImGui::SmallButton( imgui::widget::LocalizedLabel( "material_graph_editor_retry_image", "Retry image" ).c_str() ) ) {
                preview.mRequest = {};
                preview.mError.clear();
            }
        }

        // Reserve the space while loading, so a finished thumbnail does not grow the node
        // over its neighbours.
        if ( const float used{ ImGui::GetCursorPosY() - start }; used < kPreviewExtent ) {
            ImGui::Dummy( { kPreviewExtent, kPreviewExtent - used } );
        }
    }

    auto MaterialGraphEditor::Render( MaterialGraphState &graph, core::cstr surfaceLabel ) -> bool {
        auto &document{ graph.EditDocument() };
        imgui::NodeEditorScope scope{ mContext };
        const auto previousStyle{ ed::GetStyle() };
        imgui::ApplyBlueprintStyle();
        bool changed{};

        ImGui::TextDisabled( "Drag a pin into empty space to add a compatible node. Right-click for all nodes." );
        mCanvasTooltip.clear();
        ed::Begin( "Material authoring" );

        changed |= DrawFrames( document );

        // Errors of the last compile, shown on their nodes.
        eastl::unordered_map<NodeID, eastl::string> errors{};

        for ( const auto &diagnostic: graph.GetDiagnostics() ) {
            auto &message{ errors[diagnostic.mNode] };
            message += message.empty() ? "" : "\n";
            message += diagnostic.mMessage;
        }

        for ( auto &node: document.GetNodes() ) {
            const auto error{ errors.find( node.mID ) };
            changed |= DrawNode( document, node, surfaceLabel, error != errors.end() ? &error->second : nullptr );
        }

        changed |= EditLinks( document );

        if ( ed::ShowBackgroundContextMenu() ) {
            mNodeSearch.Open( 0, ImGui::GetMousePos() );
        }

        ed::End();

        if ( !mCanvasTooltip.empty() ) {
            ImGui::SetTooltip( "%s", mCanvasTooltip.c_str() );
        }

        changed |= DrawNodeSearch( document );
        changed |= DrawColorPopup( document );
        changed |= DrawChoicePopup( document );
        ed::GetStyle() = previousStyle;

        if ( mRestoreLayout ) {
            ed::ClearSelection();
            ed::NavigateToContent();
            mRestoreLayout = false;
        }

        return changed;
    }
}// namespace mikoto::editor
