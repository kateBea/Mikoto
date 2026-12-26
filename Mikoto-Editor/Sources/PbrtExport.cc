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

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/hash_set.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Material/OpenPbr.hh>
#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/Light.hh>
#include <Renderer/Core/LightUnits.hh>
#include <Renderer/Core/MeshRenderData.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/RenderingComponents.hh>
#include <Scene/World.hh>

#include <Application/PbrtExport.hh>

namespace mikoto::editor {
    using namespace core;

    static constexpr cstr kSceneFile{ "scene.pbrt" };
    static constexpr cstr kGeometryFolder{ "geometry" };

    // An interface between OpenPBR's base and coat layers has no thickness in OpenPBR; pbrt's layered
    // models need one, and with no medium albedo a thin layer only adds its interface.
    static constexpr f32 kLayerThickness{ 0.01f };

    // Below these a lobe is left out of the approximation rather than layered on.
    static constexpr f32 kLobeThreshold{ 0.5f };
    static constexpr f32 kCoatThreshold{ 0.01f };

    // OpenPBR's roughness is perceptual: alpha = r². pbrt-v4 remaps with alpha = sqrt( r ), so the
    // exporter writes alpha itself and turns the remap off.
    static auto RoughnessToAlpha( const f32 roughness ) -> f32 {
        return roughness * roughness;
    }

    static auto FormatFloat( const f32 value ) -> eastl::string {
        return string::Format( "{:.9g}", value );
    }

    static auto FormatRgb( const float3 &value ) -> eastl::string {
        return string::Format( "[ {:.9g} {:.9g} {:.9g} ]", value.x, value.y, value.z );
    }

    // pbrt strings are double-quoted; a path's backslashes become forward slashes.
    static auto Quote( eastl::string text ) -> eastl::string {
        for ( auto &character: text ) {
            if ( character == '\\' ) {
                character = '/';
            }
        }
        return string::Format( "\"{}\"", text );
    }

    // pbrt's matrices are column-major, like glm's: the 16 floats in memory order.
    static auto FormatMatrix( const float4x4 &matrix ) -> eastl::string {
        eastl::string text{ "[" };
        for ( u32 column{}; column < 4; ++column ) {
            for ( u32 row{}; row < 4; ++row ) {
                text += " " + FormatFloat( matrix[column][row] );
            }
        }
        return text + " ]";
    }

    /** Writes a mesh as binary little-endian PLY: positions, normals and UVs per vertex, triangles. */
    static auto WritePly( const std::filesystem::path &file, const renderer::MeshRenderData &mesh ) -> void {
        const auto bytes{ mesh.GetAttributes() };
        const auto &offsets{ mesh.GetOffsets() };
        const auto indices{ mesh.GetIndices() };
        const u32 vertices{ mesh.GetVertexCount() };
        const u32 triangles{ static_cast<u32>( indices.size() / 3 ) };

        std::ofstream out{ file, std::ios::binary };
        if ( !out ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot write {}.", file.string().c_str() ) );
        }

        const auto header{ string::Format( "ply\nformat binary_little_endian 1.0\n"
                                           "element vertex {}\nproperty float x\nproperty float y\nproperty float z\n"
                                           "property float nx\nproperty float ny\nproperty float nz\n"
                                           "property float u\nproperty float v\n"
                                           "element face {}\nproperty list uchar int vertex_indices\nend_header\n",
            vertices, triangles ) };
        out.write( header.data(), static_cast<std::streamsize>( header.size() ) );

        const auto read{ [&]( renderer::MeshStream stream, u32 vertex, void *destination, usize size ) {
            std::memcpy( destination, bytes.data() + offsets[static_cast<usize>( stream )] + vertex * size, size );
        } };

        for ( u32 vertex{}; vertex < vertices; ++vertex ) {
            float3 position{};
            float3 normal{};
            float2 uv{};
            read( renderer::MeshStream::Position, vertex, &position, sizeof( position ) );
            read( renderer::MeshStream::Normal, vertex, &normal, sizeof( normal ) );
            read( renderer::MeshStream::UV0, vertex, &uv, sizeof( uv ) );

            // Mikoto's UVs start at the image's top row, as glTF's; pbrt's at its bottom.
            const f32 values[]{ position.x, position.y, position.z, normal.x, normal.y, normal.z, uv.x, 1.0f - uv.y };
            out.write( reinterpret_cast<const char *>( values ), sizeof( values ) );
        }

        constexpr u8 kTriangleCorners{ 3 };
        for ( u32 triangle{}; triangle < triangles; ++triangle ) {
            const i32 corners[]{ static_cast<i32>( indices[triangle * 3] ), static_cast<i32>( indices[triangle * 3 + 1] ),
                static_cast<i32>( indices[triangle * 3 + 2] ) };
            out.write( reinterpret_cast<const char *>( &kTriangleCorners ), sizeof( kTriangleCorners ) );
            out.write( reinterpret_cast<const char *>( corners ), sizeof( corners ) );
        }
    }

