// OpenBlood2's Portable* implementation: the OpenTouch touch-UI contract in
// Clibs_OpenTouch/game_interface.h.
//
// Gameplay input goes in at the engine's action level (InputAction), so it keeps working
// whatever the player rebinds: held actions through MovementControls::held(), commands
// through its queue, look through its touch-camera accumulators. Menus get synthetic keys
// and tap-to-position mouse clicks, which is what they read.
//
// Threading: the Portable* functions run on the touch thread and only write atomics;
// OpenTouch::apply(), called from the frontend's play frame, is the only code that touches
// engine state.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <cmath>

#include <android/log.h>

#include <SDL3/SDL.h>

#include "game_interface.h"

#include "app/movement_controls.h"
#include "mobile/opentouch_input.h"

#define LOG_TAG "OpenBlood2"
#define OB_LOGI(...) ((void)__android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__))

using OpenBlood2::InputAction;
using OpenBlood2::InputActionKind;
namespace OT = OpenBlood2::OpenTouch;

// src/app/main.cpp's main(), renamed by SDL_main.h.
extern "C" int SDL_main(int argc, char *argv[]);

// The SDL window, for the Clibs touch layer (text input).
extern "C" SDL_Window *window = NULL;

static int s_mouseTapMode = 1;
static bool s_autoRenderer = true; // No --opentouch-gpu from the launcher.

// Stick deadzone; past it the deflection is rescaled to 0..1.
static const float MOVE_DEADZONE = 0.05f;

// Look. Mouse mode: screen fractions to the engine's touch-camera window units.
// Joystick mode (gamepad stick, -1..1): radians per second, the engine's own gamepad speeds.
#define LOOK_MOUSE_YAW_SCALE   2.0f
#define LOOK_MOUSE_PITCH_SCALE 2.0f
#define LOOK_JOY_YAW_SCALE     OpenBlood2::gamepad_yaw_speed
#define LOOK_JOY_PITCH_SCALE   OpenBlood2::gamepad_pitch_speed

static std::atomic<bool> s_held[OpenBlood2::input_action_count];
static std::atomic<int> s_presses[OpenBlood2::input_action_count]; // Queued down edges.
static std::atomic<int> s_weaponSlot{-1};
static std::atomic<int> s_alwaysRun{-1};
static std::atomic<float> s_moveFwd{0}, s_moveSide{0};
static std::atomic<float> s_yawMouse{0}, s_pitchMouse{0}; // Accumulated swipe.
static std::atomic<float> s_yawJoy{0}, s_pitchJoy{0};     // Held rates.
static std::atomic<int> s_screen{int(OT::Screen::Menu)};

static void addFloat(std::atomic<float> &value, float delta)
{
    float old = value.load();
    while (!value.compare_exchange_weak(old, old + delta))
    {
    }
}

static void releaseAll()
{
    for (auto &held : s_held)
        held = false;
    s_moveFwd = s_moveSide = 0;
    s_yawJoy = s_pitchJoy = 0;
}

// Written when Vulkan fails with the renderer on Auto; the launcher checks it too.
static std::string vulkanFailedPath()
{
    const char *dir = getenv("BLOOD2_USER_DIR");
    return std::string(dir ? dir : ".") + "/vulkan_failed.txt";
}

bool OT::vulkan_fallback(const std::string &error)
{
    const char *driver = SDL_GetHint(SDL_HINT_GPU_DRIVER);
    if (!s_autoRenderer || (driver && *driver) ||
        (error.find("vk") == std::string::npos && error.find("Vk") == std::string::npos))
        return false;
    FILE *marker = fopen(vulkanFailedPath().c_str(), "wb");
    if (!marker)
        return false;
    fprintf(marker, "%s\n", error.c_str());
    fclose(marker);
    OB_LOGI("Vulkan failed, recorded for OpenGL ES next launch: %s", error.c_str());
    return true;
}

