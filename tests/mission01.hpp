#pragma once
#include "game/session.hpp"

// Orders that take Data's mission 01 to its success: an RW and three RTWs called at once. The
// firefighter pulls the plank off Injured, lets it go and takes an extinguisher; the doctors treat
// Injured2 and Injured, and the paramedics lift them, which starts the cutscene. The falling debris
// throws the burning barrel into the heap and hits worker02. The firefighter puts the heap out,
// and the three victims leave in the RTWs.
inline void order_mission_01(game::Session& session) {
    session.call("RW", -780, 1080, 0);
    session.call("RTW", -560, 1260, 0);
    session.call("RTW", -720, 1040, 0);
    session.call("RTW", -1100, 1000, 0);
    for (const char* vehicle : {"#96308", "#96310", "#96313", "#96316"}) session.issue("EmptyCar", vehicle, vehicle, 30000);
    session.issue("Pull", "#96309", "Plank", 32000);
    session.issue("Heal", "#96311", "Injured2", 32000);
    session.issue("StopPull", "#96309", "#96309", 36000);
    session.issue("Heal", "#96314", "Injured", 37000);
    session.issue("GetExtinguisher", "#96309", "#96308", 37000);
    session.issue("Lift", "#96312", "Injured2", 50000);
    session.issue("Lift", "#96315", "Injured", 50000);
    session.issue("Extinguish", "#96309", "Heap", 60000);
    session.issue("Heal", "#96317", "worker02", 62000);
    session.issue("EnterCar", "#96312", "#96310", 65000);
    session.issue("EnterCar", "#96315", "#96313", 65000);
    session.issue("EnterCar", "#96311", "#96310", 65000);
    session.issue("EnterCar", "#96314", "#96313", 65000);
    session.issue("Lift", "#96318", "worker02", 75000);
    session.issue("GoHome", "#96310", "#96310", 80000);
    session.issue("GoHome", "#96313", "#96313", 80000);
    session.issue("EnterCar", "#96318", "#96316", 90000);
    session.issue("EnterCar", "#96317", "#96316", 90000);
    session.issue("GoHome", "#96316", "#96316", 110000);
}