    /** Exporter state: the scene text, written once everything is collected, and what was shared. */
    class PbrtWriter {
    public:
        PbrtWriter( const std::filesystem::path &folder, PbrtExportResult &result )
            : mFolder{ folder }, mResult{ result } {
        }

        auto Note( const eastl::string &message ) -> void {
            if ( mNotes.insert( message ).second ) {
                mResult.mMessages.push_back( message );
            }
        }

        // One PLY per distinct mesh, shared by its instances.
        auto GetMeshFile( const renderer::MeshRenderData &mesh ) -> eastl::string {
            if ( const auto found{ mMeshFiles.find( &mesh ) }; found != mMeshFiles.end() ) {
                return found->second;
            }

            const auto name{ string::Format( "{}/mesh_{}.ply", kGeometryFolder, mMeshFiles.size() ) };
            WritePly( mFolder / name.c_str(), mesh );
            ++mResult.mMeshes;
            return mMeshFiles.emplace( &mesh, name ).first->second;
        }

        // One named material per Mikoto material; its pbrt definition goes in the materials section.
        auto GetMaterialName( const material::SurfaceMaterial &material ) -> eastl::string {
            if ( const auto found{ mMaterialNames.find( &material ) }; found != mMaterialNames.end() ) {
                return found->second;
            }

            const auto name{ string::Format( "{}_{}", material.GetName(), mMaterialNames.size() ) };
            mMaterials += DefineMaterial( name, material );
            return mMaterialNames.emplace( &material, name ).first->second;
        }

    public:
        eastl::string mMaterials{};
        eastl::string mWorld{};

    private:
        // [Internal usage]
        auto DefineTexture( const eastl::string &material, const material::SurfaceMaterial &source ) -> eastl::string {
            if ( !source.IsTextureUsed( material::MapType::eBaseColor ) ) {
                return {};
            }

            const auto path{ source.GetTexturePath( material::MapType::eBaseColor ) };
            if ( path.IsEmpty() ) {
                return {};
            }

            Note( "Only base colour textures are exported, without their UV transforms; other maps keep their constant values." );
            const auto texture{ material + "_base_color" };
            mMaterials += string::Format( "Texture {} \"spectrum\" \"imagemap\" \"string filename\" {} \"string encoding\" \"sRGB\"\n",
                Quote( texture ), Quote( path.GetC_Str() ) );
            return texture;
        }

