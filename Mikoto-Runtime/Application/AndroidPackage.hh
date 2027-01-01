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

#ifndef MIKOTO_RUNTIME_ANDROID_PACKAGE_HH
#define MIKOTO_RUNTIME_ANDROID_PACKAGE_HH

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Project/ExportSettings.hh>

#include <Application/AndroidKey.hh>

namespace mikoto::runtime {

    /** What Android wants to know about a game. */
    struct AndroidApp {
        std::string mId{};      /**< "com.studio.game": what the phone tells apps apart by */
        std::string mName{};    /**< below its icon */
        std::string mVersion{}; /**< as people read it */
        core::u32 mVersionCode{ 1 }; /**< phones only take a higher one over this */
        project::ExportOrientation mOrientation{ project::ExportOrientation::eLandscape };
        std::vector<core::ubyte> mIcon{}; /**< a PNG file; empty for the one of the system */
    };

    /** A file in the package. */
    struct AndroidPackageFile {
        std::string mName{}; /**< such as "lib/arm64-v8a/libmain.so" */
        std::filesystem::path mFile{};
    };

    /** Hears how many bytes are written. */
    using AndroidPackageProgress = std::function<void( core::u64 bytes )>;

    /**
     * Writes an app that phones install ( .apk ), without any of Google's tools: the files, a manifest that starts SDL's
     * activity, and the signature.
     *
     * https://source.android.com/docs/security/features/apksigning/v2
     * https://android.googlesource.com/platform/frameworks/base/+/main/libs/androidfw/include/androidfw/ResourceTypes.h
     */
    auto WriteAndroidPackage( const AndroidApp &app, std::span<const AndroidPackageFile> files, const AndroidKey &key,
        const std::filesystem::path &package, const AndroidPackageProgress &progress = {} ) -> void;

    /** "1.2.3" as 1002003, so that a later version has the higher number. */
    MKT_NODISCARD auto MakeVersionCode( std::string_view version ) -> core::u32;
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_ANDROID_PACKAGE_HH
