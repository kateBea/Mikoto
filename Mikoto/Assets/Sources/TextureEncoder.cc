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

#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>

#include <EASTL/array.h>

#include <basisu_bc7e_scalar.h>
#include <rgbcx.h>

#define BCDEC_IMPLEMENTATION
#define BCDEC_STATIC
#include <bcdec.h>

#if MIKOTO_ENABLE_ISPC
#include <ispc_texcomp.h>
#endif

#if MIKOTO_ENABLE_ASTC
#include <astcenc.h>
#endif

#include <Core/Exception.hh>

#include <Assets/TextureEncoder.hh>

namespace mikoto::asset {
    using namespace mikoto::core;

    static constexpr usize kBlockTexels{ 16 };
    static constexpr usize kTexelBytes{ 4 };
    static constexpr usize kBlockPixelBytes{ kBlockTexels * kTexelBytes };
    static constexpr usize kBlockRowBytes{ 4 * kTexelBytes };
    static constexpr usize kWideBlockBytes{ 16 };
    static constexpr usize kNarrowBlockBytes{ 8 };

    // Copies one block out of a run: its four rows lie a whole run apart.
    static auto LoadBlock( const BlockRun &run, const usize index, ubyte *pixels ) -> void {
        const usize rowBytes{ run.mPixels.size() / 4 };

        for ( usize row{}; row < 4; ++row ) {
            std::memcpy( pixels + row * kBlockRowBytes, run.mPixels.data() + row * rowBytes + index * kBlockRowBytes, kBlockRowBytes );
        }
    }

    static auto IsOpaque( const ubyte *pixels ) -> bool {
        for ( usize texel{}; texel < kBlockTexels; ++texel ) {
            if ( pixels[texel * kTexelBytes + 3] != 0xFF ) {
                return false;
            }
        }

        return true;
    }

    // BC7's mode 6 stores seven bits per channel and one shared by all four, so 255 alpha comes back
    // as 254 whenever the colour wants that bit clear. A wall must not turn see-through for it: opaque
    // blocks get full alpha, at the price of one step in colour.
    //
    // https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc7-format-mode-reference#mode-6
    static auto KeepOpaque( ubyte *block ) -> void {
        constexpr ubyte kModeMask{ 0x7F };
        constexpr ubyte kModeSix{ 0x40 };
        constexpr u64 kAlphaAndFirstBit{ ~0ull << 49 };
        constexpr u64 kSecondBit{ 1 };

        if ( ( block[0] & kModeMask ) != kModeSix ) {
            return;
        }

        eastl::array<u64, 2> bits{};
        std::memcpy( bits.data(), block, sizeof( bits ) );
        bits[0] |= kAlphaAndFirstBit;
        bits[1] |= kSecondBit;
        std::memcpy( block, bits.data(), sizeof( bits ) );
    }

    static auto KeepOpaqueBlocks( const BlockRun &run ) -> void {
        for ( usize index{}; index < run.mBlocks.size() / kWideBlockBytes; ++index ) {
            ubyte pixels[kBlockPixelBytes];
            LoadBlock( run, index, pixels );

            if ( IsOpaque( pixels ) ) {
                KeepOpaque( run.mBlocks.data() + index * kWideBlockBytes );
            }
        }
    }

#if MIKOTO_ENABLE_ISPC
    /** Intel's ISPC texture compressor: colour and light, on the widest vectors the processor has. */
    class IspcTextureEncoder final : public ITextureEncoder {
    public:
        auto Encode( const BlockRun &run ) const -> void override {
            const bool isLight{ run.mFormat == ImageFormat::eCompressed_BC6 };
            const auto blocks{ static_cast<i32>( run.mBlocks.size() / kWideBlockBytes ) };
            const rgba_surface surface{
                .ptr = const_cast<ubyte *>( run.mPixels.data() ),
                .width = blocks * 4,
                .height = 4,
                .stride = static_cast<i32>( run.mPixels.size() / 4 ),
            };

            if ( isLight ) {
                auto settings{ GetLightSettings( run.mQuality ) };
                CompressBlocksBC6H( &surface, run.mBlocks.data(), &settings );
                return;
            }

            auto settings{ GetColorSettings( run.mQuality ) };
            CompressBlocksBC7( &surface, run.mBlocks.data(), &settings );
            KeepOpaqueBlocks( run );
        }

        MKT_NODISCARD auto GetName() const -> eastl::string_view override {
            return "Intel ISPC";
        }

        MKT_NODISCARD auto Supports( const ImageFormat format ) const -> bool override {
            return format == ImageFormat::eCompressed_BC6 || format == ImageFormat::eCompressed_BC7;
        }

    private:
        // [Internal usage]
        MKT_NODISCARD static auto GetColorSettings( const EncodeQuality quality ) -> bc7_enc_settings {
            bc7_enc_settings settings{};

            switch ( quality ) {
                case EncodeQuality::ePreview:
                    GetProfile_alpha_ultrafast( &settings );
                    break;
                case EncodeQuality::eBalanced:
                    GetProfile_alpha_fast( &settings );
                    break;
                case EncodeQuality::eBest:
                    GetProfile_alpha_basic( &settings );
                    break;
            }

            return settings;
        }

