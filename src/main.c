/*
 * MicroView — minimal USB microscope viewer.
 *
 * Native and cross-platform on SDL3:
 *   - Linux: V4L2 · Windows: Media Foundation · macOS: AVFoundation
 *   - GPU rendering with linear interpolation
 *   - Fullscreen, Ctrl+wheel zoom anchored at the cursor
 *
 * MIT License.
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_NAME "MicroView"
#define APP_VERSION "0.2.0"
#define MAX_ZOOM 8.0f

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_Camera *camera;
    SDL_CameraID camera_id;
    SDL_Texture *texture;
    Uint8 *rgba;
    size_t rgba_cap;

    int src_w, src_h;
    SDL_PixelFormat src_format;
    int tex_w, tex_h;
    bool texture_failed;

    float zoom;
    float pan_x, pan_y;
    bool panning;
    float pan_last_x, pan_last_y;

    bool fullscreen;
    bool frozen;
    bool running;
    bool dirty;

    int win_w, win_h;
    int out_w, out_h;

    Uint64 last_title_ms;
    Uint64 last_open_try_ms;
    Uint64 last_activity_ms;
    bool cursor_hidden;

    int frames;
    Uint64 fps_start_ms;
    float fps;

    int requested_device;
    bool windowed;
    int want_w, want_h;
    Uint64 fullscreen_request_ms;
} App;

static void show_error(const char *message)
{
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, message, NULL);
}

static double spec_fps(const SDL_CameraSpec *s)
{
    if (s->framerate_denominator <= 0) {
        return 0.0;
    }
    return (double)s->framerate_numerator / (double)s->framerate_denominator;
}

static bool spec_better(const SDL_CameraSpec *a, const SDL_CameraSpec *b)
{
    const long area_a = (long)a->width * a->height;
    const long area_b = (long)b->width * b->height;
    if (area_a != area_b) {
        return area_a > area_b;
    }
    const double fps_a = spec_fps(a);
    const double fps_b = spec_fps(b);
    if (fps_a != fps_b) {
        return fps_a > fps_b;
    }
    /* Prefer packed YUV formats; they are usually the fastest. */
    const bool yuv_a = (a->format == SDL_PIXELFORMAT_YUY2 || a->format == SDL_PIXELFORMAT_UYVY ||
                        a->format == SDL_PIXELFORMAT_YVYU);
    const bool yuv_b = (b->format == SDL_PIXELFORMAT_YUY2 || b->format == SDL_PIXELFORMAT_UYVY ||
                        b->format == SDL_PIXELFORMAT_YVYU);
    return yuv_a && !yuv_b;
}

static bool open_camera(App *app, int index)
{
    int count = 0;
    SDL_CameraID *ids = SDL_GetCameras(&count);
    if (ids == NULL || count == 0) {
        SDL_free(ids);
        return false;
    }
    if (index < 0 || index >= count) {
        index = 0;
    }

    const SDL_CameraID id = ids[index];
    SDL_free(ids);

    SDL_CameraSpec chosen;
    bool has_choice = false;
    int format_count = 0;
    SDL_CameraSpec **formats = SDL_GetCameraSupportedFormats(id, &format_count);
    if (formats != NULL) {
        for (int i = 0; i < format_count; i++) {
            SDL_CameraSpec *s = formats[i];
            if (s == NULL || s->width <= 0 || s->height <= 0) {
                continue;
            }
            /* MJPG cannot be converted with SDL_ConvertPixels; skip it. */
            if (s->format == SDL_PIXELFORMAT_MJPG) {
                continue;
            }
            if (!has_choice || spec_better(s, &chosen)) {
                chosen = *s;
                has_choice = true;
            }
        }
        SDL_free(formats);
    }

    SDL_Camera *camera = SDL_OpenCamera(id, has_choice ? &chosen : NULL);
    if (camera == NULL) {
        SDL_Log("Could not open camera %d: %s", index, SDL_GetError());
        return false;
    }

    if (app->texture != NULL) {
        SDL_DestroyTexture(app->texture);
        app->texture = NULL;
    }
    app->tex_w = app->tex_h = 0;
    app->src_w = app->src_h = 0;
    app->texture_failed = false;

    SDL_CameraSpec actual;
    if (SDL_GetCameraFormat(camera, &actual)) {
        SDL_Log("Camera %d: %s — %dx%d @ %.0f fps (%s)", index, SDL_GetCameraName(id),
                actual.width, actual.height, spec_fps(&actual),
                SDL_GetPixelFormatName(actual.format));
        app->src_w = actual.width;
        app->src_h = actual.height;
    }

    app->camera = camera;
    app->camera_id = id;
    app->frozen = false;
    return true;
}

