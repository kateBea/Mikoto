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

#include <fstream>
#include <iterator>

#include <openssl/evp.h>
#include <openssl/pkcs12.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Application/AndroidKey.hh>

namespace mikoto::runtime {

    namespace fs = std::filesystem;
    using namespace core;

    // The password and the names that Android Studio gives its own key for tests, too.
    static constexpr cstr kTestKeyFile{ "android-test-key.p12" };
    static constexpr cstr kTestPassword{ "android" };
    static constexpr cstr kTestName{ "Mikoto test key" };
    static constexpr int kKeyBits{ 2048 };
    static constexpr int kValidDays{ 30 * 365 };

    using CertificatePointer = std::unique_ptr<X509, decltype( &X509_free )>;
    using StorePointer = std::unique_ptr<PKCS12, decltype( &PKCS12_free )>;
    using SignerPointer = std::unique_ptr<EVP_MD_CTX, decltype( &EVP_MD_CTX_free )>;

    // OpenSSL writes as often as it is asked: once for the size, and once for the bytes.
    template<typename Value, typename Writer>
    static auto ToDer( Value *value, const Writer write ) -> std::vector<ubyte> {
        const auto size{ write( value, nullptr ) };

        if ( size <= 0 ) {
            MKT_THROW_RUNTIME_ERROR( "The key for Android can't be read." );
        }

        std::vector<ubyte> bytes( static_cast<usize>( size ) );
        auto *place{ bytes.data() };
        write( value, &place );
        return bytes;
    }

    AndroidKey::AndroidKey( std::shared_ptr<EVP_PKEY> key, const X509 *certificate )
        : mKey{ std::move( key ) },
          mCertificate{ ToDer( certificate, &i2d_X509 ) },
          mPublicKey{ ToDer( mKey.get(), &i2d_PUBKEY ) } {
    }

    auto AndroidKey::Load( const fs::path &file, const std::string &password ) -> AndroidKey {
        std::ifstream stream{ file, std::ios::binary };
        const std::vector<char> bytes{ std::istreambuf_iterator<char>{ stream }, {} };
        const auto *start{ reinterpret_cast<const ubyte *>( bytes.data() ) };
        const StorePointer store{ d2i_PKCS12( nullptr, &start, static_cast<long>( bytes.size() ) ), &PKCS12_free };

        if ( !store ) {
            MKT_THROW_RUNTIME_ERROR( "The file isn't a keystore. Older ones of Java have a format of their own; its keytool turns them into PKCS 12." );
        }

        EVP_PKEY *key{};
        X509 *certificate{};

        if ( PKCS12_parse( store.get(), password.c_str(), &key, &certificate, nullptr ) != 1 ) {
            MKT_THROW_RUNTIME_ERROR( "The keystore can't be opened. Maybe the password is another one." );
        }

        const std::shared_ptr<EVP_PKEY> ownedKey{ key, &EVP_PKEY_free };
        const CertificatePointer ownedCertificate{ certificate, &X509_free };

        if ( !key || !certificate || ( !EVP_PKEY_is_a( key, "RSA" ) && !EVP_PKEY_is_a( key, "EC" ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "The keystore has no key that apps are signed with." );
        }

        return { ownedKey, certificate };
    }

    static auto MakeTestKey( const fs::path &file ) -> void {
        const std::shared_ptr<EVP_PKEY> key{ EVP_RSA_gen( kKeyBits ), &EVP_PKEY_free };
        const CertificatePointer certificate{ X509_new(), &X509_free };
        bool isMade{ key && certificate };

        if ( isMade ) {
            auto *name{ X509_get_subject_name( certificate.get() ) };
            isMade = X509_set_version( certificate.get(), X509_VERSION_3 ) == 1 && ASN1_INTEGER_set( X509_get_serialNumber( certificate.get() ), 1 ) == 1 &&
                     X509_gmtime_adj( X509_getm_notBefore( certificate.get() ), 0 ) && X509_time_adj_ex( X509_getm_notAfter( certificate.get() ), kValidDays, 0, nullptr ) &&
                     X509_NAME_add_entry_by_txt( name, "CN", MBSTRING_ASC, reinterpret_cast<const ubyte *>( kTestName ), -1, -1, 0 ) == 1 &&
                     X509_set_issuer_name( certificate.get(), name ) == 1 && X509_set_pubkey( certificate.get(), key.get() ) == 1 &&
                     X509_sign( certificate.get(), key.get(), EVP_sha256() ) > 0;
        }

        const StorePointer store{ isMade ? PKCS12_create( kTestPassword, kTestName, key.get(), certificate.get(), nullptr, 0, 0, 0, 0, 0 ) : nullptr, &PKCS12_free };

        if ( !store ) {
            MKT_THROW_RUNTIME_ERROR( "The key for trying out games on phones can't be made." );
        }

        const auto bytes{ ToDer( store.get(), &i2d_PKCS12 ) };
        fs::create_directories( file.parent_path() );
        std::ofstream stream{ file, std::ios::binary };
        stream.write( reinterpret_cast<const char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );
        stream.close();

        if ( !stream ) {
            MKT_THROW_RUNTIME_ERROR( "The key for trying out games on phones can't be saved." );
        }
    }

    auto AndroidKey::GetTestKey( const fs::path &folder ) -> AndroidKey {
        const auto file{ folder / kTestKeyFile };

        if ( !fs::exists( file ) ) {
            MakeTestKey( file );
        }

        return Load( file, kTestPassword );
    }

    auto AndroidKey::Sign( const std::span<const ubyte> data ) const -> std::vector<ubyte> {
        const SignerPointer signer{ EVP_MD_CTX_new(), &EVP_MD_CTX_free };
        usize size{};
        std::vector<ubyte> signature{};

        if ( signer && EVP_DigestSignInit( signer.get(), nullptr, EVP_sha256(), nullptr, mKey.get() ) == 1 &&
             EVP_DigestSign( signer.get(), nullptr, &size, data.data(), data.size() ) == 1 ) {
            signature.resize( size );

            if ( EVP_DigestSign( signer.get(), signature.data(), &size, data.data(), data.size() ) == 1 ) {
                signature.resize( size );
                return signature;
            }
        }

        MKT_THROW_RUNTIME_ERROR( "The app can't be signed with this key." );
    }

    auto AndroidKey::IsRsa() const -> bool {
        return EVP_PKEY_is_a( mKey.get(), "RSA" ) == 1;
    }

    auto AndroidKey::GetCertificate() const -> const std::vector<ubyte> & {
        return mCertificate;
    }

    auto AndroidKey::GetPublicKey() const -> const std::vector<ubyte> & {
        return mPublicKey;
    }
}// namespace mikoto::runtime
