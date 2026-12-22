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
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <glm/common.hpp>
#include <glm/matrix.hpp>

#include <Core/Profiler.hh>

#include <Assets/AssetModel.hh>
#include <Renderer/Core/MeshRenderData.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/OutlineSet.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityEnvironmentModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGeometryModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityMeshArena.hh>

namespace mikoto::renderer {
    // Match CompatibilitySurface.slang and CompatibilityPBR_Frag.slang.
    static constexpr core::u32 kDrawSlot{ 1 };
    static constexpr core::u32 kMaterialSamplerSlot{ 2 };
    static constexpr core::u32 kFirstMaterialTextureSlot{ 4 };
    static constexpr core::u32 kShadowMapSlot{ 16 };

    static constexpr core::u32 kDoubleSided{ 1u };
    static constexpr core::u32 kMirrored{ 2u };
    static constexpr core::u32 kBaseColorSRGB{ 1u };
    static constexpr core::u32 kEmissiveSRGB{ 2u };

    // Normal-incidence reflectance of a dielectric of index n: F0 = ( ( n - 1 ) / ( n + 1 ) )^2; OpenPBR's
    // default specular_ior 1.5 gives 0.04, for draws without a material.
    static constexpr core::f32 kDefaultDielectricF0{ 0.04f };

    MKT_NODISCARD static auto GetDielectricF0( const core::f32 ior ) -> core::f32 {
        const auto ratio{ ( ior - 1.0f ) / ( ior + 1.0f ) };
        return ratio * ratio;
    }

    static constexpr eastl::array kMaterialMaps{
        material::MapType::eBaseColor, material::MapType::eMetalnessRoughness, material::MapType::eNormal,
        material::MapType::eOcclusion, material::MapType::eEmission,
    };

    struct VertexAttribute {
        const char *mSemantic{};
        core::u32 mLocation{};
        rhi::Format mFormat{};
    };

    // CompatibilityPBR_Vert.slang inputs, fed from the MeshRenderData streams.
    static constexpr eastl::array<eastl::pair<MeshStream, VertexAttribute>, CompatibilityMeshArena::kStreamCount> kVertexAttributes{ {
        { MeshStream::Position, { "POSITION", 0, rhi::Format::eRGB32_FLOAT } },
        { MeshStream::Normal, { "NORMAL", 1, rhi::Format::eRGB32_FLOAT } },
        { MeshStream::Color, { "COLOR", 3, rhi::Format::eRGBA32_FLOAT } },
        { MeshStream::UV0, { "TEXCOORD", 2, rhi::Format::eRG32_FLOAT } },
        { MeshStream::UV1, { "TEXCOORD", 4, rhi::Format::eRG32_FLOAT } },
    } };

    /** The draw constant buffer ( CompatibilitySurface.slang, slot kDrawSlot ). */
    struct alignas( 16 ) CompatibilityDrawConstants {
        core::float4x4 mWorld{ 1.0f };
        core::float4x4 mNormalMatrix{ 1.0f };
        core::float4 mBaseColor{ 1.0f };
        core::float4 mEmission{};// Emissive radiance, occlusion strength in W.
        core::float4 mSurface{ 0.0f, 1.0f, 0.0f, 0.0f };// base_metalness, specular_roughness, normal scale, mask cut-off.
        core::uint4 mObject{};// ID, highlighted, alpha mode, blend pass.
        core::float4 mUVTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
        core::uint4 mUVSets{};// Base colour, metalness-roughness, normal and occlusion maps.
        core::uint4 mMaterial{};// Emission UV set, side flags, material::SurfaceModel, sRGB flags.
        core::float4 mCheckerboardColorA{};// RGB tint, enabled in W.
        core::float4 mCheckerboardColorB{};// RGB tint, world-space cell size in W.
        core::float4 mCheckerboardOffset{};
        core::float4 mLayers{ kDefaultDielectricF0, kDefaultDielectricF0, 0.0f, 0.0f };// dielectric F0, coat F0, coat_weight, coat_roughness.
    };

    MKT_NODISCARD static auto IsSRGB( const rhi::TextureHandle &texture ) -> bool {
        return texture && rhi::GetFormatInfo( texture->GetFormat() ).mIsSRGB;
    }

