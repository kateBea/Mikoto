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

#include <Assets/AssetRegistryService.hh>
#include <Logging/Logger.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {
    static constexpr core::usize kGraphPayloadAlignment{ 16 };

    static auto AlignGraphPayload( core::usize bytes ) -> core::usize {
        return ( bytes + kGraphPayloadAlignment - 1 ) & ~( kGraphPayloadAlignment - 1 );
    }

    auto MaterialGraphPayload::Begin() -> void {
        mBytes.clear();
        for ( auto& [path, binding]: mTextures ) {
            binding.mUsed = false;
        }
    }

    auto MaterialGraphPayload::HasChanges() const -> bool {
        return mBytes != mUploadedBytes;
    }

    auto MaterialGraphPayload::Append( TransferContext& context, const material::MaterialGraphProgram& program ) -> material::MaterialGraphBinding {
        auto binding{ program.GetBinding() };
        if ( program.mInstructions.empty() ) {
            return binding;
        }
        const auto offset{ AlignGraphPayload( mBytes.size() ) };
        const auto instructionsOffset{ offset + sizeof( core::uint4 ) };
        const auto instructionBytes{ program.mInstructions.size() * sizeof( material::MaterialGraphInstruction ) };
        mBytes.resize( instructionsOffset + instructionBytes );
        std::memcpy( mBytes.data() + offset, &program.mHeader.mOptions, sizeof( core::uint4 ) );
        std::memcpy( mBytes.data() + instructionsOffset, program.mInstructions.data(), instructionBytes );

        for ( core::usize index{}; index < program.mInstructions.size(); ++index ) {
            auto instruction{ program.mInstructions[index] };
            const auto operation{ instruction.GetOperation() };
            if ( operation != material::MaterialGraphOperation::eTexture2D && operation != material::MaterialGraphOperation::eTextureCube ) {
                continue;
            }
            const auto& path{ program.mTextures[instruction.mOperation.z] };
            const bool cube{ operation == material::MaterialGraphOperation::eTextureCube };
            const auto kind{ cube ? asset::TextureKind::eImage :
                             ( instruction.mOperation.w & material::kMaterialGraphColorTextureBit ) != 0 ? asset::TextureKind::eColor : asset::TextureKind::ePacked };
            const auto key{ string::Format( "{}|{}", path.GetAbsolute(), static_cast<core::u32>( kind ) ) };
            auto& texture{ mTextures[key] };
            texture.mUsed = true;
            if ( !texture.mRequested ) {
                texture.mRequested = true;
                try {
                    texture.mRequest = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                        .mPath = path,
                        .mPriority = asset::LoadPriority::eBackground,
                        .mDimension = cube ? rhi::TextureDimension::eTextureCube : rhi::TextureDimension::eTexture2D,
                        .mKind = kind,
                    } );
                }
                catch ( const std::exception& error ) {
                    MKT_CORE_LOGGER_ERROR( "Material graph texture '{}': {}", path.GetC_Str(), error.what() );
                }
            }
            const auto asset{ texture.mRequest.GetIfReady() };
            instruction.mOperation.z = ~core::u32{};
            if ( asset ) {
                const auto& format{ rhi::GetFormatInfo( asset->GetFormat() ) };
                // HDR samples are already linear; sRGB views decode in hardware.
                if ( format.mKind == rhi::FormatKind::Float || format.mIsSRGB ) {
                    instruction.mOperation.w &= ~material::kMaterialGraphColorTextureBit;
                }
                instruction.mOperation.z = context.GetExternalSRV( asset->GetResource() );
            }
            std::memcpy( mBytes.data() + instructionsOffset + index * sizeof( instruction ), &instruction, sizeof( instruction ) );
        }
        // Zero remains the no-program sentinel. The owning pass resolves these
        // tokens after sizing its buffer, so growth cannot leave stale addresses.
        binding.mProgram = offset + 1;
        return binding;
    }

    auto MaterialGraphPayload::Prepare( TransferContext& context, FGBufferHandle buffer, core::usize parameterBytes ) -> core::u64 {
        for ( auto entry{ mTextures.begin() }; entry != mTextures.end(); ) {
            if ( !entry->second.mUsed ) {
                entry = mTextures.erase( entry );
            }
            else {
                ++entry;
            }
        }
        const auto offset{ AlignGraphPayload( parameterBytes ) };
        context.EnsureBufferCapacity( buffer, offset + mBytes.size() );
        return context.GetAddress( buffer ) + offset;
    }

    auto MaterialGraphPayload::Upload( TransferContext& context, FGBufferHandle buffer, core::usize parameterBytes ) -> void {
        const auto offset{ AlignGraphPayload( parameterBytes ) };
        const auto address{ context.GetAddress( buffer ) };
        if ( mBytes.empty() ) {
            mUploadedBytes.clear();
            return;
        }
        if ( mUploadedAddress == address && mUploadedOffset == offset && mBytes == mUploadedBytes ) {
            return;
        }
        context.Upload( buffer, offset, mBytes.data(), mBytes.size() );
        mUploadedAddress = address;
        mUploadedOffset = offset;
        mUploadedBytes = mBytes;
    }
}
