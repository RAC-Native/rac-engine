/* A solo Veldin challenge. Count fresh presses, so holding Square scores only once. */
#include <rac1_mod.h>
#include <stdio.h>

RAC1_MOD_DECLARE_ABI()

enum { GOAL = 5, SECONDS = 4, PRIZE = 100, SQUARE = 0x80 };
static const rac1_api* game;
static int taps, remaining, banner;
static char message[96];

static void start(void* user, const rac1_level_info* level) {
    (void)user;
    taps = banner = 0;
    remaining = level->slot == 0 ? SECONDS * 60 : 0;
    if (remaining) {
        snprintf(message, sizeof message, "Tap Square %d times in %d seconds!", GOAL, SECONDS);
        game->log(message);
    }
}

/* Play runs at 60 steps per second. A press on the last step still counts. */
static void step(void* user) {
    (void)user;
    if (!remaining) {
        if (banner) --banner;
        return;
    }
    if (game->pad_pressed() & SQUARE) ++taps;
    --remaining;
    if (taps == GOAL) {
        game->bolts_add(PRIZE);
        snprintf(message, sizeof message, "You win! +%d bolts", PRIZE);
        remaining = 0;  /* stop here so we pay only once */
    } else if (!remaining) {
        snprintf(message, sizeof message, "Time up! %d of %d", taps, GOAL);
    } else {
        return;
    }
    game->log(message);
    banner = 3 * 60;
}

/* Drawing may happen twice per step. Only read the score here. */
static void draw(void* user) {
    (void)user;
    if (remaining || banner)
        game->hud_text(80, 90, 0x80ffffff, message);
}

RAC1_MOD_EXPORT int rac1_mod_main(const rac1_api* api, rac1_mod* mod) {
    game = api;
    mod->size = sizeof *mod;
    mod->level_start = start;
    mod->frame = step;
    mod->hud = draw;
    return 0;
}
