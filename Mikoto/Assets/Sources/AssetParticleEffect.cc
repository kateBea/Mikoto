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

#include <filesystem>
#include <string>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/FileService.hh>

#include <Assets/AssetParticleEffect.hh>
#include <Assets/AssetRegistryService.hh>

#include <Renderer/Particle/ParticleEmitter.hh>
#include <Renderer/Particle/ParticleRecipeV1.hh>

namespace mikoto::asset {

    using namespace mikoto::core;

    // Version 1 stored each emitter's fixed recipe under "Settings"; version 2 stores the
    // emitter description ( module stacks ) under "Emitter".
    static constexpr u32 kRecipeVersion{ 1 };
    static constexpr u32 kStackVersion{ 2 };

    static auto GetEffectDirectory( const filesystem::Path &effectFile ) -> std::filesystem::path {
        return effectFile.IsEmpty() ? std::filesystem::path{} : effectFile.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path();
    }

    // The material path, relative to the effect file when the effect has one.
    static auto WriteMaterialPath( YAML::Emitter &out, const material::ParticleMaterialHandle &material, const std::filesystem::path &directory ) -> void {
        const auto &source{ material->GetSourcePath() };

        if ( source.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Save the particle material before saving the effect." );
        }

        const auto absolute{ source.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        const auto relative{ directory.empty() ? std::filesystem::path{} : absolute.lexically_relative( directory ) };
        const auto utf8{ ( relative.empty() ? absolute : relative ).generic_u8string() };

        out << YAML::Key << "MaterialPath" << YAML::Value
            << eastl::string{ reinterpret_cast<const char *>( utf8.data() ), utf8.size() }.c_str();
    }

    static auto ReadMaterial( const YAML::Node &entry, const filesystem::Path &effectFile ) -> material::ParticleMaterialHandle {
        const auto materialPath{ entry["MaterialPath"] };

        if ( !materialPath ) {
            return {};
        }

        auto path{ std::filesystem::u8path( materialPath.as<std::string>() ) };

        if ( path.is_relative() && !effectFile.IsEmpty() ) {
            path = GetEffectDirectory( effectFile ) / path;
        }

        const auto asset{ AssetRegistryService::Get()->LoadNow<Material>( filesystem::Path{ path.lexically_normal() } ).Get() };
        const auto material{ asset ? asset->GetResource() : material::MaterialHandle{} };

        if ( !dynamic_cast<const material::ParticleMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Particle emitter material must be a valid particle material asset." );
        }

        return material.As<material::ParticleMaterial>();
    }

    ParticleEffect::ParticleEffect( eastl::vector<renderer::ParticleEmitterHandle> emitters )
        : mEmitters{ eastl::move( emitters ) } {
    }

    auto ParticleEffect::Serialize( YAML::Emitter &out, const filesystem::Path &effectFile ) const -> void {
        MKT_BEGIN_PROFILER();

        const auto directory{ GetEffectDirectory( effectFile ) };

        out << YAML::BeginMap << YAML::Key << "Version" << YAML::Value << kStackVersion;
        out << YAML::Key << "Emitters" << YAML::Value << YAML::BeginSeq;

        for ( const auto &emitter: mEmitters ) {
            out << YAML::BeginMap << YAML::Key << "Emitter" << YAML::Value;
            emitter->GetDescription().Serialize( out );

            if ( const auto &material{ emitter->GetMaterial() } ) {
                WriteMaterialPath( out, material, directory );
            }

            out << YAML::EndMap;
        }

        out << YAML::EndSeq << YAML::EndMap;
    }

    auto ParticleEffect::Deserialize( const YAML::Node &node, const filesystem::Path &effectFile ) -> ParticleEffectHandle {
        eastl::vector<renderer::ParticleEmitterHandle> emitters{};
        const auto entries{ node["Emitters"] };

        // The first effect and scene formats stored one emitter's recipe directly.
        if ( !entries ) {
            emitters.push_back( renderer::ParticleEmitterHandle::New( renderer::ParticleRecipeV1::Deserialize( node ).ToDescription() ) );
            return ParticleEffectHandle::New( eastl::move( emitters ) );
        }

        const auto version{ node["Version"].as<u32>( 0 ) };

        if ( ( version != kRecipeVersion && version != kStackVersion ) || !entries.IsSequence() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid particle effect version or emitter list." );
        }

        const auto key{ version == kRecipeVersion ? "Settings" : "Emitter" };
        emitters.reserve( entries.size() );

        for ( const auto &entry: entries ) {
            if ( !entry.IsMap() || !entry[key].IsMap() ) {
                MKT_THROW_RUNTIME_ERROR( "Missing particle emitter description." );
            }

            auto description{ version == kRecipeVersion ?
                renderer::ParticleRecipeV1::Deserialize( entry[key] ).ToDescription() :
                renderer::ParticleEmitterDescription::Deserialize( entry[key] ) };

            description.mMaterial = ReadMaterial( entry, effectFile );
            emitters.push_back( renderer::ParticleEmitterHandle::New( eastl::move( description ) ) );
        }

        return ParticleEffectHandle::New( eastl::move( emitters ) );
    }

    auto ParticleEffect::GetEmitters() const -> const eastl::vector<renderer::ParticleEmitterHandle> & {
        return mEmitters;
    }

    auto ParticleEffect::GetResidentMemoryUsage() const -> AssetMemoryUsage {
        usize modules{};

        for ( const auto &emitter: mEmitters ) {
            for ( const auto &stack: emitter->GetDescription().mStacks ) {
                modules += stack.size();
            }
        }

        return { sizeof( *this ) + mEmitters.capacity() * sizeof( renderer::ParticleEmitterHandle ) +
            mEmitters.size() * sizeof( renderer::ParticleEmitter ) + modules * sizeof( renderer::ParticleModule ), 0 };
    }

    auto ParticleEffect::Save( const filesystem::Path &path ) const -> void {
        MKT_BEGIN_PROFILER();

        YAML::Emitter out{};
        out << YAML::BeginMap << YAML::Key << "ParticleEffect" << YAML::Value;
        Serialize( out, path );
        out << YAML::EndMap;

        if ( !out.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot serialize particle effect." );
        }

        auto file{ filesystem::FileService::Get()->CreateNewFile( path ) };

        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open particle effect file for writing." );
        }

        file->Write( eastl::string_view{ out.c_str(), out.size() } );
    }

}// namespace mikoto::asset
