#pragma once
#include <string>
// Saves the few parts of the game's code that show up in its longest frames, as
// they are in memory, for reading. Changes nothing in the game.
void SaveCodeForStudy(const std::wstring& path);
