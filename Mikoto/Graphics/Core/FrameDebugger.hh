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

#ifndef MIKOTO_GRAPHICS_FRAME_DEBUGGER_HH
#define MIKOTO_GRAPHICS_FRAME_DEBUGGER_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

struct RENDERDOC_API_1_7_0;

namespace mikoto::graphics {

    // =================================================
    // Captures
    // =================================================

    /** Programs that record a frame with every call in it, to look at it step by step. */
    enum class FrameDebuggerType : core::u8 {
        eNone,
        eRenderDoc, /**< Vulkan, Direct3D and OpenGL. It knows no video, so the device goes without. */
        ePix,       /**< Direct3D 12. */
        eNsight,    /**< NVIDIA's cards. It starts the program itself, and records with F11. */
        eCount
    };

    /** Names a debugger for the program that starts next, by GetFrameDebuggerKey. */
    inline constexpr core::cstr kFrameDebuggerVariable{ "MIKOTO_FRAME_DEBUGGER" };

    /**
     * A frame debugger inside this program. They watch every call from the first one on, so it has to be made
     * before the device. One that brought itself in, because it started the program, is found too.
     */
    class FrameDebugger final : public core::INonCopyable {
    public:
        explicit FrameDebugger( FrameDebuggerType wanted );

        /** Records the next frame into @p directory, and opens it in the debugger once it is written. */
        auto CaptureFrame( const filesystem::Path &directory ) -> void;

        /** After every frame: opens a recording that is done. */
        auto Update() -> void;

        MKT_NODISCARD auto GetType() const -> FrameDebuggerType;

        /** Whether CaptureFrame works; Nsight only records on its own key. */
        MKT_NODISCARD auto CanCapture() const -> bool;
        MKT_NODISCARD auto IsCapturing() const -> bool;

    private:
        // [Internal usage]
        auto AttachRenderDoc( void *library ) -> bool;
        auto OpenRenderDocCapture() const -> void;

        /** Whether the file is there and nobody writes to it any more. */
        MKT_NODISCARD auto IsWritten() -> bool;

    private:
        FrameDebuggerType mType{ FrameDebuggerType::eNone };
        RENDERDOC_API_1_7_0 *mRenderDoc{};
        core::u32 mCaptureCount{};

        bool mIsCapturing{};
        filesystem::Path mCapture{};
        core::u64 mCaptureSize{};
        core::u32 mUnchangedFrames{};
    };

    /** The name on screen. */
    MKT_NODISCARD auto GetFrameDebuggerName( FrameDebuggerType type ) -> core::cstr;

    /** The name in kFrameDebuggerVariable. */
    MKT_NODISCARD auto GetFrameDebuggerKey( FrameDebuggerType type ) -> core::cstr;
    MKT_NODISCARD auto InferFrameDebugger( eastl::string_view key ) -> FrameDebuggerType;

    /** What the environment asks for ( kFrameDebuggerVariable ). */
    MKT_NODISCARD auto GetRequestedFrameDebugger() -> FrameDebuggerType;

    /**
     * Finds an installed debugger, the newest one of several: the library that RenderDoc and PIX put into a
     * program, or the program that starts others for Nsight. Empty when there is none.
     */
    MKT_NODISCARD auto FindFrameDebugger( FrameDebuggerType type ) -> filesystem::Path;

    // =================================================
    // Crashes on purpose
    // =================================================

    /** Ways to lose the GPU on purpose, to try the crash reports. */
    enum class CrashTest : core::u32 {
        eNone,
        /** A shader that never ends: Windows resets the GPU after about two seconds. */
        eEndlessLoop,
        /** A shader that writes where no buffer is. */
        eInvalidAddress
    };

    /** Runs @p test with the next frame of every view. */
    auto RequestCrashTest( CrashTest test ) -> void;

    /** Adds the test's pass to every view; it stays off until one is requested. */
    auto RegisterCrashTests() -> void;

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_FRAME_DEBUGGER_HH