void PortableInit(int argc, const char **argv)
{
    // Preferences, controls, saves and logs go in user_files/openblood2 (the engine creates it).
    const char *userFiles = getenv("USER_FILES");
    if (userFiles && *userFiles)
    {
        static char userDir[1024];
        snprintf(userDir, sizeof(userDir), "%s/openblood2", userFiles);
        setenv("BLOOD2_USER_DIR", userDir, 1);
    }

    OB_LOGI("PortableInit, user dir %s", getenv("BLOOD2_USER_DIR") ? getenv("BLOOD2_USER_DIR") : "(default)");

    // The launcher's renderer choice; the engine rejects unknown arguments, so remove it.
    int out = 0;
    for (int i = 0; i < argc; i++)
    {
        if (!strcmp(argv[i], "--opentouch-gpu") && i + 1 < argc)
        {
            OB_LOGI("GPU driver: %s", argv[i + 1]);
            SDL_SetHint(SDL_HINT_GPU_DRIVER, argv[++i]);
            s_autoRenderer = false;
            continue;
        }
        argv[out++] = argv[i];
    }
    argc = out;

    // Auto after Vulkan failed on this device: OpenGL ES.
    if (s_autoRenderer)
    {
        if (FILE *marker = fopen(vulkanFailedPath().c_str(), "rb"))
        {
            fclose(marker);
            OB_LOGI("GPU driver: gles (Vulkan failed here before: %s)", vulkanFailedPath().c_str());
            SDL_SetHint(SDL_HINT_GPU_DRIVER, "gles");
        }
    }

    SDL_main(argc, (char **) argv);
}

// Synthetic key through the public SDL3 event queue (thread-safe).
static void sendKey(int state, SDL_Scancode scancode)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = state ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.timestamp = SDL_GetTicksNS();
    ev.key.windowID = window ? SDL_GetWindowID(window) : 0;
    ev.key.scancode = scancode;
    ev.key.key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
    ev.key.down = state ? true : false;
    SDL_PushEvent(&ev);
}

// The launcher sends menu actions from the pad on every screen; in play their keys turn, look and use items.
static void menuKey(int state, SDL_Scancode scancode)
{
    static std::atomic<bool> down[SDL_SCANCODE_COUNT];
    // A release always follows its press, whatever the screen has become.
    if (state ? OT::Screen(s_screen.load()) == OT::Screen::Game : !down[scancode])
        return;
    down[scancode] = state != 0;
    sendKey(state, scancode);
}

void PortableBackButton(void)
{
    sendKey(1, SDL_SCANCODE_ESCAPE);
    sendKey(0, SDL_SCANCODE_ESCAPE);
}

int PortableKeyEvent(int state, int code, int unitcode)
{
    // The shared touch layer (keyboard, blank-screen tap) sends SDL scancodes.
    sendKey(state, (SDL_Scancode) code);
    return 0;
}

static void hold(int state, InputAction action)
{
    s_held[size_t(action)] = state != 0;
}

static void press(int state, InputAction action)
{
    if (state)
        s_presses[size_t(action)]++;
}

// Custom buttons: keys with no default binding, for the player to bind in the game's Controls menu.
static const SDL_Scancode s_customKeys[] = {
    SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_M, SDL_SCANCODE_O, SDL_SCANCODE_Q, SDL_SCANCODE_U,
    SDL_SCANCODE_V, SDL_SCANCODE_X, SDL_SCANCODE_Y, SDL_SCANCODE_F7, SDL_SCANCODE_F8, SDL_SCANCODE_F9,
    SDL_SCANCODE_F11, SDL_SCANCODE_F12, SDL_SCANCODE_INSERT, SDL_SCANCODE_HOME, SDL_SCANCODE_PAGEUP,
    SDL_SCANCODE_DELETE, SDL_SCANCODE_END, SDL_SCANCODE_PAGEDOWN, SDL_SCANCODE_KP_MINUS, SDL_SCANCODE_KP_PLUS,
    SDL_SCANCODE_KP_MULTIPLY, SDL_SCANCODE_KP_DIVIDE, SDL_SCANCODE_COMMA, SDL_SCANCODE_PERIOD};

