# NVIDIA RTXDI-Library ( shader headers )

The shader side of NVIDIA RTXDI-Library ( NVIDIA RTX SDKs license, see LICENSE.txt ), from
https://github.com/NVIDIA-RTX/RTXDI-Library at commit b67f61cd0bfa6792acbf5429bb29a68ee5cdd808,
unmodified: Include/Rtxdi as Rtxdi/.

The path tracer's ReSTIR passes ( base/Restir_Bridge.slang, Restir_Comp.slang ) include its
resampling functions and implement its RAB_* bridge over Mikoto's lights, surfaces and ray queries.
The library's C++ runtime is not used: the renderer fills its parameter structs itself
( Renderer/Sources/RayTracingRestir.cc ).
