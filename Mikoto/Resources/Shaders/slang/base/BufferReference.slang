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

// Typed access to buffer device addresses across Vulkan and D3D12. Address arithmetic uses the
// element layout expected by the matching CPU upload.

#pragma once

// https://shader-slang.org/slang/user-guide/convenience-features
// https://docs.shader-slang.org/en/latest/external/core-module-reference/types/descriptorhandle-0a/index.html

// Shader references are always eight bytes in CPU/shared records. Vulkan uses
// a native device address. D3D12 packs an SRV descriptor + 1 in the high word
// and a byte offset in the low word; the paired UAV follows the SRV descriptor.
// Native addresses used to build acceleration structures are a separate API.
//
// The loads are inlined by Slang, which then only loads the members that the caller uses. On its own, D3D12's function
// loads all of a record, one number at a time, for each member that somebody asks for: thousands of times over in the
// path tracer, whose compiler didn't come to an end.
[ForceInline]
T LoadBufferValue<T>( uint64_t address, uint byteOffset ) {
#if defined( MKT_SUPPORT_D3D12 )
    ByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) - 1 )];
    return buffer.Load<T>( uint( address ) + byteOffset );
#else
    return ( ( T * )( address + byteOffset ) )[0];
#endif
}

// Packed XYZ streams require only 4-byte alignment. Keep the Vulkan access
// as one float3 OpLoad, and explicitly use HLSL Load3 because Slang's generic
// ByteAddressBuffer.Load<float3> currently lowers to three scalar DXIL loads.
// Both paths read exactly 12 bytes, including at the last vertex in a stream.
// https://docs.shader-slang.org/en/stable/external/slang/docs/language-reference/types-pointer.html
// https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/sm5-object-byteaddressbuffer-load3
[ForceInline]
float3 LoadBufferFloat3( uint64_t address, uint byteOffset ) {
#if defined( MKT_SUPPORT_D3D12 )
    ByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) - 1 )];
    return asfloat( buffer.Load3( uint( address ) + byteOffset ) );
#else
    return LoadBufferValue<float3>( address, byteOffset );
#endif
}

[ForceInline]
T LoadRWBufferValue<T>( uint64_t address, uint byteOffset ) {
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    return buffer.Load<T>( uint( address ) + byteOffset );
#else
    return ( ( T * )( address + byteOffset ) )[0];
#endif
}

void StoreBufferValue<T>( uint64_t address, uint byteOffset, T value ) {
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    buffer.Store<T>( uint( address ) + byteOffset, value );
#else
    ( ( T * )( address + byteOffset ) )[0] = value;
#endif
}

// Reserve counter slots atomically. The subscript proxy on RWBufferReference
// intentionally returns values, so it cannot be passed as an atomic l-value.
uint InterlockedAddBufferUint( uint64_t address, uint byteOffset, uint value ) {
    uint previous;
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    buffer.InterlockedAdd( uint( address ) + byteOffset, value, previous );
#else
    uint *counter = ( uint * )( address + byteOffset );
    InterlockedAdd( counter[0], value, previous );
#endif
    return previous;
}

// Sets bits of a word atomically ( occupancy masks ). Returns the word before the change.
uint InterlockedOrBufferUint( uint64_t address, uint byteOffset, uint value ) {
    uint previous;
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    buffer.InterlockedOr( uint( address ) + byteOffset, value, previous );
#else
    uint *word = ( uint * )( address + byteOffset );
    InterlockedOr( word[0], value, previous );
#endif
    return previous;
}

// Raises a word to at least value atomically ( running maxima ). Returns the word before the change.
uint InterlockedMaxBufferUint( uint64_t address, uint byteOffset, uint value ) {
    uint previous;
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    buffer.InterlockedMax( uint( address ) + byteOffset, value, previous );
#else
    uint *word = ( uint * )( address + byteOffset );
    InterlockedMax( word[0], value, previous );
#endif
    return previous;
}

// Lowers a word to at most value atomically.
void InterlockedMinBufferUint( uint64_t address, uint byteOffset, uint value ) {
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    buffer.InterlockedMin( uint( address ) + byteOffset, value );
#else
    uint *word = ( uint * )( address + byteOffset );
    InterlockedMin( word[0], value );
#endif
}

// Lowers a 64-bit number to at most value atomically, such as a depth with an identity below it. For devices with
// GpuFeatureSupportFlagsBits::BufferInt64Atomics.
void InterlockedMinBufferUint64( uint64_t address, uint byteOffset, uint64_t value ) {
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    buffer.InterlockedMin64( uint( address ) + byteOffset, value );
#else
    uint64_t *number = ( uint64_t * )( address + byteOffset );
    InterlockedMin( number[0], value );
#endif
}

// Writes value where the word equals compare, atomically ( hash-table slots ). Returns the word
// before the call, so the write happened exactly when it equals compare.
uint InterlockedCompareExchangeBufferUint( uint64_t address, uint byteOffset, uint compare, uint value ) {
    uint previous;
#if defined( MKT_SUPPORT_D3D12 )
    RWByteAddressBuffer buffer = ResourceDescriptorHeap[NonUniformResourceIndex( uint( address >> 32 ) )];
    buffer.InterlockedCompareExchange( uint( address ) + byteOffset, compare, value, previous );
#else
    uint *word = ( uint * )( address + byteOffset );
    InterlockedCompareExchange( word[0], compare, value, previous );
#endif
    return previous;
}

struct BufferReference<T> {
    uint64_t address;

    __init( uint64_t value ) {
        address = value;
    }

    __subscript( uint index )->T {
        get {
            return LoadBufferValue<T>( address, index * sizeof( T ) );
        }
    }
};

struct RWBufferReference<T> {
    uint64_t address;

    __init( uint64_t value ) {
        address = value;
    }

    __subscript( uint index )->T {
        get {
            return LoadRWBufferValue<T>( address, index * sizeof( T ) );
        }
        [nonmutating] set {
            StoreBufferValue<T>( address, index * sizeof( T ), newValue );
        }
    }
};

#if defined( MKT_SUPPORT_D3D12 )
struct ResourceArray<T : IOpaqueDescriptor> {
    __subscript( uint index )->T {
        get {
            return getDescriptorFromHandle( DescriptorHandle<T>( uint2( NonUniformResourceIndex( index ), 0 ) ) );
        }
    }
};

struct SamplerArray {
    __subscript( uint index )->SamplerState {
        get {
            return SamplerDescriptorHeap[NonUniformResourceIndex( index )];
        }
    }
};
#endif
