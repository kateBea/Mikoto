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

#ifndef MIKOTO_EDITOR_APPLICATION_IMAGE_COMPARISON_HH
#define MIKOTO_EDITOR_APPLICATION_IMAGE_COMPARISON_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::editor {

    /** How far a render is from its reference. */
    struct ImageComparison {
        /**
         * HDR-FLIP's mean over the image, from 0 ( identical ) to 1: what a viewer would notice when
         * flipping between the two at a range of exposures.
         */
        core::f32 mMeanFlip{};

        /**
         * Relative mean squared error ( see ComputeRelativeMse ): the Monte Carlo noise measure, which
         * halves when the sample count doubles for an unbiased estimator.
         */
        core::f32 mRelativeMse{};

        /** Pixels holding NaN or infinity in the render, counted as errors and compared as black. */
        core::u32 mNonFinitePixels{};

        /** FLIP's error per pixel through the magma colour map, RGBA8 at the images' size. */
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<core::u8> mErrorMap{};
    };

    /**
     * Relative mean squared error of @p test against @p reference, per channel:
     *
     *     relMSE = mean( ( t - r )^2 / ( r^2 + e ) ),  e = kRelativeMseEpsilon
     *
     * Dividing by the reference's square weighs dark and bright regions alike; e keeps black
     * reference pixels from dividing by zero ( Rousselle et al. 2011, "Adaptive Sampling and
     * Reconstruction using Greedy Error Minimization" ).
     * @pre Both images have the same size.
     */
    MKT_NODISCARD auto ComputeRelativeMse( const renderer::ReferenceImage &reference, const renderer::ReferenceImage &test ) -> core::f32;

    /**
     * Compares a render with its reference: HDR-FLIP, relative MSE and FLIP's error map.
     * Runs on the CPU and takes a few seconds at 1080p: call it off the UI thread.
     * @throws RuntimeException When the images differ in size or are empty.
     */
    MKT_NODISCARD auto CompareImages( const renderer::ReferenceImage &reference, const renderer::ReferenceImage &test ) -> ImageComparison;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_IMAGE_COMPARISON_HH
