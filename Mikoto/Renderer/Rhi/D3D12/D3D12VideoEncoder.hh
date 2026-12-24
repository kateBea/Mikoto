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

#ifndef MIKOTO_RENDERER_D3D12_VIDEO_ENCODER_HH
#define MIKOTO_RENDERER_D3D12_VIDEO_ENCODER_HH

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <EASTL/vector.h>

#include <Platform/Windows/Windows.hh>

#include <directx/d3d12video.h>
#include <wrl.h>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/D3D12/D3D12VideoDecoder.hh>
#include <Renderer/Rhi/VideoEncoder.hh>

namespace mikoto::renderer::d3d12 {

    class VideoEncoder final : public rhi::IVideoEncoder {
    public:
        explicit VideoEncoder( const rhi::VideoEncoderDescription& description );

        /** Records one picture into a list of the encode queue. */
        auto Record( ID3D12VideoEncodeCommandList3& commands, ID3D12Resource* picture, core::u32 slot ) -> void;

        /** Copies a slot's results to where the CPU can read them; on a queue that copies. */
        auto RecordReadback( ID3D12GraphicsCommandList7& commands, core::u32 slot ) -> void;

        MKT_NODISCARD auto CreateSurface() -> rhi::VideoSurfaceHandle override;
        MKT_NODISCARD auto GetParameterSets() const -> eastl::span<const core::ubyte> override;
        MKT_NODISCARD auto ReadPicture( core::u32 slot ) -> eastl::vector<core::ubyte> override;

        MKT_NODISCARD auto GetSlotCount() const -> core::u32;

        ~VideoEncoder() override;

    private:
        // [Internal types]

        // What the GPU writes for one picture, and the copies the CPU reads.
        struct Output {
            rhi::BufferHandle mPicture{};
            rhi::BufferHandle mNativeMetadata{};// in the driver's own layout
            rhi::BufferHandle mMetadata{};

            rhi::BufferHandle mPictureReadback{};
            rhi::BufferHandle mMetadataReadback{};
        };

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto ChooseSettings( ID3D12VideoDevice3& device ) -> void;
        auto CreateOutputs( ID3D12VideoDevice3& device ) -> void;

        // The API takes settings by address: these describe the members below.
        MKT_NODISCARD auto DescribeProfile() -> D3D12_VIDEO_ENCODER_PROFILE_DESC;
        MKT_NODISCARD auto DescribeLevel() -> D3D12_VIDEO_ENCODER_LEVEL_SETTING;
        MKT_NODISCARD auto DescribeCodec() -> D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION;
        MKT_NODISCARD auto DescribeRateControl() const -> D3D12_VIDEO_ENCODER_RATE_CONTROL;
        MKT_NODISCARD auto DescribeGroupOfPictures() -> D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE;

    private:
        rhi::VideoEncoderDescription mDescription{};
        rhi::H264StreamFormat mFormat{};
        rhi::H264Sequence mSequence;

        // Settings, as the API wants them.
        D3D12_VIDEO_ENCODER_PROFILE_H264 mProfile{ D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH };
        D3D12_VIDEO_ENCODER_LEVELS_H264 mLevel{};
        D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264 mCodec{};
        D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE_H264 mGroupOfPictures{};
        D3D12_VIDEO_ENCODER_RATE_CONTROL_CQP mConstantQuality{};
        D3D12_VIDEO_ENCODER_RATE_CONTROL_VBR mVariableBitrate{};
        D3D12_VIDEO_ENCODER_PICTURE_RESOLUTION_DESC mResolution{};

        Microsoft::WRL::ComPtr<ID3D12VideoEncoder> mEncoder{};
        Microsoft::WRL::ComPtr<ID3D12VideoEncoderHeap> mHeap{};

        eastl::vector<core::ubyte> mParameterSets{};

        // The pictures later ones are predicted from: slices of one texture, which every driver takes.
        core::Ref<VideoImageStorage> mReconstructions{};
        eastl::vector<Output> mOutputs{};

        bool mStarted{};
    };
}// namespace mikoto::renderer::d3d12

#endif
#endif// MIKOTO_RENDERER_D3D12_VIDEO_ENCODER_HH
