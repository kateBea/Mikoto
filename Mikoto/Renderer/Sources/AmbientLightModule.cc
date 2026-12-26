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

#include <Core/Profiler.hh>

#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeScene.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    // Cells of the smallest box, in metres, and how much larger those of the next are: the boxes are 16, 48,
    // 144 and 432 metres wide.
    static constexpr f32 kSmallestCell{ 0.5f };
    static constexpr f32 kCascadeScale{ 3.0f };

    static_assert( sizeof( AmbientCascade ) == 64 );
    static_assert( sizeof( ProbeVolumeRecord ) == 128 );
    static_assert( sizeof( AmbientLightFrame ) == kAmbientCascadeCount * sizeof( AmbientCascade ) + 32 );

    auto ReadAmbientLight( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        const auto *info{ graph.TryGetData<AmbientLightInfo>() };

        if ( !info ) {
            return task;
        }

        task.Reads( info->mFrame ).Reads( info->mVolumes );

        for ( const auto texture: info->mTextures ) {
            if ( texture.mHandle ) {
                task.Reads( texture );
            }
        }

        return task;
    }

    auto AmbientLightModule::SetView( const scene::World *world, const scene::Camera *camera ) -> void {
        mWorld = world;
        mCamera = camera;
    }

    auto AmbientLightModule::RegisterResources( FrameGraph &graph, const bool isLive ) -> void {
        MKT_BEGIN_PROFILER();

        mIsLive = isLive;
        mFrame = {};

        auto &info{ graph.GetOrCreate<AmbientLightInfo>() };
        info = AmbientLightInfo{ .mModule = this };

        const auto buffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        } };

        info.mFrame = buffer( "AmbientLight_Frame", sizeof( AmbientLightFrame ) );
        info.mVolumes = buffer( "AmbientLight_ProbeVolumes", sizeof( ProbeVolumeRecord ) );

        const auto sampler{ [&graph]( cstr name, const SamplerWrapMode wrap ) {
            return graph.Create( FGSamplerDescription{}
                .SetName( name )
                .SetFilter( SamplerFilter::eLinear )
                .SetWrap( wrap ) );
        } };

        mSampler = sampler( "AmbientLight_Sampler", SamplerWrapMode::eRepeat );
        mAtlasSampler = sampler( "AmbientLight_AtlasSampler", SamplerWrapMode::eClampToEdge );

        auto task{ FGTask::Transfer( "AmbientLight_Upload" ) };
        task.CopyDestination( info.mFrame ).CopyDestination( info.mVolumes );

        if ( isLive ) {
            static constexpr eastl::array<cstr, kAmbientTextureCount> kNames{ "AmbientLight_Red", "AmbientLight_Green", "AmbientLight_Blue", "AmbientLight_Validity" };

            for ( usize index{}; index < info.mTextures.size(); ++index ) {
                const auto kind{ index % kAmbientTextureCount };
                info.mTextures[index] = graph.Create( FGTextureDescription{}
                    .SetName( kNames[kind] )
                    .SetWidth( kAmbientCells )
                    .SetHeight( kAmbientCells )
                    .SetDepth( kAmbientCells )
                    .SetDimensions( TextureDimension::eTexture3D )
                    .SetFormat( kind + 1 == kAmbientTextureCount ? Format::eRG16_FLOAT : Format::eRGBA16_FLOAT )
                    .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
            }
        }

        graph.AddTask( task.Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
            Upload( context, blackboard.Get<AmbientLightInfo>() );
        } ) );
    }

    auto AmbientLightModule::Upload( TransferContext &context, const AmbientLightInfo &info ) -> void {
        if ( mFilledWorld != mWorld ) {
            for ( auto &cascade: mFrame.mCascades ) {
                cascade.mIsFilled = 0;
            }

            mFilledWorld = mWorld;
        }

        mFrame.mCascadeCount = mIsLive && mCamera ? kAmbientCascadeCount : 0;
        mFrame.mSampler = context.GetSampler( mSampler );
        mFrame.mAtlasSampler = context.GetSampler( mAtlasSampler );

        if ( mFrame.mCascadeCount != 0 ) {
            f32 cellSize{ kSmallestCell };

            for ( usize index{}; index < mFrame.mCascades.size(); ++index ) {
                auto &cascade{ mFrame.mCascades[index] };
                cascade.mCellSize = cellSize;
                cellSize *= kCascadeScale;

                for ( u32 kind{}; kind < kAmbientTextureCount; ++kind ) {
                    const auto texture{ info.mTextures[index * kAmbientTextureCount + kind] };
                    cascade.mTextures[static_cast<i32>( kind )] = context.GetSRV( texture );
                    cascade.mImages[static_cast<i32>( kind )] = context.GetUAV( texture );
                }
            }

            MoveCascade( mCamera->GetPosition() );
        }

        UploadProbeVolumes( context, info );
        context.UploadValue( info.mFrame, 0, mFrame );
    }

    auto AmbientLightModule::UploadProbeVolumes( TransferContext &context, const AmbientLightInfo &info ) -> void {
        eastl::vector<ProbeVolumeRecord> records{};

        for ( const auto &volume: mWorld ? GetProbeVolumes( *mWorld ) : eastl::vector<PlacedProbeVolume>{} ) {
            const auto &textures{ volume.mTextures };
            records.push_back( ProbeVolumeRecord{
                .mShape = volume.mShape,
                .mColors = { context.GetExternalSRV( textures.mColors[0] ), context.GetExternalSRV( textures.mColors[1] ),
                    context.GetExternalSRV( textures.mColors[2] ), context.GetExternalSRV( textures.mSky ) },
                .mValidity = context.GetExternalSRV( textures.mValidity ),
                .mIndex = context.GetExternalSRV( textures.mIndex ),
            } );
        }

        mFrame.mProbeVolumeCount = static_cast<u32>( records.size() );

        if ( !records.empty() ) {
            ( void )context.EnsureBufferCapacity( info.mVolumes, records.size() * sizeof( ProbeVolumeRecord ) );
            context.UploadArray( info.mVolumes, 0, records );
        }

        mFrame.mProbeVolumes = context.GetAddress( info.mVolumes );
    }

    // One box a frame: the nearest every other time, the rest in turn. A box moves only when it is filled, so
    // that shading never looks into cells that hold another place's light.
    auto AmbientLightModule::MoveCascade( const float3 eye ) -> void {
        // A frame without rays left its box in a new place with the old light.
        if ( mIsUpdateMissing ) {
            mFrame.mCascades[mFrame.mUpdatedCascade].mIsFilled = 0;
        }

        mIsUpdateMissing = true;
        const u32 turn{ mFrame.mFrameIndex++ };
        mFrame.mUpdatedCascade = turn % 2 == 0 ? 0 : 1 + turn / 2 % ( kAmbientCascadeCount - 1 );

        auto &cascade{ mFrame.mCascades[mFrame.mUpdatedCascade] };
        cascade.mPreviousOrigin = cascade.mOrigin;
        cascade.mOrigin = glm::ivec3{ glm::floor( eye / cascade.mCellSize ) } - glm::ivec3{ static_cast<i32>( kAmbientCells / 2 ) };
    }

    auto AmbientLightModule::FinishUpdate() -> void {
        mFrame.mCascades[mFrame.mUpdatedCascade].mIsFilled = 1;
        mIsUpdateMissing = false;
    }

    auto AmbientLightModule::HasUpdate() const -> bool {
        return mFrame.mCascadeCount != 0;
    }
}// namespace mikoto::renderer