static void close_camera(App *app)
{
    if (app->camera != NULL) {
        SDL_CloseCamera(app->camera);
        app->camera = NULL;
    }
}

static void fit_scale(const App *app, float *scale, float *ox, float *oy)
{
    if (app->src_w <= 0 || app->src_h <= 0 || app->out_w <= 0 || app->out_h <= 0) {
        *scale = 1.0f;
        *ox = *oy = 0.0f;
        return;
    }
    const float fit = SDL_min((float)app->out_w / (float)app->src_w,
                              (float)app->out_h / (float)app->src_h);
    *scale = fit * app->zoom;
    *ox = ((float)app->out_w - (float)app->src_w * (*scale)) / 2.0f + app->pan_x;
    *oy = ((float)app->out_h - (float)app->src_h * (*scale)) / 2.0f + app->pan_y;
}

static void clamp_pan(App *app)
{
    float scale, ox, oy;
    fit_scale(app, &scale, &ox, &oy);
    (void)ox;
    (void)oy;

    const float tw = (float)app->src_w * scale;
    const float th = (float)app->src_h * scale;

    if (tw <= (float)app->out_w) {
        app->pan_x = 0.0f;
    } else {
        const float lim = (tw - (float)app->out_w) / 2.0f;
        app->pan_x = SDL_max(-lim, SDL_min(lim, app->pan_x));
    }
    if (th <= (float)app->out_h) {
        app->pan_y = 0.0f;
    } else {
        const float lim = (th - (float)app->out_h) / 2.0f;
        app->pan_y = SDL_max(-lim, SDL_min(lim, app->pan_y));
    }
}

static void reset_view(App *app)
{
    app->zoom = 1.0f;
    app->pan_x = 0.0f;
    app->pan_y = 0.0f;
    app->dirty = true;
}

static void zoom_at(App *app, float mx, float my, float wheel_y)
{
    if (app->src_w <= 0 || app->src_h <= 0) {
        return;
    }

    float scale, ox, oy;
    fit_scale(app, &scale, &ox, &oy);
    const float vx = (mx - ox) / scale;
    const float vy = (my - oy) / scale;

    const float factor = (wheel_y > 0.0f) ? 1.15f : (1.0f / 1.15f);
    const float next = SDL_max(1.0f, SDL_min(MAX_ZOOM, app->zoom * factor));
    if (SDL_fabsf(next - app->zoom) < 0.0001f) {
        return;
    }
    app->zoom = next;

    fit_scale(app, &scale, &ox, &oy);
    app->pan_x = mx - vx * scale - ((float)app->out_w - (float)app->src_w * scale) / 2.0f;
    app->pan_y = my - vy * scale - ((float)app->out_h - (float)app->src_h * scale) / 2.0f;
    clamp_pan(app);
    app->dirty = true;
}

static void toggle_fullscreen(App *app)
{
    app->fullscreen = !app->fullscreen;
    if (!SDL_SetWindowFullscreen(app->window, app->fullscreen)) {
        SDL_Log("Could not toggle fullscreen mode: %s", SDL_GetError());
    }
    app->dirty = true;
}

static void toggle_freeze(App *app)
{
    app->frozen = !app->frozen;
    app->last_title_ms = 0;
    app->dirty = true;
}

static bool ensure_texture(App *app, SDL_Surface *frame)
{
    if (frame->w <= 0 || frame->h <= 0) {
        return false;
    }

    if (app->texture == NULL || app->tex_w != frame->w || app->tex_h != frame->h) {
        if (app->texture != NULL) {
            SDL_DestroyTexture(app->texture);
        }
        app->texture = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, frame->w, frame->h);
        if (app->texture == NULL) {
            if (!app->texture_failed) {
                SDL_Log("Could not create texture: %s", SDL_GetError());
                app->texture_failed = true;
            }
            return false;
        }
        SDL_SetTextureScaleMode(app->texture, SDL_SCALEMODE_LINEAR);
        app->tex_w = frame->w;
        app->tex_h = frame->h;
    }

    const size_t stride = (size_t)frame->w * 4u;
    const size_t needed = stride * (size_t)frame->h;
    if (app->rgba_cap < needed) {
        Uint8 *p = (Uint8 *)SDL_realloc(app->rgba, needed);
        if (p == NULL) {
            return false;
        }
        app->rgba = p;
        app->rgba_cap = needed;
    }

    if (!SDL_ConvertPixels(frame->w, frame->h, frame->format, frame->pixels, frame->pitch,
                           SDL_PIXELFORMAT_ARGB8888, app->rgba, (int)stride)) {
        if (!app->texture_failed) {
            SDL_Log("Could not convert frame (%s): %s",
                    SDL_GetPixelFormatName(frame->format), SDL_GetError());
            app->texture_failed = true;
        }
        return false;
    }

    if (!SDL_UpdateTexture(app->texture, NULL, app->rgba, (int)stride)) {
        return false;
    }

    app->src_w = frame->w;
    app->src_h = frame->h;
    app->src_format = frame->format;
    return true;
}

