#include <assert.h>
#include "navigation.h"

static int test(void) {
    View v = {0};
    for (int i = 0; i < 3; i++) {
        tap(&v, 180, 180 + 205 * i);
        assert(v.enter && v.room == i);
        advance(&v, .2);
        assert(v.zoom > 0 && v.zoom < 1);
        tap(&v, 380, 775);
        assert(v.style == i + 1 && v.room == i);
        tap(&v, 28, 32);
        advance(&v, .5);
        assert(!v.enter && v.zoom == 0);
    }
    tap(&v, 10, 10);
    assert(!v.enter);
    v.style = 0;
    tap(&v, 22, 774);
    assert(v.style == 4);
    tap(&v, 210, 130);
    advance(&v, 1);
    assert(v.zoom == 1);
    v = (View){.style = 3};
    tap(&v, 90, 313);
    assert(v.enter && v.room == 0);
    return 0;
}

#include <SDL.h>
#include "display.h"

static int proof(void) {
    cairo_surface_t *sheet = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 2000, 1600);
    c = cairo_create(sheet);
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 2; j++) {
            cairo_save(c);
            cairo_translate(c, i * 400, j * 800);
            cairo_rectangle(c, 0, 0, 400, 800);
            cairo_clip(c);
            draw((View){.style = i, .zoom = j});
            cairo_restore(c);
        }
    cairo_status_t status = cairo_status(c);
    cairo_destroy(c);
    if (!status)
        status = cairo_surface_write_to_png(sheet, "build/studies.png");
    cairo_surface_destroy(sheet);
    return status != CAIRO_STATUS_SUCCESS;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--test")) {
        test();
        assert(sizeof chats / sizeof chats[0] == 9);
        assert(chat_center(8, 1) + 32 < 748);
        assert(chat_center(1, 1) - chat_center(0, 1) >= 60);
        assert(chats[0].agent && !chats[1].agent);
        cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 400, 800);
        c = cairo_create(surface);
        for (int i = 0; i < 5; i++)
            for (int room = 0; room < 3; room++)
                for (int j = 0; j <= 4; j++) {
                    clock_s += .125;
                    draw((View){.style = i, .room = room, .zoom = j * .25});
                    assert(cairo_status(c) == CAIRO_STATUS_SUCCESS);
                }
        cairo_destroy(c);
        cairo_surface_destroy(surface);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--proof"))
        return proof();
    if (SDL_Init(SDL_INIT_VIDEO))
        goto fail;
    SDL_Window *window = SDL_CreateWindow("Foundry  /  Motion studies", SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOWPOS_CENTERED, 400, 800,
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window)
        goto fail;
    SDL_Renderer *renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    if (!renderer || SDL_RenderSetLogicalSize(renderer, 400, 800))
        goto fail;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    SDL_Texture *tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, 800, 1600);
    if (!tex)
        goto fail;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 800, 1600);
    c = cairo_create(surface);
    cairo_scale(c, 2, 2);
    View v = {0};
    if (argc == 2 && !strcmp(argv[1], "--mess"))
        v = (View){.style = 4, .enter = true, .zoom = 1};
    bool run = true, paused = false;
    Uint32 last = SDL_GetTicks();
    while (run) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT)
                run = false;
            if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT)
                tap(&v, e.button.x, e.button.y);
            if (e.type == SDL_KEYDOWN) {
                SDL_Keycode key = e.key.keysym.sym;
                if (key >= SDLK_1 && key <= SDLK_5)
                    v.style = key - SDLK_1;
                if (key == SDLK_ESCAPE)
                    v.enter = false;
                if (key == SDLK_SPACE)
                    paused = !paused;
                if (key == SDLK_LEFT || key == SDLK_RIGHT)
                    tap(&v, key == SDLK_LEFT ? 20 : 380, 775);
            }
        }
        Uint32 now = SDL_GetTicks();
        double dt = (now - last) / 1000.;
        last = now;
        if (!paused)
            clock_s += dt;
        advance(&v, dt);
        draw(v);
        cairo_surface_flush(surface);
        if (SDL_UpdateTexture(tex, NULL, cairo_image_surface_get_data(surface),
                              cairo_image_surface_get_stride(surface)) ||
            SDL_RenderClear(renderer) || SDL_RenderCopy(renderer, tex, NULL, NULL))
            goto fail;
        SDL_RenderPresent(renderer);
        if ((v.enter && v.zoom == 1) || (paused && !v.enter && v.zoom == 0)) {
            SDL_WaitEventTimeout(NULL, 500);
            last = SDL_GetTicks();
        }
    }
    cairo_destroy(c);
    cairo_surface_destroy(surface);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
fail:
    fprintf(stderr, "SDL: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
}
