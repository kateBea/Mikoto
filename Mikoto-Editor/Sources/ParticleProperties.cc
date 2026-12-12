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

#include <EASTL/algorithm.h>

#include <Application/ParticleProperties.hh>
#include <Application/MaterialProperties.hh>
#include <Application/PropertyWidgets.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/LocalizationService.hh>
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
    static auto GetModuleLabel( const renderer::ParticleModuleDescriptor &descriptor ) -> eastl::string {
        return MKT_LOC( string::Format( "particle_module_{}", descriptor.mKey ) );
    }

    static auto GetParameterRow( const renderer::ParticleParameterDescriptor &descriptor ) -> eastl::string {
        return ParticleControlRow( string::Format( "particle_parameter_{}", descriptor.mKey ).c_str() );
    }

    // Curve keys as rows of age and value; the curve stays sorted after every edit.
    static auto DrawParticleCurve( renderer::ParticleCurve &curve, bool color ) -> bool {
        static constexpr core::f32 kNewKeyAge{ 0.5f };

        bool changed{};
        core::u32 removed{ renderer::ParticleCurve::kMaxKeys };

        for ( core::u32 index{}; index < curve.mCount; ++index ) {
            ImGui::PushID( static_cast<core::i32>( index ) );

            const auto spacing{ ImGui::GetStyle().ItemSpacing.x };
            const auto removeWidth{ ImGui::GetFrameHeight() };
            const auto ageWidth{ ImGui::GetContentRegionAvail().x * 0.3f };

            ImGui::SetNextItemWidth( ageWidth );
            changed |= ImGui::DragFloat( "##Age", &curve.mTimes[index], 0.005f, 0.0f, 1.0f, "%.3f" );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( eastl::max( 1.0f, ImGui::GetContentRegionAvail().x - removeWidth - spacing ) );

            if ( color ) {
                changed |= ImGui::ColorEdit4( "##Value", &curve.mValues[index].x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float );
            }
            else {
                changed |= ImGui::DragFloat( "##Value", &curve.mValues[index].x, 0.01f );
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( curve.mCount == 1 );

            if ( imgui::widget::IconButton( "##RemoveKey", ICON_MD_CLOSE, { removeWidth, removeWidth } ) ) {
                removed = index;
            }

            ImGui::EndDisabled();
            ImGui::PopID();
        }

        if ( removed < curve.mCount ) {
            curve.RemoveKey( removed );
            changed = true;
        }

        ImGui::BeginDisabled( curve.mCount == renderer::ParticleCurve::kMaxKeys );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "particle_curve_add_key", "AddKey" ).c_str(), { -1, 0 } ) ) {
            curve.AddKey( kNewKeyAge, curve.Evaluate( kNewKeyAge ) );
            changed = true;
        }

        ImGui::EndDisabled();

        if ( changed ) {
            curve.Sanitize();
        }

        return changed;
    }

    static auto DrawParticleParameter( const renderer::ParticleParameterDescriptor &descriptor, renderer::ParticleParameter &parameter ) -> bool {
        using Kind = renderer::ParticleParameterKind;

        const auto label{ GetParameterRow( descriptor ) };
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
                return ImGui::ColorEdit4( label.c_str(), &value.x, ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float );

            case Kind::eBool: {
                bool enabled{ value.x != 0.0f };
                const bool changed{ imgui::CheckBox( label, enabled ) };
                value.x = enabled ? 1.0f : 0.0f;
                return changed;
            }

            case Kind::eEnum: {
                const auto selected{ static_cast<core::usize>( value.x ) };
                const auto preview{ string::Format( "particle_option_{}", descriptor.mOptions[selected] ) };
                bool changed{};

                if ( ImGui::BeginCombo( label.c_str(), MKT_LOC( preview ).c_str() ) ) {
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
                return DrawParticleCurve( parameter.mCurve, descriptor.mKind == Kind::eColorCurve );
        }

        return false;
    }

    // One stack: module headers with enable, reorder and remove, their parameters, and an add menu.
    static auto DrawParticleStack( renderer::ParticleStage stage, eastl::vector<renderer::ParticleModule> &stack ) -> bool {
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

            changed |= ImGui::Checkbox( "##Enabled", &module.mEnabled );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "particle_module_enabled" ).c_str() );
            ImGui::SameLine();

            // The reorder and remove buttons sit at the right end of the header row.
            const auto buttons{ 3.0f * ( ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x ) };
            const auto headerStart{ ImGui::GetCursorPosX() };
            const auto rowEnd{ headerStart + ImGui::GetContentRegionAvail().x };
            const bool open{ ImGui::TreeNodeEx( "##Module", ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth, "%s", GetModuleLabel( descriptor ).c_str() ) };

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
                        changed |= DrawParticleParameter( descriptor.mParameters[parameter], module.mParameters[parameter] );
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
            for ( const auto &descriptor: renderer::GetParticleModuleDescriptors() ) {
                if ( descriptor.AllowsStage( stage ) && ImGui::Selectable( GetModuleLabel( descriptor ).c_str() ) ) {
                    stack.push_back( renderer::ParticleModule::Create( descriptor.mType ) );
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

    static auto DrawParticleSprite( renderer::ParticleSpriteSettings &sprite ) -> bool {
        static constexpr core::cstr kFacing[]{ "camera", "velocity", "fixed_axis" };
        static constexpr core::cstr kBlend[]{ "alpha", "additive" };
        static constexpr core::cstr kFlipbookMode[]{ "by_age", "random" };
        static constexpr core::i32 kMaxFlipbookCells{ 64 };

        bool changed{};

        changed |= DrawParticleEnum( "particle_sprite_facing", sprite.mFacing, "particle_facing_", kFacing );
        changed |= DrawParticleEnum( "particle_sprite_blend", sprite.mBlend, "particle_blend_", kBlend );

        if ( sprite.mFacing == renderer::ParticleFacing::eFixedAxis ) {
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

            if ( sprite.mFlipbookMode == renderer::ParticleFlipbookMode::eByAge ) {
                changed |= DrawFloatProperty( ParticleControlRow( "particle_flipbook_cycles" ), &sprite.mFlipbookCycles, { 0.01f, 100 }, "%.2f", true );
            }
        }

        return changed;
    }

    auto DrawParticleEmitterDescription( renderer::ParticleEmitterDescription &description ) -> bool {
        bool changed{};

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "particle_emitter_properties", "EmitterProperties" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) &&
             BeginParticleSettingsRows( "##EmitterProperties" ) ) {
            auto capacity{ core::as<core::i32>( description.mCapacity ) };
            changed |= imgui::widget::CircleInt( ParticleControlRow( "particle_simulation_capacity" ), &capacity, 1, renderer::kMaxEmitterParticles );
            description.mCapacity = core::as<core::u32>( eastl::max( 1, capacity ) );

            changed |= imgui::CheckBox( ParticleControlRow( "particle_simulation_loop" ), description.mLooping );
            changed |= DrawFloatProperty( ParticleControlRow( "particle_simulation_duration" ), &description.mDuration, { 0.02f, 3600 }, "%.3f", true );
            changed |= ImGui::InputScalar( ParticleControlRow( "particle_simulation_seed" ).c_str(), ImGuiDataType_U32, &description.mSeed );

            ImGui::EndTable();
        }

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "particle_sprite_renderer", "SpriteRenderer" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) &&
             BeginParticleSettingsRows( "##SpriteRenderer" ) ) {
            changed |= DrawParticleSprite( description.mSprite );
            ImGui::EndTable();
        }

        for ( core::u32 index{}; index < renderer::kParticleStageCount; ++index ) {
            const auto stage{ static_cast<renderer::ParticleStage>( index ) };
            const auto key{ string::Format( "particle_stage_{}", renderer::GetParticleStageKey( stage ) ) };
            const auto header{ string::Format( "{}###{}", MKT_LOC( key ).c_str(), key.c_str() ) };

            if ( ImGui::CollapsingHeader( header.c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                ImGui::PushID( key.c_str() );
                changed |= DrawParticleStack( stage, description.GetStack( stage ) );
                ImGui::PopID();
            }
        }

        if ( changed ) {
            description.Sanitize();
        }

        return changed;
    }

    auto DrawParticleMaterial( material::ParticleMaterial &material ) -> bool {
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
            if ( imgui::CheckBox( ParticleControlRow( "particle_material_bloom" ).c_str(), bloom ) ) {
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
                chooseTexture = imgui::PushImageButton( "##ParticleTexturePreview",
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

    auto DrawParticleEmitterMaterial( material::ParticleMaterialHandle &material, bool sandbox ) -> bool {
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

            if ( !dynamic_cast<const material::ParticleMaterial *>( loaded.GetPtr() ) ) {
                MKT_THROW_RUNTIME_ERROR( MKT_LOC( "particle_effect_invalid_material" ).c_str() );
            }

            material = loaded.As<material::ParticleMaterial>();
            hasChanged = true;
        }

        if ( create ) {
            material = material::ParticleMaterialHandle::New( material::ParticleMaterialDescription{} );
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
                ImGui::BeginDisabled( sandbox );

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
