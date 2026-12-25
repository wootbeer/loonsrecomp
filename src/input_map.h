#ifndef LOONS_INPUT_MAP_H
#define LOONS_INPUT_MAP_H

/*
 * Which key and which controller button play each Xbox button, changed in
 * the options overlay (Controls) and saved with the settings. The sticks
 * stay where they are: the left and right sticks, and WASD/IJKL on the
 * keyboard.
 */

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stddef.h>

enum {
    LOONS_IN_A, LOONS_IN_B, LOONS_IN_X, LOONS_IN_Y, LOONS_IN_BLACK, LOONS_IN_WHITE, LOONS_IN_LTRIG, LOONS_IN_RTRIG,
    LOONS_IN_START, LOONS_IN_BACK, LOONS_IN_UP, LOONS_IN_DOWN, LOONS_IN_LEFT, LOONS_IN_RIGHT, LOONS_IN_LTHUMB, LOONS_IN_RTHUMB,
    LOONS_IN_COUNT
};

/* A controller input: a button (SDL_GamepadButton), a trigger
 * (LOONS_PAD_AXIS + SDL_GamepadAxis), or none (-1). */
#define LOONS_PAD_AXIS 100

typedef struct loons_binding {
    SDL_Scancode key;       /* SDL_SCANCODE_UNKNOWN: none */
    int          pad;
    int          mouse;     /* SDL_BUTTON_LEFT..X2, 0: none */
} loons_binding;

#define LOONS_PLAYERS 4

loons_binding *loons_input_bindings(void);          /* player 1's: LOONS_IN_COUNT of them */
loons_binding *loons_input_bindings_for(int player);   /* player 0-3's */
const char *loons_input_button_name(int b);       /* "A", "Start", ... */
void loons_input_reset(void);                     /* the defaults, every player */
void loons_input_reset_player(int player);
/* How far a binding's controller input is pressed, 0..255 (triggers are
 * analog, buttons 0 or 255); 0 without a controller. */
int loons_input_pad_level(SDL_Gamepad *g, int pad);
const char *loons_input_pad_name(int pad);        /* "a", "lefttrigger", "-" */
const char *loons_input_mouse_name(int mouse);    /* "left", ... "-" */
const char *loons_input_pad_label(int pad);       /* short, for the menu: "A", "RB", "LT" */

/* Mouse motion while the game has the mouse (renderer.c adds it, in window
 * pixels; input_hle.c takes it once a game frame). */
void loons_mouse_add(float dx, float dy);
void loons_mouse_take(float *dx, float *dy);
/* Whether the game has the mouse (held in the window): mouse buttons play
 * the game only then, so the click that takes the mouse back does not. */
void loons_mouse_set_captured(bool on);
SDL_MouseButtonFlags loons_mouse_buttons(void);    /* none while not captured */

/* Local multiplayer (Gameplay > Local multiplayer, src/hle/input_hle.c):
 * which device plays each player. Assigned in the menu (Assign players):
 * each player in turn presses a button on their controller, or a key for
 * the keyboard and mouse. Unassigned: the keyboard and the first controller
 * play player 1, further controllers players 2-4 in the order they came. */
enum { LOONS_DEV_NONE, LOONS_DEV_KEYBOARD, LOONS_DEV_PAD };
typedef struct loons_player_dev {
    int            kind;        /* LOONS_DEV_* */
    SDL_JoystickID id;          /* the controller this run (0: find it by guid) */
    char           guid[33];    /* SDL's GUID string: the kind of controller */
    char           name[40];
} loons_player_dev;

bool loons_players_assigned(void);
void loons_player_device(int player, loons_player_dev *out);
void loons_player_found(int player, SDL_JoystickID id);   /* the controller that is theirs this run */
void loons_players_auto(void);                    /* back to the automatic order */
/* Assigning (main thread): start, then each event; the next player to
 * assign, or -1 once done (all four, Escape or F1, or an assigned device
 * pressed again). True: the event was taken. */
void loons_players_assign_start(void);
int loons_players_assigning(void);
bool loons_players_assign_event(const SDL_Event *ev);

/* Settings file lines (config.c): key_<button>=<key name>,
 * pad_<button>=<controller input name>, mouse_<button>=..., player 1's; the
 * same with p2_ .. p4_ for the others; player1..4=keyboard|pad:<guid>:<name>
 * once assigned. */
bool loons_input_load_line(const char *name, const char *value);
size_t loons_input_save(char *out, size_t cap);

#endif