        /**
         * OpenPBR in pbrt's models, by its dominant lobe:
         *
         *   transmission ≥ ½   dielectric ( thindielectric when thin-walled ), eta the specular IOR
         *   metalness ≥ ½      conductor with the base colour as reflectance ( coatedconductor under a coat )
         *   otherwise          coateddiffuse: the base colour under a dielectric interface of the
         *                      specular's roughness and IOR, which is OpenPBR's glossy-diffuse slab
         *
         * Fuzz, thin film, subsurface, anisotropy and partial lobe weights have no pbrt counterpart.
         */
        auto DefineMaterial( const eastl::string &name, const material::SurfaceMaterial &source ) -> eastl::string {
            const auto &p{ source.GetOpenPbr() };
            const auto texture{ DefineTexture( name, source ) };
            const auto reflectance{ texture.empty() ? string::Format( "\"rgb reflectance\" {}", FormatRgb( p.mBase.mColor * p.mBase.mWeight ) )
                                                    : string::Format( "\"texture reflectance\" {}", Quote( texture ) ) };
            const auto alpha{ FormatFloat( RoughnessToAlpha( p.mSpecular.mRoughness ) ) };

            if ( p.mFuzz.mWeight > 0.0f || p.mThinFilm.mWeight > 0.0f || p.mSubsurface.mWeight > 0.0f ||
                 p.mSpecular.mRoughnessAnisotropy > 0.0f || p.mCoat.mRoughnessAnisotropy > 0.0f ) {
                Note( "Fuzz, thin film, subsurface and anisotropy have no pbrt-v4 counterpart and are left out." );
            }

            if ( p.mTransmission.mWeight >= kLobeThreshold ) {
                return string::Format( "MakeNamedMaterial {} \"string type\" {} \"float eta\" {} \"float roughness\" {} \"bool remaproughness\" false\n",
                    Quote( name ), p.mGeometry.mThinWalled ? "\"thindielectric\"" : "\"dielectric\"", FormatFloat( p.mSpecular.mIor ), alpha );
            }

            const bool coated{ p.mCoat.mWeight > kCoatThreshold };
            if ( p.mBase.mMetalness >= kLobeThreshold ) {
                if ( coated ) {
                    return string::Format( "MakeNamedMaterial {} \"string type\" \"coatedconductor\" {} \"float conductor.roughness\" {} "
                                           "\"float interface.eta\" {} \"float interface.roughness\" {} \"float thickness\" {} \"bool remaproughness\" false\n",
                        Quote( name ), reflectance, alpha, FormatFloat( p.mCoat.mIor ), FormatFloat( RoughnessToAlpha( p.mCoat.mRoughness ) ),
                        FormatFloat( kLayerThickness ) );
                }
                return string::Format( "MakeNamedMaterial {} \"string type\" \"conductor\" {} \"float roughness\" {} \"bool remaproughness\" false\n",
                    Quote( name ), reflectance, alpha );
            }

            if ( coated ) {
                Note( "A coat over a dielectric base exports as one interface: pbrt-v4 layers one coat at most." );
            }
            return string::Format( "MakeNamedMaterial {} \"string type\" \"coateddiffuse\" {} \"float roughness\" {} \"float eta\" {} "
                                   "\"float thickness\" {} \"bool remaproughness\" false\n",
                Quote( name ), reflectance, alpha, FormatFloat( p.mSpecular.mIor ), FormatFloat( kLayerThickness ) );
        }

    private:
        std::filesystem::path mFolder{};
        PbrtExportResult &mResult;
        eastl::hash_map<const renderer::MeshRenderData *, eastl::string> mMeshFiles{};
        eastl::hash_map<const material::SurfaceMaterial *, eastl::string> mMaterialNames{};
        eastl::hash_set<eastl::string> mNotes{};
    };
    // Lights in their photometric units, which pbrt-v4 reads as such ( its "scale" makes an RGB
    // spectrum's luminance one nit, or one candela, before scaling ).
    static auto WriteLight( PbrtWriter &writer, const scene::LightComponent &component, const float4x4 &world ) -> bool {
        using namespace renderer;
        const auto type{ component.GetActiveType() };
        const float3 position{ world[3] };

        if ( type == LightType::eDirectional ) {
            const auto &light{ component.Get<DirectionalLight>() };
            // pbrt's distant light travels from "from" to "to", as Mikoto's direction points.
            writer.mWorld += string::Format( "LightSource \"distant\" \"rgb L\" {} \"point3 from\" [ 0 0 0 ] \"point3 to\" {} \"float illuminance\" {}\n",
                FormatRgb( light.GetColor() ), FormatRgb( light.GetWorldDirection( world ) ), FormatFloat( light.GetIntensity() ) );
            if ( light.GetAngularRadius() > 0.0f ) {
                writer.Note( "The sun's angular size is not exported: pbrt-v4's distant light is a delta light." );
            }
            return true;
        }

        if ( type == LightType::ePoint ) {
            const auto &light{ component.Get<PointLight>() };
            writer.mWorld += string::Format( "AttributeBegin\n  Translate {} {} {}\n  LightSource \"point\" \"rgb I\" {} \"float power\" {}\nAttributeEnd\n",
                FormatFloat( position.x ), FormatFloat( position.y ), FormatFloat( position.z ), FormatRgb( light.GetColor() ),
                FormatFloat( light.GetIntensity() ) );
            if ( light.GetSourceRadius() > 0.0f ) {
                writer.Note( "Point lights export as points: their source radius is left out." );
            }
            return true;
        }

        if ( type == LightType::eSpot ) {
            // Mikoto spreads a spot's lumens over its whole cone ( SpotLuminousPowerToShaderIntensity ),
            // pbrt over a smoothed one: the intensity is written in candela instead, so both agree.
            const auto &light{ component.Get<SpotLight>() };
            const f32 candela{ light.GetIntensity() / GetConeSolidAngle( light.GetOuterCutOff() ) };
            const float3 target{ position + light.GetWorldDirection( world ) };
            writer.mWorld += string::Format( "LightSource \"spot\" \"rgb I\" {} \"float scale\" {} \"point3 from\" {} \"point3 to\" {} "
                                             "\"float coneangle\" {} \"float conedelta\" {}\n",
                FormatRgb( light.GetColor() ), FormatFloat( candela ), FormatRgb( position ), FormatRgb( target ),
                FormatFloat( light.GetOuterConeAngle() ), FormatFloat( light.GetOuterConeAngle() - light.GetInnerConeAngle() ) );
            return true;
        }

        if ( type == LightType::eAreaLight ) {
            const auto &light{ component.Get<AreaLight>() };
            if ( light.GetShape() != AreaLightShape::eRectangle ) {
                writer.Note( "Only rectangular area lights are exported." );
                return false;
            }

            // A rectangle in the light's local xy plane, emitting along +z.
            const auto half{ 0.5f * light.GetSize() };
            writer.mWorld += string::Format( "AttributeBegin\n  Transform {}\n  AreaLightSource \"diffuse\" \"rgb L\" {} \"float scale\" {} \"bool twosided\" {}\n"
                                             "  Material \"diffuse\" \"rgb reflectance\" [ 0 0 0 ]\n"
                                             "  Shape \"bilinearmesh\" \"point3 P\" [ {} {} 0  {} {} 0  {} {} 0  {} {} 0 ]\nAttributeEnd\n",
                FormatMatrix( world ), FormatRgb( light.GetColor() ), FormatFloat( light.GetIntensity() ), light.IsTwoSided() ? "true" : "false",
                FormatFloat( -half.x ), FormatFloat( -half.y ), FormatFloat( half.x ), FormatFloat( -half.y ),
                FormatFloat( -half.x ), FormatFloat( half.y ), FormatFloat( half.x ), FormatFloat( half.y ) );
            return true;
        }

        return false;
    }

