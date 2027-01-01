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

#include <cstring>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <glad/gl.h>

#include <glm/gtc/packing.hpp>

#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/OpenGL/OpenGLEsFunctions.hh>

namespace mikoto::renderer::opengl {

    // Extensions' functions that the loader doesn't know.
    using ElementsInstancedBase = void( GLAD_API_PTR * )( GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instances, GLint baseVertex, GLuint baseInstance );
    using ArraysInstancedBase = void( GLAD_API_PTR * )( GLenum mode, GLint first, GLsizei count, GLsizei instances, GLuint baseInstance );

    struct EsTexture {
        GLenum mTarget{};
        GLenum mInternal{};
        GLsizei mLayers{ 1 };
    };

    // What ES only says through what is bound. One context a process, and only its thread gets here.
    struct EsState {
        ankerl::unordered_dense::map<GLuint, EsTexture> mTextures{};

        GLuint mVertexArray{};
        GLuint mReadFramebuffer{};
        GLuint mDrawFramebuffer{};
        GLuint mScratchFramebuffer{};// for clearing and reading textures

        // Textures are changed on a unit that nothing draws with.
        GLenum mEditUnit{};
        GLint mColorAttachments{};

        bool mHasDepthClamp{};
        bool mHasTimers{};

        PFNGLBINDVERTEXARRAYPROC mBindVertexArray{};
        PFNGLBINDFRAMEBUFFERPROC mBindFramebuffer{};
        PFNGLDELETETEXTURESPROC mDeleteTextures{};
        PFNGLDELETEFRAMEBUFFERSPROC mDeleteFramebuffers{};
        PFNGLENABLEPROC mEnable{};
        PFNGLDISABLEPROC mDisable{};
        PFNGLPIXELSTOREIPROC mPixelStorei{};
        PFNGLGETINTEGERVPROC mGetIntegerv{};
        PFNGLGETQUERYIVPROC mGetQueryiv{};
        PFNGLSAMPLERPARAMETERFPROC mSamplerParameterf{};
        ElementsInstancedBase mDrawElementsBase{};
        ArraysInstancedBase mDrawArraysBase{};
    };

    static auto GetState() -> EsState & {
        static EsState state{};
        return state;
    }

    // [Framebuffers]

    static auto GLAD_API_PTR BindFramebuffer( const GLenum target, const GLuint framebuffer ) -> void {
        auto &state{ GetState() };

        if ( target != GL_READ_FRAMEBUFFER ) {
            state.mDrawFramebuffer = framebuffer;
        }

        if ( target != GL_DRAW_FRAMEBUFFER ) {
            state.mReadFramebuffer = framebuffer;
        }

        state.mBindFramebuffer( target, framebuffer );
    }

    // Binds a framebuffer for as long as it is changed.
    class BoundFramebuffer final {
    public:
        BoundFramebuffer( const GLenum target, const GLuint framebuffer )
            : mTarget{ target }, mPrevious{ target == GL_READ_FRAMEBUFFER ? GetState().mReadFramebuffer : GetState().mDrawFramebuffer }, mIsOther{ mPrevious != framebuffer } {
            if ( mIsOther ) {
                BindFramebuffer( target, framebuffer );
            }
        }

        BoundFramebuffer( const BoundFramebuffer & ) = delete;
        auto operator=( const BoundFramebuffer & ) -> BoundFramebuffer & = delete;

        ~BoundFramebuffer() {
            if ( mIsOther ) {
                BindFramebuffer( mTarget, mPrevious );
            }
        }

    private:
        GLenum mTarget{};
        GLuint mPrevious{};
        bool mIsOther{};
    };

    static auto GLAD_API_PTR DeleteFramebuffers( const GLsizei count, const GLuint *framebuffers ) -> void {
        auto &state{ GetState() };

        // Deleting what is bound binds the window.
        for ( GLsizei index{}; index < count; ++index ) {
            state.mDrawFramebuffer = state.mDrawFramebuffer == framebuffers[index] ? 0 : state.mDrawFramebuffer;
            state.mReadFramebuffer = state.mReadFramebuffer == framebuffers[index] ? 0 : state.mReadFramebuffer;
        }

        state.mDeleteFramebuffers( count, framebuffers );
    }

