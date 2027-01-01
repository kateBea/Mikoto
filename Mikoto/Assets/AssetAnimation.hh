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

#ifndef MIKOTO_ASSETS_ASSET_ANIMATION_HH
#define MIKOTO_ASSETS_ASSET_ANIMATION_HH

#include <Assets/AssetModel.hh>

namespace mikoto::asset {

    /** Which clip of which file to load. */
    struct AnimationLoadDescription {
        filesystem::Path mPath{};
        eastl::string mName{};
        core::u32 mRigIndex{};
        LoadPriority mPriority{ LoadPriority::eNormal };
    };

    /** Which part of a clip to import, and for which skeleton. */
    struct AnimationImportDescription {
        filesystem::Path mSource{};
        filesystem::Path mSkeletonModel{};

        eastl::string mName{};

        // What to take from the source.
        core::u32 mClipIndex{};
        core::u32 mRigIndex{};

        core::f32 mSampleRate{ 30.0f };
        core::f32 mStartTime{};
        core::f32 mEndTime{ -1.0f }; /**< Negative selects the source clip's end, in seconds. */
    };

    /** Immutable runtime clip. Saved .mktanim assets own their Ozz payload and
     * skeleton identity; loading them never imports or uploads a model.
     * Legacy model sub-assets retain their existing shared model ownership.
     */
    class Animation final : public core::ReferenceCounted<Animation> {
    public:
        using Description = AnimationLoadDescription;
        static constexpr AssetType kType{ AssetType::eAnimation };

    public:
        explicit Animation( const AnimationLoadDescription &description );
        Animation( ModelHandle model, const AnimationLoadDescription &description );
        Animation( ozz::unique_ptr<ozz::animation::Animation> data, const AnimationImportDescription &description, core::u64 skeletonSignature, core::u32 channels,
            eastl::vector<animation::ClipCurve> curves = {} );

        /** Saves source settings and the baked runtime clip in one asset file.
         * @param path Destination .mktanim file; source files are never modified.
         */
        auto Save( const filesystem::Path &path ) const -> void;

        /** Bakes the clip again for the skeleton that its own character has now, and saves its file. The
         * skeleton changes when the engine builds it in another way, or when the model is exported anew.
         * @return Whether the clip fits now. It needs the file that it was imported from.
         */
        auto Refit( const Model &model ) -> bool;

        /** Retrieves the immutable clip, retained by this asset.
         * @return Borrowed runtime animation, valid while this asset is retained.
         */
        MKT_NODISCARD auto GetResource() const -> const animation::SkinnedAnimation *;
        MKT_NODISCARD auto GetModel() const -> ModelHandle;
        MKT_NODISCARD auto GetImportDescription() const -> const AnimationImportDescription &;
        MKT_NODISCARD auto GetChannelCount() const -> core::u32;
        MKT_NODISCARD auto GetTrackCount() const -> core::u32;
        MKT_NODISCARD auto IsCompatible( const animation::Skeleton &skeleton ) const -> bool;
        MKT_NODISCARD auto GetResidentMemoryUsage() const -> AssetMemoryUsage;

        ~Animation() override;

    private:
        filesystem::Path mPath{}; /**< Only of a clip that was read from a file of its own. */
        ModelHandle mModel{};
        core::u32 mChannelCount{};
        core::u64 mSkeletonSignature{};

        AnimationImportDescription mImport{};

        // The owner comes first: the pointer is taken from it on construction.
        eastl::unique_ptr<animation::SkinnedAnimation> mOwnedResource{};
        const animation::SkinnedAnimation *mResource{};
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_ASSET_ANIMATION_HH