void PortableAction(int state, int action)
{
    if (action >= PORT_ACT_CUSTOM_0 && action <= PORT_ACT_CUSTOM_25)
    {
        sendKey(state, s_customKeys[action - PORT_ACT_CUSTOM_0]);
        return;
    }

    // The menus read raw SDL keys.
    switch (action)
    {
        case PORT_ACT_MENU_UP:      menuKey(state, SDL_SCANCODE_UP); return;
        case PORT_ACT_MENU_DOWN:    menuKey(state, SDL_SCANCODE_DOWN); return;
        case PORT_ACT_MENU_LEFT:    menuKey(state, SDL_SCANCODE_LEFT); return;
        case PORT_ACT_MENU_RIGHT:   menuKey(state, SDL_SCANCODE_RIGHT); return;
        case PORT_ACT_MENU_SELECT:  menuKey(state, SDL_SCANCODE_RETURN); return;
        case PORT_ACT_MENU_BACK:
        case PORT_ACT_MENU_ABORT:   menuKey(state, SDL_SCANCODE_ESCAPE); return;
        case PORT_ACT_MENU_SHOW:    sendKey(state, SDL_SCANCODE_ESCAPE); return;
        case PORT_ACT_MENU_CONFIRM: menuKey(state, SDL_SCANCODE_Y); return;

        case PORT_ACT_MOUSE_LEFT:   MouseButton(state, BUTTON_PRIMARY); return;
        case PORT_ACT_MOUSE_RIGHT:  MouseButton(state, BUTTON_SECONDARY); return;
    }

    switch (action)
    {
        case PORT_ACT_ATTACK:       hold(state, InputAction::FirePrimary); break;
        case PORT_ACT_ALT_ATTACK:   hold(state, InputAction::FireAlternate); break;
        case PORT_ACT_USE:          hold(state, InputAction::Use); break;
        case PORT_ACT_JUMP:
        case PORT_ACT_UP:           hold(state, InputAction::Jump); break;
        case PORT_ACT_DOWN:
        case PORT_ACT_CROUCH:       hold(state, InputAction::Crouch); break;
        case PORT_ACT_TOGGLE_CROUCH:
            if (state)
                hold(!s_held[size_t(InputAction::Crouch)], InputAction::Crouch);
            break;
        case PORT_ACT_SPEED:
        case PORT_ACT_SPRINT:       hold(state, InputAction::Run); break;
        case PORT_ACT_STRAFE:       hold(state, InputAction::Strafe); break;

        // Digital movement / look buttons; the sticks use PortableMove* / Look*.
        case PORT_ACT_FWD:          hold(state, InputAction::MoveForward); break;
        case PORT_ACT_BACK:         hold(state, InputAction::MoveBackward); break;
        case PORT_ACT_MOVE_LEFT:    hold(state, InputAction::StrafeLeft); break;
        case PORT_ACT_MOVE_RIGHT:   hold(state, InputAction::StrafeRight); break;
        case PORT_ACT_LEFT:         hold(state, InputAction::TurnLeft); break;
        case PORT_ACT_RIGHT:        hold(state, InputAction::TurnRight); break;
        case PORT_ACT_LOOK_UP:      hold(state, InputAction::LookUp); break;
        case PORT_ACT_LOOK_DOWN:    hold(state, InputAction::LookDown); break;

        case PORT_ACT_NEXT_WEP:     press(state, InputAction::NextWeapon); break;
        case PORT_ACT_PREV_WEP:     press(state, InputAction::PrevWeapon); break;

        // Inventory: previous / use / next.
        case PORT_ACT_INVNEXT:      press(state, InputAction::NextItem); break;
        case PORT_ACT_INVPREV:      press(state, InputAction::PrevItem); break;
        case PORT_ACT_INVUSE:       press(state, InputAction::UseItem); break;

        // Items with their own key in Blood II.
        case PORT_ACT_MEDKIT:           hold(state, InputAction::Medkit); break;
        case PORT_ACT_FLASH_LIGHT:      hold(state, InputAction::Flashlight); break;
        case PORT_ACT_ZOOM_IN:          hold(state, InputAction::Binoculars); break;
        case PORT_ACT_DF_NIGHT_VISION:  hold(state, InputAction::NightGoggles); break;
        case PORT_ACT_B2_EYE:           hold(state, InputAction::TheEye); break;
        case PORT_ACT_B2_DETONATE:      hold(state, InputAction::Detonate); break;

        case PORT_ACT_B2_DROP_WEAPON:   press(state, InputAction::DropWeapon); break;
        case PORT_ACT_B2_TURN_AROUND:   press(state, InputAction::TurnAround); break;

        case PORT_ACT_THIRD_PERSON: press(state, InputAction::ThirdPerson); break;
        case PORT_ACT_MAP:          press(state, InputAction::Objectives); break;
        case PORT_ACT_QUICKSAVE:    press(state, InputAction::QuickSave); break;
        case PORT_ACT_QUICKLOAD:    press(state, InputAction::QuickLoad); break;

        default:
            // Weapon numbers 1-9, then 0 for the tenth slot (as on the keyboard).
            if (action >= PORT_ACT_WEAP1 && action <= PORT_ACT_WEAP9)
            {
                if (state)
                    s_weaponSlot = action - PORT_ACT_WEAP1;
            }
            else if (action == PORT_ACT_WEAP0 || action == PORT_ACT_WEAP10)
            {
                if (state)
                    s_weaponSlot = 9;
            }
            break;
    }
}