    static auto GLAD_API_PTR CreateFramebuffers( const GLsizei count, GLuint *framebuffers ) -> void {
        glGenFramebuffers( count, framebuffers );

        for ( GLsizei index{}; index < count; ++index ) {
            const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffers[index] };// it exists from now on
        }
    }

    static auto Attach( const GLenum target, const GLenum attachment, const GLuint texture, const GLint level ) -> void {
        // There are fewer places than on a desktop. Nothing is attached beyond them, so nothing has to be taken away.
        if ( texture == 0 ) {
            const bool isBeyond{ attachment >= GL_COLOR_ATTACHMENT0 + static_cast<GLenum>( GetState().mColorAttachments ) && attachment <= GL_COLOR_ATTACHMENT31 };

            if ( !isBeyond ) {
                glFramebufferTexture2D( target, attachment, GL_TEXTURE_2D, 0, 0 );
            }

            return;
        }

        glFramebufferTexture( target, attachment, texture, level );
    }

    static auto GLAD_API_PTR NamedFramebufferTexture( const GLuint framebuffer, const GLenum attachment, const GLuint texture, const GLint level ) -> void {
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };
        Attach( GL_DRAW_FRAMEBUFFER, attachment, texture, level );
    }

    static auto GLAD_API_PTR NamedFramebufferTextureLayer( const GLuint framebuffer, const GLenum attachment, const GLuint texture, const GLint level, const GLint layer ) -> void {
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };

        if ( GetState().mTextures[texture].mTarget == GL_TEXTURE_CUBE_MAP ) {
            glFramebufferTexture2D( GL_DRAW_FRAMEBUFFER, attachment, GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>( layer ), texture, level );
        }
        else {
            glFramebufferTextureLayer( GL_DRAW_FRAMEBUFFER, attachment, texture, level, layer );
        }
    }

    static auto GLAD_API_PTR NamedFramebufferDrawBuffers( const GLuint framebuffer, const GLsizei count, const GLenum *buffers ) -> void {
        constexpr GLenum kNone{ GL_NONE };
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };
        glDrawBuffers( eastl::max( count, 1 ), count > 0 ? buffers : &kNone );
    }

    static auto GLAD_API_PTR NamedFramebufferDrawBuffer( const GLuint framebuffer, const GLenum buffer ) -> void {
        NamedFramebufferDrawBuffers( framebuffer, 1, &buffer );
    }

    static auto GLAD_API_PTR DrawBuffer( const GLenum buffer ) -> void {
        glDrawBuffers( 1, &buffer );
    }

    static auto GLAD_API_PTR NamedFramebufferReadBuffer( const GLuint framebuffer, const GLenum buffer ) -> void {
        const BoundFramebuffer bound{ GL_READ_FRAMEBUFFER, framebuffer };
        glReadBuffer( buffer );
    }

    static auto GLAD_API_PTR CheckNamedFramebufferStatus( const GLuint framebuffer, const GLenum ) -> GLenum {
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };
        return glCheckFramebufferStatus( GL_DRAW_FRAMEBUFFER );
    }

    static auto GLAD_API_PTR ClearNamedFramebufferfv( const GLuint framebuffer, const GLenum buffer, const GLint index, const GLfloat *value ) -> void {
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };
        glClearBufferfv( buffer, index, value );
    }

    static auto GLAD_API_PTR ClearNamedFramebufferiv( const GLuint framebuffer, const GLenum buffer, const GLint index, const GLint *value ) -> void {
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };
        glClearBufferiv( buffer, index, value );
    }

    static auto GLAD_API_PTR ClearNamedFramebufferuiv( const GLuint framebuffer, const GLenum buffer, const GLint index, const GLuint *value ) -> void {
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };
        glClearBufferuiv( buffer, index, value );
    }

    static auto GLAD_API_PTR ClearNamedFramebufferfi( const GLuint framebuffer, const GLenum buffer, const GLint index, const GLfloat depth, const GLint stencil ) -> void {
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, framebuffer };
        glClearBufferfi( buffer, index, depth, stencil );
    }

    static auto GLAD_API_PTR BlitNamedFramebuffer( const GLuint source, const GLuint target, const GLint sourceX0, const GLint sourceY0, const GLint sourceX1, const GLint sourceY1,
        const GLint targetX0, const GLint targetY0, const GLint targetX1, const GLint targetY1, const GLbitfield mask, const GLenum filter ) -> void {
        const BoundFramebuffer from{ GL_READ_FRAMEBUFFER, source };
        const BoundFramebuffer to{ GL_DRAW_FRAMEBUFFER, target };
        glBlitFramebuffer( sourceX0, sourceY0, sourceX1, sourceY1, targetX0, targetY0, targetX1, targetY1, mask, filter );
    }

    // [Textures]

    // Binds a texture where nothing draws with it, and says by which target it is changed.
    static auto BindForEdit( const GLuint texture ) -> GLenum {
        auto &state{ GetState() };
        const auto target{ state.mTextures[texture].mTarget };
        glActiveTexture( state.mEditUnit );
        glBindTexture( target, texture );
        return target;
    }

    static auto GLAD_API_PTR CreateTextures( const GLenum target, const GLsizei count, GLuint *textures ) -> void {
        glGenTextures( count, textures );

        for ( GLsizei index{}; index < count; ++index ) {
            GetState().mTextures[textures[index]] = { .mTarget = target };
            ( void )BindForEdit( textures[index] );
        }
    }

    static auto GLAD_API_PTR DeleteTextures( const GLsizei count, const GLuint *textures ) -> void {
        for ( GLsizei index{}; index < count; ++index ) {
            GetState().mTextures.erase( textures[index] );
        }

        GetState().mDeleteTextures( count, textures );
    }

    static auto GLAD_API_PTR BindTextureUnit( const GLuint unit, const GLuint texture ) -> void {
        glActiveTexture( GL_TEXTURE0 + unit );
        glBindTexture( texture != 0 ? GetState().mTextures[texture].mTarget : GL_TEXTURE_2D, texture );
    }

    static auto Remember( const GLuint texture, const GLenum internal, const GLsizei layers ) -> void {
        auto &entry{ GetState().mTextures[texture] };
        entry.mInternal = internal;
        entry.mLayers = entry.mTarget == GL_TEXTURE_CUBE_MAP ? 6 : layers;
    }

    // Phones can't be sure to filter numbers of 32 bits. Half of that is enough for light, and it takes them as they are.
    MKT_NODISCARD static auto GetFilteredFormat( const GLenum internal ) -> GLenum {
        return internal == GL_RGBA32F ? GL_RGBA16F : internal;
    }

    static auto GLAD_API_PTR TextureStorage2D( const GLuint texture, const GLsizei levels, const GLenum internal, const GLsizei width, const GLsizei height ) -> void {
        glTexStorage2D( BindForEdit( texture ), levels, GetFilteredFormat( internal ), width, height );
        Remember( texture, internal, 1 );
    }

    static auto GLAD_API_PTR TextureStorage3D( const GLuint texture, const GLsizei levels, const GLenum internal, const GLsizei width, const GLsizei height, const GLsizei depth ) -> void {
        glTexStorage3D( BindForEdit( texture ), levels, GetFilteredFormat( internal ), width, height, depth );
        Remember( texture, internal, depth );
    }

    static auto GLAD_API_PTR TextureStorage2DMultisample( const GLuint texture, const GLsizei samples, const GLenum internal, const GLsizei width, const GLsizei height,
        const GLboolean isFixed ) -> void {
        glTexStorage2DMultisample( BindForEdit( texture ), samples, internal, width, height, isFixed );
        Remember( texture, internal, 1 );
    }

    static auto GLAD_API_PTR TextureStorage3DMultisample( const GLuint texture, const GLsizei samples, const GLenum internal, const GLsizei width, const GLsizei height, const GLsizei depth,
        const GLboolean isFixed ) -> void {
        glTexStorage3DMultisample( BindForEdit( texture ), samples, internal, width, height, depth, isFixed );
        Remember( texture, internal, depth );
    }

    static auto GLAD_API_PTR TextureParameteri( const GLuint texture, const GLenum name, const GLint value ) -> void {
        glTexParameteri( BindForEdit( texture ), name, value );
    }

    static auto GLAD_API_PTR GenerateTextureMipmap( const GLuint texture ) -> void {
        glGenerateMipmap( BindForEdit( texture ) );
    }

    static auto SwapRedAndBlue( eastl::span<core::ubyte> pixels ) -> void {
        constexpr core::usize kTexelBytes{ 4 };

        for ( core::usize texel{}; texel + kTexelBytes <= pixels.size(); texel += kTexelBytes ) {
            eastl::swap( pixels[texel], pixels[texel + 2] );
        }
    }

    // ES takes pictures with red first only. Those with blue first are turned on the way, from memory or from the bound buffer.
    class RedFirst final {
    public:
        RedFirst( GLenum &format, const void *&pixels, const GLsizei width, const GLsizei height, const GLsizei depth ) {
            if ( format != GL_BGRA ) {
                return;
            }

            constexpr core::usize kTexelBytes{ 4 };
            auto &state{ GetState() };
            GLint row{};
            state.mGetIntegerv( GL_UNPACK_ROW_LENGTH, &row );
            state.mGetIntegerv( GL_PIXEL_UNPACK_BUFFER_BINDING, &mBuffer );
            const auto bytes{ static_cast<core::usize>( row > 0 ? row : width ) * static_cast<core::usize>( height ) * static_cast<core::usize>( depth ) * kTexelBytes };
            mPixels.resize( bytes );

            if ( mBuffer != 0 ) {
                if ( const auto *mapped{ glMapBufferRange( GL_PIXEL_UNPACK_BUFFER, reinterpret_cast<GLintptr>( pixels ), static_cast<GLsizeiptr>( bytes ), GL_MAP_READ_BIT ) } ) {
                    std::memcpy( mPixels.data(), mapped, bytes );
                    glUnmapBuffer( GL_PIXEL_UNPACK_BUFFER );
                }

                glBindBuffer( GL_PIXEL_UNPACK_BUFFER, 0 );
            }
            else {
                std::memcpy( mPixels.data(), pixels, bytes );
            }

            SwapRedAndBlue( { mPixels.data(), mPixels.size() } );
            format = GL_RGBA;
            pixels = mPixels.data();
        }

        RedFirst( const RedFirst & ) = delete;
        auto operator=( const RedFirst & ) -> RedFirst & = delete;

        ~RedFirst() {
            if ( mBuffer != 0 ) {
                glBindBuffer( GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>( mBuffer ) );
            }
        }

    private:
        eastl::vector<core::ubyte> mPixels{};
        GLint mBuffer{};
    };

    static auto GLAD_API_PTR TextureSubImage2D( const GLuint texture, const GLint level, const GLint x, const GLint y, const GLsizei width, const GLsizei height, GLenum format, const GLenum type,
        const void *pixels ) -> void {
        const auto target{ BindForEdit( texture ) };
        const RedFirst turned{ format, pixels, width, height, 1 };
        glTexSubImage2D( target, level, x, y, width, height, format, type, pixels );
    }

    static auto GLAD_API_PTR TextureSubImage3D( const GLuint texture, const GLint level, const GLint x, const GLint y, const GLint z, const GLsizei width, const GLsizei height, const GLsizei depth,
        GLenum format, const GLenum type, const void *pixels ) -> void {
        const auto target{ BindForEdit( texture ) };
        const RedFirst turned{ format, pixels, width, height, depth };

        if ( target == GL_TEXTURE_CUBE_MAP ) {
            glTexSubImage2D( GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>( z ), level, x, y, width, height, format, type, pixels );
        }
        else {
            glTexSubImage3D( target, level, x, y, z, width, height, depth, format, type, pixels );
        }
    }

    static auto GLAD_API_PTR CompressedTextureSubImage2D( const GLuint texture, const GLint level, const GLint x, const GLint y, const GLsizei width, const GLsizei height, const GLenum format,
        const GLsizei size, const void *blocks ) -> void {
        glCompressedTexSubImage2D( BindForEdit( texture ), level, x, y, width, height, format, size, blocks );
    }

    static auto GLAD_API_PTR CompressedTextureSubImage3D( const GLuint texture, const GLint level, const GLint x, const GLint y, const GLint z, const GLsizei width, const GLsizei height,
        const GLsizei depth, const GLenum format, const GLsizei size, const void *blocks ) -> void {
        const auto target{ BindForEdit( texture ) };

        if ( target == GL_TEXTURE_CUBE_MAP ) {
            glCompressedTexSubImage2D( GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>( z ), level, x, y, width, height, format, size, blocks );
        }
        else {
            glCompressedTexSubImage3D( target, level, x, y, z, width, height, depth, format, size, blocks );
        }
    }

    // ES clears what is attached to a framebuffer.
    static auto GLAD_API_PTR ClearTexImage( const GLuint texture, const GLint level, const GLenum, const GLenum type, const void *value ) -> void {
        auto &state{ GetState() };
        const auto layers{ state.mTextures[texture].mLayers };
        const bool isCut{ glIsEnabled( GL_SCISSOR_TEST ) == GL_TRUE };
        const BoundFramebuffer bound{ GL_DRAW_FRAMEBUFFER, state.mScratchFramebuffer };
        state.mDisable( GL_SCISSOR_TEST );
        glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );

        for ( GLsizei layer{}; layer < layers; ++layer ) {
            if ( state.mTextures[texture].mTarget == GL_TEXTURE_2D ) {
                Attach( GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, level );
            }
            else {
                NamedFramebufferTextureLayer( state.mScratchFramebuffer, GL_COLOR_ATTACHMENT0, texture, level, layer );
            }

            switch ( type ) {
                case GL_INT: glClearBufferiv( GL_COLOR, 0, static_cast<const GLint *>( value ) ); break;
                case GL_UNSIGNED_INT: glClearBufferuiv( GL_COLOR, 0, static_cast<const GLuint *>( value ) ); break;
                default: glClearBufferfv( GL_COLOR, 0, static_cast<const GLfloat *>( value ) ); break;
            }
        }

        Attach( GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0 );

        if ( isCut ) {
            state.mEnable( GL_SCISSOR_TEST );
        }
    }

    // [Reading textures]

    static constexpr core::usize kChannels{ 4 };

    // How many numbers a texel has, in the order that the format says.
    static auto GetChannelCount( const GLenum format ) -> core::usize {
        switch ( format ) {
            case GL_RED:
            case GL_RED_INTEGER:
                return 1;
            case GL_RG:
            case GL_RG_INTEGER:
                return 2;
            case GL_RGB:
            case GL_RGB_INTEGER:
                return 3;
            default:
                return kChannels;
        }
    }

    // Reads come as four whole numbers or four floats; the caller wants what the texture holds.
    template<typename T>
    static auto Pack( const eastl::vector<T> &read, const core::usize channels, const GLenum type, core::ubyte *target ) -> void {
        const auto write{ [&]( const auto convert ) {
            auto *at{ target };

            for ( core::usize texel{}; texel < read.size(); texel += kChannels ) {
                for ( core::usize channel{}; channel < channels; ++channel ) {
                    const auto value{ convert( read[texel + channel] ) };
                    std::memcpy( at, &value, sizeof( value ) );
                    at += sizeof( value );
                }
            }
        } };

        switch ( type ) {
            case GL_UNSIGNED_BYTE: write( []( const T value ) { return static_cast<GLubyte>( std::is_same_v<T, GLfloat> ? glm::packUnorm1x8( static_cast<GLfloat>( value ) ) : value ); } ); break;
            case GL_BYTE: write( []( const T value ) { return static_cast<GLbyte>( std::is_same_v<T, GLfloat> ? glm::packSnorm1x8( static_cast<GLfloat>( value ) ) : value ); } ); break;
            case GL_UNSIGNED_SHORT: write( []( const T value ) { return static_cast<GLushort>( std::is_same_v<T, GLfloat> ? glm::packUnorm1x16( static_cast<GLfloat>( value ) ) : value ); } ); break;
            case GL_SHORT: write( []( const T value ) { return static_cast<GLshort>( std::is_same_v<T, GLfloat> ? glm::packSnorm1x16( static_cast<GLfloat>( value ) ) : value ); } ); break;
            case GL_HALF_FLOAT: write( []( const T value ) { return glm::packHalf1x16( static_cast<GLfloat>( value ) ); } ); break;
            default: write( []( const T value ) { return value; } ); break;
        }
    }

    static auto GLAD_API_PTR GetTextureSubImage( const GLuint texture, const GLint level, const GLint x, const GLint y, const GLint z, const GLsizei width, const GLsizei height, const GLsizei depth,
        const GLenum format, const GLenum type, const GLsizei size, void *pixels ) -> void {
        auto &state{ GetState() };
        const auto channels{ GetChannelCount( format ) };
        const auto texels{ static_cast<core::usize>( width ) * static_cast<core::usize>( height ) };
        const auto layerBytes{ static_cast<core::usize>( size / eastl::max( depth, 1 ) ) };
        const bool isInteger{ format == GL_RED_INTEGER || format == GL_RG_INTEGER || format == GL_RGB_INTEGER || format == GL_RGBA_INTEGER };
        const bool isSigned{ type == GL_INT || type == GL_SHORT || type == GL_BYTE };
        const bool isBytes{ type == GL_UNSIGNED_BYTE && !isInteger && channels == kChannels };

        GLint buffer{};
        state.mGetIntegerv( GL_PIXEL_PACK_BUFFER_BINDING, &buffer );
        glBindBuffer( GL_PIXEL_PACK_BUFFER, 0 );

        const BoundFramebuffer bound{ GL_READ_FRAMEBUFFER, state.mScratchFramebuffer };
        eastl::vector<core::ubyte> result( static_cast<core::usize>( size ) );
        glReadBuffer( GL_COLOR_ATTACHMENT0 );

        for ( GLsizei layer{}; layer < depth; ++layer ) {
            auto *target{ result.data() + static_cast<core::usize>( layer ) * layerBytes };
            const auto &entry{ state.mTextures[texture] };

            if ( entry.mTarget == GL_TEXTURE_2D ) {
                glFramebufferTexture2D( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, level );
            }
            else if ( entry.mTarget == GL_TEXTURE_CUBE_MAP ) {
                glFramebufferTexture2D( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + static_cast<GLenum>( z + layer ), texture, level );
            }
            else {
                glFramebufferTextureLayer( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, level, z + layer );
            }

            if ( isBytes ) {
                glReadPixels( x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, target );

                if ( format == GL_BGRA ) {
                    SwapRedAndBlue( { target, layerBytes } );
                }
            }
            else if ( type == GL_UNSIGNED_INT_2_10_10_10_REV ) {
                glReadPixels( x, y, width, height, GL_RGBA, type, target );
            }
            else if ( isInteger && isSigned ) {
                eastl::vector<GLint> read( texels * kChannels );
                glReadPixels( x, y, width, height, GL_RGBA_INTEGER, GL_INT, read.data() );
                Pack( read, channels, type, target );
            }
            else if ( isInteger ) {
                eastl::vector<GLuint> read( texels * kChannels );
                glReadPixels( x, y, width, height, GL_RGBA_INTEGER, GL_UNSIGNED_INT, read.data() );
                Pack( read, channels, type, target );
            }
            else {
                eastl::vector<GLfloat> read( texels * kChannels );
                glReadPixels( x, y, width, height, GL_RGBA, GL_FLOAT, read.data() );
                Pack( read, channels, type, target );
            }
        }

        glFramebufferTexture2D( GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0 );
        glBindBuffer( GL_PIXEL_PACK_BUFFER, static_cast<GLuint>( buffer ) );

        // With a buffer bound, the pointer is a place in it.
        if ( buffer != 0 ) {
            glBufferSubData( GL_PIXEL_PACK_BUFFER, reinterpret_cast<GLintptr>( pixels ), size, result.data() );
        }
        else {
            std::memcpy( pixels, result.data(), result.size() );
        }
    }

    // [Buffers]

    static auto GLAD_API_PTR CreateBuffers( const GLsizei count, GLuint *buffers ) -> void {
        glGenBuffers( count, buffers );
    }

    static auto GLAD_API_PTR NamedBufferStorage( const GLuint buffer, const GLsizeiptr size, const void *data, const GLbitfield flags ) -> void {
        const auto usage{ ( flags & GL_MAP_READ_BIT ) != 0 ? GL_STREAM_READ : ( flags & GL_MAP_WRITE_BIT ) != 0 ? GL_STREAM_DRAW : GL_DYNAMIC_DRAW };
        glBindBuffer( GL_COPY_WRITE_BUFFER, buffer );
        glBufferData( GL_COPY_WRITE_BUFFER, size, data, static_cast<GLenum>( usage ) );
    }

    static auto GLAD_API_PTR NamedBufferSubData( const GLuint buffer, const GLintptr offset, const GLsizeiptr size, const void *data ) -> void {
        glBindBuffer( GL_COPY_WRITE_BUFFER, buffer );
        glBufferSubData( GL_COPY_WRITE_BUFFER, offset, size, data );
    }

    static auto GLAD_API_PTR CopyNamedBufferSubData( const GLuint source, const GLuint target, const GLintptr sourceOffset, const GLintptr targetOffset, const GLsizeiptr size ) -> void {
        glBindBuffer( GL_COPY_READ_BUFFER, source );
        glBindBuffer( GL_COPY_WRITE_BUFFER, target );
        glCopyBufferSubData( GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, sourceOffset, targetOffset, size );
    }

    static auto GLAD_API_PTR MapNamedBufferRange( const GLuint buffer, const GLintptr offset, const GLsizeiptr length, const GLbitfield access ) -> void * {
        glBindBuffer( GL_COPY_WRITE_BUFFER, buffer );
        return glMapBufferRange( GL_COPY_WRITE_BUFFER, offset, length, access );
    }

    static auto GLAD_API_PTR UnmapNamedBuffer( const GLuint buffer ) -> GLboolean {
        glBindBuffer( GL_COPY_WRITE_BUFFER, buffer );
        return glUnmapBuffer( GL_COPY_WRITE_BUFFER );
    }

    // [Vertices]

    static auto GLAD_API_PTR BindVertexArray( const GLuint array ) -> void {
        GetState().mVertexArray = array;
        GetState().mBindVertexArray( array );
    }

    class BoundVertexArray final {
    public:
        explicit BoundVertexArray( const GLuint array )
            : mPrevious{ GetState().mVertexArray }, mIsOther{ mPrevious != array } {
            if ( mIsOther ) {
                BindVertexArray( array );
            }
        }

        BoundVertexArray( const BoundVertexArray & ) = delete;
        auto operator=( const BoundVertexArray & ) -> BoundVertexArray & = delete;

        ~BoundVertexArray() {
            if ( mIsOther ) {
                BindVertexArray( mPrevious );
            }
        }

    private:
        GLuint mPrevious{};
        bool mIsOther{};
    };

    static auto GLAD_API_PTR CreateVertexArrays( const GLsizei count, GLuint *arrays ) -> void {
        glGenVertexArrays( count, arrays );
    }

    static auto GLAD_API_PTR EnableVertexArrayAttrib( const GLuint array, const GLuint index ) -> void {
        const BoundVertexArray bound{ array };
        glEnableVertexAttribArray( index );
    }

    static auto GLAD_API_PTR DisableVertexArrayAttrib( const GLuint array, const GLuint index ) -> void {
        const BoundVertexArray bound{ array };
        glDisableVertexAttribArray( index );
    }

    static auto GLAD_API_PTR VertexArrayBindingDivisor( const GLuint array, const GLuint binding, const GLuint divisor ) -> void {
        const BoundVertexArray bound{ array };
        glVertexBindingDivisor( binding, divisor );
    }

    static auto GLAD_API_PTR VertexArrayAttribBinding( const GLuint array, const GLuint attribute, const GLuint binding ) -> void {
        const BoundVertexArray bound{ array };
        glVertexAttribBinding( attribute, binding );
    }

    static auto GLAD_API_PTR VertexArrayAttribFormat( const GLuint array, const GLuint attribute, const GLint size, const GLenum type, const GLboolean isNormalized, const GLuint offset ) -> void {
        const BoundVertexArray bound{ array };
        glVertexAttribFormat( attribute, size, type, isNormalized, offset );
    }

    static auto GLAD_API_PTR VertexArrayAttribIFormat( const GLuint array, const GLuint attribute, const GLint size, const GLenum type, const GLuint offset ) -> void {
        const BoundVertexArray bound{ array };
        glVertexAttribIFormat( attribute, size, type, offset );
    }

    static auto GLAD_API_PTR VertexArrayVertexBuffer( const GLuint array, const GLuint binding, const GLuint buffer, const GLintptr offset, const GLsizei stride ) -> void {
        const BoundVertexArray bound{ array };
        glBindVertexBuffer( binding, buffer, offset, stride );
    }

    static auto GLAD_API_PTR VertexArrayElementBuffer( const GLuint array, const GLuint buffer ) -> void {
        const BoundVertexArray bound{ array };
        glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, buffer );
    }

    // [Draws]

    static auto RequireFirstInstance( const GLuint baseInstance ) -> void {
        if ( baseInstance != 0 ) {
            MKT_THROW_RUNTIME_ERROR( "This OpenGL ES driver can't start a draw at another instance than the first." );
        }
    }

    static auto GLAD_API_PTR DrawArraysInstancedBaseInstance( const GLenum mode, const GLint first, const GLsizei count, const GLsizei instances, const GLuint baseInstance ) -> void {
        if ( baseInstance != 0 && GetState().mDrawArraysBase ) {
            GetState().mDrawArraysBase( mode, first, count, instances, baseInstance );
            return;
        }

        RequireFirstInstance( baseInstance );
        glDrawArraysInstanced( mode, first, count, instances );
    }

    static auto GLAD_API_PTR DrawElementsInstancedBaseVertexBaseInstance( const GLenum mode, const GLsizei count, const GLenum type, const void *indices, const GLsizei instances,
        const GLint baseVertex, const GLuint baseInstance ) -> void {
        if ( baseInstance != 0 && GetState().mDrawElementsBase ) {
            GetState().mDrawElementsBase( mode, count, type, indices, instances, baseVertex, baseInstance );
            return;
        }

        RequireFirstInstance( baseInstance );
        glDrawElementsInstancedBaseVertex( mode, count, type, indices, instances, baseVertex );
    }

    static auto GLAD_API_PTR MultiDrawArraysIndirect( const GLenum mode, const void *indirect, const GLsizei count, const GLsizei stride ) -> void {
        for ( GLsizei draw{}; draw < count; ++draw ) {
            glDrawArraysIndirect( mode, static_cast<const core::ubyte *>( indirect ) + static_cast<core::usize>( draw ) * static_cast<core::usize>( stride ) );
        }
    }

    static auto GLAD_API_PTR MultiDrawElementsIndirect( const GLenum mode, const GLenum type, const void *indirect, const GLsizei count, const GLsizei stride ) -> void {
        for ( GLsizei draw{}; draw < count; ++draw ) {
            glDrawElementsIndirect( mode, type, static_cast<const core::ubyte *>( indirect ) + static_cast<core::usize>( draw ) * static_cast<core::usize>( stride ) );
        }
    }

    // [State]

    // What ES always does, or never.
    static auto HasCapability( const GLenum capability ) -> bool {
        switch ( capability ) {
            case GL_FRAMEBUFFER_SRGB:
            case GL_TEXTURE_CUBE_MAP_SEAMLESS:
            case GL_PROGRAM_POINT_SIZE:
            case GL_MULTISAMPLE:
                return false;
            case GL_DEPTH_CLAMP:
                return GetState().mHasDepthClamp;
            default:
                return true;
        }
    }

    static auto GLAD_API_PTR Enable( const GLenum capability ) -> void {
        if ( HasCapability( capability ) ) {
            GetState().mEnable( capability );
        }
    }

    static auto GLAD_API_PTR Disable( const GLenum capability ) -> void {
        if ( HasCapability( capability ) ) {
            GetState().mDisable( capability );
        }
    }

    // There is one viewport, and blending is the only thing that targets have of their own.
    static auto GLAD_API_PTR Enablei( const GLenum capability, const GLuint index ) -> void {
        if ( index == 0 ) {
            Enable( capability );
        }
    }

    static auto GLAD_API_PTR ViewportIndexedf( const GLuint index, const GLfloat x, const GLfloat y, const GLfloat width, const GLfloat height ) -> void {
        if ( index == 0 ) {
            glViewport( static_cast<GLint>( x ), static_cast<GLint>( y ), static_cast<GLsizei>( width ), static_cast<GLsizei>( height ) );
        }
    }

    static auto GLAD_API_PTR ScissorIndexed( const GLuint index, const GLint left, const GLint bottom, const GLsizei width, const GLsizei height ) -> void {
        if ( index == 0 ) {
            glScissor( left, bottom, width, height );
        }
    }

    static auto GLAD_API_PTR DepthRangeIndexed( const GLuint index, const GLdouble near, const GLdouble far ) -> void {
        if ( index == 0 ) {
            glDepthRangef( static_cast<GLfloat>( near ), static_cast<GLfloat>( far ) );
        }
    }

    static auto GLAD_API_PTR PolygonMode( const GLenum, const GLenum ) -> void {
    }

    static auto GLAD_API_PTR ClipControl( const GLenum, const GLenum ) -> void {
    }

    static auto GLAD_API_PTR PixelStorei( const GLenum name, const GLint value ) -> void {
        if ( name != GL_PACK_SWAP_BYTES && name != GL_UNPACK_SWAP_BYTES ) {
            GetState().mPixelStorei( name, value );
        }
    }

    static auto GLAD_API_PTR GetIntegerv( const GLenum name, GLint *value ) -> void {
        switch ( name ) {
            case GL_PACK_SWAP_BYTES:
            case GL_UNPACK_SWAP_BYTES:
            case GL_MAX_VERTEX_STREAMS:
                *value = 0;
                break;
            default:
                GetState().mGetIntegerv( name, value );
                break;
        }
    }

    static auto GLAD_API_PTR CreateSamplers( const GLsizei count, GLuint *samplers ) -> void {
        glGenSamplers( count, samplers );
    }

    static auto GLAD_API_PTR SamplerParameterf( const GLuint sampler, const GLenum name, const GLfloat value ) -> void {
        if ( name != GL_TEXTURE_LOD_BIAS ) {
            GetState().mSamplerParameterf( sampler, name, value );
        }
    }

    // [Queries]

    static auto GLAD_API_PTR CreateQueries( const GLenum, const GLsizei count, GLuint *queries ) -> void {
        glGenQueries( count, queries );
    }

    static auto GLAD_API_PTR BeginQueryIndexed( const GLenum target, const GLuint, const GLuint query ) -> void {
        glBeginQuery( target, query );
    }

    static auto GLAD_API_PTR EndQueryIndexed( const GLenum target, const GLuint ) -> void {
        glEndQuery( target );
    }

    static auto GLAD_API_PTR GetQueryiv( const GLenum target, const GLenum name, GLint *value ) -> void {
        const bool isTimer{ target == GL_TIMESTAMP || target == GL_TIME_ELAPSED };
        *value = 0;

        // Counting what the stages do is for desktops.
        if ( target == GL_ANY_SAMPLES_PASSED || ( isTimer && GetState().mHasTimers ) ) {
            GetState().mGetQueryiv( target, name, value );
        }
    }

    // [Loading]

    auto IsEsContext() -> bool {
        const auto *version{ reinterpret_cast<const char *>( glGetString( GL_VERSION ) ) };
        return version && std::strncmp( version, "OpenGL ES", std::strlen( "OpenGL ES" ) ) == 0;
    }

    static auto HasExtension( const core::cstr wanted ) -> bool {
        GLint count{};
        glGetIntegerv( GL_NUM_EXTENSIONS, &count );

        for ( GLint index{}; index < count; ++index ) {
            const auto *name{ reinterpret_cast<const char *>( glGetStringi( GL_EXTENSIONS, static_cast<GLuint>( index ) ) ) };

            if ( name && std::strcmp( name, wanted ) == 0 ) {
                return true;
            }
        }

        return false;
    }

    // Functions that came to ES with other versions than to OpenGL, which is the one the loader went by.
    static auto LoadSharedFunctions( const platform::IOpenGLWindowContext &context ) -> void {
        const auto load{ [&context]( auto &function, const core::cstr name ) {
            function = reinterpret_cast<std::remove_reference_t<decltype( function )>>( context.GetProcAddress( name ) );

            if ( !function ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "This OpenGL ES driver has no {}.", name ) );
            }
        } };

