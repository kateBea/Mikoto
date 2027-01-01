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


// What a shader says about itself: its entry points and its parameters, for tools and scripts that set them by
// name. Slang reports the types ( https://docs.shader-slang.org/en/stable/external/slang/docs/user-guide/09-reflection.html ).

#ifndef MIKOTO_SHADERS_SHADER_REFLECTION_HH
#define MIKOTO_SHADERS_SHADER_REFLECTION_HH

#include <string>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::shaders {

    /** What a parameter holds. Resources are the types of Mikoto.slang. */
    enum class ShaderValueType : core::u8 {
        eFloat,     /**< one to four */
        eInt,       /**< one to four */
        eUint,      /**< one to four */
        eMatrix,    /**< float4x4 */
        eBuffer,    /**< Buffer<T> */
        eRWBuffer,  /**< RWBuffer<T> */
        eTexture,   /**< Texture */
        eRWTexture, /**< RWTexture */
        eScene,     /**< RayScene */
    };

    /** The pipeline stage an entry point belongs to. */
    enum class ShaderEntryStage : core::u8 {
        eCompute,
        eVertex,
        ePixel,
        eOther,
    };

    /** One member of a shader's parameter struct. */
    struct ShaderParameter {
        eastl::string mName{};
        ShaderValueType mType{ ShaderValueType::eFloat };

        core::u32 mComponents{ 1 };
        core::u32 mOffset{}; /**< bytes from the start of the struct */
        core::u32 mSize{};

        eastl::string mElement{}; /**< a buffer's element, as the shader names it */
        core::u32 mStride{};      /**< bytes per element of a buffer */

        /** The initializer in the shader; zeros without one. */
        core::float4 mDefault{ 0.0f };

        // Attributes, for editors.
        core::f32 mMin{};
        core::f32 mMax{};
        bool mHasRange{};
        bool mIsColor{};

        MKT_NODISCARD auto IsResource() const -> bool { return mType >= ShaderValueType::eBuffer; }
        MKT_NODISCARD auto IsBuffer() const -> bool { return mType == ShaderValueType::eBuffer || mType == ShaderValueType::eRWBuffer; }
        MKT_NODISCARD auto IsTexture() const -> bool { return mType == ShaderValueType::eTexture || mType == ShaderValueType::eRWTexture; }
        MKT_NODISCARD auto IsWritten() const -> bool { return mType == ShaderValueType::eRWBuffer || mType == ShaderValueType::eRWTexture; }
    };

    /** The members a shader's parameter struct has, in order. */
    struct ShaderParameterLayout {
        eastl::string mStruct{};
        core::u32 mSize{};
        eastl::vector<ShaderParameter> mParameters{};

        MKT_NODISCARD auto Find( eastl::string_view name ) const -> const ShaderParameter *;
    };

    /** A function a pipeline can start. */
    struct ShaderEntryPoint {
        eastl::string mName{};
        ShaderEntryStage mStage{ ShaderEntryStage::eOther };
        core::uint3 mGroupSize{ 1 }; /**< threads in a group, for compute */
    };

    /** What a shader file declares. */
    struct ShaderReflection {
        eastl::vector<ShaderEntryPoint> mEntryPoints{};

        /** The struct named with MKT_SHADER_PARAMETERS; empty without one. */
        ShaderParameterLayout mParameters{};

        /** Structs that implement IScreenEffect; their members are their parameters. */
        eastl::vector<ShaderParameterLayout> mEffects{};

        /** Every file the shader reads, itself first. */
        eastl::vector<eastl::string> mDependencies{};

        MKT_NODISCARD auto FindEntryPoint( eastl::string_view name ) const -> const ShaderEntryPoint *;
        MKT_NODISCARD auto FindEntryPoint( ShaderEntryStage stage ) const -> const ShaderEntryPoint *;
        MKT_NODISCARD auto FindEffect( eastl::string_view name ) const -> const ShaderParameterLayout *;
    };

    /** The name of a parameter's type, as the shader writes it. */
    MKT_NODISCARD auto GetTypeName( const ShaderParameter &parameter ) -> eastl::string;

    /** A reflection as text, for devices that have no compiler to ask. The files it was made from are left out. */
    MKT_NODISCARD auto WriteReflection( const ShaderReflection &reflection ) -> std::string;

    /** Throws when the text isn't one. */
    MKT_NODISCARD auto ReadReflection( const std::string &text ) -> ShaderReflection;
}// namespace mikoto::shaders

#endif// MIKOTO_SHADERS_SHADER_REFLECTION_HH
