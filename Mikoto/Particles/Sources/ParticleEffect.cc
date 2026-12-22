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

#include <Particles/ParticleEffect.hh>
#include <Assets/AssetRegistryService.hh>

#include <Particles/ParticleEmitter.hh>

namespace mikoto::particles {

    using namespace mikoto::asset;

    using namespace mikoto::core;

    // Each entry holds its emitter's description ( module stacks ) under "Emitter".
    static constexpr u32 kFormatVersion{ 2 };

    static auto GetEffectDirectory( const filesystem::Path &effectFile ) -> std::filesystem::path {
        return effectFile.IsEmpty() ? std::filesystem::path{} : effectFile.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path();
    }

    // The material path, relative to the effect file when the effect has one.
    static auto WriteMaterialPath( YAML::Emitter &out, const particles::ParticleMaterialHandle &material, const std::filesystem::path &directory ) -> void {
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

    static auto ReadMaterial( const YAML::Node &entry, const filesystem::Path &effectFile ) -> particles::ParticleMaterialHandle {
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

        if ( !dynamic_cast<const particles::ParticleMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Particle emitter material must be a valid particle material asset." );
        }

        return material.As<particles::ParticleMaterial>();
    }

    ParticleEffect::ParticleEffect( eastl::vector<particles::ParticleEmitterHandle> emitters, eastl::vector<ParticleUserParameter> parameters )
        : mEmitters{ eastl::move( emitters ) }, mParameters{ eastl::move( parameters ) } {
        for ( auto &parameter: mParameters ) {
            parameter.Sanitize();
        }
    }

    auto ParticleEffect::Serialize( YAML::Emitter &out, const filesystem::Path &effectFile ) const -> void {
        MKT_BEGIN_PROFILER();

        const auto directory{ GetEffectDirectory( effectFile ) };

        out << YAML::BeginMap << YAML::Key << "Version" << YAML::Value << kFormatVersion;

        if ( !mParameters.empty() ) {
            out << YAML::Key << "Parameters" << YAML::Value << YAML::BeginSeq;

            for ( const auto &parameter: mParameters ) {
                parameter.Serialize( out );
            }

            out << YAML::EndSeq;
        }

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
        if ( !node || !node.IsMap() || node["Version"].as<u32>( 0 ) != kFormatVersion || !node["Emitters"] || !node["Emitters"].IsSequence() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid particle effect version or emitter list." );
        }

        const auto entries{ node["Emitters"] };
        eastl::vector<particles::ParticleEmitterHandle> emitters{};
        emitters.reserve( entries.size() );

        for ( const auto &entry: entries ) {
            if ( !entry.IsMap() || !entry["Emitter"] ) {
                MKT_THROW_RUNTIME_ERROR( "Missing particle emitter description." );
            }

            auto description{ particles::ParticleEmitterDescription::Deserialize( entry["Emitter"] ) };
            description.mMaterial = ReadMaterial( entry, effectFile );
            emitters.push_back( particles::ParticleEmitterHandle::New( eastl::move( description ) ) );
        }

        eastl::vector<ParticleUserParameter> parameters{};

        if ( const auto list{ node["Parameters"] }; list && list.IsSequence() ) {
            for ( const auto &entry: list ) {
                parameters.push_back( ParticleUserParameter::Deserialize( entry ) );
            }
        }

        return ParticleEffectHandle::New( eastl::move( emitters ), eastl::move( parameters ) );
    }

    auto ParticleEffect::GetParameters() const -> const eastl::vector<ParticleUserParameter> & {
        return mParameters;
    }

    auto ParticleEffect::FindParameter( const eastl::string_view name ) const -> const ParticleUserParameter * {
        const auto found{ eastl::find_if( mParameters.begin(), mParameters.end(), [name]( const ParticleUserParameter &parameter ) { return parameter.mName == name; } ) };
        return found != mParameters.end() ? &*found : nullptr;
    }

    auto ParticleEffect::ResolveEmitters( const eastl::span<const ParticleParameterOverride> overrides ) const -> eastl::vector<ParticleEmitterHandle> {
        MKT_BEGIN_PROFILER();

        const auto resolve{ [&]( const ParticleParameterDescriptor &descriptor, ParticleParameter &target ) {
            const auto *parameter{ FindParameter( target.mLink ) };

            if ( !parameter || parameter->mKind != descriptor.mKind ) {
                return;
            }

            const auto own{ eastl::find_if( overrides.begin(), overrides.end(), [parameter]( const ParticleParameterOverride &entry ) { return entry.mName == parameter->mName; } ) };
            target.mValue = own != overrides.end() ? parameter->Clamp( own->mValue ) : parameter->mDefault;
        } };

        auto emitters{ mEmitters };

        for ( auto &emitter: emitters ) {
            if ( !emitter->GetDescription().HasLinks() ) {
                continue;
            }

            auto description{ emitter->GetDescription() };

            for ( auto &stack: description.mStacks ) {
                for ( auto &module: stack ) {
                    const auto parameters{ module.GetDescriptor().mParameters };

                    for ( usize index{}; index < parameters.size(); ++index ) {
                        if ( !module.mParameters[index].mLink.empty() ) {
                            resolve( parameters[index], module.mParameters[index] );
                        }
                    }
                }
            }

            // The new emitter clamps the values to the modules' own ranges.
            emitter = ParticleEmitterHandle::New( eastl::move( description ) );
        }

        return emitters;
    }

    auto ParticleEffect::GetEmitters() const -> const eastl::vector<particles::ParticleEmitterHandle> & {
        return mEmitters;
    }

    auto ParticleEffect::GetResidentMemoryUsage() const -> AssetMemoryUsage {
        usize modules{};

        for ( const auto &emitter: mEmitters ) {
            for ( const auto &stack: emitter->GetDescription().mStacks ) {
                modules += stack.size();
            }
        }

        return { sizeof( *this ) + mParameters.capacity() * sizeof( ParticleUserParameter ) + mEmitters.capacity() * sizeof( particles::ParticleEmitterHandle ) +
            mEmitters.size() * sizeof( particles::ParticleEmitter ) + modules * sizeof( particles::ParticleModule ), 0 };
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

}// namespace mikoto::particles
