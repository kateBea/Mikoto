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


#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>

#include <Particles/ParticleMaterial.hh>
#include <Material/PostProcessMaterial.hh>
#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>
#include <Material/TextMaterial.hh>
#include <Material/VideoMaterial.hh>
#include <Material/VolumeMaterial.hh>

#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/SeaState.hh>

#include <Scripting/ScriptingService.hh>

#include <Animation/AnimationGraph.hh>

#include <Application/AssetTemplates.hh>
#include <Application/MaterialFunctionFile.hh>
#include <Application/ParameterCollectionFile.hh>
#include <Application/UiDocumentInspector.hh>

namespace mikoto::editor {

    // New surface materials start as a matte dielectric.
    static constexpr core::f32 kDefaultRoughness{ 0.5f };

    static constexpr const char *kDefaultFont{ "engine:/Fonts/Inter/Inter-VariableFont.ttf" };

    static constexpr std::array<eastl::string_view, static_cast<core::usize>( NewAssetType::eCount )> kNames{
        "text", "lua_script", "csharp_script", "native_script",
        "surface_material", "particle_material", "text_material", "skybox_material", "post_process_material", "volume_material",
        "material_function", "parameter_collection", "decal", "ui_document", "video_material", "font", "sea_state",
        "animation_graph",
    };

    auto GetNewAssetExtension( const NewAssetType type ) -> core::cstr {
        switch ( type ) {
            case NewAssetType::eText: return ".txt";
            case NewAssetType::eLua: return ".lua";
            case NewAssetType::eCSharp: return ".cs";
            case NewAssetType::eNative: return ".cpp";
            case NewAssetType::eMaterialFunction: return ".mfunc";
            case NewAssetType::eParameterCollection: return ".mpc";
            case NewAssetType::eDecal: return scene::DecalAsset::kExtension;
            case NewAssetType::eUiDocument: return kUiDocumentExtension;
            case NewAssetType::eFont: return ".mktfont";
            case NewAssetType::eSeaState: return scene::SeaState::kExtension;
            case NewAssetType::eAnimationGraph: return animation::AnimationGraph::kExtension;
            default: return ".mktmtl";
        }
    }

    auto GetNewAssetName( const NewAssetType type ) -> eastl::string_view {
        return type < NewAssetType::eCount ? kNames[static_cast<core::usize>( type )] : eastl::string_view{};
    }

    auto FindNewAssetType( const eastl::string_view name ) -> eastl::optional<NewAssetType> {
        for ( core::usize index{}; index < kNames.size(); ++index ) {
            if ( kNames[index] == name ) {
                return static_cast<NewAssetType>( index );
            }
        }

        return eastl::nullopt;
    }

    auto GetNewAssetLanguage( const NewAssetType type ) -> scripting::ScriptLanguage {
        switch ( type ) {
            case NewAssetType::eNative: return scripting::ScriptLanguage::eNative;
            case NewAssetType::eLua: return scripting::ScriptLanguage::eLua;
            case NewAssetType::eCSharp: return scripting::ScriptLanguage::eCSharp;
            default: return scripting::ScriptLanguage::eUnknown;
        }
    }

    static auto CreateScript( const scripting::ScriptLanguage language, const filesystem::Path &path, const core::cstr error ) -> void {
        if ( !scripting::ScriptingService::Get()->CreateScript( language, path ) ) {
            MKT_THROW_RUNTIME_ERROR( error );
        }
    }

    // Creates a file with text in it.
    static auto WriteText( const filesystem::Path &path, const core::cstr contents ) -> void {
        auto file{ filesystem::FileService::Get()->CreateNewFile( path ) };

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create the file." );
        }

        file->Write( contents );
    }

    // A font asset of the engine's variable font, with what else it can say as comments.
    static auto WriteFont( const filesystem::Path &path ) -> void {
        WriteText( path, string::Format( "# Paths are relative to this file; engine:/ is the engine's own resources.\n"
                                         "Font: \"{}\"\n"
                                         "\n"
                                         "# The thickness of a variable font's letters, from 100 to 900.\n"
                                         "Weight: 700\n"
                                         "\n"
                                         "# Fonts for characters the first one lacks, in order. Without a list it is Noto Sans JP.\n"
                                         "# Fallback: [ NotoSansJP-Bold.ttf ]\n",
            kDefaultFont ).c_str() );
    }

    auto CreateNewAsset( const NewAssetType type, const filesystem::Path &path ) -> void {
        switch ( type ) {
            case NewAssetType::eSurfaceMaterial: {
                material::SurfaceMaterial asset{ path.GetStem() };
                auto parameters{ asset.GetOpenPbr() };
                parameters.mSpecular.mRoughness = kDefaultRoughness;
                asset.SetOpenPbr( parameters );
                asset.Serialize( path );
                break;
            }
            case NewAssetType::eParticleMaterial: particles::ParticleMaterial{ path.GetStem() }.Serialize( path ); break;
            case NewAssetType::eVolumeMaterial: material::VolumeMaterial{ path.GetStem() }.Serialize( path ); break;
            case NewAssetType::eTextMaterial: material::TextMaterial{ path.GetStem() }.Serialize( path ); break;
            case NewAssetType::eSkyboxMaterial: material::SkyboxMaterial{ path.GetStem() }.Serialize( path ); break;
            case NewAssetType::ePostProcessMaterial: material::PostProcessMaterial{ path.GetStem() }.Serialize( path ); break;
            case NewAssetType::eMaterialFunction: ( void )WriteMaterialFunction( material::graph::MaterialDocument::CreateFunction(), path ); break;
            case NewAssetType::eParameterCollection: ( void )WriteParameterCollection( material::graph::ParameterCollection{}, path ); break;
            case NewAssetType::eDecal: {
                if ( !scene::DecalAsset::Save( path, scene::DecalSettings{} ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot create the decal asset." );
                }

                break;
            }
            case NewAssetType::eVideoMaterial:
                material::VideoMaterial{ path.GetStem(), material::MakeVideoMaterialPreset( material::VideoMaterialPreset::eMonitor ) }.Serialize( path );
                break;
            case NewAssetType::eUiDocument: {
                if ( !UiDocumentInspector::CreateDocument( path.GetPathTyped<std::filesystem::path>() ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot create the UI document." );
                }

                break;
            }
            case NewAssetType::eNative: CreateScript( scripting::ScriptLanguage::eNative, path, "Could not create the native script. Check the console for details." ); break;
            case NewAssetType::eCSharp: CreateScript( scripting::ScriptLanguage::eCSharp, path, MKT_LOC( "content_browser_could_not_create_the_c_script_use_letters_digits_and" ).c_str() ); break;
            case NewAssetType::eLua: CreateScript( scripting::ScriptLanguage::eLua, path, MKT_LOC( "content_browser_could_not_create_the_lua_script_check_the_console_for" ).c_str() ); break;
            case NewAssetType::eText: WriteText( path, "" ); break;
            case NewAssetType::eFont: WriteFont( path ); break;
            case NewAssetType::eSeaState: {
                scene::SeaState state{};
                state.mName = path.GetStem();

                if ( !scene::SeaState::Save( path, state ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot create the sea state." );
                }

                break;
            }
            case NewAssetType::eAnimationGraph: {
                if ( !animation::AnimationGraph::Create().Save( path ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot create the animation graph." );
                }

                break;
            }
            case NewAssetType::eCount: break;
        }
    }
}// namespace mikoto::editor
