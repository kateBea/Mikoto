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

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/vector.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Math/Math.hh>
#include <Math/Random.hh>

#include <Navigation/NavigationSystem.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Renderer/Core/AudioListenerView.hh>
#include <Renderer/Core/CameraFocus.hh>
#include <Renderer/Core/PhysicsDebugRenderer.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/DebugOverlayModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scene/Wind.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::renderer::rhi;

    // The head of an arrow, as parts of its length.
    static constexpr core::f32 kArrowHeadLength{ 0.25f };
    static constexpr core::f32 kArrowHeadWidth{ 0.15f };
    static constexpr core::f32 kMinArrowLength{ 0.001f };

    static constexpr core::float4 kFocusPlaneColor{ 1.0f, 0.6f, 0.15f, 1.0f };
    static constexpr core::float4 kWindVelocityColor{ 1.0f, 0.8f, 0.25f, 1.0f };

    // Next to the line width of the view.
    static constexpr core::f32 kListenerLineWidth{ 2.5f };
    static constexpr core::f32 kSurfaceEdgeWidth{ 1.5f };
    static constexpr core::f32 kPathWidth{ 2.0f };

    static constexpr core::float4 kSurfaceEdgeColor{ 0.2f, 0.75f, 1.0f, 1.0f };
    static constexpr core::float4 kSurfaceInsideColor{ 0.1f, 0.35f, 0.5f, 1.0f };
    static constexpr core::float4 kPathColor{ 1.0f, 0.85f, 0.3f, 1.0f };

    // Surfaces farther away from the camera aren't drawn, in metres, and they float above the ground they are made from.
    static constexpr core::f32 kSurfaceDistance{ 80.0f };
    static constexpr core::f32 kSurfaceLift{ 0.06f };

    DebugOverlayModule::DebugOverlayModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto DebugOverlayModule::SetMultisampling( rhi::Multisampling multisampling ) -> void {
    }

    auto DebugOverlayModule::SetScene( const scene::World *scene ) -> void {
        MKT_BEGIN_PROFILER();
        mScene = scene;
    }

    auto DebugOverlayModule::SetCamera( const scene::Camera *camera ) -> void {
        MKT_BEGIN_PROFILER();
        mCamera = camera;
    }

    auto DebugOverlayModule::GetSceneVolumeSettings() -> SceneVolumeSettings & {
        MKT_BEGIN_PROFILER();
        return mSceneVolumeSettings;
    }

    auto DebugOverlayModule::GetPhysicsSettings() -> physics::PhysicsDebugDrawSettings & {
        MKT_BEGIN_PROFILER();
        return mPhysicsSettings;
    }

    auto DebugOverlayModule::GetPhysicsLineCount() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return mPhysicsLineCount;
    }

    auto DebugOverlayModule::GetDroppedPhysicsLineCount() const -> core::usize {
        MKT_BEGIN_PROFILER();
        return mDroppedPhysicsLines;
    }

    auto DebugOverlayModule::RegisterSceneVolumes( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

        mVolumeLinesBuffer = graph.Create( FGBufferDescription{}
            .SetName( "SceneVolumes_Lines" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kMaxVolumeLines * sizeof( DebugLine ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );

        // Share the collider line shader: each world-space segment becomes
        // two triangles, giving both backends the same adjustable line width.
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "SceneVolumes_DepthTested" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .PushShader( "PhysicsDebugOverlay_Vert.slang", FGStageType::eVertex )
            .PushShader( "PhysicsDebugOverlay_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Transfer( "SceneVolumes_Upload", kPassGroup )
            .CopyDestination( mVolumeLinesBuffer )
            .RunsWhen( [this] { return HasVolumeLines(); } )
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                GatherSceneVolumes();

                if ( !mVolumeLines.empty() ) {
                    ctx.Upload( mVolumeLinesBuffer, 0, mVolumeLines.data(), mVolumeLines.size() * sizeof( DebugLine ) );
                }
            } ) );

        graph.AddTask( FGTask::Raster( "DebugOverlaySceneVolumes_Render", kPassGroup )
            .Reads( FGPipelineStage::eVertexShader, mVolumeLinesBuffer )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .RunsWhen( [this] { return HasVolumeLines(); } )
            .Executes( [this, pipeline]( RasterContext &ctx, core::Blackboard &b ) {
                if ( mVolumeLines.empty() ) {
                    return;
                }

                const auto [width, height]{ InferDimensions( mResolution ) };
                struct Parameters {
                    SPointer mLines;
                    SPointer mCamera;
                    core::float2 mViewport;
                    float mLineWidth;
                    core::u32 mFirstLine;
                } params{
                    .mLines = ctx.GetAddress( mVolumeLinesBuffer ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mViewport = core::float2{ width, height },
                    .mLineWidth = mSceneVolumeSettings.mLineWidth,
                    .mFirstLine = 0,
                };
                ctx.SetParameters( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, renderer::rhi::Color{}, renderer::rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad ) );
                ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<float>( width ), core::as<float>( height ) ) ) );
                ctx.Bind( pipeline );
                ctx.Draw( 6, core::as<core::u32>( mVolumeLines.size() ) );
                ctx.EndRender();
            } ) );
    }

    auto DebugOverlayModule::AddLine( const core::float3 &from, const core::float3 &to, const core::float4 &color, const core::f32 width ) -> void {
        if ( mVolumeLines.size() < kMaxVolumeLines ) {
            mVolumeLines.push_back( DebugLine{ { core::float4{ from, width }, color }, { core::float4{ to, width }, color } } );
        }
    }

    auto DebugOverlayModule::AddBox( const core::float3 &halfExtents, const core::float4x4 &world, const core::float4 &color ) -> void {
        eastl::array<core::float3, 8> corners{};

        for ( core::u32 corner{}; corner < corners.size(); ++corner ) {
            const core::float3 sign{ corner & 1 ? 1.0f : -1.0f, corner & 2 ? 1.0f : -1.0f, corner & 4 ? 1.0f : -1.0f };
            corners[corner] = core::float3{ world * core::float4{ sign * halfExtents, 1.0f } };
        }

        // To each neighbor along an axis, once.
        for ( core::u32 corner{}; corner < corners.size(); ++corner ) {
            for ( core::u32 axis{ 1 }; axis < corners.size(); axis <<= 1 ) {
                if ( ( corner & axis ) == 0 ) {
                    AddLine( corners[corner], corners[corner | axis], color );
                }
            }
        }
    }

    auto DebugOverlayModule::AddArrow( const core::float3 &from, const core::float3 &vector, const core::float4 &color, const core::f32 width ) -> void {
        const float length{ glm::length( vector ) };

        if ( length < kMinArrowLength ) {
            return;
        }

        const auto direction{ vector / length };
        const auto side{ glm::normalize( glm::cross( direction, glm::abs( direction.y ) > .9f ? core::float3{ 0, 0, 1 } : core::float3{ 0, 1, 0 } ) ) };
        const auto tip{ from + vector };
        const auto back{ tip - vector * kArrowHeadLength };
        const auto spread{ side * length * kArrowHeadWidth };

        AddLine( from, tip, color, width );
        AddLine( tip, back + spread, color, width );
        AddLine( tip, back - spread, color, width );
    }

    auto DebugOverlayModule::GatherWindAreas() -> void {
        const auto view{ mSceneVolumeSettings.mWindDebugView };

        if ( !mScene || view == WindDebugView::eDisabled ) {
            return;
        }

        // Use the simulation snapshot so disabled/singular areas and the area
        // budget match physics and grass. Sampling the combined field also
        // makes overlapping zones visible without inventing a second model.
        const auto &field{ mScene->GetWindField() };
        constexpr core::float4 boundaryColor{ .35f, .8f, 1.0f, 1.0f };
        constexpr core::float4 falloffColor{ .2f, .45f, .55f, 1.0f };

        const auto line = [this]( const core::float3 &a, const core::float3 &b, const core::float4 &color ) {
            AddLine( a, b, color );
        };

        const auto arrow = [&]( const core::float3 &origin, core::f32 length ) {
            const auto velocity{ field.Sample( origin ) };
            const float speed{ glm::length( velocity ) };

            if ( speed < .001f ) {
                return;
            }

            const float size{ length * glm::clamp( speed / 7.0f, .1f, 1.0f ) };
            AddArrow( origin, velocity / speed * size, kWindVelocityColor );
        };

        for ( const auto &area: field.GetAreas() ) {
            const auto world{ glm::inverse( area.mWorldToLocal ) };
            const auto shape{ static_cast<scene::WindAreaShape>( area.mControl.x ) };
            const auto point = [&]( const core::float3 &local ) {
                return core::float3{ world * core::float4{ local, 1.0f } };
            };

            if ( shape == scene::WindAreaShape::eDirectional ) {
                // A global field has no finite boundary; keep its direction
                // visible at the authored origin even in the boundaries view.
                arrow( point( {} ), 3.0f );
                continue;
            }

            const auto boundary = [&]( core::f32 radius, const core::float4 &color ) {
                if ( shape == scene::WindAreaShape::eBox ) {
                    for ( core::u32 corner{}; corner < 8; ++corner ) {
                        const core::float3 a{ corner & 1 ? radius : -radius,
                            corner & 2 ? radius : -radius, corner & 4 ? radius : -radius };

                        for ( core::u32 axis{ 1 }; axis <= 4; axis <<= 1 ) {
                            if ( !( corner & axis ) ) {
                                auto b{ a };
                                b[axis == 1 ? 0 : axis == 2 ? 1
                                                            : 2] = radius;
                                line( point( a ), point( b ), color );
                            }
                        }
                    }
                }
                else {
                    for ( core::u32 axis{}; axis < 3; ++axis ) {
                        for ( core::u32 segment{}; segment < 48; ++segment ) {
                            const float a{ glm::two_pi<float>() * segment / 48.0f };
                            const float b{ glm::two_pi<float>() * ( segment + 1 ) / 48.0f };
                            core::float3 p{};
                            core::float3 q{};
                            p[( axis + 1 ) % 3] = glm::cos( a ) * radius;
                            p[( axis + 2 ) % 3] = glm::sin( a ) * radius;
                            q[( axis + 1 ) % 3] = glm::cos( b ) * radius;
                            q[( axis + 2 ) % 3] = glm::sin( b ) * radius;
                            line( point( p ), point( q ), color );
                        }
                    }
                }
            };

            boundary( .5f, boundaryColor );
            const float falloff{ area.mVelocityFalloff.w };

            if ( falloff > .001f && falloff < .999f ) {
                boundary( .5f * ( 1.0f - falloff ), falloffColor );
            }

            if ( view != WindDebugView::eBoundsAndVelocity ) {
                continue;
            }

            const float extent{ glm::min( glm::length( core::float3{ world[0] } ),
                glm::min( glm::length( core::float3{ world[1] } ), glm::length( core::float3{ world[2] } ) ) ) };
            const float length{ glm::clamp( extent * .16f, .25f, 8.0f ) };

            for ( core::i32 z{ -1 }; z <= 1; ++z ) {
                for ( core::i32 y{ -1 }; y <= 1; ++y ) {
                    for ( core::i32 x{ -1 }; x <= 1; ++x ) {
                        const core::float3 local{ core::float3{ x, y, z } * .3f };

                        if ( shape != scene::WindAreaShape::eSphere || glm::length2( local ) < .25f ) {
                            arrow( point( local ), length );
                        }
                    }
                }
            }
        }
    }

    auto DebugOverlayModule::GatherAudioListeners() -> void {
        if ( !ShowsAudioListeners() ) {
            return;
        }

        const auto &settings{ mSceneVolumeSettings };

        for ( const auto &listener: GetAudioListenerViews( *mScene, settings.mShowAudioListeners, settings.mSelectedEntity ) ) {
            for ( const auto &arrow: listener.mArrows ) {
                AddArrow( listener.mPosition, arrow.mVector, arrow.mColor, kListenerLineWidth );
            }

            for ( const auto &sound: listener.mSounds ) {
                AddLine( listener.mPosition, sound.mPosition, sound.mColor, kListenerLineWidth );
            }
        }
    }

    auto DebugOverlayModule::ShowsSurfaces() const -> bool {
        const auto &settings{ mSceneVolumeSettings };

        if ( !mScene || !mScene->GetNavigation() || settings.mShowNavigation ) {
            return mScene && mScene->GetNavigation();
        }

        const auto *selected{ settings.mSelectedEntity != 0 ? mScene->FindByID( settings.mSelectedEntity ) : nullptr };
        return selected && selected->HasComponent<scene::NavigationSurfaceComponent>();
    }

    auto DebugOverlayModule::ShowsPaths() const -> bool {
        const auto &settings{ mSceneVolumeSettings };

        if ( !mScene || !mScene->GetNavigation() || settings.mShowNavigation ) {
            return mScene && mScene->GetNavigation();
        }

        const auto *selected{ settings.mSelectedEntity != 0 ? mScene->FindByID( settings.mSelectedEntity ) : nullptr };
        return selected && selected->HasComponent<scene::NavigationAgentComponent>();
    }

    auto DebugOverlayModule::GatherNavigation() -> void {
        const bool showsSurfaces{ ShowsSurfaces() };
        const bool showsPaths{ ShowsPaths() };

        if ( !showsSurfaces && !showsPaths ) {
            return;
        }

        const auto &navigation{ *mScene->GetNavigation() };
        const auto &settings{ mSceneVolumeSettings };
        const auto &origin{ mScene->GetOrigin() };
        const auto &camera{ mCamera->GetPosition() };

        // Toward the eye: up, or out of the picture of a 2D world.
        const bool isFlat{ mScene->GetPhysicsSettings().mDimension == physics::PhysicsDimension::e2D };
        const core::float3 lift{ isFlat ? core::float3{ 0.0f, 0.0f, camera.z < 0.0f ? -kSurfaceLift : kSurfaceLift } : core::float3{ 0.0f, kSurfaceLift, 0.0f } };

        const auto place = [&]( const core::double3 &point ) {
            return core::float3{ point - origin } + lift;
        };

        if ( showsSurfaces ) {
            navigation.VisitEdges( origin + core::double3{ camera }, kSurfaceDistance, [&]( const core::double3 &from, const core::double3 &to, const bool isOuter ) {
                AddLine( place( from ), place( to ), isOuter ? kSurfaceEdgeColor : kSurfaceInsideColor, isOuter ? kSurfaceEdgeWidth : 1.0f );
            } );
        }

        if ( showsPaths ) {
            navigation.VisitPaths( [&]( const core::u64 actor, const eastl::span<const core::double3> corners ) {
                if ( !settings.mShowNavigation && actor != settings.mSelectedEntity ) {
                    return;
                }

                for ( core::usize corner{ 1 }; corner < corners.size(); ++corner ) {
                    AddLine( place( corners[corner - 1] ), place( corners[corner] ), kPathColor, kPathWidth );
                }
            } );
        }
    }

    auto DebugOverlayModule::SetPostProcessVolumeDebugEnabled( bool enabled ) -> void {
        mPostProcessVolumeDebugEnabled = enabled;
    }

    auto DebugOverlayModule::ShowsAudioListeners() const -> bool {
        const auto &settings{ mSceneVolumeSettings };

        if ( !mScene || settings.mShowAudioListeners ) {
            return mScene != nullptr;
        }

        const auto *selected{ settings.mSelectedEntity != 0 ? mScene->FindByID( settings.mSelectedEntity ) : nullptr };
        return selected && selected->HasComponent<scene::AudioListenerComponent>();
    }

    auto DebugOverlayModule::ShowsSceneVolumes() const -> bool {
        const auto &settings{ mSceneVolumeSettings };

        return mPostProcessVolumeDebugEnabled || settings.mShowBounds || settings.mWindDebugView != WindDebugView::eDisabled ||
               settings.mShowCameraFrustums || settings.mShowPointLightRanges || settings.mShowSpotLightRanges ||
               ShowsAudioListeners() || ShowsSurfaces() || ShowsPaths();
    }

    auto DebugOverlayModule::HasVolumeLines() const -> bool {
        return mScene && mCamera && ( ShowsSceneVolumes() || !mScene->GetDebugDraw().GetLines().empty() );
    }

    auto DebugOverlayModule::GatherSceneVolumes() -> void {
        MKT_BEGIN_PROFILER();
        mVolumeLines.clear();
        const auto &settings{ mSceneVolumeSettings };

        // Lines scripts draw ( Debug.DrawLine ) show whatever the overlay settings are.
        if ( mScene && mCamera ) {
            for ( const auto &line: mScene->GetDebugDraw().GetLines() ) {
                if ( mVolumeLines.size() >= kMaxVolumeLines ) {
                    break;
                }

                mVolumeLines.push_back( DebugLine{ { core::float4{ line.mFrom, 1.0f }, line.mColor }, { core::float4{ line.mTo, 1.0f }, line.mColor } } );
            }
        }

        if ( !mScene || !mCamera || !ShowsSceneVolumes() ) {
            return;
        }

        constexpr core::float4 boundsAndLightColor{ 70.0f / 255, 220.0f / 255, 90.0f / 255, 1.0f };
        const auto line = [this]( core::float3 a, core::float3 b, core::float4 color ) {
            AddLine( a, b, color );
        };
        const auto circle = [&]( core::float3 center, core::float3 right, core::float3 up, float radius, core::float4 color ) {
            constexpr core::u32 segments{ 48 };

            for ( core::u32 index{}; index < segments; ++index ) {
                const float a{ glm::two_pi<float>() * index / segments };
                const float b{ glm::two_pi<float>() * ( index + 1 ) / segments };
                line( center + radius * ( right * glm::cos( a ) + up * glm::sin( a ) ),
                    center + radius * ( right * glm::cos( b ) + up * glm::sin( b ) ), color );
            }
        };

        for ( const auto [entity, area, transform, tag]: mScene->GetRegistry().view<scene::EchoAreaComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const bool isSelected{ tag.GetGuid() == settings.mSelectedEntity };

            if ( tag.IsActive() && !area.mIsEverywhere && ( isSelected || ( settings.mShowBounds && !settings.mSelectedOnly ) ) ) {
                constexpr core::float4 kEchoColor{ 0.85f, 0.6f, 1.0f, 1.0f };
                const auto &world{ transform.GetWorldTransform() };
                const core::float3 scale{ glm::length( core::float3{ world[0] } ), glm::length( core::float3{ world[1] } ), glm::length( core::float3{ world[2] } ) };
                AddBox( area.mHalfExtents, world, kEchoColor );
                AddBox( area.mHalfExtents + area.mFadeDistance / glm::max( scale, core::float3{ 0.001f } ), world, core::float4{ core::float3{ kEchoColor } * 0.45f, 1.0f } );
            }
        }

        if ( mPostProcessVolumeDebugEnabled || settings.mShowBounds ) {
            const auto contributions{ scene::GetPostProcessVolumes( mScene, mCamera ) };
            for ( const auto [entity, tag, transform, component]:
                mScene->GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::PostProcessVolumeComponent>().each() ) {
                const auto &volume{ component.GetSettings() };
                if ( !tag.IsActive() || !volume.mEnabled || volume.mUnbound ) {
                    continue;// An unbound volume covers the world and has no finite box.
                }
                if ( !mPostProcessVolumeDebugEnabled && settings.mSelectedOnly && tag.GetGuid() != settings.mSelectedEntity ) {
                    continue;
                }
                float weight{};
                for ( const auto &contribution: contributions ) {
                    if ( contribution.mEntityID == tag.GetGuid() ) {
                        weight = contribution.mWeight;
                        break;
                    }
                }
                const auto &world{ transform.GetWorldTransform() };
                const core::float4 inactive{ .12f, .55f, .9f, 1.0f };
                const core::float4 active{ .25f, 1.0f, .25f, 1.0f };
                const auto color{ glm::mix( inactive, active, weight ) };
                AddBox( volume.mHalfExtent, world, color );
                if ( volume.mBlendDistance > 0.0f ) {
                    const core::float3 scale{ glm::length( core::float3{ world[0] } ),
                        glm::length( core::float3{ world[1] } ), glm::length( core::float3{ world[2] } ) };
                    // This outer box is a conservative envelope of the rounded
                    // world-distance falloff, not another activation boundary.
                    AddBox( volume.mHalfExtent + volume.mBlendDistance / glm::max( scale, core::float3{ .001f } ), world,
                        core::float4{ core::float3{ color } * .45f, 1.0f } );
                }
            }
        }
        GatherAudioListeners();
        GatherNavigation();

        // Post-process volumes and listeners visit their own small views above,
        // without traversing every mesh instance in a large runtime scene.
        if ( !settings.mShowBounds && settings.mWindDebugView == WindDebugView::eDisabled &&
             !settings.mShowCameraFrustums && !settings.mShowPointLightRanges && !settings.mShowSpotLightRanges ) {
            return;
        }
        GatherWindAreas();

        // Reuse the palette storage; only read it after a successful build.
        eastl::vector<core::float4x4> palette{};

        for ( const auto &[id, owned]: mScene->GetActors() ) {
            const auto &entity{ *owned };

            if ( !entity.GetComponent<scene::TagComponent>().IsActive() ) {
                continue;
            }

            const auto world{ entity.GetComponent<scene::TransformComponent>().GetWorldTransform() };

            if ( settings.mShowBounds && entity.HasComponent<scene::MeshComponent>() &&
                 entity.GetComponent<scene::MeshComponent>().HasMesh() ) {
                const auto *mesh{ entity.GetComponent<scene::MeshComponent>().GetMesh() };
                bool skinned{};

                if ( entity.HasComponent<scene::SkinnedMeshRenderer>() ) {
                    const auto *animator{ mScene->GetAnimation().Find( entity.GetComponent<scene::SkinnedMeshRenderer>().GetAnimatorID() ) };

                    if ( animator ) {
                        const auto &pose{ animator->GetJointModelMatrices( mesh->GetSkinBinding().mRigIndex ) };
                        palette.resize( mesh->GetSkinBinding().mJoints.size() );
                        skinned = animation::BuildSkinningPalette( mesh->GetSkinBinding(), { pose.data(), pose.size() }, palette );
                    }
                }

                const auto bounds{ skinned ? mesh->GetSkinnedBounds( palette, world ) : mesh->GetTransformedBounds( world ) };

                if ( bounds.HasExtent() ) {
                    core::float3 corners[8];

                    for ( core::u32 index{}; index < 8; ++index ) {
                        corners[index] = { index & 1 ? bounds.mMaximum.x : bounds.mMinimum.x,
                            index & 2 ? bounds.mMaximum.y : bounds.mMinimum.y,
                            index & 4 ? bounds.mMaximum.z : bounds.mMinimum.z };
                    }

                    for ( core::u32 index{}; index < 8; ++index ) {
                        for ( core::u32 axis{ 1 }; axis <= 4; axis <<= 1 ) {
                            if ( !( index & axis ) ) {
                                line( corners[index], corners[index | axis], boundsAndLightColor );
                            }
                        }
                    }
                }
            }

            // The selection filter applies to camera/light volumes, not mesh bounds.
            if ( settings.mSelectedOnly && ( settings.mSelectedEntity == 0 || id != settings.mSelectedEntity ) ) {
                continue;
            }

            if ( settings.mShowCameraFrustums && entity.HasComponent<scene::CameraComponent>() ) {
                const auto &component{ entity.GetComponent<scene::CameraComponent>() };

                if ( component.HasCamera() ) {
                    scene::Camera camera{ static_cast<const scene::Camera &>( component.GetCamera() ) };

                    if ( !component.IsAspectRatioFixed() && settings.mGameViewport.x > 0 && settings.mGameViewport.y > 0 ) {
                        camera.SetViewportSize( settings.mGameViewport.x, settings.mGameViewport.y );
                    }

                    // Match the render camera's pose: entity scale changes neither
                    // the lens nor the near/far distances.
                    const auto pose{ scene::Camera::ExtractRenderPose( world ) };
                    const auto inverse{ pose * glm::inverse( camera.GetProjection() ) };
                    core::float3 corners[8]{};
                    bool valid{ true };

                    for ( core::u32 index{}; index < 8; ++index ) {
                        const auto corner{ inverse * core::float4{ index & 1 ? 1.0f : -1.0f, index & 2 ? 1.0f : -1.0f, index & 4 ? 1.0f : 0.0f, 1.0f } };
                        valid &= glm::abs( corner.w ) > 1e-7f;

                        if ( valid ) {
                            corners[index] = core::float3{ corner } / corner.w;
                        }
                    }

                    if ( valid ) {
                        for ( core::u32 index{}; index < 8; ++index ) {
                            for ( core::u32 axis{ 1 }; axis <= 4; axis <<= 1 ) {
                                if ( !( index & axis ) ) {
                                    line( corners[index], corners[index | axis], core::float4{ 80.0f / 255, 215.0f / 255, 1.0f, 1.0f } );
                                }
                            }
                        }

                        // The plane in focus. Only a view knows what is at a point of its picture.
                        const auto &lens{ camera.GetDepthOfFieldSettings() };

                        if ( lens.mEnabled && !camera.IsOrthographic() && lens.mFocus.mMode != scene::CameraFocusMode::eScreen ) {
                            camera.SetViewMatrix( glm::inverse( pose ) );
                            const auto found{ lens.mFocus.mMode == scene::CameraFocusMode::eActor ? GetActorFocusDistance( *mScene, camera ) : eastl::nullopt };
                            const auto distance{ found.value_or( lens.mFocusDistance ) };
                            const auto share{ ( distance - camera.GetNearPlane() ) / ( camera.GetFarPlane() - camera.GetNearPlane() ) };

                            // Around the rectangle: corners 0, 1, 3 and 2 of the near plane, each on its way to the far one.
                            constexpr eastl::array<core::u32, 4> kOutline{ 0, 1, 3, 2 };

                            for ( core::u32 side{}; side < kOutline.size(); ++side ) {
                                const auto from{ kOutline[side] };
                                const auto to{ kOutline[( side + 1 ) % kOutline.size()] };
                                line( glm::mix( corners[from], corners[from + 4], share ), glm::mix( corners[to], corners[to + 4], share ), kFocusPlaneColor );
                            }
                        }
                    }
                }
            }

            if ( entity.HasComponent<scene::LightComponent>() ) {
                const auto &light{ entity.GetComponent<scene::LightComponent>() };
                const core::float3 origin{ world[3] };
                const auto &color{ boundsAndLightColor };

                if ( settings.mShowPointLightRanges && light.IsTypeActive( renderer::LightType::ePoint ) ) {
                    const auto radius{ light.Get<renderer::PointLight>().GetRadius() };
                    circle( origin, { 1, 0, 0 }, { 0, 1, 0 }, radius, color );
                    circle( origin, { 1, 0, 0 }, { 0, 0, 1 }, radius, color );
                    circle( origin, { 0, 1, 0 }, { 0, 0, 1 }, radius, color );

                    // Latitude rings describe the same spherical range from oblique viewpoints.
                    constexpr core::u32 latitudeSteps{ 6 };

                    for ( core::u32 latitude{ 1 }; latitude < latitudeSteps; ++latitude ) {
                        if ( latitude == latitudeSteps / 2 ) {
                            continue;// The equator is already drawn above.
                        }

                        const float angle{ glm::pi<float>() * ( core::as<float>( latitude ) / latitudeSteps - 0.5f ) };
                        const core::float3 center{ origin + core::float3{ 0, radius * glm::sin( angle ), 0 } };
                        circle( center, { 1, 0, 0 }, { 0, 0, 1 }, radius * glm::cos( angle ), color );
                    }
                }
                else if ( settings.mShowSpotLightRanges && light.IsTypeActive( renderer::LightType::eSpot ) ) {
                    const auto &spot{ light.Get<renderer::SpotLight>() };
                    const auto forward{ spot.GetWorldDirection( world ) };
                    const core::float3 axis{ glm::abs( forward.y ) > 0.99f ? core::float3{ 0, 0, 1 } : core::float3{ 0, 1, 0 } };
                    const auto right{ glm::normalize( glm::cross( forward, axis ) ) };
                    const auto up{ glm::cross( right, forward ) };
                    const float angle{ glm::radians( spot.GetOuterConeAngle() ) };
                    const float range{ spot.GetRadius() };
                    const auto center{ origin + forward * ( range * glm::cos( angle ) ) };
                    const float radius{ range * glm::sin( angle ) };
                    circle( center, right, up, radius, color );

                    for ( const auto direction: { right, -right, up, -up } ) {
                        line( origin, center + direction * radius, color );
                        // The light's radial attenuation bounds the cone with a spherical cap.
                        for ( core::u32 segment{}; segment < 12; ++segment ) {
                            const float a{ angle * segment / 12.0f };
                            const float b{ angle * ( segment + 1 ) / 12.0f };
                            line( origin + range * ( forward * glm::cos( a ) + direction * glm::sin( a ) ),
                                origin + range * ( forward * glm::cos( b ) + direction * glm::sin( b ) ), color );
                        }
                    }
                }
            }
        }
    }

    // A recording that is played back is all lines, so it is drawn whether or not the debug view is on.
    auto DebugOverlayModule::IsPhysicsDrawn() const -> bool {
        const auto *physics{ mScene ? mScene->GetPhysics() : nullptr };
        return physics && ( mPhysicsSettings.mEnabled || mPhysicsSettings.mVehicles.mEnabled || physics->GetReplay() );
    }

    auto DebugOverlayModule::RegisterPhysicsDebugger( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

        mPhysicsLines = graph.Create( FGBufferDescription{}
            .SetName( "PhysicsDebug_Lines" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( PhysicsDebugRendererSimple::kMaxLines * sizeof( DebugLine ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );

        auto pipelineDesc{ FGPipelineDescription{}
            .SetName( "PhysicsDebug_DepthTested" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .PushShader( "PhysicsDebugOverlay_Vert.slang", FGStageType::eVertex )
            .PushShader( "PhysicsDebugOverlay_Frag.slang", FGStageType::ePixel ) };

        const auto depthPipeline{ graph.Create( pipelineDesc ) };
        const auto overlayPipeline{ graph.Create( pipelineDesc
                .SetName( "PhysicsDebug_ThroughGeometry" )
                .SetDepthTest( false ) ) };

        graph.AddTask( FGTask::Transfer( "PhysicsDebug_Upload", kPassGroup )
            .CopyDestination( mPhysicsLines )
            .Executes( [this]( TransferContext &ctx, core::Blackboard & ) {
                mPhysicsLineCount = 0;
                mVehicleLineCount = 0;
                mDroppedPhysicsLines = 0;
                auto *renderer{ RenderSystem::Get().GetPhysicsDebugRenderer() };

                if ( !renderer ) {
                    return;
                }
                // Gather from the scene being displayed, even before Simulate has ever run.
                // Starting a fresh capture also discards deleted bodies and previous scene data.
                renderer->BeginFrame();

                if ( !mCamera || !IsPhysicsDrawn() ) {
                    return;
                }

                auto *physics{ mScene->GetPhysics() };

                // Physics draws absolute positions; the renderer keeps them relative to the
                // world's origin, like the camera.
                renderer->SetOrigin( mScene->GetOrigin() );
                physics->DrawPhysics( *renderer, mPhysicsSettings, mCamera->GetPosition() );
                const auto &lines{ renderer->GetLines() };
                mPhysicsLineCount = core::as<core::u32>( lines.size() );

                // Behind them in the buffer, because they are drawn in another way.
                physics->DrawVehicles( *renderer, mPhysicsSettings );
                mVehicleLineCount = core::as<core::u32>( lines.size() ) - mPhysicsLineCount;
                mDroppedPhysicsLines = renderer->GetDroppedLineCount();

                if ( !lines.empty() ) {
                    ctx.Upload( mPhysicsLines, 0, lines.data(), lines.size() * sizeof( DebugLine ) );
                }
            } ) );

        graph.AddTask( FGTask::Raster( "DebugOverlayColliders_Render", kPassGroup )
            .Reads( FGPipelineStage::eVertexShader, mPhysicsLines )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .RunsWhen( [this] { return IsPhysicsDrawn(); } )
            .Executes( [this, depthPipeline, overlayPipeline]( RasterContext &ctx, core::Blackboard &b ) {
                if ( mPhysicsLineCount + mVehicleLineCount == 0 ) {
                    return;
                }

                struct Parameters {
                    SPointer mLines;
                    SPointer mCamera;
                    core::float2 mViewport;
                    float mLineWidth;
                    core::u32 mFirstLine;
                } params{
                    .mLines = ctx.GetAddress( mPhysicsLines ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mViewport = core::float2{ InferDimensions( mResolution ).first, InferDimensions( mResolution ).second },
                    .mLineWidth = mPhysicsSettings.mLineWidth,
                    .mFirstLine = 0,
                };
                const auto [width, height]{ InferDimensions( mResolution ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, renderer::rhi::Color{}, renderer::rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad ) );
                ctx
                    .SetViewport( renderer::rhi::ViewportState{}
                            .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<float>( width ), core::as<float>( height ) ) ) );

                const auto draw{ [&]( const FGPipelineHandle pipeline, const core::u32 first, const core::u32 count ) {
                    if ( count == 0 ) {
                        return;
                    }

                    params.mFirstLine = first;
                    ctx.Bind( pipeline );
                    ctx.SetParameters( params );
                    ctx.Draw( kLineVertices, count );
                } };

                // The body of a vehicle would hide its suspension and most of its wheels.
                draw( mPhysicsSettings.mShowThroughGeometry ? overlayPipeline : depthPipeline, 0, mPhysicsLineCount );
                draw( overlayPipeline, mPhysicsLineCount, mVehicleLineCount );
                ctx.EndRender();
            } ) );
    }
}// namespace mikoto::renderer
