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

#ifndef MIKOTO_SCENE_COMPONENTS_SCREEN_CONTENT_HH
#define MIKOTO_SCENE_COMPONENTS_SCREEN_CONTENT_HH

#include <EASTL/optional.h>

#include <entt/entt.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/VideoMaterial.hh>

#include <MediaPlayer/Video/ScreenPicture.hh>

namespace mikoto::scene {

    /** The video material a screen uses: a material file, the built-in default without one, or this
     * screen's own copy that scripts change at runtime. */
    class ScreenMaterial {
    public:
        /** Loads @p asset when it is another file than before; that drops the screen's own copy. */
        auto Follow( const filesystem::Path &asset ) -> void;

        auto ClearOverride() -> void;

        /** This screen's own copy of the settings, made on first use. Not saved. */
        MKT_NODISCARD auto Edit() -> material::VideoMaterialDescription &;

        /** The settings in use, with the material file's graph applied. */
        MKT_NODISCARD auto GetSettings() const -> const material::VideoMaterialDescription &;

        /** The loaded material file, shared by every screen using it; editing it changes them all. */
        MKT_NODISCARD auto GetResource() const -> material::VideoMaterialHandle;

    private:
        eastl::optional<material::VideoMaterialDescription> mOverride{};

        // The material file in use, loaded through the registry and shared like any material.
        asset::AssetHandle<asset::Material> mRequest{};
        material::VideoMaterialHandle mResource{};
        filesystem::Path mAsset{};
    };

    /** What a screen shows on top of its surface material. */
    struct ScreenContent {
        mediaplayer::ScreenPictureHandle mPicture{};
        material::VideoMaterialDescription mMaterial{};

        /** 0 shows the off state, 1 the picture. */
        core::f32 mFade{ 1.0f };
    };

    /** What an actor's screen shows: a camera's view ( TextureCapture ), or else a video ( VideoScreen ). */
    MKT_NODISCARD auto FindScreenContent( const entt::registry &registry, entt::entity entity ) -> eastl::optional<ScreenContent>;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SCREEN_CONTENT_HH
