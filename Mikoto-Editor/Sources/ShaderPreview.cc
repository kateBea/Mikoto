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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/gtc/constants.hpp>
#include <glm/trigonometric.hpp>

#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/RendererTools.hh>
#include <Application/ShaderPreview.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/AssetTexture.hh>

#include <Core/String.hh>

#include <Material/SurfaceMaterial.hh>

#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::graphics;
    using shaders::ShaderEntryStage;
    using shaders::ShaderValueType;

    // What a shader finds where a script would have brought something.
    static constexpr u32 kBufferElements{ 16'384 };
    static constexpr uint2 kPictureSize{ ShaderPreview::kSize };

    // The sphere that a material's mesh preview draws.
    static constexpr u32 kSphereRings{ 32 };
    static constexpr u32 kSphereSides{ 64 };
    static constexpr f32 kSphereRadius{ 1.0f };
    static constexpr float3 kSphereCenter{ 0.0f, 1.0f, 0.0f };

    static constexpr f32 kSunIntensity{ 3.0f / kPhotometricScale };
    static constexpr f32 kLongestStep{ 0.1f };

    static constexpr core::cstr kPictureShader{ "ShaderPreviewPicture.slang" };

    template<typename Value>
    static auto GetBytes( const eastl::vector<Value> &values ) -> eastl::span<const ubyte> {
        return { reinterpret_cast<const ubyte *>( values.data() ), values.size() * sizeof( Value ) };
    }

    static auto CreateSphere() -> eastl::shared_ptr<UserMesh> {
        eastl::vector<UserMeshVertex> vertices{};
        eastl::vector<u32> indices{};

        for ( u32 ring{}; ring <= kSphereRings; ++ring ) {
            const f32 down{ static_cast<f32>( ring ) / kSphereRings };

            for ( u32 side{}; side <= kSphereSides; ++side ) {
                const f32 around{ static_cast<f32>( side ) / kSphereSides };
                const f32 angle{ around * glm::two_pi<f32>() };
                const f32 radius{ glm::sin( down * glm::pi<f32>() ) };
                const float3 normal{ radius * glm::cos( angle ), glm::cos( down * glm::pi<f32>() ), radius * glm::sin( angle ) };

                vertices.push_back( UserMeshVertex{
                    .mPosition = normal * kSphereRadius,
                    .mNormal = normal,
                    .mUv = { around, down },
                } );

                if ( ring < kSphereRings && side < kSphereSides ) {
                    const u32 corner{ ring * ( kSphereSides + 1 ) + side };
                    const u32 below{ corner + kSphereSides + 1 };
                    const u32 corners[]{ corner, corner + 1, below, corner + 1, below + 1, below };
                    indices.insert( indices.end(), eastl::begin( corners ), eastl::end( corners ) );
                }
            }
        }

        return eastl::make_shared<UserMesh>( UserMesh{
            .mIndexCount = static_cast<u32>( indices.size() ),
            .mRadius = kSphereRadius,
            .mVertices = CreateUserBuffer( static_cast<u32>( vertices.size() ), sizeof( UserMeshVertex ), "ShaderPreview_Vertices", GetBytes( vertices ) ),
            .mIndices = CreateUserBuffer( static_cast<u32>( indices.size() ), sizeof( u32 ), "ShaderPreview_Indices", GetBytes( indices ) ),
        } );
    }

    auto ChooseShaderPreview( const shaders::ShaderReflection &reflection, ShaderPreviewSettings &settings, eastl::string &effect ) -> bool {
        const bool draws{ reflection.FindEntryPoint( ShaderEntryStage::eVertex ) && reflection.FindEntryPoint( ShaderEntryStage::ePixel ) };
        const auto *compute{ reflection.FindEntryPoint( ShaderEntryStage::eCompute ) };
        const auto *chosen{ reflection.FindEntryPoint( settings.mEntryPoint ) };

        if ( compute && ( !chosen || chosen->mStage != ShaderEntryStage::eCompute ) ) {
            settings.mEntryPoint = compute->mName;
        }

        if ( !reflection.FindEffect( effect ) ) {
            effect = reflection.mEffects.empty() ? eastl::string{} : reflection.mEffects.front().mStruct;
        }

        for ( const auto kind: { settings.mKind, ShaderPreviewKind::eEffect, ShaderPreviewKind::eDraw, ShaderPreviewKind::eCompute } ) {
            const bool isThere{ kind == ShaderPreviewKind::eEffect ? !reflection.mEffects.empty() : kind == ShaderPreviewKind::eDraw ? draws : compute != nullptr };

            if ( isThere ) {
                settings.mKind = kind;
                return true;
            }
        }

        return false;
    }

    ShaderPreview::ShaderPreview( rhi::IGpuDevice *device, EditorState &state, const SceneRendererFlags flags ) {
        CreateWorld( state );

        mRenderer = ISceneRenderer::Create()
                        .SetName( "Shader Preview" )
                        .SetDevice( device )
                        .SetFlags( flags )
                        .SetQuality( GetPreviewQuality() )
                        .Build();

        mRenderer->Initialize();
    }

    ShaderPreview::~ShaderPreview() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    // A floor with a few things on it, near and far: enough for an effect that looks at depth, normals and colors.
    auto ShaderPreview::CreateWorld( EditorState &state ) -> void {
        struct Prop {
            PrefabModelType mModel{};
            float3 mPosition{};
            float3 mSize{ 1.0f };
            float3 mColor{};
        };

        static constexpr eastl::array kProps{
            Prop{ PrefabModelType::eCube, { 0.0f, -0.05f, 0.0f }, { 24.0f, 0.1f, 24.0f }, { 0.35f, 0.36f, 0.4f } },
            Prop{ PrefabModelType::eSphere, { -2.2f, 1.0f, -0.6f }, { 2.0f, 2.0f, 2.0f }, { 0.75f, 0.2f, 0.12f } },
            Prop{ PrefabModelType::eCube, { 2.4f, 0.75f, -1.2f }, { 1.5f, 1.5f, 1.5f }, { 0.12f, 0.35f, 0.7f } },
            Prop{ PrefabModelType::eCylinder, { 0.4f, 1.5f, -5.0f }, { 1.2f, 3.0f, 1.2f }, { 0.75f, 0.6f, 0.15f } },
            Prop{ PrefabModelType::eCone, { -4.5f, 1.25f, -6.5f }, { 2.0f, 2.5f, 2.0f }, { 0.2f, 0.55f, 0.25f } },
        };

        mWorld = eastl::make_unique<scene::World>( "Shader preview" );

        for ( const auto &prop: kProps ) {
            const auto model{ state.GetPrefab( prop.mModel ) };

            if ( !model ) {
                continue;
            }

            auto *actor{ mWorld->CreateActor( scene::ActorCreateInfo{
                .mName = "Preview prop",
                .mModel = model,
            } ) };
            const auto &vertices{ model->GetMeshNode( 0 ).GetCollisionVertices() };

            // Each to its size and place, whatever the model's own are.
            float3 minimum{ vertices.front() };
            float3 maximum{ vertices.front() };

            for ( const auto &vertex: vertices ) {
                minimum = glm::min( minimum, vertex );
                maximum = glm::max( maximum, vertex );
            }

            actor->GetComponent<scene::TransformComponent>().SetTransform(
                glm::translate( float4x4{ 1.0f }, prop.mPosition ) *
                glm::scale( float4x4{ 1.0f }, prop.mSize / ( maximum - minimum ) ) *
                glm::translate( float4x4{ 1.0f }, ( minimum + maximum ) * -0.5f ) );

            auto surface{ material::SurfaceMaterialHandle::New( "Shader preview" ) };
            auto parameters{ surface->GetOpenPbr() };
            parameters.mBase.mColor = prop.mColor;
            surface->SetOpenPbr( parameters );
            actor->GetComponent<scene::MaterialComponent>().SetMaterial( surface );
        }

        auto &light{ mWorld->CreateActor( "Preview sun" )->AddComponent<scene::LightComponent>() };
        light.SetActiveType( LightType::eDirectional );
        light.Get<DirectionalLight>().SetDirection( -0.45f, -0.75f, -0.5f );
        light.Get<DirectionalLight>().SetIntensity( kSunIntensity );

        mPlain = core::Ref<material::PostProcessMaterial>::New( "Shader preview" );
        mShown = core::Ref<material::PostProcessMaterial>::New( "Shader preview effect" );
        mShown->SetCategory( material::PostProcessMaterialCategory::eCustom );

        auto *effect{ mWorld->CreateActor( "Preview effect" ) };
        effect->AddComponent<scene::PostProcessMaterialComponent>( mPlain );
        mEffect = effect->Get();
    }

    auto ShaderPreview::Restart() -> void {
        mRevision = 0;
        mTime = 0.0;
        mResources.clear();
        mParameters.Clear();
        HidePicture();

        // The world's clock too, which is the time of draws and effects.
        mWorld->SetState( scene::WorldState::eIdle );
    }

    auto ShaderPreview::SavePicture( const filesystem::Path &file, const u32 maxHeight ) -> bool {
        auto *capture{ mRenderer->GetCapture() };

        return capture && capture->RequestCapture( CaptureRequest{
            .mFile = file,
            .mMaxHeight = maxHeight,
        } );
    }

    auto ShaderPreview::CreateResources( const shaders::ShaderParameterLayout &layout ) -> void {
        for ( const auto &parameter: layout.mParameters ) {
            if ( parameter.IsBuffer() ) {
                mResources.push_back( Resource{
                    .mName = parameter.mName,
                    .mBuffer = CreateUserBuffer( kBufferElements, parameter.mStride, parameter.mName ),
                } );
                mParameters.SetBuffer( parameter.mName, mResources.back().mBuffer );
            }
            else if ( parameter.mType == ShaderValueType::eRWTexture ) {
                mResources.push_back( Resource{
                    .mName = parameter.mName,
                    .mTexture = CreateUserTexture( kPictureSize, rhi::Format::eRGBA16_FLOAT, parameter.mName ),
                } );
                mParameters.SetTexture( parameter.mName, mResources.back().mTexture );
            }
        }
    }

    auto ShaderPreview::SetValues( const material::ScreenEffectSettings &values, const shaders::ShaderParameterLayout &layout ) -> void {
        mFreeImage.clear();

        for ( const auto &parameter: layout.mParameters ) {
            const auto *value{ values.FindValue( parameter.mName ) };

            if ( parameter.mType == ShaderValueType::eTexture ) {
                rhi::TextureHandle texture{};

                if ( !value || value->mTexture.IsEmpty() ) {
                    mFreeImage = mFreeImage.empty() ? parameter.mName : mFreeImage;
                }
                else {
                    const auto image{ asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                        .mPath = value->mTexture,
                        .mKind = asset::TextureKind::eColor,
                    } ).GetIfReady() };
                    texture = image ? rhi::TextureHandle{ image->GetResource() } : texture;
                }

                mParameters.SetTexture( parameter.mName, texture );
            }
            else if ( !parameter.IsResource() && parameter.mType != ShaderValueType::eMatrix ) {
                const auto numbers{ value ? value->mNumbers : parameter.mDefault };
                const f64 list[]{ numbers.x, numbers.y, numbers.z, numbers.w };
                mParameters.SetNumbers( parameter.mName, list );
            }
        }
    }

    auto ShaderPreview::Draw( const UserShaderHandle &shader, const ShaderPreviewSettings &settings ) -> void {
        auto &world{ mWorld->GetRenderState()->GetExtension<UserShaderWorld>() };

        UserDraw draw{
            .mShader = shader,
            .mShaderRevision = shader->GetRevision(),
            .mVertexCount = static_cast<u32>( glm::max( settings.mVertices, 0 ) ),
            .mInstanceCount = static_cast<u32>( glm::max( settings.mInstances, 0 ) ),
        };

        if ( settings.mDrawsMesh ) {
            if ( !mMesh ) {
                mMesh = CreateSphere();
            }

            draw.mMesh = mMesh;
            draw.mVertexCount = mMesh->mIndexCount;
            draw.mTransform = glm::translate( float4x4{ 1.0f }, kSphereCenter );
        }

        mProblem = world.GetDrawMemory().Pack( mParameters, shader->GetReflection().mParameters, draw.mParameters );

        if ( mProblem.empty() && draw.mVertexCount * draw.mInstanceCount != 0 ) {
            world.Draw( eastl::move( draw ) );
        }
    }

    auto ShaderPreview::Dispatch( const UserShaderHandle &shader, const ShaderPreviewSettings &settings, const f32 timeStep ) -> void {
        auto &world{ mWorld->GetRenderState()->GetExtension<UserShaderWorld>() };
        const auto *entry{ shader->GetReflection().FindEntryPoint( settings.mEntryPoint ) };

        if ( !entry || entry->mStage != ShaderEntryStage::eCompute ) {
            return;
        }

        const auto picture{ eastl::find_if( mResources.begin(), mResources.end(), []( const Resource &resource ) {
            return resource.mTexture != nullptr;
        } ) };
        const bool hasPicture{ picture != mResources.end() };
        const bool goesOn{ hasPicture && !mFreeImage.empty() };

        // A script that lets a shader go on from its last picture has two, and swaps them.
        if ( goesOn ) {
            if ( picture->mLast && timeStep == 0.0f ) {
                ShowPicture( picture->mTexture );
                return;
            }

            if ( !picture->mLast ) {
                picture->mLast = CreateUserTexture( kPictureSize, rhi::Format::eRGBA16_FLOAT, picture->mName );
            }

            eastl::swap( picture->mTexture, picture->mLast );
            mParameters.SetTexture( picture->mName, picture->mTexture );
            mParameters.SetTexture( mFreeImage, picture->mLast );
        }

        const uint3 threads{ hasPicture ? uint3{ kPictureSize, 1 } : uint3{ kBufferElements, 1, 1 } };
        UserCall call{
            .mPipeline = shader->GetComputePipeline( settings.mEntryPoint ),
            .mGroups = ( threads + entry->mGroupSize - 1u ) / entry->mGroupSize,
        };

        mProblem = world.GetCallMemory().Pack( mParameters, shader->GetReflection().mParameters, call.mParameters );

        if ( mProblem.empty() ) {
            world.Call( eastl::move( call ) );
        }

        if ( hasPicture ) {
            ShowPicture( picture->mTexture );
        }
        else if ( mProblem.empty() ) {
            mProblem = MKT_LOC( "shader_preview_no_texture" );
        }
    }

    auto ShaderPreview::ShowPicture( const eastl::shared_ptr<UserTexture> &picture ) -> void {
        auto &system{ RenderSystem::Get() };
        const filesystem::Path file{ GetEditorPaths().mShaders / kPictureShader };
        const auto shader{ system.GetUserShaders()->Load( file ) };

        if ( shader->GetRevision() == 0 ) {
            return;
        }

        auto &world{ mWorld->GetRenderState()->GetExtension<UserShaderWorld>() };

        if ( !mPicturePass ) {
            mPicturePass = eastl::make_shared<UserPass>( UserPass{
                .mName = "ShaderPreview",
                .mStage = UserPassStage::eAfterToneMapping,
            } );
            mPicturePass->mTasks.push_back( UserPassTask{
                .mName = "Picture",
                .mDraws = true,
                .mUses = {
                    UserPassUse{ .mAccess = UserPassAccess::eTarget, .mResource = { .mKind = UserPassResource::Kind::eColor } },
                    UserPassUse{ .mAccess = UserPassAccess::eRead, .mTexture = picture },
                },
            } );
            world.AddPass( mPicturePass );
        }

        auto &task{ mPicturePass->mTasks.front() };
        task.mUses.back().mTexture = picture;
        task.mCommands.clear();
        task.mMemory.Clear();

        UserShaderParameters parameters{};
        parameters.SetTexture( "picture", picture );

        constexpr u32 kFullScreenCorners{ 3 };
        UserPassCommand command{
            .mKind = UserPassCommand::Kind::eDraw,
            .mShader = shader,
            .mShaderRevision = shader->GetRevision(),
            .mVertexCount = kFullScreenCorners,
        };

        if ( task.mMemory.Pack( parameters, shader->GetReflection().mParameters, command.mParameters ).empty() ) {
            task.mCommands.push_back( eastl::move( command ) );
        }
    }

    auto ShaderPreview::HidePicture() -> void {
        if ( mPicturePass ) {
            mWorld->GetRenderState()->GetExtension<UserShaderWorld>().RemovePass( *mPicturePass );
            mPicturePass.reset();
        }
    }

    auto ShaderPreview::RenderMaterial( const material::MaterialHandle &material, const ShaderPreviewSettings &settings, f32 timeStep, uint2 size ) -> rhi::TextureHandle {
        HidePicture();
        mProblem.clear();
        mWorld->GetRegistry().get<scene::PostProcessMaterialComponent>( mEffect ).SetMaterial( material );
        mWorld->GetRenderState()->GetExtension<UserShaderWorld>().BeginUpdate( mTime, timeStep );

        return Render( settings, timeStep, size );
    }

    auto ShaderPreview::RenderShader( const UserShaderHandle &shader, const material::ScreenEffectSettings &values, const ShaderPreviewSettings &settings, f32 timeStep, uint2 size )
        -> rhi::TextureHandle {
        mProblem.clear();

        const bool isEffect{ settings.mKind == ShaderPreviewKind::eEffect };
        auto &effect{ mWorld->GetRegistry().get<scene::PostProcessMaterialComponent>( mEffect ) };
        effect.SetMaterial( isEffect ? mShown : mPlain );

        if ( mShader != shader || mRevision != shader->GetRevision() ) {
            Restart();
            mShader = shader;
            mRevision = shader->GetRevision();
            CreateResources( shader->GetReflection().mParameters );
        }

        mWorld->GetRenderState()->GetExtension<UserShaderWorld>().BeginUpdate( mTime, timeStep );

        if ( mRevision == 0 ) {
            return Render( settings, timeStep, size );
        }

        SetValues( values, shader->GetReflection().mParameters );

        if ( settings.mKind != ShaderPreviewKind::eCompute ) {
            HidePicture();
        }

        switch ( settings.mKind ) {
            case ShaderPreviewKind::eEffect: {
                mShown->SetScreenEffect( values );
                break;
            }
            case ShaderPreviewKind::eDraw: {
                Draw( shader, settings );
                break;
            }
            case ShaderPreviewKind::eCompute: {
                Dispatch( shader, settings, timeStep );
                break;
            }
        }

        return Render( settings, timeStep, size );
    }

    auto ShaderPreview::Render( const ShaderPreviewSettings &settings, f32 timeStep, uint2 size ) -> rhi::TextureHandle {
        const auto step{ glm::clamp( timeStep, 0.0f, kLongestStep ) };
        mTime += step;

        const auto yaw{ glm::radians( settings.mYaw ) };
        const auto pitch{ glm::radians( settings.mPitch ) };
        const float3 offset{ glm::sin( yaw ) * glm::cos( pitch ), glm::sin( pitch ), glm::cos( yaw ) * glm::cos( pitch ) };

        mCamera.SetViewportSize( size.x, size.y );
        mCamera.LookAt( kSphereCenter + settings.mDistance * offset, kSphereCenter );

        auto look{ kDefaultViewLook };
        look.mClearFlags = scene::CameraClearFlags::eClearColor;
        mCamera.SetLook( look );
        mCamera.SetExposureSettings( scene::MakePreviewExposure() );

        mWorld->Update( step );
        mRenderer->PrepareView( { .mWorld = mWorld.get(), .mCamera = &mCamera } );
        mRenderer->Render();

        return mRenderer->GetFinalImage();
    }
}// namespace mikoto::editor
