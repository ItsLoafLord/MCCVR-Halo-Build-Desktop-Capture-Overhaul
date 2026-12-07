#include "../src/common/vr_turn_mode.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#endif
#include "../src/common/controls_diagram_logic.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <cassert>
#include <iostream>

int main()
{
    assert(VrTurnAllowed(false, false));
    assert(VrTurnAllowed(false, true));
    assert(!VrTurnAllowed(true, false));
    assert(VrTurnAllowed(true, true));

    controls_diagram::Setup foot{};
    foot.context = controls_diagram::Context::OnFoot;
    foot.game = GameTitle::Halo3;

    controls_diagram::Gestures g{};
    g.turnDisableOnFoot = true;
    const auto footLabels = controls_diagram::BuiltIns(foot, g);
    assert(footLabels[controls_diagram::RightStick].size() == 1);
    assert(footLabels[controls_diagram::RightStick][0] == "No stick turn (IRL only)");

    controls_diagram::Setup vehicle{};
    vehicle.context = controls_diagram::Context::Vehicle;
    vehicle.game = GameTitle::Halo3;
    const auto vehicleLabels = controls_diagram::BuiltIns(vehicle, g);
    assert(vehicleLabels[controls_diagram::RightStick].size() == 1);
    assert(vehicleLabels[controls_diagram::RightStick][0] == "Smooth turn");

    std::cout << "vr_turn_mode_tests passed\n";
    return 0;
}
