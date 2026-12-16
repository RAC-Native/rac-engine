#pragma once
// rac/input/codes.h: the numbers of the keys, the mouse's buttons and the gamepad's as rac/input/host_input.h keeps them. GLFW's own
// (a game on GLFW hands its numbers over as they are; check_glfw.h compares them at compile time), so that neither the
// engine nor a game on another window library needs its header. (SDL's gamepad buttons and axes are in the same order: South, East,
// West, North are A, B, X, Y; its scancodes are not these numbers.)

namespace rac::host_input {

enum KeyCode : int {
    KEY_SPACE = 32, KEY_APOSTROPHE = 39, KEY_COMMA = 44, KEY_MINUS = 45, KEY_PERIOD = 46, KEY_SLASH = 47, KEY_0 = 48,
    KEY_1 = 49, KEY_2 = 50, KEY_3 = 51, KEY_4 = 52, KEY_5 = 53, KEY_6 = 54, KEY_7 = 55, KEY_8 = 56, KEY_9 = 57,
    KEY_SEMICOLON = 59, KEY_EQUAL = 61, KEY_A = 65, KEY_B = 66, KEY_C = 67, KEY_D = 68, KEY_E = 69, KEY_F = 70,
    KEY_G = 71, KEY_H = 72, KEY_I = 73, KEY_J = 74, KEY_K = 75, KEY_L = 76, KEY_M = 77, KEY_N = 78, KEY_O = 79,
    KEY_P = 80, KEY_Q = 81, KEY_R = 82, KEY_S = 83, KEY_T = 84, KEY_U = 85, KEY_V = 86, KEY_W = 87, KEY_X = 88,
    KEY_Y = 89, KEY_Z = 90, KEY_LEFT_BRACKET = 91, KEY_BACKSLASH = 92, KEY_RIGHT_BRACKET = 93, KEY_GRAVE_ACCENT = 96,
    KEY_WORLD_1 = 161, KEY_WORLD_2 = 162, KEY_ESCAPE = 256, KEY_ENTER = 257, KEY_TAB = 258, KEY_BACKSPACE = 259,
    KEY_INSERT = 260, KEY_DELETE = 261, KEY_RIGHT = 262, KEY_LEFT = 263, KEY_DOWN = 264, KEY_UP = 265,
    KEY_PAGE_UP = 266, KEY_PAGE_DOWN = 267, KEY_HOME = 268, KEY_END = 269, KEY_CAPS_LOCK = 280, KEY_SCROLL_LOCK = 281,
    KEY_NUM_LOCK = 282, KEY_PRINT_SCREEN = 283, KEY_PAUSE = 284, KEY_F1 = 290, KEY_F2 = 291, KEY_F3 = 292,
    KEY_F4 = 293, KEY_F5 = 294, KEY_F6 = 295, KEY_F7 = 296, KEY_F8 = 297, KEY_F9 = 298, KEY_F10 = 299, KEY_F11 = 300,
    KEY_F12 = 301, KEY_F13 = 302, KEY_F14 = 303, KEY_F15 = 304, KEY_F16 = 305, KEY_F17 = 306, KEY_F18 = 307,
    KEY_F19 = 308, KEY_F20 = 309, KEY_F21 = 310, KEY_F22 = 311, KEY_F23 = 312, KEY_F24 = 313, KEY_F25 = 314,
    KEY_KP_0 = 320, KEY_KP_1 = 321, KEY_KP_2 = 322, KEY_KP_3 = 323, KEY_KP_4 = 324, KEY_KP_5 = 325, KEY_KP_6 = 326,
    KEY_KP_7 = 327, KEY_KP_8 = 328, KEY_KP_9 = 329, KEY_KP_DECIMAL = 330, KEY_KP_DIVIDE = 331, KEY_KP_MULTIPLY = 332,
    KEY_KP_SUBTRACT = 333, KEY_KP_ADD = 334, KEY_KP_ENTER = 335, KEY_KP_EQUAL = 336, KEY_LEFT_SHIFT = 340,
    KEY_LEFT_CONTROL = 341, KEY_LEFT_ALT = 342, KEY_LEFT_SUPER = 343, KEY_RIGHT_SHIFT = 344, KEY_RIGHT_CONTROL = 345,
    KEY_RIGHT_ALT = 346, KEY_RIGHT_SUPER = 347, KEY_MENU = 348,
    KEY_LAST = 348,
};
enum PadButtonCode : int {
    PAD_A = 0, PAD_B = 1, PAD_X = 2, PAD_Y = 3, PAD_LEFT_BUMPER = 4, PAD_RIGHT_BUMPER = 5, PAD_BACK = 6,
    PAD_START = 7, PAD_GUIDE = 8, PAD_LEFT_THUMB = 9, PAD_RIGHT_THUMB = 10, PAD_DPAD_UP = 11, PAD_DPAD_RIGHT = 12,
    PAD_DPAD_DOWN = 13, PAD_DPAD_LEFT = 14,
};
enum PadAxisCode : int {
    AXIS_LEFT_X = 0, AXIS_LEFT_Y = 1, AXIS_RIGHT_X = 2, AXIS_RIGHT_Y = 3, AXIS_LEFT_TRIGGER = 4,
    AXIS_RIGHT_TRIGGER = 5,
};
enum MouseButtonCode : int {
    MOUSE_1 = 0, MOUSE_LEFT = 0, MOUSE_2 = 1, MOUSE_RIGHT = 1, MOUSE_3 = 2, MOUSE_MIDDLE = 2, MOUSE_4 = 3,
    MOUSE_5 = 4, MOUSE_6 = 5, MOUSE_7 = 6, MOUSE_8 = 7,
};

}  // namespace rac::host_input
