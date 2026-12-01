#pragma once
// OpenTouch (Android launcher) touch input, implemented in mobile/game_interface.cpp.
// The touch thread writes; the engine thread reads through these calls only.
#include "app/input_actions.h"

#include <string>

namespace OpenBlood2
{
    struct MovementControls;
}

namespace OpenBlood2::OpenTouch
{
    enum class Screen
    {
        Menu,   // Menus and text entry: tap-to-position mouse.
        Game,   // Play: the game controls.
        Movie,  // Startup and cinematic movies: a tap skips (Escape).
        Blank,  // Title and loading screens: a tap continues (Enter).
        Credits // The credits roll: a tap leaves (Escape).
    };
    // Once per frame from the frontend.
    void set_screen(Screen screen);

    // Actions the touch controls hold down (digital movement, fire, use, items, ...).
    bool held(InputAction action);

    // The movement stick, analog in [-1, 1]: forward positive, strafe right positive.
    float move_forward();
    float move_strafe();

    // Once per play frame, before the play input is sampled: queues touch commands
    // (weapon slots, cycling, items), sends bound keys for interface actions, adds look.
    void apply(MovementControls& controls, double seconds);

    // A fatal stop: on a Vulkan error with the renderer on Auto, records it so later Auto
    // launches use OpenGL ES, and returns true (the launcher restarts the game, no dialog).
    bool vulkan_fallback(const std::string& error);
} // namespace OpenBlood2::OpenTouch
