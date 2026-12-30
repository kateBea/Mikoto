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

#ifndef MIKOTO_RENDERER_CORE_INTERFACE_PICTURE_HH
#define MIKOTO_RENDERER_CORE_INTERFACE_PICTURE_HH

#include <future>

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiModule.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::renderer {

    /** What an InterfacePicture shows. */
    struct InterfacePictureInputs {
        ui::UiTargetId mTarget{ ui::kNoUiTarget }; /**< whoever shows it sizes it, too ( RmlUiService::SetTargetSize ) */
        core::uint2 mSize{};

        // Behind the interface.
        core::float3 mColor{};
        rhi::TextureHandle mBackground{}; /**< cut at the sides to fill the picture; empty for the color alone */
    };

    /** Game interfaces drawn into a picture of their own, for windows that show one without a game. Needs Vulkan or Direct3D 12. */
    class InterfacePicture final {
    public:
        InterfacePicture() = default;
        InterfacePicture( const InterfacePicture & ) = delete;

        auto operator=( const InterfacePicture & ) -> InterfacePicture & = delete;

        /** Draws the target as it was laid out last. After a change of size the picture stays as it was for a few frames. */
        auto Render( const InterfacePictureInputs &inputs ) -> void;

        /** Gives back its memory; the next Render starts anew. */
        auto Clear() -> void;

        /** @param scale How large it is shown: below a half this is a smaller one, whose pixels are averages.
         * @return Empty until it is drawn for the first time. */
        MKT_NODISCARD auto GetPicture( core::f32 scale ) const -> rhi::TextureHandle;

        /** Why there is no picture; empty while all is well. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

        MKT_NODISCARD static auto IsAvailable() -> bool;

        ~InterfacePicture() = default;

    private:
        // [Internal types]
        struct Graph {
            explicit Graph( core::uint2 size );

            GameUiModule mInterface;
            core::uint2 mSize{};
            core::float4 mColor{};

            eastl::unique_ptr<FrameGraph> mGraph{};
            FGTextureHandle mPicture{};
            FGTextureHandle mSmallPicture{};
            FGPipelineHandle mShrinkPipeline{};
            FGSamplerHandle mSampler{};

            bool mHasRun{};
            std::future<void> mCompilation{}; // Last, so that it ends before the graph goes.
        };

    private:
        // [Internal usage]
        auto Build( core::uint2 size ) -> void;
        auto FillBackground( const InterfacePictureInputs &inputs ) -> void;

        static auto RegisterClear( Graph &graph ) -> void;
        static auto RegisterShrink( Graph &graph ) -> void;

    private:
        eastl::unique_ptr<Graph> mGraph{};
        eastl::unique_ptr<Graph> mBuild{}; // Until its shaders are ready.
        ui::UiDrawList mBackground{};
        eastl::string mError{};
        core::u32 mGpuView{ GpuView::kNone };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_INTERFACE_PICTURE_HH
