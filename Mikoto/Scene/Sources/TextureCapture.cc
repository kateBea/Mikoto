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

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/Components/TextureCapture.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::renderer;

    // H.273's code for sRGB, which views encode their images with.
    static constexpr core::u32 kTransferSrgb{ 13 };

    struct DrawingGuard {
        bool &mDrawing;

        ~DrawingGuard() {
            mDrawing = false;
        }
    };

    auto TextureCapture::Update(
        World &scene, const TextureRenderComponent &component, const CameraComponent &camera,
        const core::float4x4 &cameraWorld, core::f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        mMaterial.Follow( component.GetMaterialAsset() );

        auto *rendering{ RenderSystem::GetPtr() };
        auto *device{ rendering ? rendering->GetGpuDevice() : nullptr };

        if ( !device || !device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables ) ) {
            return;
        }

        const core::f64 interval{ 1.0 / component.GetFrameRate() };
        mElapsed += glm::max( core::f64{ timeStep }, 0.0 );

        // Like a SubViewport, a capture renders an additional view without ticking its world again.
        // Reference: https://docs.godotengine.org/en/stable/classes/class_subviewport.html
        if ( mRevision == component.GetRevision() && mElapsed < interval ) {
            return;
        }

        if ( !mRenderer ) {
            mRenderer = ISceneRenderer::Create()
                                    .SetName( "Camera texture" )
                                    .SetDevice( device )
                                    .SetQuality( QualityDescription{}
                                        .SetResolution( component.GetResolution() )
                                        .SetAntiAliasing( AntiAliasing::eNone ) )
                                    .Build();
            mPicture = mediaplayer::ScreenPictureHandle::New( *device );
        }

        auto &renderer{ *mRenderer };
        auto settings{ renderer.GetSettings() };
        settings.mQuality.mResolution = component.GetResolution();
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

        mDrawing = true;
        const DrawingGuard drawing{ mDrawing };
        renderer.PrepareView( { .mWorld = &scene, .mCamera = &mCamera, .mShowsOverlays = false } );
        renderer.Render();

        mElapsed = std::fmod( mElapsed, interval );
        mRevision = component.GetRevision();

        const auto image{ renderer.GetFinalImage() };

        if ( !image ) {
            return;
        }

        mPicture->SetSource( mediaplayer::PictureSource{
            .mSize = { image->GetWidth(), image->GetHeight() },
            .mTransfer = kTransferSrgb,
            .mIsRgb = true,
        } );
        mPicture->SetFrame( mediaplayer::PictureFrame{
            .mColor = image,
            .mGeneration = ++mFrameCount,
        } );
    }

    auto TextureCapture::GetMaterial() -> ScreenMaterial & {
        return mMaterial;
    }

    auto TextureCapture::GetMaterial() const -> const ScreenMaterial & {
        return mMaterial;
    }

    auto TextureCapture::GetPicture() const -> const mediaplayer::ScreenPictureHandle & {
        return mPicture;
    }

    auto TextureCapture::IsDrawing() const -> bool {
        return mDrawing;
    }
}// namespace mikoto::scene
