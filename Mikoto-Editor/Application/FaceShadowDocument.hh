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

#ifndef MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_DOCUMENT_HH
#define MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_DOCUMENT_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Application/FaceShadowMap.hh>
#include <Application/FaceShadowModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** A face shadow map in the painter, with the character it is for. */
    class FaceShadowDocument final {
    public:
        // [Constants]
        static constexpr eastl::array<core::u32, 3> kSizes{ 512, 1024, 2048 };
        static constexpr eastl::array<core::u32, 3> kAngleCounts{ 5, 8, 12 };
        static constexpr core::u32 kStandardSize{ 1024 };
        static constexpr core::u32 kStandardAngles{ 8 };

        // [Types]
        /** What undo goes back to. */
        struct State {
            core::u32 mSize{};
            eastl::vector<core::ubyte> mMap{};

            MKT_NODISCARD friend auto operator==( const State &, const State & ) -> bool = default;
        };

    public:
        /** Lit like a ball. Takes a moment. */
        explicit FaceShadowDocument( FaceShadowModel model );

        /**
         * Reads a map made elsewhere or here, with the angles there are now. A map that knows one side only is turned
         * around where its light stands at the other one.
         * @param hasBothSides Red and green hold the two sides, as Save writes them.
         * @throws core::RuntimeException If it can't be read.
         */
        auto Open( const filesystem::Path &path, bool hasBothSides ) -> void;

        /**
         * Reads a folder with one black and white picture for each angle, in the order of their names, for a light at the right.
         * @throws core::RuntimeException If there are too few, too many or unreadable ones.
         */
        auto OpenPictures( const filesystem::Path &folder ) -> void;

        /** Writes both sides into a PNG file. @throws core::RuntimeException If it can't be written. */
        auto Save( const filesystem::Path &path ) const -> void;

        auto SetSize( core::u32 size ) -> void;
        auto SetAngles( core::u32 angles ) -> void;
        auto SetHasOwnSides( bool value ) -> void;

        auto CopyToNext( FaceLightSide side, core::u32 angle ) -> void;
        auto ResetToBall( FaceLightSide side, core::u32 angle ) -> void;

        /** @param isPainted Called for each texel, from several threads. */
        template<typename Select>
        auto Paint( const FaceShadowMap::Stroke &stroke, Select &&isPainted ) -> void {
            mMap.Paint( stroke, mTexels, isPainted );
            MarkChanged();
        }

        auto Restore( const State &state ) -> void;
        MKT_NODISCARD auto Capture() const -> State;

        MKT_NODISCARD auto GetModel() const -> const FaceShadowModel &;
        MKT_NODISCARD auto GetTexels() const -> const FaceTexels &;
        MKT_NODISCARD auto GetMap() const -> const FaceShadowMap &;

        /** The finished map of a side, made when it is first asked for after a change. */
        MKT_NODISCARD auto GetValues( FaceLightSide side ) const -> const eastl::vector<core::f32> &;

        /** Counts changes. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

    private:
        // [Internal usage]
        auto MarkChanged() -> void;

        /** The side that the counts of @p side are kept for: the right one for both if the map is mirrored. */
        MKT_NODISCARD auto GetKeptSide( FaceLightSide side ) const -> FaceLightSide;

    private:
        FaceShadowModel mModel{};
        FaceTexels mTexels{};
        FaceShadowMap mMap{};
        core::u64 mRevision{ 1 };

        // Made from the map as it was at a revision.
        mutable eastl::array<eastl::vector<core::f32>, kFaceLightSides> mValues{};
        mutable eastl::array<core::u64, kFaceLightSides> mValueRevisions{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_FACE_SHADOW_DOCUMENT_HH