    // The sky, when it is an equirectangular image: pbrt-v4 lights only equal-area octahedral
    // images, which its imgtool converts to. The command is written beside the light.
    static auto WriteEnvironment( PbrtWriter &writer, const scene::World &world ) -> bool {
        for ( const auto [entity, component]: world.GetRegistry().view<scene::SkyboxMaterialComponent>().each() ) {
            const auto material{ component.GetMaterial() };
            const auto *sky{ dynamic_cast<const material::SkyboxMaterial *>( material.GetPtr() ) };

            if ( !sky || !sky->IsType( material::SkyboxType::eEquirectangular ) || !static_cast<bool>( sky->GetEquirectangularAsset() ) ) {
                continue;
            }

            const eastl::string source{ sky->GetEquirectangularAsset().GetRef().GetPath().GetC_Str() };
            writer.mWorld += string::Format( "# pbrt-v4 needs the sky as an equal-area image:\n"
                                             "#   imgtool makeequiarea {} --outfile environment.exr\n"
                                             "AttributeBegin\n  Rotate -90 1 0 0\n"
                                             "  LightSource \"infinite\" \"string filename\" \"environment.exr\" \"float scale\" {}\nAttributeEnd\n",
                Quote( source ), FormatFloat( sky->GetAmbientScale() ) );
            writer.Note( "The sky's image must be converted for pbrt-v4: scene.pbrt names the imgtool command." );
            return true;
        }

        writer.Note( "Procedural skies and atmospheres are not exported; the pbrt scene has no environment light." );
        return false;
    }