#define MKT_LOAD_ES_FUNCTION( name ) load( glad_##name, #name )
        MKT_LOAD_ES_FUNCTION( glActiveTexture );
        MKT_LOAD_ES_FUNCTION( glBindSampler );
        MKT_LOAD_ES_FUNCTION( glBindImageTexture );
        MKT_LOAD_ES_FUNCTION( glBindVertexBuffer );
        MKT_LOAD_ES_FUNCTION( glCopyImageSubData );
        MKT_LOAD_ES_FUNCTION( glDebugMessageCallback );
        MKT_LOAD_ES_FUNCTION( glDebugMessageControl );
        MKT_LOAD_ES_FUNCTION( glDeleteSamplers );
        MKT_LOAD_ES_FUNCTION( glDepthRangef );
        MKT_LOAD_ES_FUNCTION( glDispatchCompute );
        MKT_LOAD_ES_FUNCTION( glDispatchComputeIndirect );
        MKT_LOAD_ES_FUNCTION( glDrawArraysIndirect );
        MKT_LOAD_ES_FUNCTION( glDrawElementsIndirect );
        MKT_LOAD_ES_FUNCTION( glDrawElementsInstancedBaseVertex );
        MKT_LOAD_ES_FUNCTION( glFramebufferTexture );
        MKT_LOAD_ES_FUNCTION( glGenSamplers );
        MKT_LOAD_ES_FUNCTION( glMemoryBarrier );
        MKT_LOAD_ES_FUNCTION( glMinSampleShading );
        MKT_LOAD_ES_FUNCTION( glPopDebugGroup );
        MKT_LOAD_ES_FUNCTION( glProgramUniform1i );
        MKT_LOAD_ES_FUNCTION( glPushDebugGroup );
        MKT_LOAD_ES_FUNCTION( glSamplerParameterf );
        MKT_LOAD_ES_FUNCTION( glSamplerParameterfv );
        MKT_LOAD_ES_FUNCTION( glSamplerParameteri );
        MKT_LOAD_ES_FUNCTION( glTexStorage2D );
        MKT_LOAD_ES_FUNCTION( glTexStorage2DMultisample );
        MKT_LOAD_ES_FUNCTION( glTexStorage3D );
        MKT_LOAD_ES_FUNCTION( glTexStorage3DMultisample );
        MKT_LOAD_ES_FUNCTION( glVertexAttribBinding );
        MKT_LOAD_ES_FUNCTION( glVertexAttribFormat );
        MKT_LOAD_ES_FUNCTION( glVertexAttribIFormat );
        MKT_LOAD_ES_FUNCTION( glVertexBindingDivisor );
