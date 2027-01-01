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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/UserShaders/ScreenEffects.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/PostProcessVolume.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static auto GetEffectMaterial( const material::MaterialHandle &handle ) -> const material::PostProcessMaterial * {
        const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( handle.GetPtr() ) };
        const bool hasEffect{ material && material->GetCategory() == material::PostProcessMaterialCategory::eCustom && !material->GetScreenEffect().mShader.IsEmpty() };

        return hasEffect ? material : nullptr;
    }

    auto ScreenEffects::HasAny( const scene::World &world ) -> bool {
        const auto &registry{ world.GetRegistry() };

        for ( const auto [entity, component]: registry.view<scene::PostProcessMaterialComponent>().each() ) {
            if ( GetEffectMaterial( component.GetMaterial() ) ) {
                return true;
            }
        }

        for ( const auto [entity, component]: registry.view<scene::PostProcessVolumeComponent>().each() ) {
            auto handle{ component.GetMaterial() };

            if ( const auto *owner{ component.GetSceneMaterialEntityID() != 0 ? world.FindByID( component.GetSceneMaterialEntityID() ) : nullptr };
                 owner && owner->HasComponent<scene::PostProcessMaterialComponent>() ) {
                handle = owner->GetComponent<scene::PostProcessMaterialComponent>().GetMaterial();
            }

            if ( GetEffectMaterial( handle ) ) {
                return true;
            }
        }

        return false;
    }

    auto ScreenEffects::ReportOnce( const eastl::string &message ) -> void {
        if ( eastl::find( mReported.begin(), mReported.end(), message ) == mReported.end() ) {
            mReported.push_back( message );
            MKT_CORE_LOGGER_ERROR( "{}", message.c_str() );
        }
    }

    auto ScreenEffects::Collect( const scene::World *world, const scene::Camera *camera, material::PostProcessStage stage ) -> eastl::vector<ScreenEffect> {
        MKT_BEGIN_PROFILER();

        eastl::vector<ScreenEffect> effects{};

        if ( !world || !RenderSystem::Get().GetUserShaders() ) {
            return effects;
        }

        struct SceneMaterial {
            const material::PostProcessMaterial *mMaterial{};
            u64 mEntity{};
        };

        eastl::vector<SceneMaterial> materials{};

        for ( const auto [entity, tag, component]: world->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            if ( const auto *material{ tag.IsActive() ? GetEffectMaterial( component.GetMaterial() ) : nullptr }; material && material->GetStage() == stage ) {
                materials.push_back( SceneMaterial{
                    .mMaterial = material,
                    .mEntity = tag.GetGuid(),
                } );
            }
        }

        eastl::sort( materials.begin(), materials.end(), []( const SceneMaterial &left, const SceneMaterial &right ) {
            return left.mEntity < right.mEntity;
        } );

        for ( const auto &item: materials ) {
            Add( *item.mMaterial, 1.0f, effects );
        }

        for ( const auto &volume: scene::GetPostProcessVolumes( world, camera, stage ) ) {
            if ( const auto *material{ volume.mWeight > 0.0f ? GetEffectMaterial( volume.mMaterial ) : nullptr } ) {
                Add( *material, volume.mWeight, effects );
            }
        }

        return effects;
    }

    auto ScreenEffects::LoadTexture( const filesystem::Path &path ) -> rhi::TextureHandle {
        const eastl::string key{ path.GetPath() };
        auto found{ mTextures.find( key ) };

        if ( found == mTextures.end() ) {
            found = mTextures.emplace( key, asset::AssetHandle<asset::Texture>{} ).first;

            try {
                found->second = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                    .mPath = path,
                    .mKind = asset::TextureKind::eColor,
                } );
            } catch ( const std::exception &error ) {
                ReportOnce( string::Format( "The texture '{}' of a screen effect: {}", path.GetC_Str(), error.what() ) );
            }
        }

        const auto texture{ found->second.GetIfReady() };
        return texture ? rhi::TextureHandle{ texture->GetResource() } : rhi::TextureHandle{};
    }

    auto ScreenEffects::Add( const material::PostProcessMaterial &material, f32 weight, eastl::vector<ScreenEffect> &effects ) -> void {
        const auto &settings{ material.GetScreenEffect() };
        auto shader{ RenderSystem::Get().GetUserShaders()->Load( settings.mShader ) };
        const auto &reflection{ shader->GetReflection() };

        // Still compiling, or never compiled.
        if ( shader->GetRevision() == 0 ) {
            return;
        }

        const auto *layout{ settings.mEffect.empty() ? ( reflection.mEffects.empty() ? nullptr : &reflection.mEffects.front() ) : reflection.FindEffect( settings.mEffect ) };

        if ( !layout ) {
            ReportOnce( settings.mEffect.empty()
                ? string::Format( "'{}' has no struct that implements IScreenEffect, so the material '{}' does nothing.", settings.mShader.GetC_Str(), material.GetName().c_str() )
                : string::Format( "'{}' has no screen effect '{}', which the material '{}' names.", settings.mShader.GetC_Str(), settings.mEffect.c_str(), material.GetName().c_str() ) );
            return;
        }

        UserShaderParameters values{};

        for ( const auto &value: settings.mValues ) {
            const auto *parameter{ layout->Find( value.mName ) };

            // The shader lost it; the material keeps the value in case it comes back.
            if ( !parameter ) {
                continue;
            }

            if ( parameter->mType == shaders::ShaderValueType::eTexture ) {
                values.SetTexture( value.mName, value.mTexture.IsEmpty() ? rhi::TextureHandle{} : LoadTexture( value.mTexture ) );
            }
            else if ( !parameter->IsResource() ) {
                const f64 numbers[]{ value.mNumbers.x, value.mNumbers.y, value.mNumbers.z, value.mNumbers.w };
                values.SetNumbers( value.mName, numbers );
            }
        }

        effects.push_back( ScreenEffect{
            .mShader = eastl::move( shader ),
            .mLayout = layout,
            .mValues = eastl::move( values ),
            .mMaterial = &material,
            .mWeight = weight,
        } );
    }

    auto DescribeEffectProblem( const ScreenEffect &effect, const eastl::string &problem ) -> eastl::string {
        return string::Format( "The screen effect '{}' of the material '{}': {}.", effect.mLayout->mStruct.c_str(), effect.mMaterial->GetName().c_str(), problem.c_str() );
    }
}// namespace mikoto::renderer
