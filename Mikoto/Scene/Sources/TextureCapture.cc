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

#include <cmath>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/LightUnits.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/Components/TextureCapture.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::renderer;

    // Gamma that leaves colour linear: captures feed materials, and the consuming view applies display gamma.
    static constexpr core::f32 kLinearGamma{ 1.0f };

    struct TextureCaptureGuard {
        bool &mCapturing;

        ~TextureCaptureGuard() {
            mCapturing = false;
        }
    };

    auto TextureCapture::PrepareMaterial( const TextureRenderComponent &component, const material::MaterialHandle &source ) -> void {
        // Use a rendering-only material clone: authored assets remain shared.
        // Viewport-texture reference: https://docs.godotengine.org/en/stable/tutorials/shaders/using_viewport_as_texture.html
        const auto *physical{ dynamic_cast<const material::SurfaceMaterial *>( source.GetPtr() ) };
        if ( !physical ) {
            mSource.Reset();
            mMaterial.Reset();
            return;
        }

        if ( !mMaterial || mSource.GetPtr() != physical || mSourceRevision != physical->GetRevision() ||
             mOutput != component.GetRenderOutput() ) {
            mDirty = true;
            mSource = source;
            mSourceRevision = physical->GetRevision();
            mOutput = component.GetRenderOutput();
            mMaterial = material::SurfaceMaterialHandle::New( *physical );

            if ( component.GetRenderOutput() == TextureRenderOutput::eEmissive ) {
                // The map shows as it is: white emission of shader radiance one.
                auto parameters{ mMaterial->GetOpenPbr() };
                parameters.mEmission.mColor = core::float3{ 1.0f };
                parameters.mEmission.mLuminance = renderer::ShaderToLuminance( 1.0f );
                mMaterial->SetOpenPbr( parameters );
            }
        }

        if ( !mTexture ) {
            return;
        }

        const auto map{ component.GetRenderOutput() == TextureRenderOutput::eEmissive ? material::MapType::eEmission : material::MapType::eBaseColor };
        mMaterial->SetTexture( map, mTexture );
        mMaterial->UseTexture( map );
    }

    auto TextureCapture::Update(
        World &scene, const TextureRenderComponent &component, const CameraComponent &camera,
        const core::float4x4 &cameraWorld,
        const material::MaterialHandle &source,
        core::f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        auto *rendering{ RenderSystem::GetPtr() };
        auto *device{ rendering ? rendering->GetGpuDevice() : nullptr };

        if ( !device || ( !device->IsGraphicsApi( rhi::GraphicsAPI::eVulkan ) && !device->IsGraphicsApi( rhi::GraphicsAPI::eD3D12 ) ) ) {
            return;
        }

        PrepareMaterial( component, source );

        const core::f64 interval{ 1.0 / ( component.GetRenderRate() == TextureRenderRate::e120FPS ? 120.0 : component.GetRenderRate() == TextureRenderRate::e60FPS ? 60.0
                                                                                                                                       : 30.0 ) };
        mElapsed += glm::max( core::f64{ timeStep }, 0.0 );

        // Like a SubViewport, a capture renders an additional view without ticking its world again.
        // Reference: https://docs.godotengine.org/en/stable/classes/class_subviewport.html
        if ( !mDirty && mRevision == component.GetRevision() && mElapsed < interval ) {
            return;
        }

        if ( !mRenderer ) {
            mRenderer = ISceneRenderer::Create()
                                    .SetName( "TextureRenderer" )
                                    .SetDevice( device )
                                    .SetRenderResolution( component.GetResolution() )
                                    .Build();
        }

        auto &renderer{ *mRenderer };
        auto settings{ renderer.GetSettings() };
        settings.mResolution = component.GetResolution();
        settings.mRayTracing.mPathTracingEnabled = component.GetRenderPath() == TextureRenderPath::ePathTracing;
        settings.mView = {};
        renderer.ApplySettings( settings );

        if ( !renderer.IsRenderAvailable() ) {
            renderer.Initialize();
        }

        // The receiver's transform is unrelated.
        mCamera.CopyView( camera.GetCamera() );

        const auto dimensions{ rhi::InferDimensions( component.GetResolution() ) };
        mCamera.SetViewportSize( dimensions.first, dimensions.second );
        mCamera.SetRenderPose( Camera::ExtractRenderPose( cameraWorld ) );

        // Material sampling expects linear values; the consuming view applies display gamma.
        auto look{ mCamera.GetLook() };
        look.mGamma = kLinearGamma;
        mCamera.SetLook( look );

        // The receiving surface uses its authored material in its own capture. Sampling this
        // renderer's output while writing it would create an attachment feedback loop.
        mCapturing = true;
        const TextureCaptureGuard capture{ mCapturing };
        renderer.PrepareView( { .mWorld = &scene, .mCamera = &mCamera } );
        renderer.Render();
        mTexture = renderer.GetFinalImage();

        if ( !mTexture ) {
            return;
        }

        ++mTextureRevision;
        mElapsed = std::fmod( mElapsed, interval );
        mDirty = false;
        mRevision = component.GetRevision();

        PrepareMaterial( component, source );
    }

    auto TextureCapture::GetMaterial() const -> material::MaterialHandle {
        return mMaterial;
    }

    auto TextureCapture::GetViewMaterial() const -> material::MaterialHandle {
        return mCapturing ? material::MaterialHandle{} : GetMaterial();
    }

    auto TextureCapture::GetTextureRevision() const -> core::u64 {
        return mCapturing ? 0 : mTextureRevision;
    }
}// namespace mikoto::scene
