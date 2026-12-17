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

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/ReflectionProbes/ReflectionCaptureViews.hh>

namespace mikoto::renderer {

    // The key packs the resolution above the slot.
    static constexpr core::u32 kSlotBits{ 32 };

    ReflectionCaptureViews::ReflectionCaptureViews() = default;

    ReflectionCaptureViews::~ReflectionCaptureViews() {
        Shutdown();
    }

    auto ReflectionCaptureViews::GetKey( rhi::RenderResolution resolution, core::u32 slot ) -> core::u64 {
        return ( static_cast<core::u64>( resolution ) << kSlotBits ) | slot;
    }

    auto ReflectionCaptureViews::Contains( rhi::RenderResolution resolution, core::u32 slot ) const -> bool {
        return mViews.contains( GetKey( resolution, slot ) );
    }

    auto ReflectionCaptureViews::Acquire( rhi::RenderResolution resolution, core::u32 slot ) -> ISceneRenderer * {
        const auto found{ mViews.find( GetKey( resolution, slot ) ) };

        if ( found == mViews.end() ) {
            return nullptr;
        }

        auto &entry{ found->second };
        const auto frame{ RenderSystem::Get().GetFrameIndex() };

        if ( entry.mRendered && entry.mFrame == frame ) {
            return nullptr;
        }

        entry.mFrame = frame;
        entry.mRendered = true;
        return entry.mView.get();
    }

    auto ReflectionCaptureViews::Add( rhi::RenderResolution resolution, core::u32 slot, eastl::unique_ptr<ISceneRenderer> view ) -> void {
        auto &entry{ mViews[GetKey( resolution, slot )] };

        if ( entry.mView ) {
            entry.mView->Shutdown();
        }

        entry = Entry{ .mView = eastl::move( view ), .mFrame = 0, .mRendered = false };
    }

    auto ReflectionCaptureViews::Shutdown() -> void {
        for ( auto &[key, entry]: mViews ) {
            if ( entry.mView ) {
                entry.mView->Shutdown();
            }
        }

        mViews.clear();
    }
}// namespace mikoto::renderer
