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

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>

#include <Assets/Importer.hh>
#include <Assets/AssetModel.hh>

namespace mikoto::asset {
    auto ImportConfiguration::Load( const filesystem::Path& model ) -> ImportConfiguration {
        const filesystem::Path path{ string::Format( "{}.mktimport", model.GetC_Str() ) };
        ImportConfiguration settings{};

        if ( !path.Exists() ) {
            return settings;
        }

        const auto node{ core::YamlParser::ParseFile( path.GetC_Str() ) };
        settings.mImportMesh = node["Mesh"].as<bool>( true );
        settings.mImportCameras = node["Cameras"].as<bool>( true );
        settings.mCombineMeshes = node["CombineMeshes"].as<bool>( false );
        settings.mVirtualGeometry = node["VirtualGeometry"].as<bool>( false );
        settings.mBuildingBlocks = node["BuildingBlocks"].as<bool>( false );

        if ( const auto normals{ node["MissingNormals"] } ) {
            const auto mode{ normals["Mode"].as<core::u32>( 0 ) };
            settings.mMissingNormals.mMode = mode < static_cast<core::u32>( NormalMode::eCount ) ? static_cast<NormalMode>( mode ) : NormalMode::eSmooth;
            settings.mMissingNormals.mAngle = glm::clamp( normals["Angle"].as<core::f32>( settings.mMissingNormals.mAngle ), 0.0f, 180.0f );
        }

        if ( const auto standIn{ node["StandIn"] } ) {
            settings.mStandIn.mIsUsed = standIn["Used"].as<bool>( settings.mStandIn.mIsUsed );
            settings.mStandIn.mTriangles = eastl::max( standIn["Triangles"].as<core::u32>( settings.mStandIn.mTriangles ), 1u );
        }

        settings.mImportSkeletons = node["Skeletons"].as<bool>( true );
        settings.mImportAnimations = node["Animations"].as<bool>( true );
        settings.mImportTranslation = node["Translation"].as<bool>( true );
        settings.mImportRotation = node["Rotation"].as<bool>( true );
        settings.mImportScale = node["Scale"].as<bool>( true );
        settings.mImportTextures = node["Textures"].as<bool>( true );
        settings.mImportMaterials = node["Materials"].as<bool>( true );
        settings.mAnimeMaterials = node["AnimeMaterials"].as<bool>( false );

        if ( const auto lods{ node["LevelsOfDetail"] } ) {
            const auto mode{ lods["Mode"].as<core::u32>( 0 ) };
            settings.mLods.mMode = mode < static_cast<core::u32>( renderer::MeshLodMode::eCount ) ? static_cast<renderer::MeshLodMode>( mode ) : renderer::MeshLodMode::eAutomatic;
            settings.mLods.mQuality = lods["Quality"].as<core::f32>( settings.mLods.mQuality );

            for ( core::usize level{}; level < glm::min( lods["ScreenHeights"].size(), settings.mLods.mScreenHeights.size() ); ++level ) {
                settings.mLods.mScreenHeights[level] = glm::clamp( lods["ScreenHeights"][level].as<core::f32>( 0.0f ), 0.0f, 1.0f );
            }
        }

        if ( const auto impostor{ node["Impostor"] } ) {
            settings.mImpostor.mIsEnabled = impostor["Enabled"].as<bool>( settings.mImpostor.mIsEnabled );
            settings.mImpostor.mBakesOnImport = impostor["BakeOnImport"].as<bool>( settings.mImpostor.mBakesOnImport );
            settings.mImpostor.mScreenHeight = glm::clamp( impostor["ScreenHeight"].as<core::f32>( settings.mImpostor.mScreenHeight ), 0.001f, 1.0f );
        }

        return settings;
    }

    auto ImportConfiguration::Save( const filesystem::Path& model ) const -> void {
        yaml::Node node{};
        node["Mesh"] = mImportMesh;
        node["Cameras"] = mImportCameras;
        node["CombineMeshes"] = mCombineMeshes;
        node["VirtualGeometry"] = mVirtualGeometry;
        node["BuildingBlocks"] = mBuildingBlocks;
        node["Skeletons"] = mImportSkeletons;
        node["Animations"] = mImportAnimations;
        node["Translation"] = mImportTranslation;
        node["Rotation"] = mImportRotation;
        node["Scale"] = mImportScale;
        node["Textures"] = mImportTextures;
        node["Materials"] = mImportMaterials;

        if ( mAnimeMaterials ) {
            node["AnimeMaterials"] = true;
        }

        if ( mLods != renderer::MeshLodSettings{} ) {
            auto lods{ node["LevelsOfDetail"] };
            lods["Mode"] = static_cast<core::u32>( mLods.mMode );
            lods["Quality"] = mLods.mQuality;

            for ( const auto height: mLods.mScreenHeights ) {
                lods["ScreenHeights"].push_back( height );
            }
        }

        if ( mMissingNormals != MissingNormals{} ) {
            auto normals{ node["MissingNormals"] };
            normals["Mode"] = static_cast<core::u32>( mMissingNormals.mMode );
            normals["Angle"] = mMissingNormals.mAngle;
        }

        if ( mStandIn != StandInSettings{} ) {
            auto standIn{ node["StandIn"] };
            standIn["Used"] = mStandIn.mIsUsed;
            standIn["Triangles"] = mStandIn.mTriangles;
        }

        if ( mImpostor != ImpostorSettings{} ) {
            auto impostor{ node["Impostor"] };
            impostor["Enabled"] = mImpostor.mIsEnabled;
            impostor["BakeOnImport"] = mImpostor.mBakesOnImport;
            impostor["ScreenHeight"] = mImpostor.mScreenHeight;
        }

        yaml::Emitter output{};
        output << node;
        filesystem::FileHandle file{ filesystem::FileService::Get()->CreateNewFile( filesystem::Path{ string::Format( "{}.mktimport", model.GetC_Str() ) } ) };

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open model import settings for writing." );
        }

        file->Write( output.c_str() );
    }

    ModelImporter::ModelImporter( renderer::rhi::IGpuDevice* device )
        : mDevice{ device } {
    }
}
