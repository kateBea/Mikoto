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

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Platform/Window.hh>

#include <Rhi/OpenGL/OpenGLContextProvider.hh>
#include <Rhi/OpenGL/OpenGLDevice.hh>
#include <Rhi/OpenGL/OpenGLEsFunctions.hh>

namespace mikoto::rhi::opengl {

    ContextProvider::ContextProvider( const rhi::ContextProviderCreateInfo &createInfo )
        : mCreateInfo{ createInfo } {
    }

    auto ContextProvider::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mContext = mCreateInfo.mWindow ? mCreateInfo.mWindow->GetOpenGLContext() : nullptr;

        if ( !mContext || !mContext->MakeCurrent() ) {
            MKT_THROW_RUNTIME_ERROR( "The OpenGL device requires a current window context." );
        }

        // Resolve functions through the context's window backend.
        // https://wiki.libsdl.org/SDL3/SDL_GL_GetProcAddress
        const auto version{ gladLoadGLUserPtr( []( void *user, const char *name ) -> GLADapiproc {
            return static_cast<platform::IOpenGLWindowContext *>( user )->GetProcAddress( name );
        },
            mContext ) };

        mIsEs = version && IsEsContext();

        if ( mIsEs ) {
            LoadEsFunctions( *mContext );
        }
        else if ( !version || !GLAD_GL_VERSION_4_6 ) {
            MKT_THROW_RUNTIME_ERROR( "An active OpenGL 4.6 core context is required." );
        }

        SetupDebugCallback();
    }

    auto ContextProvider::Shutdown() -> void {
        mContext = nullptr;
    }

    auto ContextProvider::CreateDevice( const rhi::GpuDeviceCreateInfo &createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> {
        MKT_BEGIN_PROFILER();
        return eastl::make_unique<Device>( *this, createInfo );
    }

    auto ContextProvider::GetGraphicsApi() const -> rhi::GraphicsAPI {
        return mCreateInfo.mApi;
    }

    auto ContextProvider::GetValidationLevel() const -> rhi::ValidationLevel {
        return mCreateInfo.mValidation;
    }

    auto ContextProvider::GetCrashDiagnosticsLevel() const -> rhi::CrashDiagnosticsLevel {
        return mCreateInfo.mCrashDiagnostics;
    }

    auto ContextProvider::GetContext() const -> platform::IOpenGLWindowContext * {
        return mContext;
    }

    auto ContextProvider::IsEs() const -> bool {
        return mIsEs;
    }

    auto ContextProvider::SetupDebugCallback() -> void {
        if ( mCreateInfo.mValidation == rhi::ValidationLevel::eOff ) {
            return;
        }

        glEnable( GL_DEBUG_OUTPUT );
        glEnable( GL_DEBUG_OUTPUT_SYNCHRONOUS );

        // https://registry.khronos.org/OpenGL-Refpages/gl4/html/glDebugMessageCallback.xhtml
        glDebugMessageCallback( []( GLenum, GLenum, GLuint, GLenum severity, GLsizei, const GLchar *message, const void * ) {
            switch ( severity ) {
                case GL_DEBUG_SEVERITY_HIGH:
                    MKT_CORE_LOGGER_ERROR( "OpenGL Error: {}", message );
                    break;
                case GL_DEBUG_SEVERITY_MEDIUM:
                    MKT_CORE_LOGGER_WARN( "OpenGL Warn: {}", message );
                    break;
                case GL_DEBUG_SEVERITY_LOW:
                    MKT_CORE_LOGGER_INFO( "OpenGL Info: {}", message );
                    break;
                default:
                    MKT_CORE_LOGGER_DEBUG( "OpenGL Debug: {}", message );
                    break;
            }
        }, nullptr );

        // https://registry.khronos.org/OpenGL-Refpages/gl4/html/glDebugMessageControl.xhtml
        glDebugMessageControl( GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, nullptr, GL_TRUE );
    }
}// namespace mikoto::rhi::opengl
