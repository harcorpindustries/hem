/*
 * hem: interactive desktop application (M0: window, GPU surface, tactical backdrop).
 */
#include "hem/hem.h"

#include "app/backdrop.h"
#include "app/theme.h"
#include "gpu/gpu_context.h"
#include "io/image_png.h"
#include "platform/surface_glfw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct AppArgs {
    int smoke_frames;       /* >0: render N frames then exit */
    const char *screenshot; /* offscreen PNG written at exit in smoke mode */
    int width, height;
} AppArgs;

typedef struct App {
    GLFWwindow *window;
    HemGpu gpu;
    WGPUSurface surface;
    WGPUTextureFormat surface_format;
    int fb_width, fb_height;
    int configured;
    HemBackdrop backdrop;
} App;

static void usage(void) {
    printf("HEM %s\n\n"
           "usage: hem [options]\n"
           "  --version             print version and exit\n"
           "  --size WxH            initial window size (default 1600x900)\n"
           "  --smoke-test N        render N frames and exit (CI)\n"
           "  --screenshot FILE     with --smoke-test: write an offscreen PNG\n"
           "  --verbose             debug logging\n",
           hem_version_string());
}

static int parse_args(int argc, char **argv, AppArgs *a) {
    memset(a, 0, sizeof *a);
    a->width = 1600;
    a->height = 900;
    for (int i = 1; i < argc; ++i) {
        const char *s = argv[i];
        if (strcmp(s, "--version") == 0) {
            printf("hem %s (%s)\n", hem_version_string(), hem_git_sha());
            exit(0);
        } else if (strcmp(s, "--help") == 0 || strcmp(s, "-h") == 0) {
            usage();
            exit(0);
        } else if (strcmp(s, "--smoke-test") == 0 && i + 1 < argc) {
            a->smoke_frames = atoi(argv[++i]);
        } else if (strcmp(s, "--screenshot") == 0 && i + 1 < argc) {
            a->screenshot = argv[++i];
        } else if (strcmp(s, "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &a->width, &a->height) != 2) {
                fprintf(stderr, "bad --size\n");
                return -1;
            }
        } else if (strcmp(s, "--verbose") == 0) {
            hem_log_set_level(HEM_LOG_DEBUG);
        } else {
            fprintf(stderr, "unknown option: %s\n", s);
            usage();
            return -1;
        }
    }
    return 0;
}

static void on_glfw_error(int code, const char *desc) {
    HEM_FAIL("glfw: error %d: %s", code, desc);
}

static WGPUTextureFormat pick_surface_format(App *app) {
    WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
    WGPUTextureFormat chosen = WGPUTextureFormat_BGRA8Unorm;
    if (wgpuSurfaceGetCapabilities(app->surface, app->gpu.adapter, &caps) == WGPUStatus_Success &&
        caps.formatCount > 0) {
        chosen = caps.formats[0];
        /* Prefer non-sRGB 8-bit: the theme palette is authored as sRGB values. */
        for (size_t i = 0; i < caps.formatCount; ++i) {
            if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm ||
                caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) {
                chosen = caps.formats[i];
                break;
            }
        }
        wgpuSurfaceCapabilitiesFreeMembers(caps);
    }
    return chosen;
}

static void configure_surface(App *app) {
    glfwGetFramebufferSize(app->window, &app->fb_width, &app->fb_height);
    if (app->fb_width <= 0 || app->fb_height <= 0) {
        app->configured = 0;
        return;
    }
    WGPUSurfaceConfiguration cfg = WGPU_SURFACE_CONFIGURATION_INIT;
    cfg.device = app->gpu.device;
    cfg.format = app->surface_format;
    cfg.usage = WGPUTextureUsage_RenderAttachment;
    cfg.width = (uint32_t)app->fb_width;
    cfg.height = (uint32_t)app->fb_height;
    cfg.presentMode = WGPUPresentMode_Fifo;
    cfg.alphaMode = WGPUCompositeAlphaMode_Auto;
    wgpuSurfaceConfigure(app->surface, &cfg);
    app->configured = 1;
    HEM_DEBUG("surface: configured %dx%d", app->fb_width, app->fb_height);
}

