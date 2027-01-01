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

#ifndef MIKOTO_RUNTIME_ANDROID_KEY_HH
#define MIKOTO_RUNTIME_ANDROID_KEY_HH

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <openssl/types.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::runtime {

    /**
     * What an app for Android is signed with. Phones take a new version of an app only if the same key signed it, so
     * whoever loses the key of a game can't update it anymore.
     */
    class AndroidKey final {
    public:
        /**
         * Reads a keystore, as Android Studio makes them ( PKCS 12: .jks, .keystore, .p12 ).
         * Throws if the password is wrong or there is no key in it.
         */
        MKT_NODISCARD static auto Load( const std::filesystem::path &file, const std::string &password ) -> AndroidKey;

        /** The key for trying games out on phones, which is made the first time. Shops don't take games signed with it. */
        MKT_NODISCARD static auto GetTestKey( const std::filesystem::path &folder ) -> AndroidKey;

        /** With SHA-256. */
        MKT_NODISCARD auto Sign( std::span<const core::ubyte> data ) const -> std::vector<core::ubyte>;

        MKT_NODISCARD auto IsRsa() const -> bool;
        /** Of X.509, as DER. */
        MKT_NODISCARD auto GetCertificate() const -> const std::vector<core::ubyte> &;
        /** As a SubjectPublicKeyInfo in DER. */
        MKT_NODISCARD auto GetPublicKey() const -> const std::vector<core::ubyte> &;

    private:
        AndroidKey( std::shared_ptr<EVP_PKEY> key, const X509 *certificate );

    private:
        std::shared_ptr<EVP_PKEY> mKey{};
        std::vector<core::ubyte> mCertificate{};
        std::vector<core::ubyte> mPublicKey{};
    };
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_ANDROID_KEY_HH
