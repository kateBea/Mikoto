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

#include <fstream>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>
#include <Assets/Utility.hh>

#include <Renderer/Core/Light.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Application/EditorIcons.hh>

namespace mikoto::editor {

    // File icons

    struct ExtensionIcon {
        eastl::string_view mExtension{};
        eastl::string_view mIcon{};
    };

    // Files without a FileType of their own.
    static constexpr eastl::array kExtensionIcons{
        ExtensionIcon{ "abc", "alembic_archive" },
        ExtensionIcon{ "ase", "sprite" },
        ExtensionIcon{ "aseprite", "sprite" },
        ExtensionIcon{ "editorconfig", "configuration" },
        ExtensionIcon{ "html", "xml" },
        ExtensionIcon{ "ies", "ies_profile" },
        ExtensionIcon{ "log", "text" },
        ExtensionIcon{ "mkgroom", "hair_groom" },
        ExtensionIcon{ "mktasset", "scriptable_asset" },
        ExtensionIcon{ "mktclips", "animation_source" },
        ExtensionIcon{ "mktdecal", "decal" },
        ExtensionIcon{ "mktfracture", "fractured_mesh" },
        ExtensionIcon{ "mktriver", "river_asset" },
        ExtensionIcon{ "mktsea", "sea_state" },
        ExtensionIcon{ "mkttheme", "configuration" },
        ExtensionIcon{ "mktvol", "volume_texture" },
        ExtensionIcon{ "mtlx", "materialx" },
        ExtensionIcon{ "props", "configuration" },
        ExtensionIcon{ "rcss", "ui_stylesheet" },
        ExtensionIcon{ "rml", "ui_document" },
        ExtensionIcon{ "sln", "csharp_project" },
        ExtensionIcon{ "slnx", "csharp_project" },
        ExtensionIcon{ "sprites", "sprite" },
        ExtensionIcon{ "vdb", "volume_texture" },
        ExtensionIcon{ "yaml", "configuration" },
        ExtensionIcon{ "yml", "configuration" },
    };

    struct MaterialIcon {
        eastl::string_view mType{};
        eastl::string_view mIcon{};
    };

    static constexpr eastl::array kMaterialIcons{
        MaterialIcon{ "ParticleMaterial", "particle_material" },
        MaterialIcon{ "PostProcessMaterial", "post_process_material" },
        MaterialIcon{ "SkyboxMaterial", "skybox_material" },
        MaterialIcon{ "TextMaterial", "text_material" },
        MaterialIcon{ "VideoMaterial", "video_material" },
        MaterialIcon{ "VolumeMaterial", "volume_material" },
    };

    // A material says what it is in its first lines: "Version", "Type", "Name".
    static constexpr core::usize kMaterialHeaderSize{ 96 };

    static auto GetMaterialIcon( const filesystem::Path &path ) -> eastl::string_view {
        eastl::array<char, kMaterialHeaderSize> header{};
        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        file.read( header.data(), header.size() );

        const eastl::string_view text{ header.data(), core::as<core::usize>( file.gcount() ) };

        for ( const auto &[type, icon]: kMaterialIcons ) {
            if ( text.find( type ) != eastl::string_view::npos ) {
                return icon;
            }
        }

        return "surface_material";
    }

    auto GetFileIcon( const filesystem::Path &path, filesystem::FileType type ) -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        using filesystem::FileType;

        for ( const auto &[extension, icon]: kExtensionIcons ) {
            if ( path.IsExtension( extension ) ) {
                return icon;
            }
        }

        if ( asset::IsFileAudio( path ) ) {
            return "audio_clip";
        }

