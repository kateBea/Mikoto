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

#ifndef MIKOTO_EDITOR_APPLICATION_NOTIFICATIONS_HH
#define MIKOTO_EDITOR_APPLICATION_NOTIFICATIONS_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** Work that took this long is worth a notice when it ends: the user has gone on with something else. */
    inline constexpr core::f64 kNoticedSeconds{ 10.0 };

    /** How much a notice matters; it picks the icon and its color. */
    enum class NoticeLevel : core::u8 {
        eInfo,
        eSuccess,
        eWarning,
        eError,
        eCount,
    };

    /** Something that happened in the editor while the user was busy with something else. */
    struct Notice {
        eastl::string mKey{}; /**< a new notice takes the place of an older one with the same key */
        NoticeLevel mLevel{};
        eastl::string mTitle{};
        eastl::string mText{};
        bool mIsQuiet{}; /**< only listed: it neither shows in the corner nor lights the bell */
    };

    /** Something that is about to happen, with what the user can do about it. */
    struct NoticeCountdown {
        struct Choice {
            eastl::string mLabel{};
            eastl::function<void()> mAction{};
        };

        eastl::string mTitle{};
        eastl::string mText{};
        eastl::vector<Choice> mChoices{};
    };

    /** The bell of the status bar: the notices, how many of them are new, and the corner where new ones show up. Main thread only. */
    class Notifications final {
    public:
        auto Add( Notice notice ) -> void;

        /** Shows it over the notices in the corner until it is set to nothing. */
        auto SetCountdown( eastl::optional<NoticeCountdown> countdown ) -> void;

        /** The bell; a click opens the list above it. */
        auto DrawBell() -> void;

        /**
         * What is new, for a few seconds.
         * @param corner The lower right corner they stand on, on the screen.
         * @param showsNotices Off leaves only the countdown.
         */
        auto DrawCorner( const ImVec2 &corner, bool showsNotices ) -> void;

        MKT_NODISCARD auto GetUnreadCount() const -> core::usize;

        /** How much room the bell needs, with its count. */
        MKT_NODISCARD auto GetBellWidth() const -> core::f32;

    private:
        // [Internal types]
        struct Entry {
            Notice mNotice{};
            eastl::string mTime{};
            core::f64 mStart{}; /**< in ImGui's seconds */
            bool mIsRead{};
            bool mIsInCorner{};
        };

    private:
        // [Internal usage]
        auto DrawList() -> void;
        /** @return Whether its cross was pressed. */
        MKT_NODISCARD static auto DrawEntry( const Entry &entry ) -> bool;
        MKT_NODISCARD auto DrawCountdown( const ImVec2 &corner ) -> core::f32;

    private:
        eastl::vector<Entry> mEntries{};// the newest last
        eastl::optional<NoticeCountdown> mCountdown{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_NOTIFICATIONS_HH