void PortableMove(float fwd, float strafe)
{
    PortableMoveFwd(fwd);
    PortableMoveSide(strafe);
}

void PortableMoveFwd(float fwd)
{
    s_moveFwd = std::clamp(fwd, -1.0f, 1.0f);
}

void PortableMoveSide(float strafe)
{
    s_moveSide = std::clamp(strafe, -1.0f, 1.0f);
}

// The base's look values: positive yaw turns left; positive pitch looks up in mouse mode, down in joystick mode.
void PortableLookPitch(int mode, float pitch)
{
    if (mode == LOOK_MODE_JOYSTICK)
        s_pitchJoy = pitch;
    else
        addFloat(s_pitchMouse, pitch);
}

void PortableLookYaw(int mode, float yaw)
{
    if (mode == LOOK_MODE_JOYSTICK)
        s_yawJoy = yaw;
    else
        addFloat(s_yawMouse, yaw);
}

void PortableMouse(float dx, float dy)
{
    // A bare swipe (no virtual stick) counts as mouse-mode look.
    addFloat(s_yawMouse, dx);
    addFloat(s_pitchMouse, dy);
}

void PortableMouseAbs(float x, float y)
{
}

void PortableMouseButton(int state, int button, float dx, float dy)
{
    if (button == BUTTON_PRIMARY)
        hold(state, InputAction::FirePrimary);
}

void PortableCommand(const char *cmd)
{
}

void PortableAutomapControl(float zoom, float x, float y)
{
}

int PortableShowKeyboard(void)
{
    return 0;
}

// The base's run toggle; the engine's own auto-run (RunLock) follows it.
bool PortableSetAlwaysRun(bool run)
{
    s_alwaysRun = run ? 1 : 0;
    return run;
}

void PortableSetMouseTapMode(int enable)
{
    s_mouseTapMode = enable;
}

int PortableGetMouseTapMode(void)
{
    return s_mouseTapMode;
}

touchscreemode_t PortableGetScreenMode()
{
    // The engine owns its window; take it once SDL has given it focus.
    if (!window)
        window = SDL_GetKeyboardFocus();

    switch (OT::Screen(s_screen.load()))
    {
        case OT::Screen::Game:
            return TS_GAME;
        case OT::Screen::Movie:
        case OT::Screen::Blank:
        case OT::Screen::Credits:
            return TS_BLANK;
        default:
            return TS_MENU;
    }
}

