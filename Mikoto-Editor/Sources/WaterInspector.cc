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

#include <EASTL/array.h>
#include <EASTL/span.h>

#include <glm/gtc/type_ptr.hpp>

#include <Application/BackgroundTasks.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/WaterInspector.hh>
#include <Application/WaterTools.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/AssetTexture.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>

#include <Scene/Component.hh>
#include <Scene/Components/RiverComponent.hh>
#include <Scene/Components/SeaState.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    using Appearance = scene::WaterAppearanceSettings;
    using FftSettings = scene::WaterSimulationComponent::FftSettings;

    static constexpr int kMostCells{ 1024 };
    static constexpr f32 kTextureButtonRows{ 2.0f };

    // A number of a settings struct, as a row.
    template<typename SettingsType>
    struct Number {
        core::cstr mKey{};// Its label; its tooltip is the same key with "_help", when mHasHelp.
        f32 SettingsType::*mValue{};
        float2 mRange{};
        core::cstr mFormat{ "%.2f" };
        bool mHasHelp{};
    };

    static constexpr Number<Appearance> kLight[]{
        { "water_crest_light", &Appearance::mCrestLight, { 0.0f, 4.0f }, "%.2f", true },
    };

    static constexpr Number<Appearance> kCaustics[]{
        { "water_caustics_strength", &Appearance::mCausticsStrength, { 0.0f, 2.0f } },
        { "water_caustics_scale", &Appearance::mCausticsScale, { .01f, 4.0f }, "%.2f /m" },
        { "water_caustics_depth", &Appearance::mCausticsDepth, { .1f, 100.0f }, "%.1f m" },
    };

    static constexpr Number<Appearance> kFoamTexture[]{
        { "water_foam_tiling", &Appearance::mFoamTextureTiling, { .001f, 4.0f }, "%.3f /m" },
        { "water_foam_mask_strength", &Appearance::mFoamTextureStrength, { 0.0f, 1.0f } },
        { "water_foam_contrast", &Appearance::mFoamTextureContrast, { .1f, 4.0f } },
    };

    static constexpr Number<Appearance> kDetailNormal[]{
        { "water_normal_tiling", &Appearance::mDetailNormalTiling, { .001f, 4.0f }, "%.3f /m" },
        { "water_normal_strength", &Appearance::mDetailNormalStrength, { 0.0f, 2.0f } },
    };

    static constexpr Number<Appearance> kShore[]{
        { "water_shore_foam_depth", &Appearance::mShoreFoamDepth, { .01f, 10.0f }, "%.2f m" },
        { "water_shore_foam_amount", &Appearance::mShoreFoamAmount, { 0.0f, 1.0f } },
        { "water_shore_wave_speed", &Appearance::mShoreWaveSpeed, { 0.0f, 5.0f } },
        { "water_wave_depth", &Appearance::mWaveDepth, { .1f, 100.0f }, "%.2f m", true },
    };

    static constexpr Number<Appearance> kRipples[]{
        { "water_ripple_speed", &Appearance::mRippleSpeed, { .1f, 8.0f }, "%.2f m/s" },
        { "water_ripple_damping", &Appearance::mRippleDamping, { .05f, 8.0f }, "%.2f /s" },
        { "water_foam_spread", &Appearance::mFoamSpread, { 0.0f, 2.0f }, "%.2f m2/s" },
        { "water_foam_flow", &Appearance::mFoamWaveAdvection, { 0.0f, 2.0f } },
        { "water_foam_lifetime", &Appearance::mFoamLifetime, { .1f, 30.0f }, "%.2f s" },
    };

    static constexpr Number<Appearance> kUnderwater[]{
        { "water_anisotropy", &Appearance::mAnisotropy, { -.95f, .95f } },
        { "water_maximum_depth", &Appearance::mMaximumDepth, { .1f, 1000.0f }, "%.1f m" },
        { "water_underwater_blend", &Appearance::mUnderwaterBlend, { 0.0f, 50.0f }, "%.1f m", true },
    };

    static constexpr Number<Appearance> kScreen[]{
        { "water_screen_distance", &Appearance::mScreenTraceDistance, { 1.0f, 500.0f }, "%.1f m" },
        { "water_screen_thickness", &Appearance::mScreenTraceThickness, { .01f, 2.0f }, "%.3f m" },
    };

    static constexpr Number<FftSettings> kWind[]{
        { "water_fft_wind_speed", &FftSettings::mWindSpeed, { 0.0f, FftSettings::kMaxWindSpeed }, "%.1f" },
        { "water_fft_wind_direction", &FftSettings::mWindDirection, { -180.0f, 180.0f }, "%.1f" },
    };

    static constexpr Number<FftSettings> kWaves[]{
        { "water_amplitude", &FftSettings::mAmplitude, { 0.0f, FftSettings::kMaxAmplitude } },
        { "water_fft_choppiness", &FftSettings::mChoppiness, { 0.0f, FftSettings::kMaxChoppiness } },
    };

    static constexpr Number<FftSettings> kWindSea[]{
        { "water_wind_fetch", &FftSettings::mWindFetch, { 100.0f, 1000000.0f }, "%.0f m", true },
        { "water_peak_enhancement", &FftSettings::mPeakEnhancement, { 1.0f, 7.0f } },
    };

    static constexpr Number<FftSettings> kSwell[]{
        { "water_swell_height", &FftSettings::mSwellHeight, { 0.0f, 10.0f }, "%.2f m" },
        { "water_swell_period", &FftSettings::mSwellPeriod, { 1.0f, 30.0f }, "%.1f s" },
        { "water_swell_direction", &FftSettings::mSwellDirection, { -180.0f, 180.0f }, "%.1f" },
    };

    static constexpr Number<FftSettings> kFoam[]{
        { "water_foam_growth", &FftSettings::mFoamGrowth, { 0.0f, 20.0f }, "%.2f /s", true },
        { "water_foam_threshold", &FftSettings::mFoamThreshold, { 0.0f, 1.0f }, "%.2f", true },
        { "water_foam_decay", &FftSettings::mFoamDecay, { .01f, 5.0f }, "%.2f /s" },
        { "water_spray", &FftSettings::mSpray, { 0.0f, 4.0f }, "%.2f", true },
    };

    static constexpr Number<scene::RiverSettings> kRiver[]{
        { "river_width", &scene::RiverSettings::mWidth, { .5f, 500.0f }, "%.1f m", true },
        { "river_depth", &scene::RiverSettings::mDepth, { .05f, 100.0f }, "%.2f m" },
        { "river_speed", &scene::RiverSettings::mSpeed, { 0.0f, 20.0f }, "%.2f m/s", true },
        { "river_bank_foam", &scene::RiverSettings::mBankFoam, { 0.0f, 1.0f } },
        { "river_rapids_foam", &scene::RiverSettings::mRapidsFoam, { 0.0f, 1.0f } },
        { "river_join_length", &scene::RiverSettings::mJoinLength, { 0.0f, 200.0f }, "%.1f m", true },
    };

    // What light does in a kind of water.
    struct WaterLook {
        core::cstr mKey{};
        float3 mTint{};     // The colour of light after
        f32 mTintDepth{};   // this many metres.
        float3 mScattering{};
    };

    static constexpr eastl::array<WaterLook, 4> kLooks{ {
        { "water_look_clear", { .50f, .86f, .88f }, 10.0f, { .004f, .009f, .011f } },
        { "water_look_ocean", { .12f, .55f, .68f }, 10.0f, { .025f, .045f, .055f } },
        { "water_look_lake", { .20f, .42f, .26f }, 5.0f, { .030f, .055f, .035f } },
        { "water_look_muddy", { .42f, .30f, .14f }, 1.0f, { .350f, .270f, .170f } },
    } };

    static constexpr eastl::array<core::cstr, 4> kSeaStateKeys{ "sea_state_calm", "sea_state_breeze", "sea_state_rough", "sea_state_storm" };

    template<typename SettingsType, usize kCount>
    static auto DrawNumbers( SettingsType &settings, const Number<SettingsType> ( &numbers )[kCount] ) -> bool {
        bool changed{};

        for ( const auto &number: numbers ) {
            changed |= DrawFloatProperty( MKT_LOC( number.mKey ), &( settings.*number.mValue ), number.mRange, number.mFormat, true );

            if ( number.mHasHelp ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( ( eastl::string{ number.mKey } + "_help" ).c_str() ).c_str() );
            }
        }

        return changed;
    }

    static auto DrawSwitch( const core::cstr key, bool &value ) -> bool {
        return DrawSwitchProperty( MKT_LOC( key ), value );
    }

    static auto BeginSection( const core::cstr key, const bool isOpen = false ) -> bool {
        return ImGui::CollapsingHeader( MKT_LOC( key ).c_str(), isOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None );
    }

    // A list of localized choices.
    static auto DrawChoice( const core::cstr key, int &choice, eastl::span<const core::cstr> labelKeys ) -> bool {
        eastl::string items{};

        for ( const auto labelKey: labelKeys ) {
            items += MKT_LOC( labelKey );
            items += '\0';
        }

        return DrawComboProperty( MKT_LOC( key ), &choice, items.c_str() );
    }

    // Buttons side by side, as wide as the column; returns the one pressed, or none.
    static auto DrawButtonRow( eastl::span<const core::cstr> labelKeys, const int active = -1 ) -> int {
        const auto count{ static_cast<f32>( labelKeys.size() ) };
        const f32 width{ ( ImGui::GetContentRegionAvail().x - ( count - 1.0f ) * ImGui::GetStyle().ItemSpacing.x ) / count };
        int pressed{ -1 };

        for ( int index{}; index < static_cast<int>( labelKeys.size() ); ++index ) {
            if ( index > 0 ) {
                ImGui::SameLine();
            }

            if ( index == active ) {
                ImGui::PushStyleColor( ImGuiCol_Button, ImGui::GetStyleColorVec4( ImGuiCol_ButtonActive ) );
            }

            if ( ImGui::Button( imgui::widget::LocalizedLabel( labelKeys[index], labelKeys[index] ).c_str(), { width, 0.0f } ) ) {
                pressed = index;
            }

            if ( index == active ) {
                ImGui::PopStyleColor();
            }
        }

        return pressed;
    }

    // A texture as a picture, to click or to drop one on.
    static auto DrawTexture( const core::cstr key, const asset::AssetHandle<asset::Texture> &handle ) -> eastl::optional<filesystem::Path> {
        eastl::optional<filesystem::Path> chosen{};
        ImGui::PushID( key );
        ImGui::TextUnformatted( MKT_LOC( key ).c_str() );

        const auto image{ handle.GetIfReady() };
        const auto resource{ image ? image->GetResource() : asset::AssetRegistryService::Get()->GetDummyTexture() };
        const f32 side{ ImGui::GetFrameHeight() * kTextureButtonRows };
        bool browses{ imgui::widget::PushImageButton( "##Preview", imgui::ImGuiService::Get()->GetTextureID( resource ), { side, side } ) };

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                chosen = filesystem::Path{ static_cast<core::cstr>( payload->Data ) };
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine();
        ImGui::BeginGroup();
        const auto &path{ handle.GetRef().GetPath() };
        const eastl::string caption{ path.IsEmpty() ? eastl::string_view{ MKT_LOC( "water_choose_texture" ) } : path.GetFilename() };
        browses |= ImGui::Button( caption.c_str() );

        if ( !path.IsEmpty() && ImGui::Button( MKT_LOC( "water_clear_texture" ).c_str() ) ) {
            chosen = filesystem::Path{};
        }

        ImGui::EndGroup();

        if ( browses ) {
            const auto file{ filesystem::OpenFileDialog( { { "Image", "png,jpg,jpeg,tga,bmp,exr,hdr,ktx,ktx2" } } ) };

            if ( !file.IsEmpty() ) {
                chosen = file;
            }
        }

        ImGui::PopID();
        return chosen;
    }

    // The colour of the water and of what is under it.
    static auto DrawLook( scene::WaterRenderComponent &water, Appearance &appearance ) -> bool {
        static constexpr float2 kRoughnessRange{ .04f, 1.0f };
        static constexpr float2 kIorRange{ 1.0f, 2.5f };
        static constexpr float2 kTintDepthRange{ .001f, 1000.0f };

        auto parameters{ water.GetMaterial()->GetOpenPbr() };
        eastl::array<core::cstr, kLooks.size()> keys{};
        int active{ -1 };
        bool changed{};

        for ( usize index{}; index < kLooks.size(); ++index ) {
            const auto &look{ kLooks[index] };
            const bool isActive{ parameters.mTransmission.mColor == look.mTint && parameters.mTransmission.mDepth == look.mTintDepth && appearance.mScattering == look.mScattering };
            keys[index] = look.mKey;
            active = isActive ? static_cast<int>( index ) : active;
        }

        if ( const int pressed{ DrawButtonRow( keys, active ) }; pressed >= 0 ) {
            const auto &look{ kLooks[static_cast<usize>( pressed )] };
            parameters.mTransmission.mColor = look.mTint;
            parameters.mTransmission.mDepth = look.mTintDepth;
            appearance.mScattering = look.mScattering;
            changed = true;
        }

        // The tint is the colour light has left after its depth ( OpenPBR transmission ).
        bool isEdited{ changed };
        isEdited |= DrawColorProperty( MKT_LOC( "water_tint" ), glm::value_ptr( parameters.mTransmission.mColor ) );
        isEdited |= DrawFloatProperty( MKT_LOC( "water_tint_depth" ), &parameters.mTransmission.mDepth, kTintDepthRange, "%.3f m", true );
        isEdited |= DrawFloatProperty( MKT_LOC( "openpbr_weight" ), &parameters.mTransmission.mWeight, { 0.0f, 1.0f }, "%.3f", true );
        isEdited |= DrawColorProperty( MKT_LOC( "inspector_base_color" ), glm::value_ptr( parameters.mBase.mColor ) );
        isEdited |= DrawFloatProperty( MKT_LOC( "inspector_roughness" ), &parameters.mSpecular.mRoughness, kRoughnessRange, "%.3f", true );
        isEdited |= DrawFloatProperty( MKT_LOC( "openpbr_ior" ), &parameters.mSpecular.mIor, kIorRange, "%.3f", true );

        if ( isEdited ) {
            water.GetMaterial()->SetOpenPbr( parameters );
        }

        changed |= DrawSwitch( "water_scattering", appearance.mUnderwaterScatteringEnabled );
        changed |= DrawFloatVectorProperty( MKT_LOC( "water_scattering_color" ), glm::value_ptr( appearance.mScattering ), 3, { 0.0f, 1.0f }, "%.4f /m", true );
        return changed;
    }

    static auto DrawFoamSection( scene::WaterRenderComponent &water, Appearance &appearance ) -> bool {
        auto amount{ water.GetFoamAmount() };

        if ( DrawFloatProperty( MKT_LOC( "water_foam_amount" ), &amount, { 0.0f, 1.0f }, "%.3f", true ) ) {
            water.SetFoamAmount( amount );
        }

        if ( const auto path{ DrawTexture( "water_foam_mask", water.GetFoamTexture() ) } ) {
            water.SetFoamTexture( asset::AssetRef<asset::Texture>{ *path } );
        }

        bool changed{ DrawNumbers( appearance, kFoamTexture ) };

        if ( const auto path{ DrawTexture( "water_detail_normal", water.GetDetailNormalTexture() ) } ) {
            water.SetDetailNormalTexture( asset::AssetRef<asset::Texture>{ *path } );
        }

        changed |= DrawNumbers( appearance, kDetailNormal );
        changed |= DrawFloatVectorProperty( MKT_LOC( "water_texture_scroll" ), glm::value_ptr( appearance.mTextureScroll ), 2, { -2.0f, 2.0f }, "%.2f m/s", true );
        return changed;
    }

    static auto DrawGeometrySection( scene::WaterRenderComponent &water, Appearance &appearance ) -> bool {
        bool changed{};
        ImGui::BeginDisabled( appearance.mInfiniteOcean );
        changed |= DrawSwitch( "water_quadtree_geometry", appearance.mQuadtreeGeometry );
        ImGui::BeginDisabled( appearance.mQuadtreeGeometry );
        changed |= DrawSwitch( "water_adaptive_geometry", appearance.mAdaptiveGeometry );
        ImGui::EndDisabled();
        changed |= DrawFloatProperty( MKT_LOC( "water_geometry_focus" ), &appearance.mGeometryFocusRadius, { 1.0f, 200.0f }, "%.1f m", true );
        ImGui::EndDisabled();

        const auto resolution{ water.GetPlaneResolution() };
        int cellsX{ static_cast<int>( resolution.x ) };
        int cellsZ{ static_cast<int>( resolution.y ) };
        bool isDivided{ imgui::widget::CircleInt( MKT_LOC( "water_cells_x" ), &cellsX, 1, kMostCells ) };
        isDivided |= imgui::widget::CircleInt( MKT_LOC( "water_cells_z" ), &cellsZ, 1, kMostCells );

        if ( isDivided ) {
            water.SetPlaneResolution( float2{ cellsX, cellsZ } );
        }

        ImGui::Text( "%s: %u   %s: %u", MKT_LOC( "water_vertices" ).c_str(), static_cast<unsigned>( ( cellsX + 1 ) * ( cellsZ + 1 ) ),
            MKT_LOC( "water_triangles" ).c_str(), static_cast<unsigned>( cellsX * cellsZ * 2 ) );
        return changed;
    }

    static auto DrawDebugSection( scene::WaterRenderComponent &water ) -> void {
        static constexpr core::cstr kOverlays[]{ "render_debug_none", "render_debug_vertices", "render_debug_grid", "render_debug_vertices_grid" };
        static constexpr int kShowsVertices{ 1 };
        static constexpr int kShowsGrid{ 2 };

        WaterInspector::DrawDebugView( water );
        int overlay{ ( water.AreVerticesVisible() ? kShowsVertices : 0 ) | ( water.IsGridVisible() ? kShowsGrid : 0 ) };

        if ( DrawChoice( "water_overlay", overlay, kOverlays ) ) {
            water.SetShowVertices( ( overlay & kShowsVertices ) != 0 );
            water.SetShowGrid( ( overlay & kShowsGrid ) != 0 );
        }

        auto color{ water.GetDebugPreviewColor() };

        if ( DrawColorProperty( MKT_LOC( "render_debug_preview_color" ), glm::value_ptr( color ) ) ) {
            water.SetDebugPreviewColor( color );
        }
    }

    auto WaterInspector::DrawDebugView( scene::WaterRenderComponent &water ) -> void {
        static constexpr eastl::array<core::cstr, static_cast<usize>( scene::WaterDebugView::eCount )> kViews{
            "render_debug_none", "water_debug_height", "water_debug_slope", "water_debug_foam", "water_debug_cascades"
        };
        auto view{ static_cast<int>( water.GetDebugView() ) };

        if ( DrawChoice( "render_debug_view", view, kViews ) ) {
            water.SetDebugView( static_cast<scene::WaterDebugView>( view ) );
        }
    }

    auto WaterInspector::DrawSurface( EditorState &state, scene::Actor &actor ) -> void {
        // The enumeration has custom meshes between the two, which nothing draws yet.
        static constexpr core::cstr kShapes[]{ "water_plane", "water_river" };
        static constexpr float2 kSizeRange{ .01f, 100000.0f };

        auto &water{ actor.GetComponent<scene::WaterRenderComponent>() };
        auto appearance{ water.GetAppearance() };
        int shape{ water.GetShape() == scene::WaterShape::eRiver ? 1 : 0 };
        bool changed{};
        ImGui::PushID( "##WaterSurface" );

        if ( DrawChoice( "water_shape", shape, kShapes ) ) {
            water.SetShape( shape == 1 ? scene::WaterShape::eRiver : scene::WaterShape::ePlane );
        }

        const bool isRiver{ water.GetShape() == scene::WaterShape::eRiver };

        if ( isRiver && !actor.HasComponent<scene::RiverComponent>() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "water_river_missing" ).c_str() );
        }

        if ( !isRiver ) {
            changed |= DrawSwitch( "water_infinite", appearance.mInfiniteOcean );
            ImGui::BeginDisabled( appearance.mInfiniteOcean );
            auto size{ water.GetPlaneDimensions() };
            bool isResized{ DrawFloatProperty( MKT_LOC( "water_width" ), &size.x, kSizeRange, "%.2f", true ) };
            isResized |= DrawFloatProperty( MKT_LOC( "water_depth" ), &size.y, kSizeRange, "%.2f", true );
            ImGui::EndDisabled();

            if ( isResized ) {
                water.SetPlaneDimensions( size );
            }
        }

        if ( BeginSection( "water_section_look", true ) ) {
            changed |= DrawLook( water, appearance );
        }

        if ( BeginSection( "water_section_light" ) ) {
            changed |= DrawNumbers( appearance, kLight );
            changed |= DrawSwitch( "water_caustics", appearance.mCausticsEnabled );
            ImGui::BeginDisabled( !appearance.mCausticsEnabled );
            changed |= DrawSwitch( "water_wave_caustics", appearance.mWaveCausticsEnabled );
            changed |= DrawNumbers( appearance, kCaustics );
            ImGui::EndDisabled();
        }

        if ( BeginSection( "water_section_foam" ) ) {
            changed |= DrawFoamSection( water, appearance );
        }

        if ( BeginSection( "water_section_shore" ) ) {
            changed |= DrawSwitch( "water_shore_foam", appearance.mShoreFoamEnabled );
            changed |= DrawNumbers( appearance, kShore );
            changed |= DrawSwitch( "water_interactions", appearance.mInteractionsEnabled );
            changed |= DrawNumbers( appearance, kRipples );
        }

        if ( BeginSection( "water_section_underwater" ) ) {
            changed |= DrawNumbers( appearance, kUnderwater );
        }

        if ( BeginSection( "water_screen_optics" ) ) {
            changed |= DrawSwitch( "water_reflection_filter", appearance.mDistantReflectionFiltering );
            changed |= DrawSwitch( "water_depth_refraction", appearance.mDepthBasedRefractionEnabled );
            changed |= DrawSwitch( "water_screen_reflections", appearance.mScreenSpaceReflectionsEnabled );
            changed |= DrawSwitch( "water_screen_refraction", appearance.mScreenSpaceRefractionEnabled );
            changed |= DrawNumbers( appearance, kScreen );
        }

        if ( !isRiver && BeginSection( "water_section_geometry" ) ) {
            changed |= DrawGeometrySection( water, appearance );
        }

        if ( BeginSection( "water_section_debug" ) ) {
            DrawDebugSection( water );
        }

        if ( changed ) {
            water.SetAppearance( appearance );
        }

        ImGui::BeginDisabled( state.mViewerMode || !actor.HasComponent<scene::WaterSimulationComponent>() );

        if ( ImGui::Button( MKT_LOC( "water_add_spray" ).c_str(), { -1.0f, 0.0f } ) ) {
            AddSeaSpray( state, actor );
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "water_add_spray_help" ).c_str() );
        ImGui::PopID();
    }

    auto WaterInspector::DrawSeaStates( scene::WaterSimulationComponent &water, const f32 seconds ) -> void {
        const auto presets{ scene::SeaState::GetPresets() };
        const auto &settings{ water.GetBlend() ? water.GetBlend()->mTarget : water.GetFftSettings() };
        int active{ -1 };

        for ( usize index{}; index < presets.size(); ++index ) {
            active = presets[index].Apply( settings ) == settings ? static_cast<int>( index ) : active;
        }

        const auto change{ [&]( const scene::SeaState &state ) {
            water.SetType( scene::WaterSimulationType::eFastFourierTransform );

            if ( seconds > 0.0f ) {
                water.BlendTo( state, seconds );
            }
            else {
                water.SetSeaState( state );
            }
        } };

        ImGui::PushID( "##SeaStates" );

        if ( const int pressed{ DrawButtonRow( kSeaStateKeys, active ) }; pressed >= 0 ) {
            change( presets[static_cast<usize>( pressed )] );
        }

        static constexpr core::cstr kFileButtons[]{ "sea_state_load", "sea_state_save" };
        const filesystem::FileDialogPair filter{ MKT_LOC( "sea_state_asset" ).c_str(), scene::SeaState::kExtension + 1 };
        const int file{ DrawButtonRow( kFileButtons ) };

        if ( file == 0 ) {
            const auto path{ filesystem::OpenFileDialog( { filter } ) };

            if ( const auto state{ path.IsEmpty() ? eastl::nullopt : scene::SeaState::Load( path ) } ) {
                change( *state );
            }
        }
        else if ( file == 1 ) {
            const auto path{ filesystem::SaveFileDialog( "Sea.mktsea", { filter } ) };

            if ( !path.IsEmpty() ) {
                auto state{ scene::SeaState::From( settings ) };
                state.mName = path.GetStem();
                ( void )scene::SeaState::Save( path, state );
            }
        }

        ImGui::PopID();
    }

    static auto DrawFft( FftSettings &settings ) -> bool {
        static constexpr core::cstr kSpectra[]{ "water_spectrum_phillips", "water_spectrum_jonswap", "water_spectrum_tma" };
        static constexpr core::cstr kSpreadings[]{ "water_spreading_cosine", "water_spreading_wavelength" };
        bool changed{};

        if ( BeginSection( "water_section_wind", true ) ) {
            changed |= DrawSwitch( "water_fft_use_world_wind", settings.mUseWorldWind );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "water_fft_use_world_wind_help" ).c_str() );
            ImGui::BeginDisabled( settings.mUseWorldWind );
            changed |= DrawNumbers( settings, kWind );
            ImGui::EndDisabled();
            changed |= DrawNumbers( settings, kWaves );
        }

        if ( BeginSection( "water_section_foam", true ) ) {
            changed |= DrawNumbers( settings, kFoam );
        }

        if ( settings.mSpectrum != scene::WaterSpectrumType::ePhillips && BeginSection( "water_swell", true ) ) {
            changed |= DrawNumbers( settings, kSwell );
            ImGui::BeginDisabled( settings.mSpreading != scene::WaterSpreading::eDonelanBanner );
            changed |= DrawFloatProperty( MKT_LOC( "water_swell_elongation" ), &settings.mSwellElongation, { 0.0f, 1.0f }, "%.2f", true );
            ImGui::EndDisabled();
        }

        if ( BeginSection( "water_section_spectrum" ) ) {
            auto spectrum{ static_cast<int>( settings.mSpectrum ) };

            if ( DrawChoice( "water_fft_spectrum", spectrum, kSpectra ) ) {
                settings.mSpectrum = static_cast<scene::WaterSpectrumType>( spectrum );
                changed = true;
            }

            if ( settings.mSpectrum != scene::WaterSpectrumType::ePhillips ) {
                changed |= DrawNumbers( settings, kWindSea );
                auto spreading{ static_cast<int>( settings.mSpreading ) };

                if ( DrawChoice( "water_spreading", spreading, kSpreadings ) ) {
                    settings.mSpreading = static_cast<scene::WaterSpreading>( spreading );
                    changed = true;
                }

                ImGui::BeginDisabled( settings.mSpreading == scene::WaterSpreading::eDonelanBanner );
                changed |= DrawFloatProperty( MKT_LOC( "water_directional_spread" ), &settings.mDirectionalSpread, { 1.0f, 64.0f }, "%.1f", true );
                ImGui::EndDisabled();
            }

            if ( settings.mSpectrum == scene::WaterSpectrumType::eTma ) {
                changed |= DrawFloatProperty( MKT_LOC( "water_spectrum_depth" ), &settings.mWaterDepth, { .5f, 10000.0f }, "%.1f m", true );
            }

            auto cascades{ static_cast<int>( settings.mCascadeCount ) - 1 };

            if ( DrawComboProperty( MKT_LOC( "water_fft_cascades" ), &cascades, "1\0002\0003\0" ) ) {
                settings.mCascadeCount = static_cast<u32>( cascades + 1 );
                changed = true;
            }

            changed |= DrawFloatProperty( MKT_LOC( "water_fft_patch_length" ), &settings.mPatchLength,
                { FftSettings::kMinPatchLength, FftSettings::kMaxPatchLength }, "%.1f", true );
            changed |= ImGui::InputScalar( PropertyLabel( MKT_LOC( "inspector_random_seed" ) ).c_str(), ImGuiDataType_U32, &settings.mSeed );
        }

        return changed;
    }

    static auto DrawAnalyticWaves( scene::WaterSimulationComponent &water ) -> void {
        ImGui::TextWrapped( "%s", MKT_LOC( "water_wave_units" ).c_str() );
        auto waves{ water.GetWaves() };
        bool changed{};
        auto removed{ waves.size() };

        for ( usize index{}; index < waves.size(); ++index ) {
            ImGui::PushID( static_cast<int>( index ) );

            if ( ImGui::TreeNodeEx( "##Wave", ImGuiTreeNodeFlags_DefaultOpen, "%s %u", MKT_LOC( "water_wave" ).c_str(), static_cast<unsigned>( index + 1 ) ) ) {
                auto &wave{ waves[index] };
                f32 direction{ glm::degrees( glm::atan( wave.mDirection.y, wave.mDirection.x ) ) };

                if ( DrawFloatProperty( MKT_LOC( "water_direction" ), &direction, { -180.0f, 180.0f }, "%.1f", true ) ) {
                    wave.mDirection = { glm::cos( glm::radians( direction ) ), glm::sin( glm::radians( direction ) ) };
                    changed = true;
                }

                changed |= DrawFloatProperty( MKT_LOC( "water_amplitude" ), &wave.mAmplitude, { 0.0f, 100.0f }, "%.2f", true );
                changed |= DrawFloatProperty( MKT_LOC( "water_wavelength" ), &wave.mWavelength, { .01f, 10000.0f }, "%.2f", true );
                changed |= DrawFloatProperty( MKT_LOC( "water_speed" ), &wave.mSpeed, { -100.0f, 100.0f }, "%.2f", true );
                changed |= DrawFloatProperty( MKT_LOC( "water_phase" ), &wave.mPhaseOffset, { -glm::two_pi<f32>(), glm::two_pi<f32>() }, "%.2f", true );

                if ( ImGui::Button( MKT_LOC( "water_remove_wave" ).c_str() ) ) {
                    removed = index;
                }

                ImGui::TreePop();
            }

            ImGui::PopID();
        }

        if ( removed < waves.size() ) {
            waves.erase( waves.begin() + removed );
            changed = true;
        }

        if ( changed ) {
            water.SetWaves( eastl::move( waves ) );
        }

        static constexpr core::cstr kButtons[]{ "water_add_wave", "water_clear_waves" };
        const int pressed{ DrawButtonRow( kButtons ) };

        // A full list takes no more.
        if ( pressed == 0 ) {
            water.AddWave( {} );
        }
        else if ( pressed == 1 ) {
            water.ClearWaves();
        }
    }

    auto WaterInspector::DrawSimulation( scene::WaterSimulationComponent &water ) -> void {
        static constexpr core::cstr kTypes[]{ "water_sines", "water_gerstner", "water_fft" };
        ImGui::PushID( "##WaterSimulation" );
        auto type{ static_cast<int>( water.GetType() ) };

        if ( DrawChoice( "water_simulation_type", type, kTypes ) ) {
            water.SetType( static_cast<scene::WaterSimulationType>( type ) );
        }

        const bool isFft{ water.GetType() == scene::WaterSimulationType::eFastFourierTransform };

        if ( isFft ) {
            DrawSeaStates( water, 0.0f );
        }

        auto timeScale{ water.GetTimeScale() };

        if ( DrawFloatProperty( MKT_LOC( "water_time_scale" ), &timeScale, { 0.0f, 10.0f }, "%.2f", true ) ) {
            water.SetTimeScale( timeScale );
        }

        if ( ImGui::Button( MKT_LOC( "water_reset_time" ).c_str() ) ) {
            water.ResetTime();
        }

        if ( water.GetType() == scene::WaterSimulationType::eGerstner ) {
            auto steepness{ water.GetSteepness() };

            if ( DrawFloatProperty( MKT_LOC( "water_steepness" ), &steepness, { 0.0f, .95f }, "%.3f", true ) ) {
                water.SetSteepness( steepness );
            }
        }

        if ( !isFft ) {
            DrawAnalyticWaves( water );
        }
        else if ( auto settings{ water.GetFftSettings() }; DrawFft( settings ) ) {
            water.SetFftSettings( settings );
        }

        ImGui::PopID();
    }

    auto WaterInspector::DrawInteractor( scene::WaterInteractorComponent &interactor ) -> void {
        ImGui::PushID( "##WaterInteractor" );
        DrawSwitch( "water_enabled", interactor.mEnabled );
        DrawFloatProperty( MKT_LOC( "water_contact_radius" ), &interactor.mRadius, { .1f, 8.0f }, "%.2f m", true );
        DrawFloatProperty( MKT_LOC( "water_contact_strength" ), &interactor.mStrength, { 0.0f, 10.0f }, "%.2f", true );
        DrawFloatProperty( MKT_LOC( "water_contact_foam" ), &interactor.mFoamAmount, { 0.0f, 1.0f }, "%.2f", true );
        DrawFloatVectorProperty( MKT_LOC( "water_contact_offset" ), glm::value_ptr( interactor.mOffset ), 3, { -10.0f, 10.0f }, "%.2f m", true );
        ImGui::TextWrapped( "%s", MKT_LOC( "water_interactor_help" ).c_str() );
        ImGui::PopID();
    }

    auto WaterInspector::DrawRiver( EditorState &state, BackgroundTasks &tasks, scene::Actor &actor ) -> void {
        auto &river{ actor.GetComponent<scene::RiverComponent>() };

        // The other parts of a river, with one button.
        const bool hasSpline{ actor.HasComponent<scene::SplineComponent>() };
        const bool hasWater{ actor.HasComponent<scene::WaterRenderComponent>() };

        if ( !hasSpline || !hasWater || actor.GetComponent<scene::WaterRenderComponent>().GetShape() != scene::WaterShape::eRiver ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "river_incomplete" ).c_str() );

            if ( ImGui::Button( MKT_LOC( "river_complete" ).c_str(), { -1.0f, 0.0f } ) ) {
                scene::CompleteRiver( actor );
            }

            return;
        }

        ImGui::PushID( "##River" );
        auto settings{ river.GetSettings() };

        if ( DrawNumbers( settings, kRiver ) ) {
            river.SetSettings( settings );
        }

        ImGui::BeginDisabled( state.mViewerMode || !state.mActiveScene );

        if ( ImGui::Button( MKT_LOC( "river_carve" ).c_str(), { -1.0f, 0.0f } ) ) {
            CarveRiverBed( state, actor );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "river_carve_help" ).c_str() );
        const bool isBaking{ IsBakingRiver( tasks, actor ) };
        ImGui::BeginDisabled( isBaking );

        if ( ImGui::Button( MKT_LOC( isBaking ? "river_bake_running" : "river_bake" ).c_str(), { -1.0f, 0.0f } ) ) {
            BakeRiver( state, tasks, actor );
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "river_bake_help" ).c_str() );

        if ( ImGui::Button( MKT_LOC( "river_add_mist" ).c_str(), { -1.0f, 0.0f } ) ) {
            AddFallMist( state, actor );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "river_add_mist_help" ).c_str() );
        ImGui::EndDisabled();

        if ( river.GetFlowPath().IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "river_flow_plain" ).c_str() );
        }
        else {
            const eastl::string name{ river.GetFlowPath().GetFilename() };
            ImGui::TextWrapped( "%s", name.c_str() );

            if ( ImGui::Button( MKT_LOC( "river_flow_clear" ).c_str(), { -1.0f, 0.0f } ) ) {
                river.SetFlow( {} );
            }
        }

        ImGui::PopID();
    }

    auto WaterInspector::DrawDryArea( scene::DryAreaComponent &area ) -> void {
        static constexpr core::cstr kShapes[]{ "dry_area_box", "dry_area_mesh" };
        ImGui::PushID( "##DryArea" );
        DrawSwitch( "water_enabled", area.mEnabled );
        auto shape{ static_cast<int>( area.mShape ) };

        if ( DrawChoice( "water_shape", shape, kShapes ) ) {
            area.mShape = static_cast<scene::DryAreaShape>( shape );
        }

        if ( area.mShape == scene::DryAreaShape::eBox ) {
            DrawFloatVectorProperty( MKT_LOC( "dry_area_half_extents" ), glm::value_ptr( area.mHalfExtents ), 3, { .01f, 1000.0f }, "%.2f m", true );
        }
        else {
            DrawFloatProperty( MKT_LOC( "dry_area_margin" ), &area.mMargin, { -1.0f, 1.0f }, "%.3f m", true );
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "dry_area_help" ).c_str() );
        ImGui::PopID();
    }
}// namespace mikoto::editor
