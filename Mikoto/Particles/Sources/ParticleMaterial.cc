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

#include <glm/gtx/compatibility.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Types.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <Material/Graph/MaterialPaths.hh>
#include <Particles/ParticleMaterial.hh>

namespace mikoto::particles {

    using namespace mikoto::material;
    auto ParticleMaterial::ApplyGraph() -> void {
        if ( !mGraph.Apply() ) {
            MKT_THROW_RUNTIME_ERROR( graph::FormatDiagnostics( mGraph ).c_str() );
        }

        // Constants a link sets also become the material's own settings.
        const auto& program{ mGraph.GetProgram() };
        const auto binding{ program.GetBinding() };
        if ( program.IsConstant( MaterialGraphOutput::eColor ) && program.IsConnected( MaterialGraphOutput::eColor ) ) {
            mColor = core::float4{ core::float3{ binding.mColorOpacity }, mColor.a };
        }
    }

    auto ParticleMaterial::SetCompressionEnabled( bool enabled ) -> void {
        if ( enabled ) {
            MKT_THROW_RUNTIME_ERROR( "ParticleMaterial serialization does not support compression." );
        }
    }

    auto ParticleMaterial::IsCompressionEnabled() const -> bool {
        return false;
    }

    auto ParticleMaterial::SetColorGradient( const ColorGradientSettings &settings ) -> void {
        mColorGradient = settings;
        SanitizeColorGradient( mColorGradient );
    }

    auto ParticleMaterial::GetColorGradient() const -> const ColorGradientSettings & {
        return mColorGradient;
    }

    using namespace mikoto::core;

    static auto WriteColor( const core::float4 &color ) -> yaml::Node {
        yaml::Node node;

        for ( core::i32 component{}; component < 4; ++component ) {
            node.push_back( color[component] );
        }

        return node;
    }

    static auto ReadColor( const yaml::Node &node ) -> core::float4 {
        if ( !node.IsSequence() || node.size() != 4 ) {
            MKT_THROW_RUNTIME_ERROR( "Material color needs four components." );
        }

        core::float4 color{};

        for ( core::i32 component{}; component < 4; ++component ) {
            color[component] = node[component].as<core::f32>();
        }

        return color;
    }


    ParticleMaterial::ParticleMaterial( eastl::string_view name )
        : mName{ name } {
    }

    ParticleMaterial::ParticleMaterial( const ParticleMaterialDescription &description )
        : mName{ description.mName } {
        SetColor( description.mColor );
        SetBloomEnabled( description.mBloomEnabled );
        SetBloomIntensity( description.mBloomIntensity );
    }

    ParticleMaterial::ParticleMaterial( const ParticleMaterial &other )
        : mName{ other.mName },
          mColorGradient{ other.mColorGradient },
          mColor{ other.mColor },
          mBloomEnabled{ other.mBloomEnabled },
          mBloomIntensity{ other.mBloomIntensity },
          mGraph{ other.mGraph },
          mTexture{ other.mTexture } {
    }

    auto ParticleMaterial::SetBloomEnabled( bool enabled ) -> void {
        mBloomEnabled = enabled;
    }

    auto ParticleMaterial::SetBloomIntensity( core::f32 intensity ) -> void {
        mBloomIntensity = glm::clamp( intensity, 0.0f, 1000.0f );
    }

    auto ParticleMaterial::IsBloomEnabled() const -> bool {
        return mBloomEnabled;
    }

    auto ParticleMaterial::GetBloomIntensity() const -> core::f32 {
        return mBloomIntensity;
    }

    auto ParticleMaterial::SetColor( const core::float4 &value ) -> void {
        mColor = glm::max( value, core::float4{ 0 } );
        mColor.a = glm::clamp( value.a, 0.0f, 1.0f );
    }

    auto ParticleMaterial::SetTexture( asset::AssetHandle<asset::Texture> texture ) -> void {
        mTexture = eastl::move( texture );
    }

    auto ParticleMaterial::GetTexture() const -> renderer::rhi::TextureHandle {
        const auto texture{ mTexture.GetIfReady() };
        return texture ? texture->GetResource() : renderer::rhi::TextureHandle{};
    }

    auto ParticleMaterial::GetTexturePath() const -> filesystem::Path {
        return mTexture.GetRef().GetPath();
    }

    auto ParticleMaterial::GetColor() const -> const core::float4 & {
        return mColor;
    }

    auto ParticleMaterial::GetGraph() -> graph::MaterialGraphState * {
        return &mGraph;
    }

    auto ParticleMaterial::GetGraph() const -> const graph::MaterialGraphState * {
        return &mGraph;
    }

    auto ParticleMaterial::Serialize( const filesystem::Path &filename ) const -> void {
        MKT_BEGIN_PROFILER();

        yaml::Node root{};
        root["Version"] = kMaterialFileVersion;
        root["Type"] = "ParticleMaterial";
        root["Name"] = GetName().c_str();
        root["Material"] = SerializeProperties();

        // Paths are saved relative to this file.
        graph::RelativizeMaterialPaths( root["Material"], filename.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() );

        // Publish the complete document before updating the material's source path.
        yaml::Emitter emitter{};
        emitter << root;

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not encode material." );
        }