static void render(App *app)
{
    SDL_GetWindowSize(app->window, &app->win_w, &app->win_h);
    SDL_GetRenderOutputSize(app->renderer, &app->out_w, &app->out_h);
    if (app->out_w <= 0 || app->out_h <= 0) {
        return;
    }

    SDL_SetRenderDrawColor(app->renderer, 11, 11, 13, 255);
    SDL_RenderClear(app->renderer);

    if (app->texture != NULL && app->src_w > 0 && app->src_h > 0) {
        float scale, ox, oy;
        fit_scale(app, &scale, &ox, &oy);
        const SDL_FRect dst = {
            ox, oy,
            (float)app->src_w * scale,
            (float)app->src_h * scale,
        };
        SDL_RenderTexture(app->renderer, app->texture, NULL, &dst);
    }

    if (app->frozen) {
        const float u = SDL_max(1.0f, (float)app->out_h / 1080.0f);
        const float margin = 20.0f * u;
        const float bw = 64.0f * u;
        const float bh = 44.0f * u;
        const float bar_w = 7.0f * u;
        const float bar_h = 22.0f * u;
        const float gap = 10.0f * u;
        const SDL_FRect bg = {margin, margin, bw, bh};
        const SDL_FRect bar1 = {margin + (bw - (bar_w * 2.0f + gap)) / 2.0f,
                                margin + (bh - bar_h) / 2.0f, bar_w, bar_h};
        const SDL_FRect bar2 = {bar1.x + bar_w + gap, bar1.y, bar_w, bar_h};

        SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 180);
        SDL_RenderFillRect(app->renderer, &bg);
        SDL_SetRenderDrawColor(app->renderer, 255, 255, 255, 255);
        SDL_RenderFillRect(app->renderer, &bar1);
        SDL_RenderFillRect(app->renderer, &bar2);
        SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
    }

    SDL_RenderPresent(app->renderer);
    app->dirty = false;
}

static void update_title(App *app)
{
    const Uint64 now = SDL_GetTicks();
    if (now - app->last_title_ms < 400) {
        return;
    }
    app->last_title_ms = now;

    char title[192];
    if (app->src_w > 0) {
        SDL_snprintf(title, sizeof(title),
                     APP_NAME " - %dx%d -> %dx%d | %.0f fps | %.2fx%s",
                     app->src_w, app->src_h, app->out_w, app->out_h, app->fps,
                     app->zoom, app->frozen ? " | FROZEN" : "");
    } else {
        SDL_snprintf(title, sizeof(title), APP_NAME " — waiting for camera…");
    }
    SDL_SetWindowTitle(app->window, title);
}

static void update_cursor(App *app)
{
    const Uint64 now = SDL_GetTicks();
    if (!app->panning && !app->cursor_hidden && now - app->last_activity_ms > 1600) {
        SDL_HideCursor();
        app->cursor_hidden = true;
    }
}

static void on_activity(App *app)
{
    app->last_activity_ms = SDL_GetTicks();
    if (app->cursor_hidden) {
        SDL_ShowCursor();
        app->cursor_hidden = false;
    }
}

static void print_formats(SDL_CameraID id)
{
    int count = 0;
    SDL_CameraSpec **formats = SDL_GetCameraSupportedFormats(id, &count);
    if (formats == NULL) {
        return;
    }
    for (int i = 0; i < count; i++) {
        const SDL_CameraSpec *s = formats[i];
        printf("    %4dx%-4d @ %5.1f fps  %s\n", s->width, s->height, spec_fps(s),
               SDL_GetPixelFormatName(s->format));
    }
    SDL_free(formats);
}

