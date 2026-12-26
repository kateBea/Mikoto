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


#ifndef MIKOTO_SEQUENCER_SEQUENCE_OVERLAY_HH
#define MIKOTO_SEQUENCER_SEQUENCE_OVERLAY_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Ui/UiDocument.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::sequencer {

    /** What sequences put over the picture. */
    struct SequenceScreen {
        /** A color, and the share of the picture it covers. */
        core::float4 mFade{ 0.0f };
        eastl::string mSubtitle{};
        core::f32 mSubtitleOpacity{};

        MKT_NODISCARD auto operator==( const SequenceScreen & ) const -> bool = default;
    };

    /** Draws the fades and subtitles of a world's sequences, as a document over its game's own. */
    class SequenceOverlay final : public core::INonCopyable {
    public:
        SequenceOverlay() = default;

        auto Show( scene::World &world, const SequenceScreen &screen ) -> void;
        auto Close() -> void;

        ~SequenceOverlay();

    private:
        eastl::optional<ui::UiDocumentId> mDocument{};
        SequenceScreen mShown{};
    };

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_SEQUENCE_OVERLAY_HH