static void encode_frame(HemBackdrop *backdrop, WGPUCommandEncoder enc, WGPUTextureView target) {
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = target;
    ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    ca.loadOp = WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Store;
    ca.clearValue.r = hem_theme_channel(HEM_COL_BG, 16);
    ca.clearValue.g = hem_theme_channel(HEM_COL_BG, 8);
    ca.clearValue.b = hem_theme_channel(HEM_COL_BG, 0);
    ca.clearValue.a = 1.0;
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    hem_backdrop_draw(backdrop, pass);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

static int render_frame(App *app, float t) {
    if (!app->configured) {
        return 0;
    }
    WGPUSurfaceTexture st = WGPU_SURFACE_TEXTURE_INIT;
    wgpuSurfaceGetCurrentTexture(app->surface, &st);
    switch (st.status) {
    case WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal:
    case WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal:
        break;
    case WGPUSurfaceGetCurrentTextureStatus_Timeout:
    case WGPUSurfaceGetCurrentTextureStatus_Outdated:
    case WGPUSurfaceGetCurrentTextureStatus_Lost:
        if (st.texture) {
            wgpuTextureRelease(st.texture);
        }
        configure_surface(app);
        return 0;
    default:
        HEM_FAIL("surface: get current texture failed (%d)", (int)st.status);
        return -1;
    }

    hem_backdrop_update(&app->backdrop, &app->gpu, (float)app->fb_width, (float)app->fb_height, t,
                        1);
    WGPUTextureView view = wgpuTextureCreateView(st.texture, NULL);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(app->gpu.device, NULL);
    encode_frame(&app->backdrop, enc, view);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(app->gpu.queue, 1, &cmd);
    wgpuSurfacePresent(app->surface);

    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    wgpuTextureViewRelease(view);
    wgpuTextureRelease(st.texture);
    return 0;
}

/* Render one frame into an offscreen RGBA8 texture and write it as PNG. */
static int offscreen_screenshot(App *app, const char *path, uint32_t w, uint32_t h, float t) {
    int rc = -1;
    HemBackdrop bd;
    if (hem_backdrop_init(&bd, &app->gpu, WGPUTextureFormat_RGBA8Unorm) != 0) {
        return -1;
    }
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.label = hem_sv("screenshot");
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
    td.dimension = WGPUTextureDimension_2D;
    td.size.width = w;
    td.size.height = h;
    td.size.depthOrArrayLayers = 1;
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    WGPUTexture tex = wgpuDeviceCreateTexture(app->gpu.device, &td);
    WGPUTextureView view = wgpuTextureCreateView(tex, NULL);

    const uint32_t row = (w * 4u + 255u) & ~255u;
    WGPUBufferDescriptor bdesc = WGPU_BUFFER_DESCRIPTOR_INIT;
    bdesc.label = hem_sv("screenshot-readback");
    bdesc.size = (uint64_t)row * h;
    bdesc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    WGPUBuffer buf = wgpuDeviceCreateBuffer(app->gpu.device, &bdesc);

    hem_backdrop_update(&bd, &app->gpu, (float)w, (float)h, t, 1);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(app->gpu.device, NULL);
    encode_frame(&bd, enc, view);
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = tex;
    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    dst.buffer = buf;
    dst.layout.bytesPerRow = row;
    dst.layout.rowsPerImage = h;
    WGPUExtent3D ext = {w, h, 1};
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &ext);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(app->gpu.queue, 1, &cmd);

    uint8_t *pixels = (uint8_t *)malloc((size_t)row * h);
    if (pixels && hem_gpu_map_read(&app->gpu, buf, 0, (size_t)row * h, pixels) == 0) {
        if (hem_write_png_rgba8(path, w, h, pixels, row) == 0) {
            HEM_INFO("screenshot: wrote %s (%ux%u)", path, w, h);
            rc = 0;
        } else {
            HEM_FAIL("screenshot: could not write %s", path);
        }
    }
    free(pixels);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    wgpuBufferRelease(buf);
    wgpuTextureViewRelease(view);
    wgpuTextureRelease(tex);
    hem_backdrop_destroy(&bd);
    return rc;
}

int main(int argc, char **argv) {
    AppArgs args;
    if (parse_args(argc, argv, &args) != 0) {
        return 2;
    }
    HEM_INFO("HEM %s (%s) // FDTD SYSTEM ONLINE", hem_version_string(), hem_git_sha());

    glfwSetErrorCallback(on_glfw_error);
    if (!glfwInit()) {
        HEM_FAIL("glfw: init failed");
        return 1;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

    App app;
    memset(&app, 0, sizeof app);
    char title[128];
    snprintf(title, sizeof title, "HEM // FDTD  v%s", hem_version_string());
    app.window = glfwCreateWindow(args.width, args.height, title, NULL, NULL);
    if (!app.window) {
        glfwTerminate();
        return 1;
    }

    int rc = 1;
    HemGpuOptions opt;
    hem_gpu_options_from_env(&opt);
    if (hem_gpu_create_instance(&app.gpu, &opt) != 0) {
        goto done;
    }
    app.surface = hem_glfw_create_surface(app.gpu.instance, app.window);
    if (!app.surface) {
        HEM_FAIL("surface: creation failed");
        goto done;
    }
    if (hem_gpu_create_device(&app.gpu, &opt, app.surface) != 0) {
        goto done;
    }
    app.surface_format = pick_surface_format(&app);
    configure_surface(&app);
    if (hem_backdrop_init(&app.backdrop, &app.gpu, app.surface_format) != 0) {
        goto done;
    }

    rc = 0;
    int frame = 0;
    double t0 = glfwGetTime();
    while (!glfwWindowShouldClose(app.window)) {
        glfwPollEvents();
        int w, h;
        glfwGetFramebufferSize(app.window, &w, &h);
        if (w != app.fb_width || h != app.fb_height) {
            configure_surface(&app);
        }
        if (render_frame(&app, (float)(glfwGetTime() - t0)) != 0) {
            rc = 1;
            break;
        }
        ++frame;
        if (args.smoke_frames > 0 && frame >= args.smoke_frames) {
            HEM_INFO("smoke: rendered %d frames", frame);
            break;
        }
    }

    if (rc == 0 && args.smoke_frames > 0 && args.screenshot) {
        rc = offscreen_screenshot(&app, args.screenshot, 1280, 720, 1.25f) == 0 ? 0 : 1;
    }

done:
    hem_backdrop_destroy(&app.backdrop);
    if (app.surface) {
        if (app.configured) {
            wgpuSurfaceUnconfigure(app.surface);
        }
        wgpuSurfaceRelease(app.surface);
    }
    hem_gpu_destroy(&app.gpu);
    glfwDestroyWindow(app.window);
    glfwTerminate();
    return rc;
}