static void list_cameras(void)
{
    int count = 0;
    SDL_CameraID *ids = SDL_GetCameras(&count);
    if (ids == NULL || count == 0) {
        printf("No cameras detected.\n");
        SDL_free(ids);
        return;
    }
    for (int i = 0; i < count; i++) {
        printf("%d: %s\n", i, SDL_GetCameraName(ids[i]));
        print_formats(ids[i]);
    }
    SDL_free(ids);
}

static void usage(const char *argv0)
{
    printf(APP_NAME " " APP_VERSION "\n\n"
           "Usage: %s [options]\n\n"
           "  --list              list cameras and formats\n"
           "  --device N          camera index (default: 0)\n"
           "  --size WxH          window size (default: 1920x1080)\n"
           "  --windowed          start windowed instead of fullscreen\n"
           "  -h, --help          show this help\n"
           "  --version           show version\n\n"
           "Controls:\n"
           "  Ctrl + wheel        zoom anchored at the cursor\n"
           "  Drag                pan the zoomed image\n"
           "  Double-click / 0    reset zoom\n"
           "  Space               freeze / unfreeze image\n"
           "  F11                 toggle fullscreen\n"
           "  Esc                 leave fullscreen / quit\n"
           "  Q                   quit\n",
           argv0);
}

int main(int argc, char *argv[])
{
    App app;
    SDL_memset(&app, 0, sizeof(app));
    app.requested_device = 0;
    app.want_w = 1920;
    app.want_h = 1080;
    app.zoom = 1.0f;
    app.running = true;
    app.dirty = true;

    bool list_only = false;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (SDL_strcmp(arg, "--list") == 0) {
            list_only = true;
        } else if (SDL_strcmp(arg, "--windowed") == 0) {
            app.windowed = true;
        } else if (SDL_strcmp(arg, "--device") == 0 && i + 1 < argc) {
            app.requested_device = SDL_atoi(argv[++i]);
        } else if (SDL_strcmp(arg, "--size") == 0 && i + 1 < argc) {
            int w = 0, h = 0;
            if (sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
                app.want_w = w;
                app.want_h = h;
            }
        } else if (SDL_strcmp(arg, "-h") == 0 || SDL_strcmp(arg, "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (SDL_strcmp(arg, "--version") == 0) {
            printf(APP_NAME " " APP_VERSION "\n");
            return 0;
        } else {
            SDL_Log("Unknown option: %s", arg);
            usage(argv[0]);
            return 1;
        }
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_CAMERA)) {
        show_error(SDL_GetError());
        return 1;
    }

    if (list_only) {
        list_cameras();
        SDL_Quit();
        return 0;
    }

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    app.window = SDL_CreateWindow(APP_NAME, app.want_w, app.want_h, flags);
    if (app.window == NULL) {
        show_error(SDL_GetError());
        SDL_Quit();
        return 1;
    }

    app.renderer = SDL_CreateRenderer(app.window, NULL);
    if (app.renderer == NULL) {
        show_error(SDL_GetError());
        SDL_DestroyWindow(app.window);
        SDL_Quit();
        return 1;
    }
    if (!SDL_SetRenderVSync(app.renderer, 1)) {
        SDL_Log("VSync not available: %s", SDL_GetError());
    }
    SDL_Log("Render: %s", SDL_GetRendererName(app.renderer));

    app.fullscreen = false;
    /* Request fullscreen after the window is mapped. */
    app.fullscreen_request_ms = app.windowed ? 0 : SDL_GetTicks() + 120;

    if (!open_camera(&app, app.requested_device)) {
        SDL_Log("No camera available; will retry automatically.");
        app.last_open_try_ms = SDL_GetTicks();
    }

    app.fps_start_ms = SDL_GetTicks();
    app.last_activity_ms = app.fps_start_ms;

    while (app.running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
                app.running = false;
                break;
            case SDL_EVENT_KEY_DOWN:
                if (event.key.repeat) {
                    break;
                }
                if (event.key.key == SDLK_F11) {
                    toggle_fullscreen(&app);
                } else if (event.key.key == SDLK_ESCAPE) {
                    if (app.fullscreen) {
                        toggle_fullscreen(&app);
                    } else {
                        app.running = false;
                    }
                } else if (event.key.key == SDLK_Q) {
                    app.running = false;
                } else if (event.key.key == SDLK_0) {
                    reset_view(&app);
                } else if (event.key.key == SDLK_SPACE) {
                    toggle_freeze(&app);
                }
                on_activity(&app);
                break;
            case SDL_EVENT_MOUSE_WHEEL: {
                const SDL_Keymod mod = SDL_GetModState();
                if ((mod & SDL_KMOD_CTRL) != 0 && event.wheel.y != 0.0f) {
                    float mx = event.wheel.mouse_x;
                    float my = event.wheel.mouse_y;
                    if (app.win_w > 0 && app.win_h > 0) {
                        mx *= (float)app.out_w / (float)app.win_w;
                        my *= (float)app.out_h / (float)app.win_h;
                    }
                    float dy = event.wheel.y;
                    if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                        dy = -dy;
                    }
                    zoom_at(&app, mx, my, dy);
                }
                on_activity(&app);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                on_activity(&app);
                if (event.button.button == SDL_BUTTON_LEFT) {
                    if (event.button.clicks >= 2) {
                        reset_view(&app);
                    } else if (app.zoom > 1.0f) {
                        app.panning = true;
                        app.pan_last_x = event.button.x;
                        app.pan_last_y = event.button.y;
                    }
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button == SDL_BUTTON_LEFT) {
                    app.panning = false;
                }
                on_activity(&app);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                on_activity(&app);
                if (app.panning && app.win_w > 0 && app.win_h > 0) {
                    const float dx = (event.motion.x - app.pan_last_x) *
                                     (float)app.out_w / (float)app.win_w;
                    const float dy = (event.motion.y - app.pan_last_y) *
                                     (float)app.out_h / (float)app.win_h;
                    app.pan_x += dx;
                    app.pan_y += dy;
                    app.pan_last_x = event.motion.x;
                    app.pan_last_y = event.motion.y;
                    clamp_pan(&app);
                    app.dirty = true;
                }
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                clamp_pan(&app);
                app.dirty = true;
                break;
            case SDL_EVENT_CAMERA_DEVICE_REMOVED:
                if (app.camera != NULL && event.cdevice.which == app.camera_id) {
                    SDL_Log("Camera disconnected.");
                    close_camera(&app);
                    if (app.texture != NULL) {
                        SDL_DestroyTexture(app.texture);
                        app.texture = NULL;
                    }
                    app.tex_w = app.tex_h = 0;
                    app.src_w = app.src_h = 0;
                    app.frozen = false;
                    app.last_title_ms = 0;
                    app.last_open_try_ms = 0;
                    app.dirty = true;
                }
                break;
            case SDL_EVENT_CAMERA_DEVICE_APPROVED:
                if (app.camera == NULL) {
                    app.last_open_try_ms = 0;
                }
                break;
            default:
                break;
            }
        }

        if (app.fullscreen_request_ms != 0 && SDL_GetTicks() >= app.fullscreen_request_ms) {
            app.fullscreen_request_ms = 0;
            if (SDL_SetWindowFullscreen(app.window, true)) {
                app.fullscreen = true;
            } else {
                SDL_Log("Could not enable fullscreen: %s", SDL_GetError());
            }
            clamp_pan(&app);
            app.dirty = true;
        }

        if (app.camera == NULL) {
            const Uint64 now = SDL_GetTicks();
            if (now - app.last_open_try_ms > 1000) {
                app.last_open_try_ms = now;
                open_camera(&app, app.requested_device);
                app.dirty = true;
            }
        }

        if (app.camera != NULL) {
            Uint64 timestamp = 0;
            SDL_Surface *frame = SDL_AcquireCameraFrame(app.camera, &timestamp);
            if (frame != NULL) {
                /* While frozen, keep draining frames so the camera stays live
                   and the next unfrozen frame is always fresh. */
                if (!app.frozen && ensure_texture(&app, frame)) {
                    app.dirty = true;
                    app.frames++;
                }
                SDL_ReleaseCameraFrame(app.camera, frame);
            }
        }

        const Uint64 now = SDL_GetTicks();
        if (now - app.fps_start_ms >= 1000) {
            app.fps = (float)app.frames * 1000.0f / (float)(now - app.fps_start_ms);
            app.frames = 0;
            app.fps_start_ms = now;
        }

        if (app.dirty) {
            render(&app);
        }

        update_title(&app);
        update_cursor(&app);
        SDL_Delay(2);
    }

    close_camera(&app);
    if (app.texture != NULL) {
        SDL_DestroyTexture(app.texture);
    }
    SDL_free(app.rgba);
    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
    return 0;
}
