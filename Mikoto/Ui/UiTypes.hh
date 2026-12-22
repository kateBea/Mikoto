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

#ifndef MIKOTO_UI_UI_TYPES_HH
#define MIKOTO_UI_UI_TYPES_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Platform/KeyCodes.hh>

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::ui {

    /** Where a set of documents is drawn: the game's screen ( the runtime window, the editor's
     * Game view ) or one world-space panel, whose id is its actor's GUID. */
    using UiTargetId = core::u64;

    inline constexpr UiTargetId kScreenTarget{ 0 };
    inline constexpr UiTargetId kNoUiTarget{ ~core::u64{ 0 } };

    // World panels' targets have this bit set: never the screen's, never none.
    inline constexpr UiTargetId kUiPanelTargetBit{ core::u64{ 1 } << 63 };

    /** A world panel's target: its world and actor, since a Play copy keeps the actors' ids. */
    MKT_NODISCARD inline auto GetPanelTarget( const void *world, const core::u64 actor ) -> UiTargetId {
        constexpr core::u64 kWorldShift{ 32 };
        const auto worldBits{ static_cast<core::u64>( reinterpret_cast<core::ptr>( world ) ) << kWorldShift };
        return ( ( worldBits ^ actor ) & ~kUiPanelTargetBit ) | kUiPanelTargetBit;
    }

    /** A document opened by the service; 0 is none. */
    using UiDocumentId = core::u64;

    inline constexpr UiDocumentId kNoUiDocument{ 0 };

    // Documents size "dp" units against this image height: 1 dp is one pixel at 1080 lines, so a
    // layout keeps its proportions at any resolution, like canvases' 1920 by 1080 reference.
    inline constexpr core::f32 kUiReferenceHeight{ 1080.0f };

    inline constexpr core::u32 kUiInvalidIndex{ 0xFFFFFFFFu };

    // Gradients ( CSS linear, radial and conic ) keep this many colour stops, as RmlUi's GL3 backend.
    inline constexpr core::u32 kUiMaxGradientStops{ 16 };

    /** A vertex as the UI shader reads it: position in pixels and texture coordinates, then a
     * premultiplied RGBA8 colour ( red in the lowest byte ). Mirrored by base/GameUi_Helpers.slang. */
    struct UiVertex {
        core::float4 mPositionUv{};// xy: position, zw: texture coordinates ( or the element position for gradients )
        core::u32 mColor{};
        core::u32 mPadding[3]{};
    };

    // How a texture's texels become the premultiplied display colours the UI blends with.
    inline constexpr core::u32 kUiTextureSrgb{ 1u << 0 };       // sampled as linear: encode back to display values
    inline constexpr core::u32 kUiTexturePremultiply{ 1u << 1 };// straight alpha ( images ): multiply colour by alpha

    // UiGradient::mFunction, as RmlUi's gradient decorators name them.
    enum class UiGradientFunction : core::u32 {
        eLinear,
        eRadial,
        eConic,
        eRepeatingLinear,
        eRepeatingRadial,
        eRepeatingConic,
    };

    /** A CSS gradient as the UI shader evaluates it ( RmlUi's CompileShader parameters ). float4s
     * lead; mirrored by base/GameUi_Helpers.slang. */
    struct UiGradient {
        core::float4 mPoints{};                            // xy: start or centre; zw: towards the end, inverse radius, or unit angle
        core::float4 mStopColors[kUiMaxGradientStops]{};   // premultiplied, linear in display values
        core::float4 mStopPositions[kUiMaxGradientStops / 4]{};// normalized, four per float4
        core::u32 mFunction{};                             // UiGradientFunction
        core::u32 mStopCount{};
        core::u32 mPadding[2]{};
    };

    /** A texture a draw samples, with how to read it. */
    struct UiTextureRef {
        renderer::rhi::TextureHandle mTexture{};
        core::u32 mFlags{};// kUiTexture* bits
    };

    /** One recorded draw of a target's list: a range of its triangles with the state RmlUi set
     * when it drew them. */
    struct UiDrawCommand {
        core::float4x4 mTransform{ 1.0f };// the element's transform in pixels; identity for most
        core::float2 mTranslation{};

        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mFirstVertex{};

        core::u32 mTexture{ kUiInvalidIndex };  // into UiDrawList::mTextures
        core::u32 mGradient{ kUiInvalidIndex }; // into UiDrawList::mGradients

        core::uint4 mScissor{};                 // min x, min y, max x, max y in pixels, within the target
        bool mScissorEnabled{};
    };

    /** What a target draws this frame: RmlUi's calls flattened into triangles and draws, in order. */
    struct UiDrawList {
        eastl::vector<UiVertex> mVertices{};
        eastl::vector<core::u32> mIndices{};
        eastl::vector<UiDrawCommand> mCommands{};
        eastl::vector<UiTextureRef> mTextures{};
        eastl::vector<UiGradient> mGradients{};
        core::uint2 mSize{};// the target's size in pixels when it was recorded

        auto Clear() -> void {
            mVertices.clear();
            mIndices.clear();
            mCommands.clear();
            mTextures.clear();
            mGradients.clear();
        }
    };

    /** One key press or release, with its repeats ( text editing holds keys down ). */
    struct UiKeyStroke {
        platform::KeyCode mKey{ platform::Key_Unknown };
        platform::ModKey mModifiers{ platform::ModKey::eNone };
        bool mDown{};
    };

    // Mouse buttons RmlUi tells apart, by its indices: left, right, middle.
    inline constexpr core::u32 kUiMouseButtons{ 3 };

    /** A frame's pointer for one target, gathered by the layer that shows it. Keys and typed
     * text come from the window's events ( RmlUiService::QueueEvent ) and the first gamepad. */
    struct UiInputFrame {
        core::float2 mPointer{};             // 0..1 across the target's image, top left origin
        bool mInside{};                      // the pointer is over the image
        bool mKeyboard{};                    // the target has the keyboard ( its view is focused )
        bool mButtonsDown[kUiMouseButtons]{};// left, right, middle, held this frame
        core::f32 mWheel{};                  // notches, positive away from the user
    };

}// namespace mikoto::ui

#endif// MIKOTO_UI_UI_TYPES_HH
