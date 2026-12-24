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

// Direct constant-buffer declarations for layouts compatible with CPU and cbuffer packing.
// Packed root-constant records use the separate decoding wrapper in Base.slang.

#pragma once

// Use for layouts that already match the CPU and HLSL cbuffer packing rules.
// D3D12 root constants are exposed at b0; Vulkan carries the same bytes through
// its push-constant range. Packed layouts use Base.slang's decoding wrapper.
#if defined( MKT_SUPPORT_D3D12 )
#define MKT_DECLARE_PUSH_CONSTANT_BUFFER( Type, Name ) ConstantBuffer<Type> Name : register( b0 )
#elif defined( MKT_SUPPORT_D3D11 )
#define MKT_DECLARE_PUSH_CONSTANT_BUFFER( Type, Name ) ConstantBuffer<Type> Name : register( b0 )
#else
#define MKT_DECLARE_PUSH_CONSTANT_BUFFER( Type, Name ) [[vk::push_constant]] ConstantBuffer<Type> Name
#endif
