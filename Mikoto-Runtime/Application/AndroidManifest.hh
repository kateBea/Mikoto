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

#ifndef MIKOTO_RUNTIME_ANDROID_MANIFEST_HH
#define MIKOTO_RUNTIME_ANDROID_MANIFEST_HH

#include <vector>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/AndroidPackage.hh>

namespace mikoto::runtime {

    /** The name of the icon in the package. */
    inline constexpr const char *kAndroidIconFile{ "res/icon.png" };

    /** AndroidManifest.xml in the binary form that phones read. */
    MKT_NODISCARD auto MakeAndroidManifest( const AndroidApp &app ) -> std::vector<core::ubyte>;

    /** resources.arsc: a list with one thing in it, the icon. */
    MKT_NODISCARD auto MakeAndroidResources( const AndroidApp &app ) -> std::vector<core::ubyte>;
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_ANDROID_MANIFEST_HH