        switch ( type ) {
            case FileType::eMikoto_Project:
                return "mikoto_project";
            case FileType::eMikoto_Scene:
                return "scene";
            case FileType::eMikoto_Prefab:
                return "prefab";
            case FileType::eMikoto_Material:
                return GetMaterialIcon( path );
            case FileType::eMikoto_MaterialFunction:
                return "material_function";
            case FileType::eMikoto_ParameterCollection:
                return "parameter_collection";
            case FileType::eMikoto_Particle:
                return "particle_effect";
            case FileType::eMikoto_Animation:
                return "animation_clip";
            case FileType::eMikoto_AnimationGraph:
                return "animation_graph";
            case FileType::eMikoto_AnimationRig:
                return "animation_rig";
            case FileType::eMikoto_Sequence:
                return "sequence";
            case FileType::eMikoto_ScriptGraph:
                return "script_graph";

            case FileType::eGltf:
            case FileType::eGlb:
            case FileType::eFbx:
            case FileType::eObj:
            case FileType::eBlend:
            case FileType::eDae:
                return "static_mesh";

            case FileType::eHdr:
            case FileType::eExr:
                return "hdr_environment";
            case FileType::eDds:
            case FileType::eKtx:
            case FileType::eKtx2:
                return "compressed_texture";
            case FileType::eBmp:
            case FileType::eIco:
            case FileType::eJpeg:
            case FileType::eJpg:
            case FileType::ePng:
            case FileType::eTarga:
            case FileType::eTiff:
            case FileType::eGif:
            case FileType::ePsd:
            case FileType::eWebp:
                return "texture_2d";

            case FileType::eMp4:
                return "video_clip";
            case FileType::eSubtitle:
                return "subtitles";
            case FileType::eTtf:
            case FileType::eOtf:
            case FileType::eWoff:
                return "font";

            case FileType::eSlang:
            case FileType::eSprv:
            case FileType::eGlsl:
            case FileType::eHlsl:
            case FileType::eFrag:
            case FileType::eVert:
                return "shader";

            case FileType::eC_Source:
            case FileType::eCpp_Source:
                return "cpp_source";
            case FileType::eC_Header:
            case FileType::eCpp_Header:
                return "cpp_header";
            case FileType::eCSharp:
                return "csharp_script";
            case FileType::eCSharpProject:
                return "csharp_project";
            case FileType::eLua:
                return "lua_script";

            case FileType::eJson:
                return "json";
            case FileType::eXml:
                return "xml";
            case FileType::ePdf:
                return "pdf";
            case FileType::eMarkdown:
                return "markdown";
            case FileType::ePlainText:
                return "text";
            case FileType::eIni:
            case FileType::eToml:
            case FileType::eCmake:
            case FileType::eGitignore:
                return "configuration";

            default:
                return "file";
        }
    }

    // Actor icons

    struct ActorIcon {
        eastl::string_view mIcon{};
        bool ( *mMarks )( const scene::Actor & ){};
        void ( *mCollect )( const entt::registry &, eastl::vector<entt::entity> & ){}; // whoever it might mark
    };

    template<typename... Components>
    MKT_NODISCARD static auto HasAny( const scene::Actor &actor ) -> bool {
        return ( actor.HasComponent<Components>() || ... );
    }

    template<typename... Components>
    static auto Collect( const entt::registry &registry, eastl::vector<entt::entity> &entities ) -> void {
        const auto add{ [&]( const auto &view ) {
            for ( const auto entity: view ) {
                entities.push_back( entity );
            }
        } };
        ( add( registry.view<Components>() ), ... );
    }

    template<typename Collider>
    MKT_NODISCARD static auto IsTrigger( const scene::Actor &actor ) -> bool {
        return actor.HasComponent<Collider>() && actor.GetComponent<Collider>().IsTrigger();
    }

    template<typename... Colliders>
    MKT_NODISCARD static auto HasTrigger( const scene::Actor &actor ) -> bool {
        return ( IsTrigger<Colliders>( actor ) || ... );
    }

    MKT_NODISCARD static auto HasGlobalFog( const scene::Actor &actor ) -> bool {
        return actor.HasComponent<scene::FogComponent>() && actor.GetComponent<scene::FogComponent>().GetShape() == scene::FogShape::eGlobal;
    }

    MKT_NODISCARD static auto HasSphereProbe( const scene::Actor &actor ) -> bool {
        return actor.HasComponent<scene::ReflectionProbeComponent>() &&
               actor.GetComponent<scene::ReflectionProbeComponent>().mShape == scene::ReflectionProbeShape::eSphere;
    }

    // The first that fits is the actor's, so what an actor is mainly for comes first.
    static constexpr eastl::array kActorIcons{
        ActorIcon{ "camera", &HasAny<scene::CameraComponent>, &Collect<scene::CameraComponent> },
        ActorIcon{ "audio_source", &HasAny<scene::AudioSourceComponent, scene::MusicComponent, scene::EchoAreaComponent>, &Collect<scene::AudioSourceComponent, scene::MusicComponent, scene::EchoAreaComponent> },
        ActorIcon{ "audio_listener", &HasAny<scene::AudioListenerComponent>, &Collect<scene::AudioListenerComponent> },
        ActorIcon{ "sky_light", &HasAny<scene::SkyLightComponent>, &Collect<scene::SkyLightComponent> },
        ActorIcon{ "volumetric_cloud", &HasAny<scene::CloudComponent>, &Collect<scene::CloudComponent> },
        ActorIcon{ "global_fog", &HasGlobalFog, &Collect<scene::FogComponent> },
        ActorIcon{ "local_fog", &HasAny<scene::FogComponent>, &Collect<scene::FogComponent> },
        ActorIcon{ "local_fog", &HasAny<scene::SmokeComponent>, &Collect<scene::SmokeComponent> },
        ActorIcon{ "global_fog", &HasAny<scene::WeatherComponent>, &Collect<scene::WeatherComponent> },
        ActorIcon{ "sphere_reflection_probe", &HasSphereProbe, &Collect<scene::ReflectionProbeComponent> },
        ActorIcon{ "box_reflection_probe", &HasAny<scene::ReflectionProbeComponent>, &Collect<scene::ReflectionProbeComponent> },
        ActorIcon{ "box_reflection_probe", &HasAny<scene::ProbeVolumeComponent>, &Collect<scene::ProbeVolumeComponent> },
        ActorIcon{ "post_process_volume", &HasAny<scene::PostProcessVolumeComponent, scene::PostProcessMaterialComponent>, &Collect<scene::PostProcessVolumeComponent, scene::PostProcessMaterialComponent> },
        ActorIcon{ "particle_system", &HasAny<particles::ParticleSimulatorComponent>, &Collect<particles::ParticleSimulatorComponent> },
        ActorIcon{ "decal", &HasAny<scene::DecalComponent>, &Collect<scene::DecalComponent> },
        ActorIcon{ "wind_area", &HasAny<scene::WindAreaComponent>, &Collect<scene::WindAreaComponent> },
        ActorIcon{ "water_volume", &HasAny<scene::WaterVolumeComponent>, &Collect<scene::WaterVolumeComponent> },
        ActorIcon{ "dry_area", &HasAny<scene::DryAreaComponent>, &Collect<scene::DryAreaComponent> },
        ActorIcon{ "river", &HasAny<scene::RiverComponent>, &Collect<scene::RiverComponent> },
        ActorIcon{ "water", &HasAny<scene::WaterRenderComponent>, &Collect<scene::WaterRenderComponent> },
        ActorIcon{ "spline", &HasAny<scene::SplineComponent>, &Collect<scene::SplineComponent> },
        ActorIcon{ "camera_shake", &HasAny<scene::CameraShakeSourceComponent>, &Collect<scene::CameraShakeSourceComponent> },
        ActorIcon{ "spring_arm", &HasAny<scene::SpringArmComponent>, &Collect<scene::SpringArmComponent> },
        ActorIcon{ "text", &HasAny<scene::TextComponent>, &Collect<scene::TextComponent> },
        ActorIcon{ "canvas", &HasAny<scene::CanvasComponent>, &Collect<scene::CanvasComponent> },
        ActorIcon{ "ui_document", &HasAny<scene::UiDocumentComponent>, &Collect<scene::UiDocumentComponent> },
    };

    static constexpr eastl::array kMeshlessActorIcons{
        ActorIcon{ "character_controller", &HasAny<scene::CharacterControllerComponent>, &Collect<scene::CharacterControllerComponent> },
        ActorIcon{ "vehicle", &HasAny<scene::VehicleComponent>, &Collect<scene::VehicleComponent> },
        ActorIcon{ "ragdoll", &HasAny<scene::RagdollComponent>, &Collect<scene::RagdollComponent> },
        ActorIcon{ "cloth", &HasAny<scene::ClothComponent>, &Collect<scene::ClothComponent> },
        ActorIcon{ "soft_body", &HasAny<scene::SoftBodyComponent>, &Collect<scene::SoftBodyComponent> },
        ActorIcon{ "physics_joint",
            &HasAny<scene::DistanceJointComponent, scene::FixedJointComponent, scene::PointJointComponent, scene::HingeJointComponent,
                scene::SliderJointComponent, scene::ConeJointComponent, scene::SwingTwistJointComponent, scene::SixDofJointComponent,
                scene::PathJointComponent, scene::GearJointComponent, scene::RackAndPinionJointComponent, scene::PulleyJointComponent>,
            &Collect<scene::DistanceJointComponent, scene::FixedJointComponent, scene::PointJointComponent, scene::HingeJointComponent,
                scene::SliderJointComponent, scene::ConeJointComponent, scene::SwingTwistJointComponent, scene::SixDofJointComponent,
                scene::PathJointComponent, scene::GearJointComponent, scene::RackAndPinionJointComponent, scene::PulleyJointComponent> },
        ActorIcon{ "buoyancy", &HasAny<scene::BuoyancyComponent>, &Collect<scene::BuoyancyComponent> },
        ActorIcon{ "water_interactor", &HasAny<scene::WaterInteractorComponent>, &Collect<scene::WaterInteractorComponent> },
        ActorIcon{ "trigger",
            &HasTrigger<scene::BoxColliderComponent, scene::SphereColliderComponent, scene::CapsuleColliderComponent,
                scene::CylinderColliderComponent, scene::MeshColliderComponent, scene::CompoundColliderComponent,
                scene::BoxCollider2DComponent, scene::CircleCollider2DComponent, scene::CapsuleCollider2DComponent,
                scene::PolygonCollider2DComponent>,
            &Collect<scene::BoxColliderComponent, scene::SphereColliderComponent, scene::CapsuleColliderComponent,
                scene::CylinderColliderComponent, scene::MeshColliderComponent, scene::CompoundColliderComponent,
                scene::BoxCollider2DComponent, scene::CircleCollider2DComponent, scene::CapsuleCollider2DComponent,
                scene::PolygonCollider2DComponent> },
        ActorIcon{ "video", &HasAny<scene::VideoComponent>, &Collect<scene::VideoComponent> },
        ActorIcon{ "render_texture", &HasAny<scene::TextureRenderComponent>, &Collect<scene::TextureRenderComponent> },
        ActorIcon{ "actor_group", &HasAny<scene::GroupComponent>, &Collect<scene::GroupComponent> },
    };

    MKT_NODISCARD static auto GetLightIcon( const scene::LightComponent &light ) -> eastl::string_view {
        switch ( light.GetActiveType() ) {
            case renderer::LightType::eDirectional:
                return "directional_light";
            case renderer::LightType::eSpot:
                return "spot_light";
            case renderer::LightType::eSkyLight:
                return "sky_light";
            case renderer::LightType::eAreaLight:
                switch ( light.Get<renderer::AreaLight>().GetShape() ) {
                    case renderer::AreaLightShape::eMesh:
                        return "mesh_light";
                    case renderer::AreaLightShape::eSphere:
                        return "sphere_light";
                    case renderer::AreaLightShape::eTube:
                        return "tube_light";
                    default:
                        return "rect_light";
                }
            default:
                return "point_light";
        }
    }

    auto GetActorIcon( const scene::Actor &actor ) -> eastl::string_view {
        if ( actor.HasComponent<scene::LightComponent>() ) {
            return GetLightIcon( actor.GetComponent<scene::LightComponent>() );
        }

        for ( const auto &icon: kActorIcons ) {
            if ( icon.mMarks( actor ) ) {
                return icon.mIcon;
            }
        }

        if ( actor.HasComponent<scene::MeshComponent>() ) {
            return {};
        }

        for ( const auto &icon: kMeshlessActorIcons ) {
            if ( icon.mMarks( actor ) ) {
                return icon.mIcon;
            }
        }

        return {};
    }

    auto GetIconActors( const scene::World &world ) -> eastl::vector<entt::entity> {
        MKT_BEGIN_PROFILER();

        const auto &registry{ world.GetRegistry() };
        eastl::vector<entt::entity> entities{};
        Collect<scene::LightComponent>( registry, entities );

        for ( const auto &icon: kActorIcons ) {
            icon.mCollect( registry, entities );
        }

        for ( const auto &icon: kMeshlessActorIcons ) {
            icon.mCollect( registry, entities );
        }

        eastl::sort( entities.begin(), entities.end() );
        entities.erase( eastl::unique( entities.begin(), entities.end() ), entities.end() );
        return entities;
    }

    // IconSet

    static constexpr core::usize kPixelSize{ 4 };

    // Transparent pixels are white in these files. Smaller mips average each channel by itself, so
    // they would turn the icon's dark outline white.
    static auto ClearTransparentPixels( asset::Image &image ) -> void {
        const auto *source{ static_cast<const core::ubyte *>( image.mBufferSpan->GetData() ) };
        eastl::vector<core::ubyte> pixels{ source, source + image.mBufferSpan->GetSize() };

        for ( core::usize pixel{}; pixel + kPixelSize <= pixels.size(); pixel += kPixelSize ) {
            if ( pixels[pixel + 3] == 0 ) {
                pixels[pixel] = 0;
                pixels[pixel + 1] = 0;
                pixels[pixel + 2] = 0;
            }
        }

        image.mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
    }

    IconSet::IconSet( renderer::rhi::IGpuDevice &device, const std::filesystem::path &folder )
        : mDevice{ &device },
          mUploads{ device },
          mFolder{ folder } {
    }

    auto IconSet::GetTexture( eastl::string_view name ) -> renderer::rhi::TextureHandle {
        const auto [entry, added]{ mTextures.try_emplace( eastl::string{ name } ) };

        if ( added ) {
            const filesystem::Path path{ mFolder / ( entry->first + ".png" ).c_str() };

            try {
                entry->second = LoadIcon( path );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "Cannot load the icon '{}': {}", path.GetC_Str(), error.what() );
            }
        }

        return entry->second;
    }

    auto IconSet::SubmitUploads() -> void {
        mUploads.Submit();
    }

    auto IconSet::LoadIcon( const filesystem::Path &path ) -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();

        // Icons are drawn far smaller than their files, so they need the smaller mips.
        auto image{ asset::ProcessImage2D( path ) };

        if ( !image ) {
            MKT_THROW_RUNTIME_ERROR( "The file is missing." );
        }

        ClearTransparentPixels( *image );
        image = asset::GenerateImageMipChain( image );

        auto icon{ mDevice->CreateTexture( asset::DescribeTexture( *image )
            .SetName( path.GetFilename().data() )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) ) };
        mUploads.Write( icon, *image );

        return icon;
    }
}// namespace mikoto::editor