    auto ExportPbrtScene( const scene::World &world, const PbrtExportView &view, const filesystem::Path &folder ) -> PbrtExportResult {
        const std::filesystem::path root{ folder.GetC_Str() };
        std::filesystem::create_directories( root / kGeometryFolder );

        PbrtExportResult result{};
        PbrtWriter writer{ root, result };
        const auto &registry{ world.GetRegistry() };

        for ( const auto [entity, tag, transform, mesh, material]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent, scene::MaterialComponent>().each() ) {
            // pbrt has no meshes that only cast shadows.
            if ( !tag.IsActive() || !mesh.HasMesh() || !material.HasMaterial() || mesh.IsShadowOnly() || mesh.IsReplaced() ) {
                continue;
            }

            const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( material.GetMaterialReference().GetPtr() ) };
            const auto data{ mesh.GetMesh()->GetRenderData() };

            if ( !surface || !data || data->GetIndices().empty() ) {
                continue;
            }

            if ( data->IsSkinned() ) {
                writer.Note( "Skinned meshes export in their bind pose." );
            }

            const auto file{ writer.GetMeshFile( *data ) };
            const auto name{ writer.GetMaterialName( *surface ) };
            const auto &emission{ surface->GetOpenPbr().mEmission };

            writer.mWorld += string::Format( "AttributeBegin\n  Transform {}\n  NamedMaterial {}\n", FormatMatrix( transform.GetWorldTransform() ), Quote( name ) );
            if ( emission.mLuminance > 0.0f ) {
                writer.mWorld += string::Format( "  AreaLightSource \"diffuse\" \"rgb L\" {} \"float scale\" {}\n", FormatRgb( emission.mColor ),
                    FormatFloat( emission.mLuminance ) );
                ++result.mLights;
            }
            if ( surface->GetOpenPbr().mGeometry.mOpacity < 1.0f ) {
                writer.Note( "Constant opacity is left out; pbrt-v4 cuts out only by texture alpha." );
            }
            writer.mWorld += string::Format( "  Shape \"plymesh\" \"string filename\" {}\nAttributeEnd\n", Quote( file ) );
        }

        for ( const auto [entity, tag, transform, light]: registry.view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            if ( tag.IsActive() && WriteLight( writer, light, transform.GetWorldTransform() ) ) {
                ++result.mLights;
            }
        }

        if ( WriteEnvironment( writer, world ) ) {
            ++result.mLights;
        }

        // pbrt's camera space is left-handed: the x flip keeps the image unmirrored. Its "fov" spans the
        // image's shorter side, the vertical one in landscape.
        const f32 aspect{ static_cast<f32>( view.mResolution.x ) / static_cast<f32>( glm::max( view.mResolution.y, 1u ) ) };
        const f32 shortSideFov{ aspect >= 1.0f ? view.mVerticalFieldOfView
                                               : glm::degrees( 2.0f * glm::atan( glm::tan( glm::radians( view.mVerticalFieldOfView ) * 0.5f ) * aspect ) ) };
        const float3 target{ view.mPosition + view.mForward };
        constexpr float3 kUp{ 0.0f, 1.0f, 0.0f };

        const auto header{ string::Format( "# Exported by Mikoto: the scene for a pbrt-v4 reference render.\n"
                                           "# Lights are photometric: the render's pixel values are in nits.\n\n"
                                           "Scale -1 1 1\n"
                                           "LookAt {} {} {}  {} {} {}  {} {} {}\n"
                                           "Camera \"perspective\" \"float fov\" {}\n"
                                           "Film \"rgb\" \"integer xresolution\" {} \"integer yresolution\" {} \"string filename\" \"pbrt.exr\"\n"
                                           "Sampler \"zsobol\" \"integer pixelsamples\" {}\n"
                                           "Integrator \"volpath\" \"integer maxdepth\" {}\n\n"
                                           "WorldBegin\n\n",
            FormatFloat( view.mPosition.x ), FormatFloat( view.mPosition.y ), FormatFloat( view.mPosition.z ),
            FormatFloat( target.x ), FormatFloat( target.y ), FormatFloat( target.z ),
            FormatFloat( kUp.x ), FormatFloat( kUp.y ), FormatFloat( kUp.z ),
            FormatFloat( shortSideFov ), view.mResolution.x, view.mResolution.y, view.mSamples, view.mMaxDepth ) };

        const auto path{ root / kSceneFile };
        std::ofstream out{ path, std::ios::binary };
        if ( !out ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot write {}.", path.string().c_str() ) );
        }

        const eastl::array<const eastl::string *, 3> sections{ &header, &writer.mMaterials, &writer.mWorld };
        for ( const auto *text: sections ) {
            out.write( text->data(), static_cast<std::streamsize>( text->size() ) );
            out.put( '\n' );
        }

        result.mScene = filesystem::Path{ path.string().c_str() };
        return result;
    }
}// namespace mikoto::editor
