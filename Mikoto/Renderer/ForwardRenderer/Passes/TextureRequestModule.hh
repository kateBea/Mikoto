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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_TEXTURE_REQUEST_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_TEXTURE_REQUEST_MODULE_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>

namespace mikoto::renderer {

    /**
     * How large the shaders of one frame graph want each material's textures, brought back to the
     * processor a few frames late. Shaders raise a number per material ( base/TextureRequest_Helpers );
     * once a frame the numbers are copied out and start again at nothing.
     */
    class TextureRequests final {
    public:
        /** Materials past this many get no number of their own. */
        static constexpr core::u32 kMaximumMaterials{ 16384 };

    public:
        /** @param hasClusters Makes room for a bit per group of clusters, too. */
        auto CreateResources( FrameGraph &graph, eastl::string_view name, eastl::string_view group, bool hasClusters = false ) -> void;

        /** After the last pass that raises a number. */
        auto RegisterReadback( FrameGraph &graph ) -> void;

        /** What shaders write. */
        MKT_NODISCARD auto GetBuffer() const -> FGBufferHandle;

        /** Texels per unit of UV; zero where nothing on the screen shows the material. */
        MKT_NODISCARD auto GetSize( core::u32 material ) const -> core::u32;

        /** The groups of clusters that shaders asked for ( VirtualGeometryWorld::Request ). */
        MKT_NODISCARD auto GetClusterGroups() const -> eastl::span<const core::u32>;

    private:
        eastl::string mName{};
        eastl::string mPassGroup{};

        FGBufferHandle mRequests{};
        FGBufferHandle mTaken{};
        FGBufferHandle mReadback{};
        FGPipelineHandle mPipeline{};

        eastl::vector<core::u32> mSteps{};
        eastl::vector<core::u32> mClusterGroups{};
        core::u32 mCount{}; /**< of 32 bits */

        // What a new buffer holds is not a request.
        bool mIsFirst{ true };
    };

    /**
     * Asks for the textures of what a view shows. A few of its pixels per frame say how finely they
     * read their material, from the visibility buffer; without one every material's textures are
     * wanted whole. So are those of a displaced mesh, whose shape would change with them.
     */
    class TextureRequestModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Texture streaming" };

        auto SetWorld( const GeometryWorld *world ) -> void;

        /** After the visibility buffer is complete, which is this large. */
        auto RegisterPasses( FrameGraph &graph, core::uint2 size ) -> void;

        /** Hands the view's wishes to the materials. Once per frame. */
        auto Update() -> void;

    private:
        const GeometryWorld *mWorld{};
        TextureRequests mRequests{};

        core::u32 mFrame{};
        bool mIsMeasured{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_TEXTURE_REQUEST_MODULE_HH
