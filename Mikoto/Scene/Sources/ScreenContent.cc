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

#include <Logging/Logger.hh>

#include <Scene/Components/ScreenContent.hh>
#include <Scene/Components/TextureCapture.hh>
#include <Scene/Components/VideoScreen.hh>

namespace mikoto::scene {

    // =================================================
    // ScreenMaterial
    // =================================================

    auto ScreenMaterial::Follow( const filesystem::Path &asset ) -> void {
        if ( mAsset == asset ) {
            return;
        }

        mAsset = asset;
        mRequest = {};
        mResource = {};
        mOverride.reset();

        if ( mAsset.IsEmpty() ) {
            return;
        }

        mRequest = asset::AssetRegistryService::Get()->LoadNow<asset::Material>( mAsset );
        const auto resource{ mRequest.GetResource() };

        if ( dynamic_cast<const material::VideoMaterial *>( resource.GetPtr() ) ) {
            mResource = resource.As<material::VideoMaterial>();
        }
        else {
            MKT_CORE_LOGGER_WARN( "'{}' is not a video material; the screen uses the default.", mAsset.GetC_Str() );
        }
    }

    auto ScreenMaterial::ClearOverride() -> void {
        mOverride.reset();
    }

    auto ScreenMaterial::Edit() -> material::VideoMaterialDescription & {
        if ( !mOverride ) {
            mOverride = GetSettings();
        }

        return *mOverride;
    }

    auto ScreenMaterial::GetSettings() const -> const material::VideoMaterialDescription & {
        static const material::VideoMaterialDescription kDefault{};

        if ( mOverride ) {
            return *mOverride;
        }

        return mResource ? mResource->GetSettings() : kDefault;
    }

    auto ScreenMaterial::GetResource() const -> material::VideoMaterialHandle {
        return mResource;
    }

    // =================================================
    // ScreenContent
    // =================================================

    auto FindScreenContent( const entt::registry &registry, const entt::entity entity ) -> eastl::optional<ScreenContent> {
        if ( const auto *capture{ registry.try_get<TextureCapture>( entity ) } ) {
            return ScreenContent{
                .mPicture = capture->GetPicture(),
                .mMaterial = capture->GetMaterial().GetSettings(),
            };
        }

        const auto *video{ registry.try_get<VideoScreen>( entity ) };

        if ( video && video->GetPlayer() ) {
            return ScreenContent{
                .mPicture = video->GetPlayer()->GetPicture(),
                .mMaterial = video->GetMaterial().GetSettings(),
                .mFade = video->GetFade(),
            };
        }

        return eastl::nullopt;
    }
}// namespace mikoto::scene