    // What the ID pass writes beside the actor: bit 0 selected, bits 1 to 15 the outline group and
    // bits 16 to 31 its style. Matches CompatibilityOutline_Frag.slang.
    MKT_NODISCARD static auto PackCompatibilityOutline( bool selected, const OutlineSet::Item *item ) -> core::u32 {
        constexpr core::u32 kGroupShift{ 1 };
        constexpr core::u32 kStyleShift{ 16 };
        const auto style{ item ? glm::min( item->mStyle, kMaxCompatibilityOutlineStyles - 1 ) : 0u };
        return ( selected ? 1u : 0u ) | ( item ? item->mGroup << kGroupShift | style << kStyleShift : 0u );
    }

    MKT_NODISCARD static auto MakeDrawConstants( const material::SurfaceMaterial *surface, const core::float4x4 &world,
        const core::float4x4 &normalMatrix, core::u32 id, core::u32 outline, bool blendPass ) -> CompatibilityDrawConstants {
        CompatibilityDrawConstants constants{
            .mWorld = world,
            .mNormalMatrix = normalMatrix,
            .mObject = { id, outline, 0u, blendPass ? 1u : 0u },
            .mMaterial = { 0u, glm::determinant( core::float3x3{ world } ) < 0.0f ? kMirrored : 0u, 0u, 0u },
        };

        if ( !surface ) {
            return constants;
        }

        const auto &checker{ surface->GetCheckerboard() };
        const auto &parameters{ surface->GetOpenPbr() };
        const auto uvSet{ [&]( material::MapType type ) { return core::as<core::u32>( surface->GetUvSet( type ) ); } };
        constants.mBaseColor = { parameters.mBase.mColor * parameters.mBase.mWeight, parameters.mGeometry.mOpacity };
        constants.mObject.z = core::as<core::u32>( surface->GetAlphaMode() );
        constants.mEmission = core::float4{ material::GetOpenPbrEmissionRadiance( parameters ), surface->GetOcclusionStrength() };
        constants.mUVTransform = surface->GetUvTransform();
        constants.mCheckerboardColorA = { checker.mColorA, checker.mEnabled ? 1.0f : 0.0f };
        constants.mCheckerboardColorB = { checker.mColorB, checker.mCellSize };
        constants.mCheckerboardOffset = { checker.mOffset, 0.0f };
        constants.mUVSets = {
            uvSet( material::MapType::eBaseColor ),
            uvSet( material::MapType::eMetalnessRoughness ),
            uvSet( material::MapType::eNormal ),
            uvSet( material::MapType::eOcclusion ),
        };
        constants.mMaterial.x = uvSet( material::MapType::eEmission );
        constants.mMaterial.y |= surface->IsDoubleSided() ? kDoubleSided : 0u;
        constants.mMaterial.z = core::as<core::u32>( surface->GetModel() );
        constants.mMaterial.w |= IsSRGB( surface->GetTexture( material::MapType::eBaseColor ) ) ? kBaseColorSRGB : 0u;
        constants.mMaterial.w |= IsSRGB( surface->GetTexture( material::MapType::eEmission ) ) ? kEmissiveSRGB : 0u;
        // specular_weight scales the dielectric's F0 ( OpenPBR's modulated reflectance ).
        constants.mLayers = { GetDielectricF0( parameters.mSpecular.mIor ) * parameters.mSpecular.mWeight, GetDielectricF0( parameters.mCoat.mIor ),
            parameters.mCoat.mWeight, parameters.mCoat.mRoughness };
        constants.mSurface = {
            parameters.mBase.mMetalness,
            parameters.mSpecular.mRoughness,
            surface->GetTexture( material::MapType::eNormal ) ? surface->GetNormalScale() : 0.0f,
            surface->GetAlphaMode() == material::AlphaMode::eMask ? surface->GetAlphaCutoff() : 0.0f,
        };

        return constants;
    }