// The blank-screen tap: movies and the credits end on Escape, the other screens continue on Enter.
extern "C" int OpenBlood2_BlankKey(void)
{
    return OT::Screen(s_screen.load()) == OT::Screen::Blank ? SDL_SCANCODE_RETURN : SDL_SCANCODE_ESCAPE;
}

// -------------------------------------------------------------------------
// Engine side (engine thread)
// -------------------------------------------------------------------------
void OT::set_screen(Screen screen)
{
    // Nothing stays held once play stops (the controls are hidden, their releases may be lost).
    if (Screen(s_screen.exchange(int(screen))) == Screen::Game && screen != Screen::Game)
        releaseAll();
}

bool OT::held(InputAction action)
{
    return s_held[size_t(action)];
}

static float stickAxis(float v)
{
    const float magnitude = std::fabs(v);
    if (magnitude <= MOVE_DEADZONE)
        return 0;
    const float scaled = std::min((magnitude - MOVE_DEADZONE) / (1 - MOVE_DEADZONE), 1.0f);
    return v < 0 ? -scaled : scaled;
}

float OT::move_forward()
{
    return stickAxis(s_moveFwd);
}

// The base's strafe is positive to the right.
float OT::move_strafe()
{
    return stickAxis(s_moveSide);
}

void OT::apply(MovementControls &controls, double seconds)
{
    for (size_t i = 0; i < OpenBlood2::input_action_count; i++)
    {
        if (!s_presses[i].exchange(0))
            continue;

        const auto action = InputAction(i);
        if (OpenBlood2::info(action).kind == InputActionKind::Interface)
        {
            // Interface actions are read from key events: send the key the player bound.
            for (const auto &b : controls.bindings.entries)
                if (b.action == action && b.source == OpenBlood2::InputSource::Key)
                {
                    sendKey(1, SDL_Scancode(b.code));
                    sendKey(0, SDL_Scancode(b.code));
                    break;
                }
        }
        else
            controls.pending[i] = true;
    }

    const int slot = s_weaponSlot.exchange(-1);
    if (slot >= 0)
        controls.pending_weapon_slot = slot;

    const int run = s_alwaysRun.exchange(-1);
    if (run >= 0 && controls.run_lock != (run != 0))
        controls.pending[size_t(InputAction::RunLock)] = true;

    // Look, in the engine's touch-camera units (right and down positive).
    const float dt = float(std::clamp(seconds, 0.0, 0.1));
    float x = -s_yawMouse.exchange(0) * LOOK_MOUSE_YAW_SCALE;
    float y = -s_pitchMouse.exchange(0) * LOOK_MOUSE_PITCH_SCALE;
    x += -s_yawJoy * LOOK_JOY_YAW_SCALE * dt / OpenBlood2::touch_yaw_per_width;
    y += s_pitchJoy * LOOK_JOY_PITCH_SCALE * dt / OpenBlood2::touch_pitch_per_height;
    controls.touch_x = std::clamp(controls.touch_x + x, -100.f, 100.f);
    controls.touch_y = std::clamp(controls.touch_y + y, -100.f, 100.f);
}

// Linked with --wrap: every frame's swapchain acquire first updates the touch layer.
extern "C" void frameControlsSDLCallback(void);
extern "C" void SDL_SetSwapBufferCallBack(void (*pt2Func)(void));
extern "C" bool __real_SDL_WaitAndAcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *command_buffer, SDL_Window *window,
                                                             SDL_GPUTexture **swapchain_texture, Uint32 *w, Uint32 *h);

extern "C" bool __wrap_SDL_WaitAndAcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *command_buffer, SDL_Window *window,
                                                             SDL_GPUTexture **swapchain_texture, Uint32 *w, Uint32 *h)
{
    // The GLES driver presents through SDL's buffer swap, which would run the touch frame again.
    static bool swapHookRemoved = false;
    if (!swapHookRemoved)
    {
        SDL_SetSwapBufferCallBack(nullptr);
        swapHookRemoved = true;
    }
    frameControlsSDLCallback();
    return __real_SDL_WaitAndAcquireGPUSwapchainTexture(command_buffer, window, swapchain_texture, w, h);
}
