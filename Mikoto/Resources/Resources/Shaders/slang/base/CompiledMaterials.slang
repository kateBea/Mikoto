// Compiled materials ( phase 23e ), written by the renderer from the materials marked Compiled.
// This file is generated: it is replaced at run time and its default declares no shapes.
#ifndef MIKOTO_COMPILED_MATERIALS_SLANG
#define MIKOTO_COMPILED_MATERIALS_SLANG

// Runs shape @p shape, numbered by the engine from 1; false when this build of the shader does not know it.
bool EvaluateCompiledMaterialGraph( uint shape, MaterialGraphBinding binding, MaterialGraphInputs input,
    SamplerState sampler, uint requestedOutputs, out MaterialGraphResult result ) {
    switch ( shape ) {
        default:
            result = BeginMaterialGraphResult( binding, requestedOutputs );
            return false;
    }
}

#endif// MIKOTO_COMPILED_MATERIALS_SLANG