    auto CompatibilityGeometryModule::Register( FrameGraph &graph, const CompatibilityMeshArena &meshes ) -> void {
        MKT_BEGIN_PROFILER();

        mMeshes = &meshes;

        auto description{ FGPipelineDescription{}
            .SetName( "Compatibility.OpaquePipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .AddColorFormat( kCompatibilitySceneFormat )
            .SetDepthFormat( kCompatibilityDepthFormat )
            .PushShader( "../compatibility/slang/CompatibilityPBR_Vert.slang", FGStageType::eVertex )
            .PushShader( "../compatibility/slang/CompatibilityPBR_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kCompatibilityFrameSlot ) )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kDrawSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kMaterialSamplerSlot ) )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kShadowMapSlot ) ) };

        // One vertex stream per MeshRenderData stream, in the arena ( see CompatibilityMeshArena ).
        for ( const auto &[stream, attribute]: kVertexAttributes ) {
            const auto slot{ static_cast<core::u32>( stream ) };

            description.AddVertexStream( rhi::VertexBindingDescription{}
                    .SetBinding( slot )
                    .SetStride( CompatibilityMeshArena::kStreamStrides[slot] )
                    .SetInputRate( rhi::InputRate::ePerVertex ) )
                .AddVertexAttribute( rhi::VertexAttributeDescription{}
                    .SetName( attribute.mSemantic )
                    .SetLocation( attribute.mLocation )
                    .SetBinding( slot )
                    .SetFormat( attribute.mFormat ) );
        }

        for ( core::u32 i{}; i < kMaterialMaps.size(); ++i ) {
            description.AddBinding( rhi::BindingLayoutItem::TextureSRV( kFirstMaterialTextureSlot + i ) );
        }

        CompatibilityEnvironmentModule::AddSourceBindings( description );
        CompatibilityEnvironmentModule::AddLightingBindings( description );
        mOpaquePipeline = graph.Create( description );

        // glTF BLEND: source-over composition with opaque depth still tested.
        // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#alpha-coverage
        auto blend{ description };
        mBlendPipeline = graph.Create( blend
            .SetName( "Compatibility.BlendPipeline" )
            .SetBlendEnable( true )
            .SetDepthWrite( false ) );

        auto selection{ description };
        selection.mColorFormats.clear();
        selection.mShaders.erase( FGStageType::ePixel );
        mSelectionPipeline = graph.Create( selection
            .SetName( "Compatibility.SelectionPipeline" )
            .AddColorFormat( kCompatibilitySelectionFormat )
            .PushShader( "../compatibility/slang/CompatibilitySelection_Frag.slang", FGStageType::ePixel ) );

        auto shadow{ description };
        shadow.mColorFormats.clear();
        shadow.mShaders.erase( FGStageType::ePixel );
        mShadowPipeline = graph.Create( shadow
            .SetName( "Compatibility.ShadowPipeline" )
            .AddColorFormat( kCompatibilityShadowFormat )
            .PushShader( "../compatibility/slang/CompatibilityShadow_Frag.slang", FGStageType::ePixel ) );
    }

    auto CompatibilityGeometryModule::DeclareMeshReads( FGTask &task ) const -> void {
        task.VertexBuffer( mMeshes->GetAttributes() ).IndexBuffer( mMeshes->GetIndices() );
    }

    auto CompatibilityGeometryModule::Prepare( const scene::World &scene, const scene::Camera &camera, core::u32 hoverID,
        const OutlineSet &selection, const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void {
        MKT_BEGIN_PROFILER();

        Clear();

        const auto &view{ camera.GetViewMatrix() };
        const auto &registry{ scene.GetRegistry() };

        for ( const auto &[entity, tag, transform, mesh]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent>().each() ) {
            const auto *node{ tag.IsActive() ? mesh.GetMesh() : nullptr };

            if ( !node ) {
                continue;
            }

            const auto &renderData{ node->GetRenderData() };

            if ( !renderData ) {
                continue;
            }

            meshes.Acquire( renderData );

            const auto *component{ registry.try_get<scene::MaterialComponent>( entity ) };
            const auto *surface{ component ? dynamic_cast<const material::SurfaceMaterial *>( component->GetMaterialReference().GetPtr() ) : nullptr };
            const auto world{ transform.GetWorldTransform() * node->GetSkinBinding().mBindPoseTransform };
            const auto id{ core::as<core::u32>( tag.GetGuid() ) };
            const auto outline{ PackCompatibilityOutline( selection.Find( entity ) || ( hoverID && id == hoverID ), outlines.Find( entity ) ) };

            mHasOutlines |= outline != 0;

            Draw draw{
                .mMesh = renderData,
                .mSurface = surface,
                .mWorld = world,
                .mNormalMatrix = glm::transpose( glm::inverse( world ) ),
                .mID = tag.IsPickable() ? id : 0u,
                .mOutline = outline,
            };
            if ( surface && surface->GetAlphaMode() == material::AlphaMode::eBlend ) {
                const auto center{ renderData->GetSortCenter() };
                draw.mDepth = ( view * world * core::float4{ center, 1.0f } ).z;
                mTransparent.push_back( eastl::move( draw ) );
            }
            else {
                mOpaque.push_back( eastl::move( draw ) );
            }
        }

        eastl::sort( mTransparent.begin(), mTransparent.end(), []( const Draw &first, const Draw &second ) {
            return first.mDepth == second.mDepth ? first.mID < second.mID : first.mDepth < second.mDepth;
        } );
    }

    auto CompatibilityGeometryModule::Clear() -> void {
        mOpaque.clear();
        mTransparent.clear();
        mHasOutlines = false;
    }

    auto CompatibilityGeometryModule::BeginPipeline( RasterContext &context, FGPipelineHandle pipeline, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame, FGTextureHandle shadowMap ) const -> void {
        context.Bind( pipeline );
        mMeshes->BindIndices( context );
        context.BindConstants( kCompatibilityFrameSlot, frame );
        context.BindSampler( kMaterialSamplerSlot, targets.mMaterialSampler );
        context.BindTexture( kShadowMapSlot, shadowMap );
        environment.BindSources( context, targets );
        environment.BindLighting( context, targets );
    }

    auto CompatibilityGeometryModule::DrawList( RasterContext &context, eastl::span<const Draw> draws,
        const CompatibilityTargets &targets, bool blendPass ) const -> void {
        // Material textures change with the surface; the draw constants change every draw.
        const material::SurfaceMaterial *boundSurface{};
        bool texturesBound{};

        for ( const auto &draw: draws ) {
            const auto *range{ mMeshes->Find( draw.mMesh.GetPtr() ) };

            if ( !range ) {
                continue;
            }

            if ( !texturesBound || draw.mSurface != boundSurface ) {
                for ( core::u32 i{}; i < kMaterialMaps.size(); ++i ) {
                    const auto texture{ draw.mSurface ? draw.mSurface->GetTexture( kMaterialMaps[i] ) : rhi::TextureHandle{} };

                    if ( texture ) {
                        context.BindExternalTexture( kFirstMaterialTextureSlot + i, texture );
                    }
                    else {
                        context.BindTexture( kFirstMaterialTextureSlot + i, targets.mFallback );
                    }
                }

                boundSurface = draw.mSurface;
                texturesBound = true;
            }

            context.BindConstants( kDrawSlot, MakeDrawConstants( draw.mSurface, draw.mWorld, draw.mNormalMatrix,
                draw.mID, draw.mOutline, blendPass ) );
            mMeshes->BindStreams( context, *draw.mMesh, *range );
            context.DrawIndexed( range->mIndexCount, 1, range->mFirstIndex );
        }
    }

    auto CompatibilityGeometryModule::DrawEverything( RasterContext &context, FGPipelineHandle pipeline, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void {
        BeginPipeline( context, pipeline, targets, environment, frame, targets.mFallback );
        DrawList( context, mOpaque, targets, false );
        DrawList( context, mTransparent, targets, false );
    }

    auto CompatibilityGeometryModule::DrawScene( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame, bool shadowed ) const -> void {
        const auto shadowMap{ shadowed ? targets.mShadowMap : targets.mFallback };

        // Like the forward PBR pass, blended meshes first write depth where their texels
        // are opaque, then composite their remaining coverage back to front.
        BeginPipeline( context, mOpaquePipeline, targets, environment, frame, shadowMap );
        DrawList( context, mOpaque, targets, false );
        DrawList( context, mTransparent, targets, false );

        if ( mTransparent.empty() ) {
            return;
        }

        BeginPipeline( context, mBlendPipeline, targets, environment, frame, shadowMap );
        DrawList( context, mTransparent, targets, true );
    }

    auto CompatibilityGeometryModule::DrawSelection( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void {
        DrawEverything( context, mSelectionPipeline, targets, environment, frame );
    }

    auto CompatibilityGeometryModule::DrawShadows( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void {
        DrawEverything( context, mShadowPipeline, targets, environment, frame );
    }
}// namespace mikoto::renderer
