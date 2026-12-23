#pragma once

namespace tadm::pages
{
    // Every page, in the order the menu shows them. The kit adds Settings after them.
    void Add();

    // Once the settings are read, long before the game has a window.
    void Loaded();

    void AddSquad();
    void AddMarines();
    void AddMission();
    void AddTravel();
    void AddOtago();
    void AddTools();
}