        MKT_NODISCARD static auto GetLightSettings( const EncodeQuality quality ) -> bc6h_enc_settings {
            bc6h_enc_settings settings{};

            switch ( quality ) {
                case EncodeQuality::ePreview:
                    GetProfile_bc6h_veryfast( &settings );
                    break;
                case EncodeQuality::eBalanced:
                    GetProfile_bc6h_fast( &settings );
                    break;
                case EncodeQuality::eBest:
                    GetProfile_bc6h_basic( &settings );
                    break;
            }

            return settings;
        }
    };
#endif

#if MIKOTO_ENABLE_ASTC
    /** Arm's astcenc: ASTC in blocks of 4 by 4, for phones. */
    class PhoneEncoder final : public ITextureEncoder {
    public:
        auto Encode( const BlockRun &run ) const -> void override {
            // It allocates a lot and remembers nothing, so each thread keeps its own for every quality.
            static thread_local eastl::array<Context, 3> contexts{};
            auto &context{ contexts[static_cast<usize>( run.mQuality )] };

            if ( !context ) {
                context = MakeContext( run.mQuality );
            }

            void *slice{ const_cast<ubyte *>( run.mPixels.data() ) };
            astcenc_image image{
                .dim_x = static_cast<unsigned int>( run.mBlocks.size() / kWideBlockBytes * 4 ),
                .dim_y = 4,
                .dim_z = 1,
                .data_type = ASTCENC_TYPE_U8,
                .data = &slice,
            };
            static constexpr astcenc_swizzle kAsIs{ ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
            Check( astcenc_compress_image( context.get(), &image, &kAsIs, run.mBlocks.data(), run.mBlocks.size(), 0 ) );
            Check( astcenc_compress_reset( context.get() ) );
        }

        MKT_NODISCARD auto GetName() const -> eastl::string_view override {
            return "astcenc";
        }

        MKT_NODISCARD auto Supports( const ImageFormat format ) const -> bool override {
            return format == ImageFormat::eCompressed_ASTC;
        }

    private:
        // [Internal usage]
        struct ContextDeleter {
            auto operator()( astcenc_context *context ) const -> void { astcenc_context_free( context ); }
        };
        using Context = std::unique_ptr<astcenc_context, ContextDeleter>;

        static auto Check( const astcenc_error error ) -> void {
            if ( error != ASTCENC_SUCCESS ) {
                MKT_THROW_RUNTIME_ERROR( astcenc_get_error_string( error ) );
            }
        }

        MKT_NODISCARD static auto MakeContext( const EncodeQuality quality ) -> Context {
            const eastl::array<f32, 3> efforts{ ASTCENC_PRE_FASTEST, ASTCENC_PRE_MEDIUM, ASTCENC_PRE_THOROUGH };
            static constexpr unsigned int kThreads{ 1 };
            astcenc_config config{};
            astcenc_context *context{};
            Check( astcenc_config_init( ASTCENC_PRF_LDR, 4, 4, 1, efforts[static_cast<usize>( quality )], ASTCENC_FLG_SELF_DECOMPRESS_ONLY, &config ) );
            Check( astcenc_context_alloc( &config, kThreads, &context, nullptr ) );
            return Context{ context };
        }
    };
#endif

    /** bc7e in plain C++: colour, for builds without ISPC. */
    class PortableColorEncoder final : public ITextureEncoder {
    public:
        PortableColorEncoder() {
            bc7e_scalar::bc7e_compress_block_init();
        }

        auto Encode( const BlockRun &run ) const -> void override {
            bc7e_scalar::bc7e_compress_block_params settings{};

            switch ( run.mQuality ) {
                case EncodeQuality::ePreview:
                    bc7e_scalar::bc7e_compress_block_params_init_ultrafast( &settings, false );
                    break;
                case EncodeQuality::eBalanced:
                    bc7e_scalar::bc7e_compress_block_params_init_fast( &settings, false );
                    break;
                case EncodeQuality::eBest:
                    bc7e_scalar::bc7e_compress_block_params_init_basic( &settings, false );
                    break;
            }

            for ( usize index{}; index < run.mBlocks.size() / kWideBlockBytes; ++index ) {
                alignas( u32 ) ubyte pixels[kBlockPixelBytes];
                eastl::array<u64, 2> block{};
                LoadBlock( run, index, pixels );
                bc7e_scalar::bc7e_compress_blocks( 1, block.data(), reinterpret_cast<const u32 *>( pixels ), &settings );
                std::memcpy( run.mBlocks.data() + index * kWideBlockBytes, block.data(), kWideBlockBytes );
            }

            KeepOpaqueBlocks( run );
        }

        MKT_NODISCARD auto GetName() const -> eastl::string_view override {
            return "bc7e";
        }

