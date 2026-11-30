#include "engine/runtime.h"
#include "build_info.h"
#include "engine/world_shaders.h"
#ifdef __ANDROID__
#include "engine/gpu_registry.h"
#endif

namespace OpenBlood2
{

    bool Runtime::initialize(bool gpu_debug, std::string& error)
    {
        SDL_SetAppMetadata("OpenBlood 2", build::version, build::game_identifier);
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        {
            error = SDL_GetError();
            return false;
        }
        sdl_initialized = true;
        SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#if defined(SDL_PLATFORM_ANDROID)
        // SDL's Android fullscreen path owns the immersive system bars.
        window_flags |= SDL_WINDOW_FULLSCREEN;
#endif
        window = SDL_CreateWindow("OpenBlood 2", 1200, 780, window_flags);
        if (!window)
        {
            error = SDL_GetError();
            return false;
        }
#ifdef __ANDROID__
        // Opt out of Vulkan features the renderer never uses; many phone GPUs lack them
        // (drawIndirectFirstInstance on Adreno 5xx), and SDL requires them by default.
        {
            const SDL_PropertiesID props = SDL_CreateProperties();
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN,
                                   (WorldShaderFormats & SDL_GPU_SHADERFORMAT_SPIRV) != 0);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN,
                                   (WorldShaderFormats & SDL_GPU_SHADERFORMAT_MSL) != 0);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, gpu_debug);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN, false);

            // Vulkan, then SDL's GLES driver, unless the launcher picked one (SDL_GPU_DRIVER).
            const char* forced = SDL_GetHint(SDL_HINT_GPU_DRIVER);
            const char* const order[] = {forced && *forced ? forced : "vulkan", forced && *forced ? nullptr : "gles"};
            for (const char* name : order)
            {
                if (!name || gpu)
                    continue;
                SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, name);
                SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, true);
                gpu = SDL_CreateGPUDeviceWithProperties(props);
                if (!gpu)
                {
                    // Some Mali GPUs have no samplerAnisotropy; retry and sample without it.
                    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, false);
                    gpu = SDL_CreateGPUDeviceWithProperties(props);
                    gpu_sampler_anisotropy = gpu == nullptr;
                }
            }
            SDL_DestroyProperties(props);
            // With SDL's default of 2, Vulkan waits on the display every frame (Pixel 2: 22 fps, not 47).
            if (gpu)
                SDL_SetGPUAllowedFramesInFlight(gpu, 3);
        }
#else
        gpu = SDL_CreateGPUDevice(WorldShaderFormats, gpu_debug, nullptr);
#endif
        if (!gpu || !SDL_ClaimWindowForGPUDevice(gpu, window))
        {
            error = SDL_GetError();
            return false;
        }
        window_claimed = true;
        if (!SDL_SetGPUSwapchainParameters(gpu, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC))
        {
            error = SDL_GetError();
            return false;
        }
        return true;
    }

    bool Runtime::initialize_window(std::string& error)
    {
        SDL_SetAppMetadata("OpenBlood 2", build::version, build::game_identifier);
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        {
            error = SDL_GetError();
            return false;
        }
        sdl_initialized = true;
        window = SDL_CreateWindow("OpenBlood 2", 1200, 780, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!window)
        {
            error = SDL_GetError();
            return false;
        }
        return true;
    }

    Runtime::~Runtime()
    {
        if (gpu && owns_gpu)
        {
            SDL_WaitForGPUIdle(gpu);
            if (window_claimed)
                SDL_ReleaseWindowFromGPUDevice(gpu, window);
            SDL_DestroyGPUDevice(gpu);
        }
        if (window)
            SDL_DestroyWindow(window);
        if (sdl_initialized)
            SDL_Quit();
    }

} // namespace OpenBlood2