        // Unchanged materials are left alone, so their files keep their time.
        ( void )filesystem::WriteTextIfChanged( filename, emitter.c_str() );
        mSourcePath = filename.ToAbsolute();
    }

    auto ParticleMaterial::Serialize( filesystem::FileHandle file ) const -> void {
        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( "Material file is null." );
        }

        Serialize( file->GetPath() );
        file->UpdateContentsFromDisk();
    }

    auto ParticleMaterial::Deserialize( const filesystem::Path &filename ) -> void {
        Deserialize( filesystem::FileHandle::New( filename ) );
    }

    auto ParticleMaterial::Deserialize( filesystem::FileHandle file ) -> void {
        if ( !file ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        // Validate the file envelope before restoring any material state.
        auto root{ core::YamlParser::Parse( file->GetContentsString() ) };

        if ( !root.IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Material asset must be a map." );
        }

        const auto type{ root["Type"].as<std::string>() };

        if ( root["Version"].as<core::i32>( 0 ) != kMaterialFileVersion || !root["Material"].IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported material file version or missing properties." );
        }

        if ( type != "ParticleMaterial" ) {
            MKT_THROW_RUNTIME_ERROR( "Material asset has a different type." );
        }

        graph::ResolveMaterialPaths( root["Material"], file->GetDirectory().GetPathTyped<std::filesystem::path>() );

        // Restore into a candidate so malformed properties leave this material unchanged.
        auto value{ core::Ref<ParticleMaterial>::New( root["Name"].as<std::string>( "Material" ).c_str() ) };
        value->RestoreProperties( root["Material"] );
        value->SetName( root["Name"].as<std::string>( "Material" ).c_str() );

        mSourcePath = file->GetPath();
        mName = eastl::move( value->mName );
        mColorGradient = value->mColorGradient;
        mColor = value->mColor;
        mBloomEnabled = value->mBloomEnabled;
        mBloomIntensity = value->mBloomIntensity;
        mGraph = eastl::move( value->mGraph );
        mTexture = eastl::move( value->mTexture );
    }

    auto ParticleMaterial::GetName() const -> const eastl::string & {
        MKT_BEGIN_PROFILER();
        return mName;
    }

    auto ParticleMaterial::SetName( const eastl::string_view newName ) -> void {
        MKT_BEGIN_PROFILER();
        mName = newName;
    }

    auto ParticleMaterial::SerializeProperties( bool includeGraph ) const -> yaml::Node {
        MKT_BEGIN_PROFILER();

        yaml::Node data{ yaml::NodeType::eMap };
        data["Color"] = WriteColor( GetColor() );
        data["BloomEnabled"] = IsBloomEnabled();
        data["BloomIntensity"] = GetBloomIntensity();

        if ( const auto path{ GetTexturePath() }; !path.IsEmpty() ) {
            data["TexturePath"] = path.GetC_Str();
        }

        if ( !includeGraph ) {
            data["Texture"]["Present"] = static_cast<bool>( mTexture );
            data["Texture"]["TexturePath"] = GetTexturePath().GetC_Str();
        }
        if ( includeGraph && GetGraph()->IsAuthored() ) {
            data["Graph"] = GetGraph()->Serialize();
        }

        data["ColorGradient"] = SerializeColorGradient( mColorGradient );
        return data;
    }

    auto ParticleMaterial::RestoreProperties( const yaml::Node &node ) -> void {
        SetColorGradient( DeserializeColorGradient( node["ColorGradient"], mColorGradient ) );

        MKT_BEGIN_PROFILER();

        SetColor( ReadColor( node["Color"] ) );
        SetBloomEnabled( node["BloomEnabled"].as<bool>( false ) );
        SetBloomIntensity( node["BloomIntensity"].as<core::f32>( 4.0f ) );

        if ( const auto path{ node["TexturePath"] }; path && path.as<std::string>() != GetTexturePath().GetC_Str() ) {
            const asset::AssetRef<asset::Texture> reference{ filesystem::Path{ path.as<std::string>().c_str() } };
            SetTexture( asset::AssetRegistryService::Get()->Load<asset::Texture>( reference ) );
        }

        if ( const auto image{ node["Texture"] } ) {
            const auto path{ image["TexturePath"].as<std::string>( "" ) };
            if ( !image["Present"].as<bool>( false ) ) {
                mTexture = {};
            }
            else if ( !path.empty() && path != GetTexturePath().GetC_Str() ) {
                const asset::AssetRef<asset::Texture> reference{ filesystem::Path{ path.c_str() } };
                SetTexture( asset::AssetRegistryService::Get()->Load<asset::Texture>( reference ) );
            }
        }
        if ( node["Graph"] ) {
            GetGraph()->Deserialize( node["Graph"] );
        }
    }

    auto ParticleMaterial::GetSourcePath() const -> const filesystem::Path & {
        return mSourcePath;
    }

}// namespace mikoto::particles
