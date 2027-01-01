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

#ifndef MIKOTO_PROJECT_EXPORT_SETTINGS_HH
#define MIKOTO_PROJECT_EXPORT_SETTINGS_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/TextureEncoder.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

namespace mikoto::project {

    /** The systems a game can be exported for. */
    enum class ExportSystem : core::u8 {
        eWindows,
        eLinux,
        eAndroid,
        eCount,
    };

    inline constexpr core::u32 kExportSystemCount{ static_cast<core::u32>( ExportSystem::eCount ) };

    /** What the exported program does when it is opened. */
    enum class ExportKind : core::u8 {
        eGame,
        eServer, /**< for others, without a window */
        eHost,   /**< a game that others can join */
        eCount,
    };

    /** How a phone is held for a game. */
    enum class ExportOrientation : core::u8 {
        eLandscape,
        ePortrait,
        eBoth,
        eCount,
    };

    /** How a project becomes a game that others can start. Saved with the project once something in it was changed. */
    struct ExportSettings {
        eastl::string mName{}; /**< empty for the project's */
        eastl::string mVersion{ "0.1.0" };
        filesystem::Path mIcon{};       /**< a picture; empty for none */
        filesystem::Path mFirstScene{}; /**< empty for the one the project opens with */

        ExportKind mKind{ ExportKind::eGame };
        asset::EncodeQuality mTextureQuality{ asset::EncodeQuality::eBest };

        bool mIsForWindows{ true };
        bool mIsForLinux{};
        bool mIsForAndroid{};

        // For phones alone.
        eastl::string mAndroidId{}; /**< "com.studio.game", which they know it by; empty for one made from the name */
        ExportOrientation mOrientation{ ExportOrientation::eLandscape };
        filesystem::Path mAndroidKey{}; /**< the keystore it is signed with; empty for a key that is only for trying it out */

        filesystem::Path mFolder{}; /**< empty for `Builds` beside the project's folder */
        bool mIsPacked{ true };     /**< into one file for each system, beside the folder */

        /** Scenes that stay at home. */
        eastl::vector<filesystem::Path> mLeftOut{};

        /** Phones run no servers. */
        MKT_NODISCARD auto IsFor( ExportSystem system ) const -> bool;
        auto SetFor( ExportSystem system, bool isWanted ) -> void;

        /** Writes what differs from a new project's. Files in the project's folder are named from there. */
        auto Serialize( yaml::Emitter &out, const std::filesystem::path &folder ) const -> void;
        MKT_NODISCARD static auto Deserialize( const yaml::Node &node, const std::filesystem::path &folder ) -> ExportSettings;

        auto operator==( const ExportSettings & ) const -> bool = default;
    };

    /** "windows", "linux" and "android", as on the command line and in the names of the files. */
    MKT_NODISCARD auto GetExportSystemName( ExportSystem system ) -> core::cstr;
    /** "Windows", "Linux" and "Android". */
    MKT_NODISCARD auto GetExportSystemTitle( ExportSystem system ) -> core::cstr;
    /** The one this program runs on. */
    MKT_NODISCARD auto GetHostSystem() -> ExportSystem;

    /** "Landscape", "Portrait" and "Both", as in files. */
    MKT_NODISCARD auto GetOrientationName( ExportOrientation orientation ) -> core::cstr;
    /** Landscape for any other text. */
    MKT_NODISCARD auto ReadOrientation( eastl::string_view name ) -> ExportOrientation;

    /** Whether phones take it: two or more words of letters, digits and underscores with points between them, each starting with a letter. */
    MKT_NODISCARD auto IsAndroidId( eastl::string_view id ) -> bool;
    /** "com.mikoto.onikiri" for "Onikiri". */
    MKT_NODISCARD auto MakeAndroidId( eastl::string_view name ) -> eastl::string;

    /** A name without what file names can't have, such as "Onikiri" for "Oni: kiri?". Never empty. */
    MKT_NODISCARD auto MakeProgramName( eastl::string_view name ) -> eastl::string;
}// namespace mikoto::project

#endif// MIKOTO_PROJECT_EXPORT_SETTINGS_HH