        MKT_NODISCARD auto Supports( const ImageFormat format ) const -> bool override {
            return format == ImageFormat::eCompressed_BC7;
        }
    };

    /** rgbcx: one channel ( BC4 ) and two ( BC5 ). */
    class ChannelEncoder final : public ITextureEncoder {
    public:
        ChannelEncoder() {
            rgbcx::init();
        }

        auto Encode( const BlockRun &run ) const -> void override {
            const bool isBest{ run.mQuality == EncodeQuality::eBest };
            const bool hasTwoChannels{ run.mFormat == ImageFormat::eCompressed_BC5 };
            const usize blockBytes{ hasTwoChannels ? kWideBlockBytes : kNarrowBlockBytes };

            for ( usize index{}; index < run.mBlocks.size() / blockBytes; ++index ) {
                ubyte pixels[kBlockPixelBytes];
                auto *block{ run.mBlocks.data() + index * blockBytes };
                LoadBlock( run, index, pixels );

                if ( hasTwoChannels ) {
                    isBest ? rgbcx::encode_bc5_hq( block, pixels ) : rgbcx::encode_bc5( block, pixels );
                }
                else if ( isBest ) {
                    rgbcx::encode_bc4_hq( block, pixels );
                }
                else {
                    rgbcx::encode_bc4( block, pixels );
                }
            }
        }

        MKT_NODISCARD auto GetName() const -> eastl::string_view override {
            return "rgbcx";
        }

        MKT_NODISCARD auto Supports( const ImageFormat format ) const -> bool override {
            return format == ImageFormat::eCompressed_BC4 || format == ImageFormat::eCompressed_BC5;
        }
    };

    auto GetTextureEncoders() -> eastl::span<const ITextureEncoder *const> {
#if MIKOTO_ENABLE_ISPC
        static const IspcTextureEncoder ispc{};
#endif
#if MIKOTO_ENABLE_ASTC
        static const PhoneEncoder phones{};
#endif
        static const PortableColorEncoder portable{};
        static const ChannelEncoder channels{};
        static const eastl::array encoders{
#if MIKOTO_ENABLE_ISPC
            static_cast<const ITextureEncoder *>( &ispc ),
#endif
#if MIKOTO_ENABLE_ASTC
            static_cast<const ITextureEncoder *>( &phones ),
#endif
            static_cast<const ITextureEncoder *>( &portable ),
            static_cast<const ITextureEncoder *>( &channels ),
        };

        return { encoders.data(), encoders.size() };
    }

    auto FindTextureEncoder( const ImageFormat format ) -> const ITextureEncoder * {
        for ( const auto *encoder: GetTextureEncoders() ) {
            if ( encoder->Supports( format ) ) {
                return encoder;
            }
        }

        return nullptr;
    }

    auto DecodeBlock( const ImageFormat format, const ubyte *block, ubyte *pixels ) -> void {
        switch ( format ) {
            case ImageFormat::eCompressed_BC4: {
                ubyte red[kBlockTexels];
                bcdec_bc4( block, red, 4 );

                for ( usize texel{}; texel < kBlockTexels; ++texel ) {
                    const eastl::array<ubyte, kTexelBytes> value{ red[texel], red[texel], red[texel], 0xFF };
                    std::memcpy( pixels + texel * kTexelBytes, value.data(), kTexelBytes );
                }
                break;
            }
            case ImageFormat::eCompressed_BC5: {
                ubyte directions[kBlockTexels * 2];
                bcdec_bc5( block, directions, 8 );

                for ( usize texel{}; texel < kBlockTexels; ++texel ) {
                    const f32 x{ directions[texel * 2] / 127.5f - 1.0f };
                    const f32 y{ directions[texel * 2 + 1] / 127.5f - 1.0f };
                    const f32 z{ std::sqrt( std::fmax( 1.0f - x * x - y * y, 0.0f ) ) };
                    const eastl::array<ubyte, kTexelBytes> value{ directions[texel * 2], directions[texel * 2 + 1], static_cast<ubyte>( std::lround( ( z + 1.0f ) * 127.5f ) ), 0xFF };
                    std::memcpy( pixels + texel * kTexelBytes, value.data(), kTexelBytes );
                }
                break;
            }
            case ImageFormat::eCompressed_BC6: {
                eastl::array<f32, kBlockTexels * 3> light{};
                bcdec_bc6h_float( block, light.data(), 4 * 3, 0 );

                for ( usize texel{}; texel < kBlockTexels; ++texel ) {
                    const eastl::array<f32, 4> value{ light[texel * 3], light[texel * 3 + 1], light[texel * 3 + 2], 1.0f };
                    std::memcpy( pixels + texel * sizeof( value ), value.data(), sizeof( value ) );
                }
                break;
            }
            case ImageFormat::eCompressed_BC7:
                bcdec_bc7( block, pixels, static_cast<int>( kBlockRowBytes ) );
                break;
            default:
                MKT_THROW_INVALID_ARGUMENT( "Only BC4, BC5, BC6H and BC7 blocks can be read back." );
        }
    }
}