#undef MKT_LOAD_ES_FUNCTION
    }

    auto LoadEsFunctions( const platform::IOpenGLWindowContext &context ) -> void {
        GLint major{};
        GLint minor{};
        glGetIntegerv( GL_MAJOR_VERSION, &major );
        glGetIntegerv( GL_MINOR_VERSION, &minor );

        if ( major < 3 || ( major == 3 && minor < 2 ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "OpenGL ES 3.2 is needed, and this driver has {}.{}.", major, minor ) );
        }

        LoadSharedFunctions( context );

        auto &state{ GetState() };
        state = EsState{};
        state.mHasDepthClamp = HasExtension( "GL_EXT_depth_clamp" );
        state.mHasTimers = HasExtension( "GL_EXT_disjoint_timer_query" );

        if ( HasExtension( "GL_EXT_base_instance" ) ) {
            state.mDrawArraysBase = reinterpret_cast<ArraysInstancedBase>( context.GetProcAddress( "glDrawArraysInstancedBaseInstanceEXT" ) );
            state.mDrawElementsBase = reinterpret_cast<ElementsInstancedBase>( context.GetProcAddress( "glDrawElementsInstancedBaseVertexBaseInstanceEXT" ) );
        }

        if ( state.mHasTimers ) {
            glad_glQueryCounter = reinterpret_cast<PFNGLQUERYCOUNTERPROC>( context.GetProcAddress( "glQueryCounterEXT" ) );
            glad_glGetQueryObjectui64v = reinterpret_cast<PFNGLGETQUERYOBJECTUI64VPROC>( context.GetProcAddress( "glGetQueryObjectui64vEXT" ) );
        }

        // Views of textures are an extension; without it, only whole textures can be read.
        for ( const auto name: { "glTextureViewEXT", "glTextureViewOES" } ) {
            if ( !glad_glTextureView ) {
                glad_glTextureView = reinterpret_cast<PFNGLTEXTUREVIEWPROC>( context.GetProcAddress( name ) );
            }
        }

        GLint units{};
        glGetIntegerv( GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &units );
        glGetIntegerv( GL_MAX_COLOR_ATTACHMENTS, &state.mColorAttachments );
        state.mEditUnit = GL_TEXTURE0 + static_cast<GLenum>( units ) - 1;
        glGenFramebuffers( 1, &state.mScratchFramebuffer );

        // Those that are followed: kept, and called by what takes their place.
        const auto replace{ []( auto &kept, auto &function, const auto replacement ) {
            kept = function;
            function = replacement;
        } };
        replace( state.mBindVertexArray, glad_glBindVertexArray, &BindVertexArray );
        replace( state.mBindFramebuffer, glad_glBindFramebuffer, &BindFramebuffer );
        replace( state.mDeleteTextures, glad_glDeleteTextures, &DeleteTextures );
        replace( state.mDeleteFramebuffers, glad_glDeleteFramebuffers, &DeleteFramebuffers );
        replace( state.mEnable, glad_glEnable, &Enable );
        replace( state.mDisable, glad_glDisable, &Disable );
        replace( state.mPixelStorei, glad_glPixelStorei, &PixelStorei );
        replace( state.mGetIntegerv, glad_glGetIntegerv, &GetIntegerv );
        replace( state.mGetQueryiv, glad_glGetQueryiv, &GetQueryiv );
        replace( state.mSamplerParameterf, glad_glSamplerParameterf, &SamplerParameterf );

        glad_glBeginQueryIndexed = &BeginQueryIndexed;
        glad_glBindTextureUnit = &BindTextureUnit;
        glad_glBlitNamedFramebuffer = &BlitNamedFramebuffer;
        glad_glCheckNamedFramebufferStatus = &CheckNamedFramebufferStatus;
        glad_glClearNamedFramebufferfi = &ClearNamedFramebufferfi;
        glad_glClearNamedFramebufferfv = &ClearNamedFramebufferfv;
        glad_glClearNamedFramebufferiv = &ClearNamedFramebufferiv;
        glad_glClearNamedFramebufferuiv = &ClearNamedFramebufferuiv;
        glad_glClearTexImage = &ClearTexImage;
        glad_glClipControl = &ClipControl;
        glad_glCompressedTextureSubImage2D = &CompressedTextureSubImage2D;
        glad_glCompressedTextureSubImage3D = &CompressedTextureSubImage3D;
        glad_glCopyNamedBufferSubData = &CopyNamedBufferSubData;
        glad_glCreateBuffers = &CreateBuffers;
        glad_glCreateFramebuffers = &CreateFramebuffers;
        glad_glCreateQueries = &CreateQueries;
        glad_glCreateSamplers = &CreateSamplers;
        glad_glCreateTextures = &CreateTextures;
        glad_glCreateVertexArrays = &CreateVertexArrays;
        glad_glDepthRangeIndexed = &DepthRangeIndexed;
        glad_glDisableVertexArrayAttrib = &DisableVertexArrayAttrib;
        glad_glDrawArraysInstancedBaseInstance = &DrawArraysInstancedBaseInstance;
        glad_glDrawBuffer = &DrawBuffer;
        glad_glDrawElementsInstancedBaseVertexBaseInstance = &DrawElementsInstancedBaseVertexBaseInstance;
        glad_glEnableVertexArrayAttrib = &EnableVertexArrayAttrib;
        glad_glEnablei = &Enablei;
        glad_glEndQueryIndexed = &EndQueryIndexed;
        glad_glGenerateTextureMipmap = &GenerateTextureMipmap;
        glad_glGetTextureSubImage = &GetTextureSubImage;
        glad_glMapNamedBufferRange = &MapNamedBufferRange;
        glad_glMultiDrawArraysIndirect = &MultiDrawArraysIndirect;
        glad_glMultiDrawElementsIndirect = &MultiDrawElementsIndirect;
        glad_glNamedBufferStorage = &NamedBufferStorage;
        glad_glNamedBufferSubData = &NamedBufferSubData;
        glad_glNamedFramebufferDrawBuffer = &NamedFramebufferDrawBuffer;
        glad_glNamedFramebufferDrawBuffers = &NamedFramebufferDrawBuffers;
        glad_glNamedFramebufferReadBuffer = &NamedFramebufferReadBuffer;
        glad_glNamedFramebufferTexture = &NamedFramebufferTexture;
        glad_glNamedFramebufferTextureLayer = &NamedFramebufferTextureLayer;
        glad_glPolygonMode = &PolygonMode;
        glad_glScissorIndexed = &ScissorIndexed;
        glad_glTextureParameteri = &TextureParameteri;
        glad_glTextureStorage2D = &TextureStorage2D;
        glad_glTextureStorage2DMultisample = &TextureStorage2DMultisample;
        glad_glTextureStorage3D = &TextureStorage3D;
        glad_glTextureStorage3DMultisample = &TextureStorage3DMultisample;
        glad_glTextureSubImage2D = &TextureSubImage2D;
        glad_glTextureSubImage3D = &TextureSubImage3D;
        glad_glUnmapNamedBuffer = &UnmapNamedBuffer;
        glad_glVertexArrayAttribBinding = &VertexArrayAttribBinding;
        glad_glVertexArrayAttribFormat = &VertexArrayAttribFormat;
        glad_glVertexArrayAttribIFormat = &VertexArrayAttribIFormat;
        glad_glVertexArrayBindingDivisor = &VertexArrayBindingDivisor;
        glad_glVertexArrayElementBuffer = &VertexArrayElementBuffer;
        glad_glVertexArrayVertexBuffer = &VertexArrayVertexBuffer;
        glad_glViewportIndexedf = &ViewportIndexedf;
    }
}// namespace mikoto::renderer::opengl
